// SPDX-License-Identifier: LGPL-3.0-or-later
// RAR engine: reads/extracts/tests with `unrar` (or `rar` when only that is
// installed) and creates/updates only when the proprietary `rar` is present.
#include "engine_factories.h"
#include "legacy_common.h"
#include "rar_internal.h"
#include "../path_safety.h"
#include <QFileInfo>
#include <QMutex>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>

namespace qa {

namespace {

using namespace qa::rar;

QString pwArg(const QString &password)
{
    // AGENT-NOTE: "-p-" means "no password, never prompt"; a real password is
    // passed as -p<pw> (visible in the process list for the run's duration).
    return password.isEmpty() ? QStringLiteral("-p-") : QStringLiteral("-p") + password;
}

class RarEngine final : public Engine {
public:
    QString id() const override { return QStringLiteral("rar"); }
    QString displayName() const override { return QStringLiteral("RAR (unrar / rar)"); }

    EngineStatus probe() const override
    {
        QMutexLocker lock(&m_mutex);
        if (!m_probed) {
            m_probed = true;
            m_reader = findProgram({ QStringLiteral("unrar"), QStringLiteral("rar") });
            m_rar = findProgram({ QStringLiteral("rar") });
            m_status.available = !m_reader.isEmpty();
            if (m_status.available) {
                m_status.programs << m_reader;
                m_status.version = legacy::versionLine(m_reader, {});
            } else {
                m_status.missingHint = QStringLiteral("Install app-arch/unrar");
            }
            if (!m_rar.isEmpty()) {
                if (m_rar != m_reader) m_status.programs << m_rar;
            } else {
                m_status.notes = QStringLiteral("Creating and modifying RAR archives needs the proprietary "
                                                "\"rar\" program (app-arch/rar); only reading is available.");
            }
        }
        return m_status;
    }

    Capabilities capabilities(const QString &formatId) const override
    {
        probe();
        if (formatId != QLatin1String("rar") && formatId != QLatin1String("exe"))
            return Capability::None;
        Capabilities c;
        if (!m_reader.isEmpty())
            c = Capability::List | Capability::Extract | Capability::Test | Capability::ReadPassword;
        if (formatId == QLatin1String("rar") && !m_rar.isEmpty())
            c |= Capability::Create | Capability::Add | Capability::Delete | Capability::Rename | Capability::Encrypt
                | Capability::EncryptHeaders | Capability::Volumes | Capability::Comment | Capability::Solid;
        return c;
    }

    Result list(const ArchiveRef &archive, const QString &password, OperationContext &ctx,
                ArchiveListing &out) override
    {
        probe();
        if (m_reader.isEmpty())
            return Result::failure(Status::ToolMissing, QStringLiteral("unrar is not installed."));
        if (!QFileInfo::exists(archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        ctx.setPhase(QStringLiteral("Reading"));
        ProcessSpec spec;
        spec.program = m_reader;
        spec.args = { QStringLiteral("lta"), QStringLiteral("-idc"), pwArg(password), archive.path };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = legacy::startFailure(r, QStringLiteral("unrar")); !f.ok())
            return f;
        const QString text = QString::fromUtf8(r.stdoutData);
        Result res = mapExit(r.exitCode, text + QString::fromUtf8(r.stderrData), !password.isEmpty(), r.tail());
        if (!res.ok())
            return res;
        ParsedListing p = parseTechnicalListing(text);
        p.info.formatId = archive.formatId.isEmpty() ? QStringLiteral("rar") : archive.formatId;
        p.info.engineId = id();
        if (p.info.formatName.isEmpty())
            p.info.formatName = QStringLiteral("RAR");
        p.info.volumes = p.info.multiVolume ? volumeSet(archive.path) : QStringList { archive.path };
        p.info.physicalSize = 0;
        for (const QString &v : std::as_const(p.info.volumes))
            p.info.physicalSize += QFileInfo(v).size();
        // AGENT-NOTE: `unrar lta` hides names of header-encrypted archives; without a
        // password it fails with an "encrypted" message that mapExit() turns into
        // PasswordRequired, so a listing here always has readable names.
        if (!password.isEmpty() && p.info.encryptedEntries)
            p.info.extra.insert(QStringLiteral("Password"), QStringLiteral("accepted"));
        out.info = p.info;
        out.entries = p.entries;
        res.details.clear();
        return res;
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        ArchiveListing listing;
        Result lr = list(req.archive, req.password, ctx, listing);
        if (!lr.ok())
            return lr;
        QStringList selected;
        QSet<QString> keep;
        int fileCount = 0;
        qint64 totalBytes = 0;
        const QSet<QString> wanted(req.entries.begin(), req.entries.end());
        for (const ArchiveEntry &e : std::as_const(listing.entries)) {
            if (!wanted.isEmpty() && !wanted.contains(e.path))
                continue;
            selected << e.path;
            keep.insert(e.path);
            if (!e.isDir) { ++fileCount; totalBytes += qMax<qint64>(e.size, 0); }
        }
        if (!wanted.isEmpty() && selected.isEmpty())
            return Result::failure(Status::NotFound, QStringLiteral("None of the requested entries exist in the archive."));
        bool wildcard = false;
        for (const QString &s : std::as_const(selected))
            wildcard = wildcard || s.contains(QLatin1Char('*')) || s.contains(QLatin1Char('?'));

        QStringList args { QStringLiteral("x"), QStringLiteral("-o+"), QStringLiteral("-y"), QStringLiteral("-idc"),
                           pwArg(req.password), req.archive.path };
        std::unique_ptr<TempListFile> listFile;
        if (!wanted.isEmpty()) {
            listFile = std::make_unique<TempListFile>(selected);
            if (!listFile->isValid())
                return Result::failure(Status::Failed, QStringLiteral("Cannot create a temporary list file."));
            args << QStringLiteral("@") + listFile->path();
        }
        QString dest = req.destination;
        if (!dest.endsWith(QLatin1Char('/'))) dest += QLatin1Char('/');
        args << dest;

        ctx.setPhase(QStringLiteral("Extracting"));
        int idx = 0;
        ProcessSpec spec;
        spec.program = m_reader;
        spec.args = args;
        spec.onLine = [&](const QString &line, bool) {
            ctx.log(line);
            const QString t = line.trimmed();
            if (t.startsWith(QLatin1String("Extracting ")) && !t.startsWith(QLatin1String("Extracting from"))) {
                ++idx;
                QString item = t.mid(11).trimmed();
                if (item.startsWith(dest)) item = item.mid(dest.size());
                const int sp = item.indexOf(QRegularExpression(QStringLiteral("\\s{2,}\\d*%?\\s*(OK)?\\s*$")));
                ctx.setCurrentItem(sp > 0 ? item.left(sp) : item);
            }
            const int pct = percentOf(t);
            if (pct >= 0 && fileCount > 0)
                ctx.setFraction((qMax(idx - 1, 0) + pct / 100.0) / fileCount);
        };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = legacy::startFailure(r, QStringLiteral("unrar")); !f.ok())
            return f;
        Result res = mapExit(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData), !req.password.isEmpty(), r.tail());
        if (!res.ok())
            return res;
        if (wildcard && !wanted.isEmpty()) {
            // AGENT-NOTE: unrar expands * and ? inside @listfile entries (a name "a*.txt" also
            // matches "ax.txt"); there is no switch to turn that off, so extras are pruned.
            legacy::pruneTree(req.destination, keep);
            res.warnings << QStringLiteral("Names containing * or ? were extracted by pattern and the extras removed.");
        }
        if (totalBytes > 0)
            ctx.setBytes(totalBytes, totalBytes);
        res.details = r.tail();
        return res;
    }

    Result test(const ArchiveRef &archive, const QString &password, OperationContext &ctx) override
    {
        probe();
        if (m_reader.isEmpty())
            return Result::failure(Status::ToolMissing, QStringLiteral("unrar is not installed."));
        if (!QFileInfo::exists(archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        ctx.setPhase(QStringLiteral("Testing"));
        ProcessSpec spec;
        spec.program = m_reader;
        spec.args = { QStringLiteral("t"), QStringLiteral("-idc"), pwArg(password), archive.path };
        spec.onLine = [&](const QString &line, bool) {
            ctx.log(line);
            const int pct = percentOf(line);
            if (pct >= 0) ctx.setFraction(pct / 100.0);
            if (line.trimmed().startsWith(QLatin1String("Testing ")))
                ctx.setCurrentItem(line.trimmed().mid(8).simplified());
        };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = legacy::startFailure(r, QStringLiteral("unrar")); !f.ok())
            return f;
        return mapExit(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData), !password.isEmpty(), r.tail());
    }

    Result create(const CreateRequest &req, OperationContext &ctx) override
    {
        probe();
        if (req.formatId != QLatin1String("rar"))
            return Result::failure(Status::Unsupported, QStringLiteral("Only RAR archives can be created."));
        if (m_rar.isEmpty())
            return Result::failure(Status::ToolMissing,
                                   QStringLiteral("Creating RAR archives needs the proprietary \"rar\" program (app-arch/rar)."));
        return createWithRar(m_rar, req, ctx);
    }

    Result update(const UpdateRequest &req, OperationContext &ctx) override
    {
        probe();
        if (req.archive.formatId == QLatin1String("exe"))
            return Result::failure(Status::Unsupported, QStringLiteral("Self-extracting archives cannot be modified."));
        if (m_rar.isEmpty())
            return Result::failure(Status::ToolMissing,
                                   QStringLiteral("Modifying RAR archives needs the proprietary \"rar\" program (app-arch/rar)."));
        return updateWithRar(m_rar, req, ctx);
    }

private:
    mutable QMutex m_mutex;
    mutable bool m_probed = false;
    mutable EngineStatus m_status;
    mutable QString m_reader, m_rar;
};

} // namespace

std::unique_ptr<Engine> createRarEngine()
{
    return std::make_unique<RarEngine>();
}

} // namespace qa
