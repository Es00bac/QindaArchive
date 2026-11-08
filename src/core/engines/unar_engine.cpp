// SPDX-License-Identifier: LGPL-3.0-or-later
// unar engine (The Unarchiver CLI: lsar + unar). Read-only, a fallback for the
// many classic formats nothing else opens. NOT installed on the development
// machine: probe() reports unavailable and live paths are untested (AGENT-NOTE).
#include "engine_factories.h"
#include "legacy_common.h"
#include "unar_internal.h"
#include "../format_registry.h"
#include "../path_safety.h"
#include <QFileInfo>
#include <QMutex>
#include <QSet>

namespace qa {

namespace {

using namespace qa::unar;

class UnarEngine final : public Engine {
public:
    QString id() const override { return QStringLiteral("unar"); }
    QString displayName() const override { return QStringLiteral("The Unarchiver (unar / lsar)"); }

    EngineStatus probe() const override
    {
        QMutexLocker lock(&m_mutex);
        if (!m_probed) {
            m_probed = true;
            m_lsar = findProgram({ QStringLiteral("lsar") });
            m_unar = findProgram({ QStringLiteral("unar") });
            m_status.available = !m_lsar.isEmpty() && !m_unar.isEmpty();
            if (m_status.available) {
                m_status.programs << m_lsar << m_unar;
                m_status.version = legacy::versionLine(m_unar, { QStringLiteral("-v") });
                m_status.notes = QStringLiteral("Read-only. Cannot test archives; encrypted archives need the password up front.");
            } else {
                m_status.missingHint = QStringLiteral("Install app-arch/unar");
            }
        }
        return m_status;
    }

    Capabilities capabilities(const QString &formatId) const override
    {
        probe();
        if (!m_status.available)
            return Capability::None;
        const FormatSpec *spec = FormatRegistry::instance().byId(formatId);
        if (!spec || !spec->readEngines.contains(id()))
            return Capability::None;
        return Capability::List | Capability::Extract | Capability::ReadPassword;
    }

    Result list(const ArchiveRef &archive, const QString &password, OperationContext &ctx,
                ArchiveListing &out) override
    {
        probe();
        if (!m_status.available)
            return Result::failure(Status::ToolMissing, QStringLiteral("unar is not installed (Install app-arch/unar)."));
        if (!QFileInfo::exists(archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        ctx.setPhase(QStringLiteral("Reading"));
        ProcessSpec spec;
        spec.program = m_lsar;
        spec.args = { QStringLiteral("-j") };
        if (!password.isEmpty())
            spec.args << QStringLiteral("-p") << password;
        spec.args << archive.path;
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = legacy::startFailure(r, QStringLiteral("lsar")); !f.ok())
            return f;
        const QString text = QString::fromUtf8(r.stdoutData + r.stderrData);
        if (r.exitCode != 0)
            return mapUnarFailure(r.exitCode, text, !password.isEmpty(), r.tail());
        LsarListing p = parseLsarJson(r.stdoutData);
        if (!p.valid)
            return Result::failure(Status::Failed, p.error, r.tail());
        p.info.formatId = archive.formatId;
        p.info.engineId = id();
        p.info.physicalSize = QFileInfo(archive.path).size();
        p.info.volumes = { archive.path };
        out.info = p.info;
        out.entries = p.entries;
        return Result::success();
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        ArchiveListing listing;
        const Result lr = list(req.archive, req.password, ctx, listing);
        if (!lr.ok())
            return lr;
        if (listing.info.encryptedEntries && req.password.isEmpty())
            return Result::failure(Status::PasswordRequired, QStringLiteral("This archive needs a password."));
        QStringList indexes;
        int total = 0;
        const QSet<QString> wanted(req.entries.begin(), req.entries.end());
        for (const ArchiveEntry &e : std::as_const(listing.entries)) {
            if (!wanted.isEmpty() && !wanted.contains(e.path))
                continue;
            ++total;
            if (e.index >= 0) indexes << QString::number(e.index);
        }
        if (!wanted.isEmpty() && (total == 0 || indexes.size() != total))
            return Result::failure(total == 0 ? Status::NotFound : Status::Unsupported,
                                   QStringLiteral("The requested entries cannot be selected by index."));

        // AGENT-NOTE: -f overwrite, -D no enclosing folder, -k skip drops Mac resource forks,
        // -i takes entry indexes instead of paths. Without -p unar would prompt on a
        // terminal; encrypted archives without a password were rejected above.
        QStringList args { QStringLiteral("-f"), QStringLiteral("-D"), QStringLiteral("-k"), QStringLiteral("skip"),
                           QStringLiteral("-o"), req.destination };
        if (!req.password.isEmpty())
            args << QStringLiteral("-p") << req.password;
        if (!wanted.isEmpty())
            args << QStringLiteral("-i");   // trailing arguments are entry indexes, not paths
        args << req.archive.path;
        if (!wanted.isEmpty())
            args << indexes;
        ctx.setPhase(QStringLiteral("Extracting"));
        int done = 0;
        ProcessSpec spec;
        spec.program = m_unar;
        spec.args = args;
        spec.onLine = [&](const QString &line, bool) {
            ctx.log(line);
            const QString t = line.trimmed();
            if (t.endsWith(QLatin1String("OK.")) || t.endsWith(QLatin1String("OK"))) {
                ++done;
                ctx.setCurrentItem(t.section(QStringLiteral("  "), 0, 0));
                if (total > 0)
                    ctx.setFraction(qMin(1.0, double(done) / total));
            }
        };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = legacy::startFailure(r, QStringLiteral("unar")); !f.ok())
            return f;
        const QString text = QString::fromUtf8(r.stdoutData + r.stderrData);
        if (r.exitCode == 0)
            return Result::success();
        Result res = mapUnarFailure(r.exitCode, text, !req.password.isEmpty(), r.tail());
        if (res.status == Status::Failed && r.exitCode == 1)
            res.message = QStringLiteral("unar reported errors for some entries.");
        return res;
    }

private:
    mutable QMutex m_mutex;
    mutable bool m_probed = false;
    mutable EngineStatus m_status;
    mutable QString m_lsar, m_unar;
};

} // namespace

std::unique_ptr<Engine> createUnarEngine()
{
    return std::make_unique<UnarEngine>();
}

} // namespace qa
