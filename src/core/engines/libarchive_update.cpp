// SPDX-License-Identifier: LGPL-3.0-or-later
// libarchive engine: update() by rewriting the archive into a temp file.
#include "libarchive_internal.h"
#include "../path_safety.h"
#include <QFile>
#include <QFileInfo>

namespace qa::la {

namespace {

QString applyRenames(const QString &path, const QList<QPair<QString, QString>> &renames)
{
    QString p = path;
    for (const auto &r : renames) {
        if (p == r.first)
            p = r.second;
        else if (isSameOrDescendant(p, r.first))
            p = r.second + p.mid(r.first.size());
    }
    return p;
}

} // namespace

Result updateArchive(const UpdateRequest &req, OperationContext &ctx)
{
    ScopedUtf8Locale locale;
    const FormatInfo f = formatInfo(req.archive.formatId);
    const bool writable = f.kind == Kind::Zip || f.kind == Kind::SevenZip || f.kind == Kind::Tar
                          || f.kind == Kind::Cpio || f.kind == Kind::Ar || f.kind == Kind::Xar
                          || f.kind == Kind::Warc;
    if (!writable)
        return Result::failure(Status::Unsupported, QStringLiteral("libarchive cannot modify this format."));
    if (!compressorUsable(f.compressor))
        return Result::failure(Status::ToolMissing, QStringLiteral("%1 is not installed.").arg(f.compressor));
    if (f.kind != Kind::Zip && !req.password.isEmpty())
        return Result::failure(Status::Unsupported, QStringLiteral("libarchive cannot encrypt this format."));

    Result result;
    QStringList deletes;
    for (const QString &d : req.deletes)
        deletes << normalizeEntryPath(d);
    QList<QPair<QString, QString>> renames;
    for (const auto &r : req.renames) {
        const QString to = normalizeEntryPath(r.second);
        if (!isSafeRelativePath(to))
            return Result::failure(Status::Failed, QStringLiteral("Invalid new name: %1").arg(r.second));
        renames << qMakePair(normalizeEntryPath(r.first), to);
    }
    QList<Node> adds;
    qint64 total = 0;
    ctx.setPhase(QStringLiteral("Compressing"));
    if (Result r = collectNodes(req.adds, req.options.storeSymlinks, ctx, adds, total, result.warnings); !r.ok())
        return r;
    QSet<QString> addPaths;
    for (const Node &n : std::as_const(adds))
        addPaths.insert(n.arch);
    if (f.kind == Kind::Ar)
        for (const Node &n : std::as_const(adds))
            if (!S_ISREG(n.st.st_mode) || n.arch.contains(QLatin1Char('/')))
                return Result::failure(Status::Failed, QStringLiteral("ar archives hold only flat regular files."));

    ReadHandle h;
    if (Result r = openRead(req.archive, req.password, h); !r.ok())
        return r;

    CompressionOptions opts = req.options;
    opts.password = req.password;
    const QString tmp = tempSiblingPath(req.archive.path);
    ArchiveWriter w;
    auto fail = [&](const Result &r) { w.discard(); QFile::remove(tmp); return r; };
    if (Result r = w.open(tmp, f, opts, result.warnings); !r.ok())
        return fail(r);

    QSet<QString> present;
    for (;;) {
        if (ctx.isCancelled())
            return fail(Result::failure(Status::Cancelled, QStringLiteral("Cancelled")));
        archive_entry *e = nullptr;
        const int rc = archive_read_next_header(h.a, &e);
        if (rc == ARCHIVE_EOF)
            break;
        if (rc < ARCHIVE_WARN)
            return fail(readError(h, QStringLiteral("Cannot read archive")));
        const QString path = entryPathOf(h, e);
        if (path.isEmpty())
            continue;
        bool drop = false;
        for (const QString &d : std::as_const(deletes))
            drop = drop || isSameOrDescendant(path, d);
        if (drop)
            continue;
        const QString np = applyRenames(path, renames);
        if (addPaths.contains(np))
            continue;                       // replaced by an added item
        ctx.setCurrentItem(np);
        archive_entry *c = archive_entry_clone(e);
        archive_entry_set_pathname(c, np.toUtf8().constData());
        if (const char *hl = archive_entry_hardlink(c))
            archive_entry_set_hardlink(c, applyRenames(normalizeEntryPath(QString::fromUtf8(hl)), renames).toUtf8().constData());
        Result r = w.copyEntry(c, h.a, ctx);
        archive_entry_free(c);
        if (!r.ok())
            return fail(r);
        present.insert(np);
    }
    for (const QString &nf : std::as_const(req.newFolders)) {
        const QString p = normalizeEntryPath(nf);
        if (!isSafeRelativePath(p) || present.contains(p) || addPaths.contains(p))
            continue;
        if (f.kind == Kind::Ar)
            return fail(Result::failure(Status::Failed, QStringLiteral("ar archives cannot contain folders.")));
        if (Result r = w.writeFolder(p); !r.ok())
            return fail(r);
        present.insert(p);
    }
    qint64 done = 0;
    for (const Node &n : std::as_const(adds)) {
        if (n.synthetic && present.contains(n.arch))
            continue;
        Result r = n.synthetic ? w.writeFolder(n.arch) : w.writeNode(n, ctx, done, total, result.warnings);
        if (!r.ok())
            return fail(r);
    }
    if (Result r = w.finish(); !r.ok()) {
        QFile::remove(tmp);
        return r;
    }
    QFile::setPermissions(tmp, QFileInfo(req.archive.path).permissions());
    if (!replaceFile(tmp, req.archive.path)) {
        QFile::remove(tmp);
        return Result::failure(Status::Failed, QStringLiteral("Cannot replace %1").arg(req.archive.path));
    }
    return result;
}

} // namespace qa::la
