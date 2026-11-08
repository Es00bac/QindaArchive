// SPDX-License-Identifier: LGPL-3.0-or-later
#include "archive_document.h"
#include "app_options.h"
#include "engine_registry.h"
#include "format_registry.h"
#include "formatting.h"
#include "job.h"
#include "path_safety.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QUrl>

using namespace qa;

ArchiveDocument::ArchiveDocument(const QString &path, QObject *parent)
    : QObject(parent)
    , m_path(QFileInfo(path).absoluteFilePath())
{
}

QString ArchiveDocument::fileName() const { return QFileInfo(m_path).fileName(); }
QString ArchiveDocument::archiveDir() const { return QFileInfo(m_path).absolutePath(); }

QString ArchiveDocument::formatName() const
{
    const FormatSpec *spec = FormatRegistry::instance().byId(formatId());
    QString name = spec ? spec->name : m_opened.listing.info.formatName;
    if (!m_opened.detection.note.isEmpty() && !m_opened.detection.note.startsWith(QLatin1String("detected")))
        name += QStringLiteral(" (%1)").arg(m_opened.detection.note);
    return name;
}

QString ArchiveDocument::engineName() const
{
    Engine *e = EngineRegistry::instance().byId(m_opened.engineId);
    return e ? e->displayName() : m_opened.engineId;
}

bool ArchiveDocument::encrypted() const
{
    return m_opened.listing.info.encryptedEntries || m_opened.listing.info.encryptedHeaders;
}

bool ArchiveDocument::singleFile() const
{
    const FormatSpec *spec = FormatRegistry::instance().byId(formatId());
    return spec && spec->singleFile;
}

QString ArchiveDocument::summary() const
{
    if (m_state != QLatin1String("ready"))
        return {};
    QString s = QStringLiteral("%1 %2, %3 %4 · %5")
                    .arg(m_tree.fileCount()).arg(m_tree.fileCount() == 1 ? QStringLiteral("file") : QStringLiteral("files"))
                    .arg(m_tree.folderCount()).arg(m_tree.folderCount() == 1 ? QStringLiteral("folder") : QStringLiteral("folders"))
                    .arg(fmt::size(m_tree.totalSize()));
    const qint64 physical = m_opened.listing.info.physicalSize;
    if (physical > 0 && m_tree.totalSize() > 0)
        s += QStringLiteral(" → %1 (%2)").arg(fmt::size(physical), fmt::ratio(physical, m_tree.totalSize()));
    return s;
}

QVariantList ArchiveDocument::properties() const
{
    QVariantList rows;
    auto add = [&rows](const QString &key, const QString &value) {
        if (!value.isEmpty())
            rows << QVariantMap { { QStringLiteral("key"), key }, { QStringLiteral("value"), value } };
    };
    const ArchiveInfo &info = m_opened.listing.info;
    auto yes = [](bool b) { return b ? QStringLiteral("Yes") : QStringLiteral("No"); };
    add(QStringLiteral("Name"), fileName());
    add(QStringLiteral("Location"), archiveDir());
    add(QStringLiteral("Format"), formatName());
    if (!info.formatName.isEmpty() && info.formatName != formatName())
        add(QStringLiteral("Reported as"), info.formatName);
    add(QStringLiteral("Opened with"), engineName());
    add(QStringLiteral("Size on disk"), fmt::size(info.physicalSize));
    add(QStringLiteral("Uncompressed"), fmt::size(m_tree.totalSize()));
    add(QStringLiteral("Ratio"), fmt::ratio(info.physicalSize, m_tree.totalSize()));
    add(QStringLiteral("Files"), QString::number(m_tree.fileCount()));
    add(QStringLiteral("Folders"), QString::number(m_tree.folderCount()));
    add(QStringLiteral("Method"), info.method);
    add(QStringLiteral("Solid"), yes(info.solid));
    add(QStringLiteral("Encrypted files"), yes(info.encryptedEntries));
    add(QStringLiteral("Encrypted names"), yes(info.encryptedHeaders));
    if (info.multiVolume)
        add(QStringLiteral("Volumes"), QString::number(info.volumes.size()));
    if (info.isSfx)
        add(QStringLiteral("Self-extracting"), yes(true));
    if (info.hasRecoveryRecord)
        add(QStringLiteral("Recovery record"), yes(true));
    add(QStringLiteral("Modified"), fmt::dateTime(QFileInfo(m_path).lastModified()));
    add(QStringLiteral("Read-only"), readOnly() ? QStringLiteral("Yes — the installed backends cannot modify this archive")
                                                : QStringLiteral("No"));
    for (auto it = info.extra.cbegin(); it != info.extra.cend(); ++it)
        add(it.key(), it.value().toString());
    add(QStringLiteral("Comment"), info.comment);
    return rows;
}

QVariantList ArchiveDocument::breadcrumb() const
{
    QVariantList out;
    out << QVariantMap { { QStringLiteral("id"), QStringLiteral("/") }, { QStringLiteral("label"), fileName() } };
    if (!m_search.isEmpty()) {
        out << QVariantMap { { QStringLiteral("id"), QStringLiteral("?search") },
                             { QStringLiteral("label"), QStringLiteral("Search: %1").arg(m_search) } };
        return out;
    }
    QString acc;
    for (const QString &part : m_folder.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        acc = joinEntryPath(acc, part);
        out << QVariantMap { { QStringLiteral("id"), acc }, { QStringLiteral("label"), part } };
    }
    return out;
}

QString ArchiveDocument::smartDestination() const
{
    return ArchiveService::smartDestination(m_opened.listing, m_path, archiveDir());
}

bool ArchiveDocument::smartCreatesFolder() const
{
    bool creates = false;
    ArchiveService::smartDestination(m_opened.listing, m_path, archiveDir(), &creates);
    return creates;
}

ArchiveRef ArchiveDocument::ref() const
{
    return { m_opened.listing.info.volumes.value(0, m_path), formatId() };
}

Job *ArchiveDocument::startJob(const QString &kind, const QString &title,
                               std::function<Result(OperationContext &, const Interaction &, Job *)> work,
                               std::function<void(Job *, const Result &)> done)
{
    auto *job = new Job(kind, title, parent() ? parent() : this);
    ++m_busy;
    emit busyChanged();
    QPointer<ArchiveDocument> self(this);
    job->start([work, job](OperationContext &ctx, const Interaction &ui) { return work(ctx, ui, job); },
               [self, done](Job *j, const Result &r) {
                   if (!self)
                       return;
                   --self->m_busy;
                   emit self->busyChanged();
                   if (done)
                       done(j, r);
               });
    emit jobStarted(job);
    return job;
}

void ArchiveDocument::reload()
{
    if (m_state != QLatin1String("ready")) {
        m_state = QStringLiteral("loading");
        emit stateChanged();
    }
    auto result = std::make_shared<OpenResult>();
    const QString path = m_path;
    const QString password = m_password;
    QPointer<ArchiveDocument> self(this);
    m_openJob = startJob(QStringLiteral("open"), QStringLiteral("Opening %1").arg(fileName()),
        [result, path, password](OperationContext &ctx, const Interaction &ui, Job *) {
            *result = ArchiveService().open(path, ctx, ui, password);
            return result->result;
        },
        [self, result](Job *, const Result &r) {
            if (!self)
                return;
            if (r.ok()) {
                self->applyOpened(*result);
                return;
            }
            self->m_state = QStringLiteral("error");
            self->m_errorText = r.status == Status::Cancelled ? QStringLiteral("Opening was cancelled.") : r.message;
            self->m_errorDetails = r.details;
            emit self->stateChanged();
        });
}

void ArchiveDocument::cancelLoading()
{
    if (m_openJob)
        m_openJob->cancel();
}

void ArchiveDocument::applyOpened(const OpenResult &opened)
{
    m_opened = opened;
    m_password = opened.password;
    m_caps = ArchiveService().capabilitiesFor(opened);
    m_tree.build(opened.listing);
    m_model.setTree(&m_tree);
    while (!m_folder.isEmpty() && m_tree.find(m_folder) < 0)
        m_folder = parentEntryPath(m_folder);
    m_state = QStringLiteral("ready");
    m_errorText.clear();
    m_errorDetails.clear();
    showCurrent();
    if (!m_selectAfterReload.isEmpty()) {
        m_model.selectPaths(m_selectAfterReload);
        m_selectAfterReload.clear();
    }
    emit loaded();
    emit stateChanged();
    emit folderChanged();
}

void ArchiveDocument::showCurrent()
{
    if (!m_search.isEmpty())
        m_model.showSearch(m_tree.search(m_search));
    else
        m_model.showFolder(qMax(0, m_tree.find(m_folder)));
}

void ArchiveDocument::setSearchText(const QString &text)
{
    if (m_search == text)
        return;
    m_search = text;
    showCurrent();
    emit searchChanged();
    emit folderChanged();
}

void ArchiveDocument::enterFolder(const QString &path)
{
    QString target = path == QLatin1String("/") ? QString() : normalizeEntryPath(path);
    if (path == QLatin1String("?search"))
        return;
    const int node = m_tree.find(target);
    if (node < 0 || !m_tree.node(node).isDir)
        return;
    const QString previous = m_folder;
    m_folder = target;
    if (!m_search.isEmpty()) {
        m_search.clear();
        emit searchChanged();
    }
    showCurrent();
    // Coming back up: keep the folder we left selected.
    if (isSameOrDescendant(previous, target) && previous != target) {
        QString child = previous;
        while (parentEntryPath(child) != target && !child.isEmpty())
            child = parentEntryPath(child);
        m_model.selectPaths({ child });
    }
    emit folderChanged();
}

void ArchiveDocument::goUp()
{
    if (!m_search.isEmpty()) {
        setSearchText({});
        return;
    }
    if (!m_folder.isEmpty())
        enterFolder(parentEntryPath(m_folder).isEmpty() ? QStringLiteral("/") : parentEntryPath(m_folder));
}

void ArchiveDocument::activateRow(int row)
{
    const QString path = m_model.pathAt(row);
    if (path.isEmpty())
        return;
    if (m_model.isDirAt(row))
        enterFolder(path);
    else
        openEntry(path);
}

QVariantMap ArchiveDocument::entryInfo(const QString &path) const
{
    QVariantMap m;
    const int node = m_tree.find(normalizeEntryPath(path));
    if (node < 0)
        return m;
    const EntryNode &n = m_tree.node(node);
    const ArchiveEntry *e = m_tree.entry(node);
    m[QStringLiteral("name")] = n.name;
    m[QStringLiteral("path")] = n.path;
    m[QStringLiteral("isDir")] = n.isDir;
    m[QStringLiteral("size")] = n.isDir ? QStringLiteral("%1 in %2 files").arg(fmt::size(n.size)).arg(n.files)
                                        : fmt::size(e ? e->size : -1);
    m[QStringLiteral("packed")] = fmt::size(n.packed);
    m[QStringLiteral("ratio")] = fmt::ratio(n.packed, n.size);
    if (e) {
        m[QStringLiteral("modified")] = fmt::dateTime(e->modified);
        m[QStringLiteral("mode")] = e->mode ? fmt::permissions(e->mode) : e->attributes;
        m[QStringLiteral("method")] = e->method;
        m[QStringLiteral("crc")] = e->crc;
        m[QStringLiteral("encrypted")] = e->encrypted;
        m[QStringLiteral("link")] = e->linkTarget;
        m[QStringLiteral("owner")] = e->user.isEmpty() ? QString() : e->user + QLatin1Char(':') + e->group;
        m[QStringLiteral("comment")] = e->comment;
    }
    return m;
}

Job *ArchiveDocument::extract(const QString &destination, const QVariantMap &options)
{
    ExtractPlan plan;
    plan.archive = ref();
    plan.password = m_password;
    plan.destination = destination;
    plan.entries = options.contains(QStringLiteral("paths")) ? options.value(QStringLiteral("paths")).toStringList()
                                                             : m_model.selectedPaths();
    plan.flattenSelection = !plan.entries.isEmpty() && !options.value(QStringLiteral("keepPaths")).toBool();
    plan.overwrite = overwritePolicyFromString(options.value(QStringLiteral("overwrite")).toString());
    plan.preservePermissions = options.value(QStringLiteral("permissions"), true).toBool();
    const ArchiveListing listing = m_opened.listing;
    const bool openAfter = options.value(QStringLiteral("openAfter")).toBool();
    auto outcome = std::make_shared<ExtractOutcome>();
    QPointer<ArchiveDocument> self(this);
    const QString what = plan.entries.isEmpty() ? fileName()
        : plan.entries.size() == 1 ? entryFileName(plan.entries.first())
                                   : QStringLiteral("%1 items").arg(plan.entries.size());
    return startJob(QStringLiteral("extract"), QStringLiteral("Extracting %1").arg(what),
        [plan, listing, outcome](OperationContext &ctx, const Interaction &ui, Job *) {
            *outcome = ArchiveService().extract(plan, listing, ctx, ui);
            return outcome->result;
        },
        [self, outcome, destination, openAfter](Job *job, const Result &r) {
            if (self && !outcome->password.isEmpty())
                self->m_password = outcome->password;
            job->setResultPath(destination);
            if (r.ok() && openAfter)
                QDesktopServices::openUrl(QUrl::fromLocalFile(destination));
        });
}

Job *ArchiveDocument::extractHere()
{
    return extract(smartDestination(), { { QStringLiteral("paths"), QStringList() },
                                         { QStringLiteral("overwrite"), QStringLiteral("ask") } });
}

Job *ArchiveDocument::openEntry(const QString &path)
{
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/open/")
        + QString::fromLatin1(QCryptographicHash::hash(m_path.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
    ExtractPlan plan;
    plan.archive = ref();
    plan.password = m_password;
    plan.destination = cache;
    plan.entries = { path };
    plan.flattenSelection = true;
    plan.overwrite = OverwritePolicy::Overwrite;
    const ArchiveListing listing = m_opened.listing;
    const QString target = cache + QLatin1Char('/') + entryFileName(path);
    QPointer<ArchiveDocument> self(this);
    auto outcome = std::make_shared<ExtractOutcome>();
    return startJob(QStringLiteral("preview"), QStringLiteral("Opening %1").arg(entryFileName(path)),
        [plan, listing, outcome](OperationContext &ctx, const Interaction &ui, Job *) {
            *outcome = ArchiveService().extract(plan, listing, ctx, ui);
            return outcome->result;
        },
        [self, target, outcome](Job *job, const Result &r) {
            if (self && !outcome->password.isEmpty())
                self->m_password = outcome->password;
            job->setResultPath(target);
            if (r.ok())
                QDesktopServices::openUrl(QUrl::fromLocalFile(target));
        });
}

QStringList ArchiveDocument::dragUrls(const QStringList &paths)
{
    if (paths.isEmpty() || m_state != QLatin1String("ready"))
        return {};
    // AGENT-NOTE: an outgoing drag needs real files before QDrag starts, so
    // this extracts synchronously. Large selections are refused; the user
    // gets Extract… instead of a frozen window.
    qint64 bytes = 0;
    for (const QString &p : paths)
        if (const int n = m_tree.find(p); n >= 0)
            bytes += m_tree.node(n).size;
    if (bytes > 512ll * 1024 * 1024) {
        emit message(QStringLiteral("Selection too large to drag"),
                     QStringLiteral("Use Extract… for %1 of data.").arg(fmt::size(bytes)), QStringLiteral("warning"));
        return {};
    }
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/drag/")
        + QString::number(QDateTime::currentMSecsSinceEpoch());
    ExtractPlan plan;
    plan.archive = ref();
    plan.password = m_password;
    plan.destination = cache;
    plan.entries = paths;
    plan.flattenSelection = true;
    plan.overwrite = OverwritePolicy::Overwrite;
    Interaction ui;
    const QString known = m_password;
    ui.askPassword = [known](const QString &, bool retry) -> std::optional<QString> {
        if (retry || known.isEmpty())
            return std::nullopt;
        return known;
    };
    OperationContext ctx;
    const ExtractOutcome out = ArchiveService().extract(plan, m_opened.listing, ctx, ui);
    if (!out.result.ok()) {
        emit message(QStringLiteral("Cannot drag these files"),
                     out.result.status == Status::Cancelled && encrypted()
                         ? QStringLiteral("Extract them once (to enter the password), then drag again.")
                         : out.result.message,
                     QStringLiteral("warning"));
        return {};
    }
    QStringList urls;
    for (const QString &p : out.topLevel)
        urls << QUrl::fromLocalFile(p).toString(QUrl::FullyEncoded);
    return urls;
}

Job *ArchiveDocument::modify(const QString &title, UpdateRequest request, const QStringList &selectAfter)
{
    QPointer<ArchiveDocument> self(this);
    return startJob(QStringLiteral("modify"), title,
        [request](OperationContext &ctx, const Interaction &ui, Job *) {
            return ArchiveService().update(request, ctx, ui);
        },
        [self, selectAfter](Job *, const Result &r) {
            if (!self)
                return;
            if (r.ok())
                self->m_selectAfterReload = selectAfter;
            self->reload();
        });
}

Job *ArchiveDocument::addPaths(const QStringList &localPaths, const QString &folder)
{
    UpdateRequest req;
    req.archive = ref();
    req.password = m_password;
    QStringList added;
    const QString base = normalizeEntryPath(folder);
    for (const QString &p : localPaths) {
        const QFileInfo info(p);
        if (!info.exists() && !info.isSymLink())
            continue;
        const QString inArchive = joinEntryPath(base, info.fileName());
        req.adds << SourceItem { info.absoluteFilePath(), inArchive };
        added << inArchive;
    }
    if (req.adds.isEmpty())
        return nullptr;
    if (encrypted() && m_caps.testFlag(Capability::Encrypt) && !m_password.isEmpty())
        req.options.password = m_password;   // keep the archive uniformly protected
    req.options.encryptHeaders = m_opened.listing.info.encryptedHeaders;
    req.options.solid = m_opened.listing.info.solid;
    return modify(added.size() == 1 ? QStringLiteral("Adding %1").arg(entryFileName(added.first()))
                                    : QStringLiteral("Adding %1 items").arg(added.size()),
                  req, added);
}

Job *ArchiveDocument::deletePaths(const QStringList &paths)
{
    if (paths.isEmpty())
        return nullptr;
    UpdateRequest req;
    req.archive = ref();
    req.password = m_password;
    req.deletes = paths;
    return modify(paths.size() == 1 ? QStringLiteral("Deleting %1").arg(entryFileName(paths.first()))
                                    : QStringLiteral("Deleting %1 items").arg(paths.size()),
                  req, {});
}

Job *ArchiveDocument::renameEntry(const QString &path, const QString &newName)
{
    const QString name = newName.trimmed();
    if (name.isEmpty() || name.contains(QLatin1Char('/')) || name == QLatin1String(".") || name == QLatin1String("..")) {
        emit message(QStringLiteral("Cannot rename"), QStringLiteral("“%1” is not a valid name.").arg(newName),
                     QStringLiteral("warning"));
        return nullptr;
    }
    const QString to = joinEntryPath(parentEntryPath(path), name);
    if (to == path)
        return nullptr;
    if (m_tree.find(to) >= 0) {
        emit message(QStringLiteral("Cannot rename"), QStringLiteral("“%1” already exists in this folder.").arg(name),
                     QStringLiteral("warning"));
        return nullptr;
    }
    UpdateRequest req;
    req.archive = ref();
    req.password = m_password;
    req.renames << qMakePair(path, to);
    return modify(QStringLiteral("Renaming %1").arg(entryFileName(path)), req, { to });
}

Job *ArchiveDocument::newFolder(const QString &name)
{
    const QString clean = name.trimmed();
    if (clean.isEmpty() || clean.contains(QLatin1Char('/')) || clean == QLatin1String("..")) {
        emit message(QStringLiteral("Cannot create folder"), QStringLiteral("“%1” is not a valid name.").arg(name),
                     QStringLiteral("warning"));
        return nullptr;
    }
    const QString path = joinEntryPath(m_folder, clean);
    if (m_tree.find(path) >= 0) {
        emit message(QStringLiteral("Cannot create folder"), QStringLiteral("“%1” already exists.").arg(clean),
                     QStringLiteral("warning"));
        return nullptr;
    }
    UpdateRequest req;
    req.archive = ref();
    req.password = m_password;
    req.newFolders << path;
    return modify(QStringLiteral("Creating folder %1").arg(clean), req, { path });
}

Job *ArchiveDocument::test()
{
    const ArchiveRef archive = ref();
    const QString password = m_password;
    const bool enc = m_opened.listing.info.encryptedEntries;
    const int files = m_tree.fileCount();
    QPointer<ArchiveDocument> self(this);
    auto used = std::make_shared<QString>(password);
    return startJob(QStringLiteral("test"), QStringLiteral("Testing %1").arg(fileName()),
        [archive, used, enc](OperationContext &ctx, const Interaction &ui, Job *) {
            return ArchiveService().test(archive, *used, enc, ctx, ui);
        },
        [self, used, files](Job *, const Result &r) {
            if (!self)
                return;
            if (!used->isEmpty())
                self->m_password = *used;
            if (r.ok())
                emit self->message(QStringLiteral("No errors found"),
                                   QStringLiteral("%1 tested %2 files and found no problems.").arg(self->fileName()).arg(files),
                                   QStringLiteral("success"));
        });
}

Job *ArchiveDocument::convert(const QString &outputPath, const QString &formatId, const QVariantMap &options)
{
    CreateRequest req;
    req.archivePath = outputPath;
    req.formatId = formatId;
    req.options = compressionFromMap(options);
    const ArchiveRef source = ref();
    const QString password = m_password;
    const bool replace = options.value(QStringLiteral("replace")).toBool();
    return startJob(QStringLiteral("convert"), QStringLiteral("Converting to %1").arg(QFileInfo(outputPath).fileName()),
        [source, password, req, replace](OperationContext &ctx, const Interaction &ui, Job *job) {
            job->setProperty("output", req.archivePath);
            return ArchiveService().convert(source, password, req, replace, ctx, ui);
        },
        [outputPath](Job *job, const Result &) { job->setResultPath(outputPath); });
}
