// SPDX-License-Identifier: LGPL-3.0-or-later
// Modifying 7z / zip / tar / wim archives: delete (`d`), rename (`rn`), new
// folders and adds (`a`). The work happens on a reflink/copy of the archive
// next to the original, which then atomically replaces it, so a cancelled or
// failed update never damages the archive.
#include "sevenzip_internal.h"
#include "../path_safety.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <cstdio>

namespace qa::sz {

namespace {

QStringList subtree(const QSet<QString> &paths, const QString &root)
{
    QStringList out;
    for (const QString &p : paths)
        if (isSameOrDescendant(p, root))
            out << p;
    out.sort();
    return out;
}

void cleanupTemp(const QString &tmp)
{
    const QFileInfo fi(tmp);
    for (const QString &n : QDir(fi.absolutePath()).entryList(QDir::Files | QDir::Hidden))
        if (n.startsWith(fi.fileName()))
            QFile::remove(fi.absolutePath() + QLatin1Char('/') + n);
}

struct Ctx {
    const UpdateRequest &req;
    OperationContext &ctx;
    QString tmp, type, pw;
    bool encryptedHeaders = false;
    QStringList common;
    Result agg;

    // Runs one 7zz command on the temp archive; false (with `fail` set) on error.
    bool step(const QStringList &cmd, const QStringList &tail, const QString &cwd, Result &fail)
    {
        QStringList args = cmd + common;
        args << tmp << tail;
        RunOptions opt;
        opt.cwd = cwd;
        const Result r = finishRun(runSevenZip(args, opt, ctx), pw);
        if (!r.ok()) {
            fail = r;
            return false;
        }
        agg.warnings += r.warnings;
        return true;
    }
};

} // namespace

Result updateArchive(const UpdateRequest &req, OperationContext &ctx)
{
    const ToolInfo &tool = toolInfo();
    if (!tool.available)
        return Result::failure(Status::ToolMissing, QStringLiteral("7-Zip is not installed."));
    const QFileInfo target(req.archive.path);
    if (!target.isFile())
        return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
    static const QRegularExpression volume(QStringLiteral("\\.\\d{3,}$"));
    if (target.fileName().contains(volume))
        return Result::failure(Status::Unsupported, QStringLiteral("Multi-volume archives cannot be modified."));

    ArchiveListing listing;
    const QString pw = req.password.isEmpty() ? req.options.password : req.password;
    Result lr = listArchive(req.archive, req.password, ctx, listing);
    if (!lr.ok())
        return lr;
    const QString type = listing.info.formatName.toLower();
    if (!isUpdatableType(type) || listing.info.multiVolume || listing.info.isSfx)
        return Result::failure(Status::Unsupported, QStringLiteral("7-Zip cannot modify this kind of archive."));
    const bool encrypted = listing.info.encryptedEntries || listing.info.encryptedHeaders;
    if (!req.adds.isEmpty() && encrypted && pw.isEmpty())
        return Result::failure(Status::PasswordRequired, QStringLiteral("A password is required to add to this archive."));

    QSet<QString> paths;
    QSet<QString> dirs;
    for (const ArchiveEntry &e : std::as_const(listing.entries)) {
        paths.insert(e.path);
        if (e.isDir)
            dirs.insert(e.path);
    }

    Ctx c { req, ctx, tempSibling(target.absoluteFilePath()), type, pw };
    c.encryptedHeaders = listing.info.encryptedHeaders;
    c.common = { QStringLiteral("-t") + type, QStringLiteral("-y"), QStringLiteral("-spd"), QStringLiteral("-bsp1"),
                 QStringLiteral("-bb1"), QStringLiteral("-bso1"), QStringLiteral("-sccUTF-8"), QStringLiteral("-scsUTF-8") };

    // Validate renames before touching anything.
    QList<QPair<QString, QString>> renameOps;
    for (const auto &rn : req.renames) {
        const QString from = normalizeEntryPath(rn.first), to = normalizeEntryPath(rn.second);
        if (!isSafeRelativePath(to) || from.isEmpty())
            return Result::failure(Status::Failed, QStringLiteral("Invalid rename: %1 -> %2").arg(rn.first, rn.second));
        if (subtree(paths, from).isEmpty())
            return Result::failure(Status::NotFound, QStringLiteral("Entry not found: %1").arg(from));
        if (paths.contains(to) && !isSameOrDescendant(to, from))
            return Result::failure(Status::Failed, QStringLiteral("An entry named \"%1\" already exists.").arg(to));
        for (const QString &p : subtree(paths, from)) {
            paths.remove(p);
            paths.insert(to + p.mid(from.size()));
        }
        renameOps << qMakePair(from, to);
    }
    paths.clear();
    for (const ArchiveEntry &e : std::as_const(listing.entries))
        paths.insert(e.path);

    ctx.setPhase(QStringLiteral("Preparing"));
    ProcessSpec cpSpec;
    cpSpec.program = findProgram({ QStringLiteral("cp") });
    if (cpSpec.program.isEmpty())
        return Result::failure(Status::ToolMissing, QStringLiteral("cp is needed to update archives."));
    cpSpec.args = { QStringLiteral("-a"), QStringLiteral("--reflink=auto"), QStringLiteral("--"),
                    target.absoluteFilePath(), c.tmp };
    cpSpec.captureStdout = false;
    const ProcessResult cp = runProcess(cpSpec, ctx);
    if (cp.cancelled)
        return Result::failure(Status::Cancelled, QStringLiteral("Cancelled."));
    if (!cp.ok()) {
        cleanupTemp(c.tmp);
        return Result::failure(Status::Failed, QStringLiteral("Cannot copy the archive for updating."), cp.tail());
    }

    // Encryption switches that keep an encrypted archive encrypted.
    QStringList keep;
    if (!pw.isEmpty() && (type == QLatin1String("7z") || type == QLatin1String("zip"))) {
        keep << QStringLiteral("-p") + pw;
        if (type == QLatin1String("7z") && c.encryptedHeaders)
            keep << QStringLiteral("-mhe=on");
    }
    ctx.setPhase(QStringLiteral("Updating"));
    Result fail;
    bool ok = true;

    if (ok && !req.deletes.isEmpty()) {
        QSet<QString> doomed;
        for (const QString &d : req.deletes)
            for (const QString &p : subtree(paths, normalizeEntryPath(d)))
                doomed.insert(p);
        if (!doomed.isEmpty()) {
            QStringList names(doomed.cbegin(), doomed.cend());
            names.sort();
            TempListFile list(names);
            const QStringList saved = c.common;
            c.common += keep;
            ok = c.step({ QStringLiteral("d") }, { QStringLiteral("@") + list.path() }, {}, fail);
            c.common = saved;
            paths -= doomed;
        } else {
            c.agg.warnings << QStringLiteral("Nothing to delete: the entries were not found.");
        }
    }
    for (const auto &rn : renameOps) {
        if (!ok)
            break;
        QStringList pairs;
        for (const QString &p : subtree(paths, rn.first))
            pairs << p << rn.second + p.mid(rn.first.size());
        for (qsizetype i = 0; ok && i < pairs.size();) {
            QStringList chunk;
            qsizetype bytes = 0;
            while (i < pairs.size() && (chunk.isEmpty() || bytes < 100000)) {
                chunk << pairs.at(i) << pairs.at(i + 1);
                bytes += pairs.at(i).size() + pairs.at(i + 1).size();
                i += 2;
            }
            const QStringList saved = c.common;
            c.common += keep;
            ok = c.step({ QStringLiteral("rn") }, chunk, {}, fail);
            c.common = saved;
        }
        for (const QString &p : subtree(paths, rn.first)) {
            paths.remove(p);
            paths.insert(rn.second + p.mid(rn.first.size()));
        }
    }
    if (ok && (!req.adds.isEmpty() || !req.newFolders.isEmpty())) {
        QStringList folders;
        for (const QString &f : req.newFolders)
            if (!dirs.contains(normalizeEntryPath(f)))
                folders << f;
        CompressionOptions o = req.options;
        o.password = (type == QLatin1String("7z") || type == QLatin1String("zip")) ? pw : QString();
        o.encryptHeaders = c.encryptedHeaders;
        o.volumeSize = 0;
        o.comment.clear();
        o.solid = listing.info.solid && o.solid;
        if (listing.info.encryptedEntries)
            for (const ArchiveEntry &e : std::as_const(listing.entries))
                if (e.encrypted && e.method.contains(QLatin1String("ZipCrypto"))) {
                    o.encryptionMethod = QStringLiteral("zipcrypto");
                    break;
                }
        const auto plan = planAdds(req.adds, folders, target.absolutePath(), ctx);
        if (!plan->error.ok()) {
            cleanupTemp(c.tmp);
            return plan->error;
        }
        if (!plan->names.isEmpty()) {
            ctx.setPhase(QStringLiteral("Updating"));
            TempListFile list(plan->names);
            const QStringList saved = c.common;
            c.common += compressionArgs(type, o, c.agg.warnings);
            ok = c.step({ QStringLiteral("a") }, { QStringLiteral("@") + list.path() }, plan->cwd, fail);
            c.common = saved;
        }
    }
    if (!ok) {
        cleanupTemp(c.tmp);
        return fail;
    }
    if (ctx.isCancelled()) {
        cleanupTemp(c.tmp);
        return Result::failure(Status::Cancelled, QStringLiteral("Cancelled."));
    }
    if (std::rename(QFile::encodeName(c.tmp).constData(), QFile::encodeName(target.absoluteFilePath()).constData()) != 0) {
        cleanupTemp(c.tmp);
        return Result::failure(Status::Failed, QStringLiteral("Could not replace the archive with the updated copy."));
    }
    cleanupTemp(c.tmp);
    return c.agg;
}

} // namespace qa::sz
