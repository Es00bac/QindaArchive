// SPDX-License-Identifier: LGPL-3.0-or-later
// 7-Zip engine: list / extract / test here, create and update in
// sevenzip_create.cpp / sevenzip_update.cpp, parsing in sevenzip_parse.cpp.
#include "engine_factories.h"
#include "sevenzip_internal.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

namespace qa {

namespace sz {

namespace {

QStringList volumeFiles(const QString &first)
{
    static const QRegularExpression num(QStringLiteral("^(.*)\\.(\\d{3,})$"));
    const QFileInfo fi(first);
    const auto m = num.match(fi.fileName());
    if (!m.hasMatch())
        return { first };
    QStringList out;
    const QString prefix = m.captured(1) + QLatin1Char('.');
    for (const QString &n : QDir(fi.absolutePath()).entryList(QDir::Files, QDir::Name))
        if (n.startsWith(prefix) && n.mid(prefix.size()).size() >= 3
            && n.mid(prefix.size()).toULongLong() > 0)
            out << fi.absolutePath() + QLatin1Char('/') + n;
    return out.isEmpty() ? QStringList { first } : out;
}

} // namespace

Result listArchive(const ArchiveRef &archive, const QString &password, OperationContext &ctx,
                   ArchiveListing &out)
{
    if (!toolInfo().available)
        return Result::failure(Status::ToolMissing, QStringLiteral("7-Zip is not installed."));
    if (!QFileInfo(archive.path).isFile())
        return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
    ctx.setPhase(QStringLiteral("Reading"));
    QStringList args { QStringLiteral("l"), QStringLiteral("-slt"), QStringLiteral("-bd"), QStringLiteral("-sccUTF-8") };
    RunOptions opt;
    opt.captureStdout = true;
    opt.progress = false;
    readPasswordArgs(password, args, opt);
    args << QStringLiteral("--") << archive.path;
    const RunOutput run = runSevenZip(args, opt, ctx);
    out = {};
    const bool parsed = !run.proc.cancelled && run.proc.started
        && parseListing(run.stdoutText, out, QFileInfo(archive.path).completeBaseName());
    Result r = finishRun(run, password);
    if (!parsed) {
        if (r.ok())
            r = Result::failure(Status::Failed, QStringLiteral("7-Zip printed no archive listing."), run.details());
        return r;
    }
    // A listing exists. Hard failures (wrong password, unsupported) still win.
    if (!r.ok() && (r.status == Status::PasswordRequired || r.status == Status::WrongPassword
                    || r.status == Status::Cancelled))
        return r;
    Result res;
    if (!r.ok())
        res.warnings << QStringLiteral("The archive is damaged or incomplete; the listing may be partial.");
    res.warnings += r.warnings;
    res.details = run.details();
    ArchiveInfo &info = out.info;
    info.formatId = archive.formatId;
    info.volumes = info.multiVolume ? volumeFiles(archive.path) : QStringList { archive.path };
    // AGENT-NOTE: header-encrypted 7z lists with the right password only; the
    // listing looks the same as a data-encrypted one, so ask once more
    // with a dummy password to learn whether the *headers* are encrypted.
    if (!password.isEmpty() && info.formatName.compare(QLatin1String("7z"), Qt::CaseInsensitive) == 0
        && info.method.contains(QLatin1String("7zAES"))) {
        QStringList probe { QStringLiteral("l"), QStringLiteral("-slt"), QStringLiteral("-bd"),
                            QStringLiteral("-p") + dummyPassword(), QStringLiteral("--"), archive.path };
        RunOptions po;
        po.progress = false;
        const RunOutput pr = runSevenZip(probe, po, ctx);
        info.encryptedHeaders = pr.proc.started && pr.proc.exitCode != 0 && !pr.proc.cancelled;
    }
    return res;
}

} // namespace sz

namespace {

class SevenZipEngine final : public Engine {
public:
    QString id() const override { return QStringLiteral("7zip"); }
    QString displayName() const override { return QStringLiteral("7-Zip"); }

    EngineStatus probe() const override
    {
        const sz::ToolInfo &t = sz::toolInfo();
        EngineStatus s;
        s.available = t.available;
        s.version = t.version;
        if (!t.available) {
            s.missingHint = QStringLiteral("Install app-arch/7zip");
            return s;
        }
        s.programs = { t.program };
        if (!t.rarCodec)
            s.notes = QStringLiteral("This 7-Zip has no RAR codec: RAR archives can be listed but not extracted.");
        return s;
    }

    Capabilities capabilities(const QString &formatId) const override { return sz::capabilitiesFor(formatId); }

    Result list(const ArchiveRef &archive, const QString &password, OperationContext &ctx,
                ArchiveListing &out) override
    {
        return sz::listArchive(archive, password, ctx, out);
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        if (!sz::toolInfo().available)
            return Result::failure(Status::ToolMissing, QStringLiteral("7-Zip is not installed."));
        if (!QFileInfo(req.archive.path).isFile())
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        if (rarWithoutCodec(req.archive))
            return Result::failure(Status::Unsupported, QStringLiteral("This 7-Zip cannot extract RAR archives."));
        ctx.setPhase(QStringLiteral("Extracting"));
        QStringList args { QStringLiteral("x"), QStringLiteral("-y"), QStringLiteral("-aoa"), QStringLiteral("-spd"),
                           QStringLiteral("-snl"), QStringLiteral("-bsp1"), QStringLiteral("-bb1"),
                           QStringLiteral("-bso1"), QStringLiteral("-sccUTF-8"), QStringLiteral("-scsUTF-8"),
                           QStringLiteral("-o") + req.destination };
        sz::RunOptions opt;
        sz::readPasswordArgs(req.password, args, opt);
        // AGENT-NOTE: after "--" 7-Zip treats "@list" as a literal name, so the
        // extract command omits "--"; archive paths are absolute, never "-x".
        args << (req.archive.path.startsWith(QLatin1Char('-')) ? QStringLiteral("./") + req.archive.path : req.archive.path);
        std::unique_ptr<TempListFile> list;
        if (!req.entries.isEmpty()) {
            list = std::make_unique<TempListFile>(req.entries);
            if (!list->isValid())
                return Result::failure(Status::Failed, QStringLiteral("Cannot create a temporary list file."));
            args << QStringLiteral("@") + list->path();
        }
        const sz::RunOutput run = sz::runSevenZip(args, opt, ctx);
        Result r = sz::finishRun(run, req.password);
        // AGENT-NOTE: names that match nothing are not an error for 7-Zip (exit 0).
        if (r.ok() && !req.entries.isEmpty()) {
            for (const QString &l : run.diag)
                if (l.contains(QLatin1String("No files to process")))
                    return Result::failure(Status::NotFound, QStringLiteral("None of the requested entries were found."),
                                           run.details());
        }
        return r;
    }

    Result test(const ArchiveRef &archive, const QString &password, OperationContext &ctx) override
    {
        if (!sz::toolInfo().available)
            return Result::failure(Status::ToolMissing, QStringLiteral("7-Zip is not installed."));
        if (!QFileInfo(archive.path).isFile())
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        if (rarWithoutCodec(archive))
            return Result::failure(Status::Unsupported, QStringLiteral("This 7-Zip cannot test RAR archives."));
        ctx.setPhase(QStringLiteral("Testing"));
        QStringList args { QStringLiteral("t"), QStringLiteral("-y"), QStringLiteral("-bsp1"), QStringLiteral("-bb1"),
                           QStringLiteral("-bso1"), QStringLiteral("-sccUTF-8") };
        sz::RunOptions opt;
        sz::readPasswordArgs(password, args, opt);
        args << QStringLiteral("--") << archive.path;
        return sz::finishRun(sz::runSevenZip(args, opt, ctx), password);
    }

    Result create(const CreateRequest &req, OperationContext &ctx) override { return sz::createArchive(req, ctx); }
    Result update(const UpdateRequest &req, OperationContext &ctx) override { return sz::updateArchive(req, ctx); }

private:
    static bool rarWithoutCodec(const ArchiveRef &a)
    {
        if (sz::toolInfo().rarCodec)
            return false;
        const QString lower = a.path.toLower();
        return a.formatId == QLatin1String("rar") || lower.endsWith(QLatin1String(".rar"))
            || lower.endsWith(QLatin1String(".cbr"));
    }
};

} // namespace

std::unique_ptr<Engine> createSevenZipEngine()
{
    return std::make_unique<SevenZipEngine>();
}

} // namespace qa
