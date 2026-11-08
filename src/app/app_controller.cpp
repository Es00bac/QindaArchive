// SPDX-License-Identifier: LGPL-3.0-or-later
#include "app_controller.h"
#include "app_options.h"
#include "archive_document.h"
#include "archive_service.h"
#include "engine_registry.h"
#include "format_detector.h"
#include "format_registry.h"
#include "formatting.h"
#include "job.h"
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

using namespace qa;

AppController::AppController(QObject *parent)
    : QObject(parent)
    , m_settings(QStringLiteral("Qinda"), QStringLiteral("QindaArchive"))
{
    pruneCache();
}

void AppController::pruneCache()
{
    // Files opened from archives and drag sources live in the cache; drop
    // anything older than two days so it never grows without bound.
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    const QDateTime cutoff = QDateTime::currentDateTime().addDays(-2);
    for (const QString &area : { QStringLiteral("open"), QStringLiteral("drag") }) {
        QDir dir(cache + QLatin1Char('/') + area);
        for (const QFileInfo &info : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (info.lastModified() < cutoff)
                QDir(info.absoluteFilePath()).removeRecursively();
    }
}

AppController::~AppController()
{
    // Running jobs reference their workers' captures; cancel and let the
    // thread pool drain before QObjects go away.
    for (const auto &job : m_jobs)
        if (job && job->running())
            job->cancel();
}

QVariantList AppController::documents() const
{
    QVariantList out;
    for (const auto &d : m_documents)
        if (d)
            out << QVariant::fromValue<QObject *>(d.data());
    return out;
}

void AppController::setCurrentIndex(int index)
{
    if (index < -1 || index >= m_documents.size() || index == m_current)
        return;
    m_current = index;
    emit currentChanged();
}

QObject *AppController::current() const
{
    return m_current >= 0 && m_current < m_documents.size() ? m_documents.at(m_current).data() : nullptr;
}

QVariantList AppController::jobs() const
{
    QVariantList out;
    for (const auto &j : m_jobs)
        if (j)
            out << QVariant::fromValue<QObject *>(j.data());
    return out;
}

int AppController::activeJobs() const
{
    int n = 0;
    for (const auto &j : m_jobs)
        if (j && j->running())
            ++n;
    return n;
}

QObject *AppController::promptJob() const
{
    for (const auto &j : m_jobs)
        if (j && !j->prompt().isEmpty())
            return j.data();
    return nullptr;
}

void AppController::adoptJob(Job *job)
{
    job->setParent(this);
    m_jobs << job;
    connect(job, &Job::promptChanged, this, &AppController::promptJobChanged);
    connect(job, &Job::stateChanged, this, &AppController::jobsChanged);
    connect(job, &Job::finished, this, [this, job](bool ok) {
        if (!ok && job->state() == QLatin1String("failed") && job->kind() != QLatin1String("open"))
            emit notify(job->title() + QStringLiteral(" failed"), job->message(), QStringLiteral("danger"));
        else if (ok && !job->warnings().isEmpty())
            emit notify(job->title(), job->warnings().first()
                            + (job->warnings().size() > 1 ? QStringLiteral(" (+%1 more)").arg(job->warnings().size() - 1) : QString()),
                        QStringLiteral("warning"));
        if (!ok && job->state() == QLatin1String("failed"))
            m_batchFailed = true;
        checkBatchDone();
    });
    emit jobsChanged();
}

void AppController::open(const QString &pathOrUrl)
{
    const QString path = QFileInfo(toLocalPath(pathOrUrl)).absoluteFilePath();
    for (int i = 0; i < m_documents.size(); ++i) {
        if (m_documents.at(i) && m_documents.at(i)->path() == path) {
            setCurrentIndex(i);
            return;
        }
    }
    auto *doc = new ArchiveDocument(path, this);
    connect(doc, &ArchiveDocument::jobStarted, this, &AppController::adoptJob);
    connect(doc, &ArchiveDocument::message, this, &AppController::notify);
    connect(doc, &ArchiveDocument::loaded, this, [this, path] { addRecent(path); });
    m_documents << doc;
    emit documentsChanged();
    m_current = int(m_documents.size()) - 1;
    emit currentChanged();
    doc->reload();
}

void AppController::openUrls(const QVariantList &urls)
{
    for (const QVariant &u : urls)
        open(toLocalPath(u));
}

void AppController::closeDocument(int index)
{
    if (index < 0 || index >= m_documents.size())
        return;
    QPointer<ArchiveDocument> doc = m_documents.takeAt(index);
    if (m_current >= m_documents.size())
        m_current = int(m_documents.size()) - 1;
    emit documentsChanged();
    emit currentChanged();
    if (doc)
        doc->deleteLater();   // jobs belong to this controller and finish on their own
}

void AppController::reloadCurrent()
{
    if (auto *doc = qobject_cast<ArchiveDocument *>(current()))
        doc->reload();
}

QString AppController::toLocalPath(const QVariant &url) const
{
    if (url.canConvert<QUrl>() && url.typeId() == QMetaType::QUrl)
        return url.toUrl().toLocalFile();
    const QString s = url.toString();
    if (s.startsWith(QLatin1String("file:")))
        return QUrl(s).toLocalFile();
    return s;
}

QStringList AppController::toLocalPaths(const QVariantList &urls) const
{
    QStringList out;
    for (const QVariant &u : urls) {
        const QString p = toLocalPath(u);
        if (!p.isEmpty())
            out << p;
    }
    return out;
}

bool AppController::isArchive(const QString &path) const
{
    const QFileInfo info(path);
    if (!info.isFile())
        return false;
    const Detection d = FormatDetector::detect(info.absoluteFilePath());
    if (d.formatId.isEmpty())
        return false;
    // Executables and disk images are only "archives" when named like one.
    const FormatSpec *spec = FormatRegistry::instance().byId(d.formatId);
    if (spec && (spec->kind == FormatKind::Installer || spec->kind == FormatKind::DiskImage) && !d.sfx)
        return !FormatRegistry::instance().idForFileName(path).isEmpty() && d.formatId != QLatin1String("exe");
    return true;
}

QVariantMap AppController::formatInfo(const QString &formatId) const
{
    QVariantMap m;
    const FormatSpec *f = FormatRegistry::instance().byId(formatId);
    if (!f)
        return m;
    const Capabilities caps = EngineRegistry::instance().capabilitiesFor(formatId);
    QVariantList methods;
    for (const MethodSpec &ms : f->methods)
        methods << QVariantMap { { QStringLiteral("value"), ms.id }, { QStringLiteral("text"), ms.label } };
    m[QStringLiteral("id")] = f->id;
    m[QStringLiteral("name")] = f->name;
    m[QStringLiteral("description")] = f->description;
    m[QStringLiteral("suffix")] = FormatRegistry::instance().defaultSuffix(f->id);
    m[QStringLiteral("kind")] = formatKindName(f->kind);
    m[QStringLiteral("singleFile")] = f->singleFile;
    m[QStringLiteral("hasLevels")] = f->hasLevels;
    m[QStringLiteral("defaultLevel")] = f->defaultLevel;
    m[QStringLiteral("methods")] = methods;
    m[QStringLiteral("canCreate")] = caps.testFlag(Capability::Create);
    m[QStringLiteral("canEncrypt")] = caps.testFlag(Capability::Encrypt);
    m[QStringLiteral("canEncryptHeaders")] = caps.testFlag(Capability::EncryptHeaders);
    m[QStringLiteral("canVolumes")] = caps.testFlag(Capability::Volumes);
    m[QStringLiteral("canSolid")] = caps.testFlag(Capability::Solid);
    m[QStringLiteral("canComment")] = caps.testFlag(Capability::Comment);
    return m;
}

QString AppController::formatForFileName(const QString &fileName) const
{
    return FormatRegistry::instance().idForFileName(fileName);
}

QVariantList AppController::createFormats() const
{
    QVariantList out;
    for (const QString &id : EngineRegistry::instance().creatableFormats())
        out << formatInfo(id);
    return out;
}

QVariantList AppController::supportMatrix() const
{
    QVariantList out;
    auto &registry = EngineRegistry::instance();
    for (const FormatSpec &f : FormatRegistry::instance().formats()) {
        QStringList readers, writers;
        for (Engine *e : registry.engines()) {
            if (!registry.isAvailable(e->id()))
                continue;
            const Capabilities c = e->capabilities(f.id);
            if (c.testFlag(Capability::List))
                readers << e->displayName();
            if (c.testFlag(Capability::Create) || c.testFlag(Capability::Add))
                writers << e->displayName();
        }
        QStringList hints;
        for (const QString &id : f.readEngines + f.writeEngines)
            if (Engine *e = registry.byId(id); e && !registry.isAvailable(id) && !e->probe().missingHint.isEmpty())
                hints << e->probe().missingHint;
        hints.removeDuplicates();
        QStringList exts;
        for (const QString &x : f.extensions.mid(0, 6))
            exts << QLatin1Char('.') + x;
        out << QVariantMap {
            { QStringLiteral("id"), f.id }, { QStringLiteral("name"), f.name },
            { QStringLiteral("kind"), formatKindName(f.kind) },
            { QStringLiteral("extensions"), exts.join(QStringLiteral(" ")) },
            { QStringLiteral("read"), !readers.isEmpty() }, { QStringLiteral("write"), !writers.isEmpty() },
            { QStringLiteral("readers"), readers.join(QStringLiteral(", ")) },
            { QStringLiteral("writers"), writers.join(QStringLiteral(", ")) },
            { QStringLiteral("hint"), hints.join(QStringLiteral("; ")) },
        };
    }
    return out;
}

QVariantList AppController::backends() const
{
    QVariantList out;
    auto &registry = EngineRegistry::instance();
    for (Engine *e : registry.engines()) {
        const EngineStatus s = e->probe();
        int formats = 0;
        for (const FormatSpec &f : FormatRegistry::instance().formats())
            if (e->capabilities(f.id) != Capability::None)
                ++formats;
        out << QVariantMap {
            { QStringLiteral("id"), e->id() }, { QStringLiteral("name"), e->displayName() },
            { QStringLiteral("available"), registry.isAvailable(e->id()) },
            { QStringLiteral("version"), s.version }, { QStringLiteral("programs"), s.programs.join(QStringLiteral(", ")) },
            { QStringLiteral("hint"), s.missingHint }, { QStringLiteral("notes"), s.notes },
            { QStringLiteral("formats"), formats },
        };
    }
    return out;
}

void AppController::refreshBackends() { emit backendsChanged(); }

QStringList AppController::recentArchives() const
{
    QStringList out;
    for (const QString &p : m_settings.value(QStringLiteral("recent")).toStringList())
        if (QFileInfo::exists(p))
            out << p;
    return out;
}

void AppController::addRecent(const QString &path)
{
    QStringList list = m_settings.value(QStringLiteral("recent")).toStringList();
    list.removeAll(path);
    list.prepend(path);
    m_settings.setValue(QStringLiteral("recent"), list.mid(0, 12));
    emit recentChanged();
}

void AppController::clearRecent()
{
    m_settings.remove(QStringLiteral("recent"));
    emit recentChanged();
}

QStringList AppController::openMimeTypes() const { return FormatRegistry::instance().allMimeTypes(); }
QString AppController::homeDir() const { return QDir::homePath(); }
QString AppController::version() const { return QStringLiteral(QINDAARCHIVE_VERSION); }

QString AppController::overwritePolicy() const
{
    return m_settings.value(QStringLiteral("overwrite"), QStringLiteral("ask")).toString();
}
void AppController::setOverwritePolicy(const QString &v) { m_settings.setValue(QStringLiteral("overwrite"), v); emit settingsChanged(); }
bool AppController::openAfterExtract() const { return m_settings.value(QStringLiteral("openAfterExtract"), false).toBool(); }
void AppController::setOpenAfterExtract(bool v) { m_settings.setValue(QStringLiteral("openAfterExtract"), v); emit settingsChanged(); }
QString AppController::lastFormat() const { return m_settings.value(QStringLiteral("lastFormat"), QStringLiteral("zip")).toString(); }
void AppController::setLastFormat(const QString &v) { m_settings.setValue(QStringLiteral("lastFormat"), v); emit settingsChanged(); }
QString AppController::lastExtractDir() const { return m_settings.value(QStringLiteral("lastExtractDir")).toString(); }
void AppController::setLastExtractDir(const QString &v) { m_settings.setValue(QStringLiteral("lastExtractDir"), v); emit settingsChanged(); }

QString AppController::withSuffix(const QString &name, const QString &formatId) const
{
    const QString suffix = FormatRegistry::instance().defaultSuffix(formatId);
    QString base = name.trimmed();
    if (!FormatRegistry::instance().idForFileName(base).isEmpty())
        base = FormatRegistry::instance().baseName(base);
    return base + suffix;
}

QVariantMap AppController::suggestCreate(const QStringList &paths, const QString &formatId) const
{
    QString folder = QDir::homePath();
    QString name = QStringLiteral("Archive");
    const FormatSpec *spec = FormatRegistry::instance().byId(formatId);
    const QString suffix = FormatRegistry::instance().defaultSuffix(formatId);
    if (!paths.isEmpty()) {
        const QFileInfo first(paths.first());
        folder = first.absolutePath();
        if (paths.size() == 1 && spec && spec->singleFile)
            name = first.fileName();                        // report.pdf -> report.pdf.gz
        else if (paths.size() == 1)
            name = first.isDir() ? first.fileName() : first.completeBaseName();
        else if (!QFileInfo(folder).fileName().isEmpty())
            name = QFileInfo(folder).fileName();
    }
    QString path = QDir(folder).absoluteFilePath(name + suffix);
    for (int n = 2; QFileInfo::exists(path) && n < 1000; ++n)
        path = QDir(folder).absoluteFilePath(QStringLiteral("%1 (%2)%3").arg(name).arg(n).arg(suffix));
    return { { QStringLiteral("folder"), folder }, { QStringLiteral("name"), QFileInfo(path).fileName() },
             { QStringLiteral("path"), path } };
}

bool AppController::exists(const QString &path) const { return QFileInfo::exists(path); }

Job *AppController::createArchive(const QVariantMap &opts)
{
    CreateRequest req;
    req.archivePath = opts.value(QStringLiteral("output")).toString();
    req.formatId = opts.value(QStringLiteral("format")).toString();
    req.options = compressionFromMap(opts);
    for (const QString &p : opts.value(QStringLiteral("paths")).toStringList()) {
        const QFileInfo info(p);
        req.items << SourceItem { info.absoluteFilePath(), info.fileName() };
    }
    const bool replace = opts.value(QStringLiteral("replace")).toBool();
    const bool openAfter = opts.value(QStringLiteral("openAfter")).toBool();
    setLastFormat(req.formatId);
    auto *job = new Job(QStringLiteral("create"), QStringLiteral("Creating %1").arg(QFileInfo(req.archivePath).fileName()), this);
    adoptJob(job);
    QPointer<AppController> self(this);
    const QString output = req.archivePath;
    job->start([req, replace](OperationContext &ctx, const Interaction &) {
                   return ArchiveService().create(req, replace, ctx);
               },
               [self, output, openAfter](Job *j, const Result &r) {
                   QString produced = output;
                   if (!QFileInfo::exists(produced) && QFileInfo::exists(output + QStringLiteral(".001")))
                       produced = output + QStringLiteral(".001");
                   j->setResultPath(produced);
                   if (self && r.ok() && openAfter)
                       self->open(produced);
               });
    return job;
}

void AppController::extractFiles(const QStringList &archives, const QString &destination)
{
    const OverwritePolicy policy = overwritePolicyFromString(overwritePolicy());
    for (const QString &archive : archives) {
        const QString path = QFileInfo(toLocalPath(archive)).absoluteFilePath();
        auto *job = new Job(QStringLiteral("extract"), QStringLiteral("Extracting %1").arg(QFileInfo(path).fileName()), this);
        adoptJob(job);
        auto dest = std::make_shared<QString>();
        job->start([path, destination, policy, dest](OperationContext &ctx, const Interaction &ui) {
                       ArchiveService service;
                       const OpenResult opened = service.open(path, ctx, ui);
                       if (!opened.result.ok())
                           return opened.result;
                       const QString base = destination.isEmpty() ? QFileInfo(path).absolutePath() : destination;
                       *dest = ArchiveService::smartDestination(opened.listing, path, base);
                       ExtractPlan plan;
                       plan.archive = { opened.listing.info.volumes.value(0, path), opened.listing.info.formatId };
                       plan.password = opened.password;
                       plan.destination = *dest;
                       plan.overwrite = policy;
                       return service.extract(plan, opened.listing, ctx, ui).result;
                   },
                   [dest](Job *j, const Result &) { j->setResultPath(*dest); });
    }
}

void AppController::openPath(const QString &path) const
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void AppController::revealPath(const QString &path) const
{
    const QFileInfo info(path);
    QDesktopServices::openUrl(QUrl::fromLocalFile(info.isDir() ? info.absoluteFilePath() : info.absolutePath()));
}

void AppController::clearFinishedJobs()
{
    for (int i = int(m_jobs.size()) - 1; i >= 0; --i) {
        Job *j = m_jobs.at(i);
        if (!j || !j->running()) {
            m_jobs.removeAt(i);
            if (j)
                j->deleteLater();
        }
    }
    emit jobsChanged();
}

void AppController::dismissJob(QObject *object)
{
    auto *job = qobject_cast<Job *>(object);
    if (!job || job->running())
        return;
    m_jobs.removeAll(job);
    job->deleteLater();
    emit jobsChanged();
}

QString AppController::humanSize(double bytes) const { return fmt::size(qint64(bytes)); }
QString AppController::parentDir(const QString &path) const { return QFileInfo(path).absolutePath(); }
QString AppController::fileName(const QString &path) const { return QFileInfo(path).fileName(); }

void AppController::setBatch(const QString &mode, const QStringList &paths, const QString &argument)
{
    m_batchMode = mode;
    m_batchArgument = argument;
    for (const QString &p : paths)
        m_batchPaths << QFileInfo(toLocalPath(p)).absoluteFilePath();
}

void AppController::startBatch()
{
    if (m_batchMode == QLatin1String("extract-here"))
        extractFiles(m_batchPaths, {});
    else if (m_batchMode == QLatin1String("extract-to"))
        extractFiles(m_batchPaths, QFileInfo(m_batchArgument).absoluteFilePath());
    else if (m_batchMode == QLatin1String("extract"))
        emit extractRequested(m_batchPaths);
    else if (m_batchMode == QLatin1String("compress"))
        emit createRequested(m_batchPaths);
    else if (m_batchMode == QLatin1String("compress-as")) {
        const QVariantMap s = suggestCreate(m_batchPaths, m_batchArgument);
        createArchive({ { QStringLiteral("paths"), m_batchPaths }, { QStringLiteral("format"), m_batchArgument },
                        { QStringLiteral("output"), s.value(QStringLiteral("path")) } });
    } else if (m_batchMode == QLatin1String("add-to")) {
        auto *doc = new ArchiveDocument(m_batchArgument, this);
        connect(doc, &ArchiveDocument::jobStarted, this, &AppController::adoptJob);
        const QStringList paths = m_batchPaths;
        connect(doc, &ArchiveDocument::loaded, this, [doc, paths] {
            if (!doc->property("added").toBool()) {
                doc->setProperty("added", true);
                doc->addPaths(paths, {});
            }
        });
        connect(doc, &ArchiveDocument::stateChanged, this, [this, doc] {
            if (doc->state() == QLatin1String("error")) {
                m_batchFailed = true;
                emit notify(QStringLiteral("Cannot open archive"), doc->errorText(), QStringLiteral("danger"));
                checkBatchDone();
            }
        });
        doc->reload();
    }
}

void AppController::checkBatchDone()
{
    if (m_batchMode.isEmpty())
        return;
    if ((m_batchMode == QLatin1String("compress") || m_batchMode == QLatin1String("extract")) && m_jobs.isEmpty())
        return;
    if (activeJobs() > 0)
        return;
    // add-to: the document reloads after the update; wait for that job too.
    for (const auto &j : m_jobs)
        if (j && j->running())
            return;
    emit batchFinished(m_batchFailed ? 1 : 0);
}
