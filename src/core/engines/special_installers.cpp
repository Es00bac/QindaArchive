// SPDX-License-Identifier: LGPL-3.0-or-later
// Read-only installer engines: innoextract (Inno Setup, format "inno") and
// unshield (InstallShield cabinets, format "installshield").
//
// AGENT-NOTE: no Inno Setup / InstallShield sample exists on this machine, so
// the listing parsers are written against the documented/observed shape of
// the tools' output and covered by unit tests on representative text; the
// live paths only run when a fixture is present (QSKIP otherwise).
// AGENT-NOTE: innoextract takes passwords through --password-file (a 0600
// temp file) so they never show up in the process list. A password given for
// an installer that has no encrypted files is harmless.
// AGENT-NOTE: innoextract `--include` selects by installer path (as printed in
// the listing); that is what ExtractRequest::entries carries.
// unshield has no reliable name selection, so selected extraction runs a full
// extract into a private temp directory next to the destination and moves the
// requested entries over (documented cost: the whole cabinet is unpacked).
#include "special_common.h"
#include "special_parsers.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace qa::special {
namespace {

const QString kInno = QStringLiteral("inno");
const QString kShield = QStringLiteral("installshield");

qint64 parseSizeToken(const QString &text, bool *approx)
{
    static const QRegularExpression re(QStringLiteral("(\\d+(?:\\.\\d+)?)\\s*(bytes?|B|kB|KiB|MiB|GiB|KB|MB|GB)\\b"));
    const QRegularExpressionMatch m = re.match(text);
    if (!m.hasMatch())
        return -1;
    const double v = m.captured(1).toDouble();
    const QString u = m.captured(2);
    double mul = 1;
    if (u == QLatin1String("KiB") || u == QLatin1String("kB") || u == QLatin1String("KB")) mul = 1024.0;
    else if (u == QLatin1String("MiB") || u == QLatin1String("MB")) mul = 1024.0 * 1024.0;
    else if (u == QLatin1String("GiB") || u == QLatin1String("GB")) mul = 1024.0 * 1024.0 * 1024.0;
    if (approx && mul != 1)
        *approx = true;
    return qint64(v * mul + 0.5);
}

// Moves `from` (file or directory tree) to `to`; false when impossible.
bool moveTree(const QString &from, const QString &to)
{
    QDir().mkpath(QFileInfo(to).absolutePath());
    if (QFileInfo(to).exists())
        return true;
    return QDir().rename(from, to);
}

class InstallerBase : public Engine {
protected:
    static Result missing(const QString &tool, const QString &pkg) { return toolMissing(tool, pkg); }
};

class InnoEngine : public InstallerBase {
public:
    QString id() const override { return QStringLiteral("innoextract"); }
    QString displayName() const override { return QStringLiteral("innoextract (Inno Setup)"); }

    EngineStatus probe() const override
    {
        std::call_once(m_probe.once, [this] {
            EngineStatus &s = m_probe.status;
            const QString p = programPath(QStringLiteral("innoextract"));
            s.available = !p.isEmpty();
            if (!s.available) {
                s.missingHint = QStringLiteral("Install app-arch/innoextract");
                return;
            }
            s.programs = { p };
            s.version = probeVersion(p, { QStringLiteral("--version") }, QStringLiteral("innoextract (\\S+)"));
            s.notes = QStringLiteral("Read-only. File sizes in listings are rounded by the tool.");
        });
        return m_probe.status;
    }

    Capabilities capabilities(const QString &formatId) const override
    {
        if (formatId != kInno || !probe().available)
            return Capability::None;
        return Capability::List | Capability::Extract | Capability::Test | Capability::ReadPassword;
    }

    Result list(const ArchiveRef &archive, const QString &password, OperationContext &ctx, ArchiveListing &out) override
    {
        const QString prog = programPath(QStringLiteral("innoextract"));
        if (prog.isEmpty())
            return missing(QStringLiteral("innoextract"), QStringLiteral("app-arch/innoextract"));
        if (!QFileInfo::exists(archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The installer does not exist."));
        ProcessResult pr;
        Result r = run(prog, { QStringLiteral("--list"), QStringLiteral("--list-sizes") }, archive.path, password, QString(), ctx, &pr, {});
        // A missing password only blocks extraction, never the listing.
        if (!r.ok() && r.status != Status::PasswordRequired)
            return r;
        out.entries = parseInnoListing(QString::fromUtf8(pr.stdoutData), &out.info);
        out.info.formatId = kInno;
        out.info.engineId = id();
        out.info.physicalSize = QFileInfo(archive.path).size();
        return Result::success();
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        const QString prog = programPath(QStringLiteral("innoextract"));
        if (prog.isEmpty())
            return missing(QStringLiteral("innoextract"), QStringLiteral("app-arch/innoextract"));
        ctx.setPhase(QStringLiteral("Reading"));
        ArchiveListing l;
        Result lr = list(req.archive, req.password, ctx, l);
        if (!lr.ok())
            return lr;
        QStringList extra = { QStringLiteral("--extract"), QStringLiteral("--output-dir"), req.destination };
        for (const QString &e : req.entries)
            extra << QStringLiteral("--include") << e;
        ctx.setPhase(QStringLiteral("Extracting"));
        qint64 done = 0;
        const qint64 total = req.entries.isEmpty() ? l.entries.size() : req.entries.size();
        return run(prog, extra, req.archive.path, req.password, QString(), ctx, nullptr, [&](const QString &line) {
            static const QRegularExpression item(QStringLiteral("^\\s*-\\s+\"(.*)\""));
            const QRegularExpressionMatch m = item.match(line);
            if (m.hasMatch()) {
                ctx.setCurrentItem(m.captured(1));
                if (total > 0)
                    ctx.setFraction(qMin(1.0, double(++done) / double(total)));
            }
        });
    }

    Result test(const ArchiveRef &archive, const QString &password, OperationContext &ctx) override
    {
        const QString prog = programPath(QStringLiteral("innoextract"));
        if (prog.isEmpty())
            return missing(QStringLiteral("innoextract"), QStringLiteral("app-arch/innoextract"));
        ctx.setPhase(QStringLiteral("Testing"));
        return run(prog, { QStringLiteral("--test") }, archive.path, password, QString(), ctx, nullptr, {});
    }

private:
    Result run(const QString &prog, const QStringList &mode, const QString &path, const QString &password, const QString &,
               OperationContext &ctx, ProcessResult *capture, const std::function<void(const QString &)> &onLine) const
    {
        std::unique_ptr<QTemporaryDir> pwDir;
        QStringList args = mode;
        args << QStringLiteral("--color=0") << QStringLiteral("--progress=0") << QStringLiteral("--no-warn-unused");
        if (!password.isEmpty()) {
            pwDir = std::make_unique<QTemporaryDir>();
            QSaveFile f(pwDir->filePath(QStringLiteral("pw")));
            if (!f.open(QIODevice::WriteOnly))
                return Result::failure(Status::Failed, QStringLiteral("Could not create a password file."));
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            f.write(password.toUtf8());
            f.commit();
            args << QStringLiteral("--password-file") << pwDir->filePath(QStringLiteral("pw")) << QStringLiteral("--check-password");
        }
        args << path;
        ProcessSpec spec;
        spec.program = prog;
        spec.args = args;
        spec.onLine = [&](const QString &line, bool) { if (onLine) onLine(line); };
        const ProcessResult pr = runProcess(spec, ctx);
        if (capture)
            *capture = pr;
        Result r = processProblem(pr, QStringLiteral("innoextract"));
        if (!r.ok())
            return r;
        const QString text = QString::fromUtf8(pr.stdoutData) + QString::fromUtf8(pr.stderrData);
        if (text.contains(QStringLiteral("Could not open file")))
            return Result::failure(Status::NotFound, QStringLiteral("The installer could not be opened."), pr.tail());
        if (text.contains(QStringLiteral("Not a supported Inno Setup installer")))
            return Result::failure(Status::Unsupported, QStringLiteral("Not a supported Inno Setup installer."), pr.tail());
        if (text.contains(QStringLiteral("Incorrect password")))
            return Result::failure(password.isEmpty() ? Status::PasswordRequired : Status::WrongPassword,
                                   QStringLiteral("The installer password is missing or wrong."), pr.tail());
        if (password.isEmpty() && text.contains(QStringLiteral("use the --password option")))
            return Result::failure(Status::PasswordRequired, QStringLiteral("This installer contains encrypted files."), pr.tail());
        if (text.contains(QStringLiteral("checksum mismatch")))
            return Result::failure(Status::Corrupt, QStringLiteral("Checksum mismatch: the installer is damaged."), pr.tail());
        if (pr.exitCode != 0)
            return Result::failure(Status::Failed, QStringLiteral("innoextract failed."), pr.tail());
        return Result::success();
    }

    mutable ProbeCache m_probe;
};

class UnshieldEngine : public InstallerBase {
public:
    QString id() const override { return QStringLiteral("unshield"); }
    QString displayName() const override { return QStringLiteral("unshield (InstallShield)"); }

    EngineStatus probe() const override
    {
        std::call_once(m_probe.once, [this] {
            EngineStatus &s = m_probe.status;
            const QString p = programPath(QStringLiteral("unshield"));
            s.available = !p.isEmpty();
            if (!s.available) {
                s.missingHint = QStringLiteral("Install app-arch/unshield");
                return;
            }
            s.programs = { p };
            s.version = probeVersion(p, { QStringLiteral("-V") }, QStringLiteral("(\\d+\\.\\d+(?:\\.\\d+)?)"));
            s.notes = QStringLiteral("Read-only. Opening data1.cab finds the other cabinets of the set.");
        });
        return m_probe.status;
    }

    Capabilities capabilities(const QString &formatId) const override
    {
        if (formatId != kShield || !probe().available)
            return Capability::None;
        return Capability::List | Capability::Extract | Capability::Test;
    }

    Result list(const ArchiveRef &archive, const QString &, OperationContext &ctx, ArchiveListing &out) override
    {
        const QString prog = programPath(QStringLiteral("unshield"));
        if (prog.isEmpty())
            return missing(QStringLiteral("unshield"), QStringLiteral("app-arch/unshield"));
        if (!QFileInfo::exists(archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The cabinet does not exist."));
        ProcessResult pr;
        Result r = run(prog, { QStringLiteral("l"), archive.path }, ctx, &pr, {});
        if (!r.ok())
            return r;
        out.entries = parseUnshieldListing(QString::fromUtf8(pr.stdoutData));
        out.info.formatId = kShield;
        out.info.formatName = QStringLiteral("InstallShield cabinet");
        out.info.engineId = id();
        out.info.physicalSize = QFileInfo(archive.path).size();
        return Result::success();
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        const QString prog = programPath(QStringLiteral("unshield"));
        if (prog.isEmpty())
            return missing(QStringLiteral("unshield"), QStringLiteral("app-arch/unshield"));
        ctx.setPhase(QStringLiteral("Reading"));
        ArchiveListing l;
        Result lr = list(req.archive, {}, ctx, l);
        if (!lr.ok())
            return lr;
        ctx.setPhase(QStringLiteral("Extracting"));
        qint64 done = 0;
        auto onLine = [&](const QString &line) {
            static const QRegularExpression item(QStringLiteral("^\\s*extracting:\\s*(.*)$"));
            const QRegularExpressionMatch m = item.match(line);
            if (m.hasMatch()) {
                ctx.setCurrentItem(m.captured(1));
                if (!l.entries.isEmpty())
                    ctx.setFraction(qMin(1.0, double(++done) / double(l.entries.size())));
            }
        };
        if (req.entries.isEmpty())
            return run(prog, { QStringLiteral("-d"), req.destination, QStringLiteral("x"), req.archive.path }, ctx, nullptr, onLine);
        QTemporaryDir tmp(QFileInfo(req.destination).absolutePath() + QStringLiteral("/.qa-unshield-XXXXXX"));
        if (!tmp.isValid())
            return Result::failure(Status::Failed, QStringLiteral("Could not create a temporary directory."));
        Result r = run(prog, { QStringLiteral("-d"), tmp.path(), QStringLiteral("x"), req.archive.path }, ctx, nullptr, onLine);
        if (!r.ok())
            return r;
        // Entry paths are relative to the extraction root; move the requested ones.
        for (const QString &e : req.entries) {
            if (ctx.isCancelled())
                return Result::failure(Status::Cancelled, QStringLiteral("Cancelled."));
            const QString from = tmp.filePath(e);
            if (!QFileInfo::exists(from))
                continue;
            if (!isSafeRelativePath(e) || !moveTree(from, req.destination + QLatin1Char('/') + e))
                r.warnings << QStringLiteral("Could not place %1.").arg(e);
        }
        return r;
    }

    Result test(const ArchiveRef &archive, const QString &, OperationContext &ctx) override
    {
        const QString prog = programPath(QStringLiteral("unshield"));
        if (prog.isEmpty())
            return missing(QStringLiteral("unshield"), QStringLiteral("app-arch/unshield"));
        ctx.setPhase(QStringLiteral("Testing"));
        return run(prog, { QStringLiteral("t"), archive.path }, ctx, nullptr, {});
    }

private:
    Result run(const QString &prog, const QStringList &args, OperationContext &ctx, ProcessResult *capture,
               const std::function<void(const QString &)> &onLine) const
    {
        ProcessSpec spec;
        spec.program = prog;
        spec.args = args;
        spec.onLine = [&](const QString &line, bool) { if (onLine) onLine(line); };
        const ProcessResult pr = runProcess(spec, ctx);
        if (capture)
            *capture = pr;
        Result r = processProblem(pr, QStringLiteral("unshield"));
        if (!r.ok())
            return r;
        const QString text = QString::fromUtf8(pr.stdoutData) + QString::fromUtf8(pr.stderrData);
        if (text.contains(QStringLiteral("as an InstallShield Cabinet File")))
            return Result::failure(Status::Unsupported, QStringLiteral("Not an InstallShield cabinet."), pr.tail());
        if (text.contains(QStringLiteral("CRC"), Qt::CaseSensitive) || text.contains(QStringLiteral("failed to"), Qt::CaseInsensitive))
            return Result::failure(Status::Corrupt, QStringLiteral("The cabinet is damaged."), pr.tail());
        if (pr.exitCode != 0)
            return Result::failure(Status::Failed, QStringLiteral("unshield failed."), pr.tail());
        return Result::success();
    }

    mutable ProbeCache m_probe;
};

} // namespace

QList<ArchiveEntry> parseInnoListing(const QString &text, ArchiveInfo *info)
{
    static const QRegularExpression itemRe(QStringLiteral("^\\s*-\\s+\"(.*?)\"(.*)$"));
    static const QRegularExpression versionRe(QStringLiteral("setup data version ([0-9][0-9a-z.]*)"));
    QList<ArchiveEntry> entries;
    bool approx = false;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const QRegularExpressionMatch v = versionRe.match(line);
        if (v.hasMatch() && info) {
            info->extra.insert(QStringLiteral("setupDataVersion"), v.captured(1));
            const QRegularExpression nameRe(QStringLiteral("^(?:Listing|Extracting) \"(.*)\" - "));
            const QRegularExpressionMatch n = nameRe.match(line);
            if (n.hasMatch())
                info->extra.insert(QStringLiteral("applicationName"), n.captured(1));
            continue;
        }
        const QRegularExpressionMatch m = itemRe.match(line);
        if (!m.hasMatch())
            continue;
        ArchiveEntry e;
        e.path = safeEntryPath(m.captured(1));
        if (e.path.isEmpty())
            continue;
        const QString rest = m.captured(2);
        e.size = parseSizeToken(rest, &approx);
        e.encrypted = rest.contains(QStringLiteral("encrypted"));
        e.mode = 0100644;
        if (e.encrypted && info)
            info->encryptedEntries = true;
        entries << e;
    }
    if (info) {
        info->formatName = QStringLiteral("Inno Setup installer");
        if (approx)
            info->extra.insert(QStringLiteral("sizesApproximate"), true);
    }
    return entries;
}

QList<ArchiveEntry> parseUnshieldListing(const QString &text)
{
    static const QRegularExpression rowRe(QStringLiteral("^\\s*(\\d+)\\s+(.+?)\\s*$"));
    static const QRegularExpression summaryRe(QStringLiteral("^\\s*\\d+\\s+files?\\s*$"), QRegularExpression::CaseInsensitiveOption);
    QList<ArchiveEntry> entries;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (line.startsWith(QStringLiteral("Cabinet:")) || line.trimmed().startsWith(QLatin1Char('-')) || summaryRe.match(line).hasMatch())
            continue;
        const QRegularExpressionMatch m = rowRe.match(line);
        if (!m.hasMatch())
            continue;
        ArchiveEntry e;
        e.path = safeEntryPath(m.captured(2));
        if (e.path.isEmpty())
            continue;
        e.size = m.captured(1).toLongLong();
        e.mode = 0100644;
        entries << e;
    }
    return entries;
}

std::unique_ptr<Engine> createInnoextractEngine() { return std::make_unique<InnoEngine>(); }
std::unique_ptr<Engine> createUnshieldEngine() { return std::make_unique<UnshieldEngine>(); }

} // namespace qa::special
