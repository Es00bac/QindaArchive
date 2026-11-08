// SPDX-License-Identifier: LGPL-3.0-or-later
// Creating archives with `7zz a` (7z, zip, tar, wim, gz, bz2, xz).
//
// Archive paths with folder prefixes ("docs/report.pdf"): all sources are
// mirrored in a staging directory next to the target (hard links when on the
// same file system, else reflink/copy) and 7zz runs inside it. Plain
// "basename from one parent" requests run directly in the parent instead.
#include "sevenzip_internal.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace qa::sz {

Result createArchive(const CreateRequest &req, OperationContext &ctx)
{
    const ToolInfo &tool = toolInfo();
    if (!tool.available)
        return Result::failure(Status::ToolMissing, QStringLiteral("7-Zip is not installed."));
    const QString type = writeTypeFor(req.formatId);
    if (type.isEmpty())
        return Result::failure(Status::Unsupported, QStringLiteral("7-Zip cannot create %1 archives.").arg(req.formatId));
    if (req.items.isEmpty())
        return Result::failure(Status::Failed, QStringLiteral("Nothing to add."));
    const CompressionOptions &o = req.options;
    if (!o.password.isEmpty() && type != QLatin1String("7z") && type != QLatin1String("zip"))
        return Result::failure(Status::Unsupported, QStringLiteral("%1 archives cannot be encrypted by 7-Zip.").arg(req.formatId));
    if (isSingleStream(req.formatId)) {
        const QFileInfo fi(req.items.first().sourcePath);
        if (req.items.size() != 1 || !fi.isFile())
            return Result::failure(Status::Unsupported, QStringLiteral("Single-file formats hold exactly one regular file."));
    }
    const QFileInfo target(req.archivePath);
    if (target.exists())
        return Result::failure(Status::Failed, QStringLiteral("The output file already exists: %1").arg(req.archivePath));
    if (!QDir(target.absolutePath()).exists())
        return Result::failure(Status::NotFound, QStringLiteral("The output folder does not exist."));

    Result result;
    const QString tmp = tempSibling(req.archivePath);
    QStringList args { QStringLiteral("a"), QStringLiteral("-t") + type, QStringLiteral("-y"), QStringLiteral("-spd"),
                       QStringLiteral("-bsp1"), QStringLiteral("-bb1"), QStringLiteral("-bso1"),
                       QStringLiteral("-sccUTF-8"), QStringLiteral("-scsUTF-8") };
    args += compressionArgs(type, o, result.warnings);

    ctx.setPhase(QStringLiteral("Compressing"));
    std::unique_ptr<AddPlan> plan;
    if (isSingleStream(req.formatId)) {
        plan = std::make_unique<AddPlan>();
        const QFileInfo fi(req.items.first().sourcePath);
        plan->cwd = fi.absolutePath();
        plan->names = { fi.fileName() };
    } else {
        plan = planAdds(req.items, {}, target.absolutePath(), ctx);
        if (!plan->error.ok())
            return plan->error;
    }
    TempListFile list(plan->names);
    if (!list.isValid())
        return Result::failure(Status::Failed, QStringLiteral("Cannot create a temporary list file."));
    ctx.setPhase(QStringLiteral("Compressing"));
    args << tmp << QStringLiteral("@") + list.path();

    RunOptions opt;
    opt.cwd = plan->cwd;
    const RunOutput out = runSevenZip(args, opt, ctx);
    Result r = finishRun(out, o.password);
    if (!r.ok()) {
        removeVolumes(tmp);
        return r;
    }
    result.warnings += r.warnings;
    result.details = r.details;
    const bool volumes = o.volumeSize > 0 && !isSingleStream(req.formatId);
    bool moved = false;
    if (volumes && !QFileInfo::exists(tmp))
        moved = renameVolumes(tmp, req.archivePath);
    else
        moved = QFile::rename(tmp, req.archivePath);
    if (!moved) {
        removeVolumes(tmp);
        return Result::failure(Status::Failed, QStringLiteral("Could not move the finished archive into place."));
    }
    return result;
}

} // namespace qa::sz
