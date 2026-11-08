// SPDX-License-Identifier: LGPL-3.0-or-later
// ACE engine (/usr/bin/unace 2.5): list, extract, test. No ACE creator exists.
// AGENT-NOTE: no sample .ace file exists on this machine; the live paths and the
// listing format are derived from the binary's usage text and format strings and
// are untested against a real archive. Selected extraction extracts everything and
// prunes the destination, because unace's name matching and path separators
// (DOS backslashes) cannot be verified here.
#include "legacy_common.h"
#include "legacy_internal.h"
#include "../path_safety.h"
#include <QFileInfo>
#include <QMutex>
#include <QSet>

namespace qa::legacy {

namespace {

class UnaceEngine final : public Engine {
public:
    QString id() const override { return QStringLiteral("unace"); }
    QString displayName() const override { return QStringLiteral("unace"); }

    EngineStatus probe() const override
    {
        QMutexLocker lock(&m_mutex);
        if (!m_probed) {
            m_probed = true;
            m_prog = findProgram({ QStringLiteral("unace") });
            m_status.available = !m_prog.isEmpty();
            if (m_status.available) {
                m_status.programs << m_prog;
                m_status.version = versionLine(m_prog, {});
                m_status.notes = QStringLiteral("Extract-only. Passwords are passed with -p<password>.");
            } else {
                m_status.missingHint = QStringLiteral("Install app-arch/unace");
            }
        }
        return m_status;
    }

    Capabilities capabilities(const QString &formatId) const override
    {
        probe();
        if (formatId != QLatin1String("ace") || m_prog.isEmpty())
            return Capability::None;
        return Capability::List | Capability::Extract | Capability::Test | Capability::ReadPassword;
    }

    Result list(const ArchiveRef &archive, const QString &password, OperationContext &ctx,
                ArchiveListing &out) override
    {
        probe();
        if (m_prog.isEmpty())
            return Result::failure(Status::ToolMissing, QStringLiteral("unace is not installed."));
        if (!QFileInfo::exists(archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        ctx.setPhase(QStringLiteral("Reading"));
        ProcessSpec spec;
        spec.program = m_prog;
        spec.args = args(QStringLiteral("v"), password, archive.path);
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("unace")); !f.ok())
            return f;
        const QString text = QString::fromUtf8(r.stdoutData + r.stderrData);
        const ParsedList p = parseUnaceListing(text);
        if (!p.sawHeader && p.entries.isEmpty()) {
            // The tool prints only its banner (exit 10) for files that are not ACE archives.
            return Result::failure(Status::Unsupported, QStringLiteral("Not an ACE archive."), r.tail());
        }
        out.info.formatId = QStringLiteral("ace");
        out.info.formatName = QStringLiteral("ACE");
        out.info.engineId = id();
        out.info.encryptedEntries = p.encrypted;
        out.info.physicalSize = QFileInfo(archive.path).size();
        out.info.volumes = { archive.path };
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
        ctx.setPhase(QStringLiteral("Extracting"));
        QString dest = req.destination;
        if (!dest.endsWith(QLatin1Char('/'))) dest += QLatin1Char('/');
        int done = 0;
        const int total = int(listing.entries.size());
        ProcessSpec spec;
        spec.program = m_prog;
        spec.args = { QStringLiteral("x"), QStringLiteral("-y"), QStringLiteral("-o") };
        if (!req.password.isEmpty())
            spec.args << QStringLiteral("-p") + req.password;
        spec.args << req.archive.path << dest;
        spec.onLine = [&](const QString &line, bool) {
            ctx.log(line);
            const QString t = line.trimmed();
            if (t.startsWith(QLatin1String("Extracting")) || t.contains(QLatin1String("extracting"))) {
                ++done;
                ctx.setCurrentItem(t);
                if (total > 0) ctx.setFraction(qMin(1.0, double(done) / total));
            }
        };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("unace")); !f.ok())
            return f;
        const Result m = mapUnaceOutput(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData),
                                        !req.password.isEmpty(), r.tail());
        if (m.ok() && !req.entries.isEmpty()) {
            QSet<QString> keep(req.entries.begin(), req.entries.end());
            pruneTree(req.destination, keep);
        }
        return m;
    }

    Result test(const ArchiveRef &archive, const QString &password, OperationContext &ctx) override
    {
        probe();
        if (m_prog.isEmpty())
            return Result::failure(Status::ToolMissing, QStringLiteral("unace is not installed."));
        if (!QFileInfo::exists(archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        ctx.setPhase(QStringLiteral("Testing"));
        ProcessSpec spec;
        spec.program = m_prog;
        spec.args = args(QStringLiteral("t"), password, archive.path);
        spec.onLine = [&](const QString &line, bool) { ctx.log(line); };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("unace")); !f.ok())
            return f;
        return mapUnaceOutput(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData), !password.isEmpty(), r.tail());
    }

private:
    static QStringList args(const QString &cmd, const QString &password, const QString &archive)
    {
        QStringList a { cmd };
        if (!password.isEmpty())
            a << QStringLiteral("-p") + password;
        a << archive;
        return a;
    }

    mutable QMutex m_mutex;
    mutable bool m_probed = false;
    mutable EngineStatus m_status;
    mutable QString m_prog;
};

} // namespace

std::unique_ptr<Engine> createUnaceEngine() { return std::make_unique<UnaceEngine>(); }

} // namespace qa::legacy
