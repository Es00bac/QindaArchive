// SPDX-License-Identifier: LGPL-3.0-or-later
// Drives the proprietary `rar` creator (verified against rar 7.23, see tests/tst_engine_rar.cpp).
#include "legacy_common.h"
#include "rar_internal.h"
#include "../path_safety.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QPair>
#include <QSet>
#include <QTemporaryDir>
#include <QTemporaryFile>

namespace qa::rar {

namespace {

QStringList commonSwitches(const QString &password, bool headers)
{
    QStringList a { QStringLiteral("-idc"), QStringLiteral("-y") };
    if (!password.isEmpty())
        a << (headers ? QStringLiteral("-hp") : QStringLiteral("-p")) + password;
    // AGENT-NOTE: do NOT pass "-p-" to rar when writing: rar 7.x treats it as the literal password "-"
    // and encrypts the data. Without a password rar never prompts.
    return a;
}

Result runRar(const QString &program, const QStringList &args, const QString &cwd, OperationContext &ctx,
              bool passwordGiven, int totalHint)
{
    int idx = 0;
    ProcessSpec spec;
    spec.program = program;
    spec.args = args;
    spec.workingDirectory = cwd;
    spec.onLine = [&](const QString &line, bool) {
        ctx.log(line);
        const QString t = line.trimmed();
        for (const char *verb : { "Adding", "Updating", "Deleting", "Renaming", "Moving" }) {
            if (t.startsWith(QLatin1String(verb))) {
                ++idx;
                QString item = t.mid(int(qstrlen(verb))).trimmed();
                const int pct = item.lastIndexOf(QLatin1Char(' '));
                if (pct > 0 && item.endsWith(QLatin1Char('%')))
                    item.truncate(pct);
                ctx.setCurrentItem(item.simplified());
            }
        }
        const int pct = percentOf(t);
        if (pct >= 0 && totalHint > 0)
            ctx.setFraction((qMax(idx - 1, 0) + pct / 100.0) / totalHint);
    };
    const ProcessResult r = runProcess(spec, ctx);
    if (const Result f = legacy::startFailure(r, QStringLiteral("rar")); !f.ok())
        return f;
    if (ctx.isCancelled())
        return Result::failure(Status::Cancelled, QStringLiteral("Cancelled."));
    return mapExit(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData), passwordGiven, r.tail());
}

// Source groups: items whose archive name keeps the source basename run in place
// (cwd = source parent, -ap<prefix> puts them under a folder prefix, symlinks can be
// stored with -ol); anything renamed goes through a symlink staging folder (symlinks followed).
struct Group {
    QString cwd;
    QString prefix;
    QStringList names;
    bool followed = false;
    int files = 0;
};
struct Sources {
    QList<Group> groups;
    std::unique_ptr<QTemporaryDir> staging;
    QStringList warnings;
    int fileCount = 0;
    QString error;
};

bool prepareSources(const QList<SourceItem> &items, const QStringList &emptyFolders, Sources &s)
{
    QMap<QPair<QString, QString>, Group> inPlace;
    QList<SourceItem> staged;
    for (const SourceItem &it : items) {
        const QFileInfo fi(it.sourcePath);
        const QString name = normalizeEntryPath(it.archivePath);
        if (entryFileName(name) == fi.fileName() && !(fi.isSymLink() && fi.isDir())) {
            Group &g = inPlace[{ fi.absolutePath(), parentEntryPath(name) }];
            g.cwd = fi.absolutePath();
            g.prefix = parentEntryPath(name);
            g.names << fi.fileName();
            ++g.files;
        } else {
            staged.append({ it.sourcePath, name });
        }
    }
    s.groups = inPlace.values();
    if (!staged.isEmpty() || !emptyFolders.isEmpty()) {
        s.staging = std::make_unique<QTemporaryDir>();
        if (!s.staging->isValid()) {
            s.error = QStringLiteral("Cannot create a staging folder.");
            return false;
        }
        QList<legacy::FlatItem> flat = legacy::flattenSources(staged, s.warnings);
        for (const QString &f : emptyFolders)
            flat.append({ QString(), normalizeEntryPath(f), true, false });
        if (!legacy::stageSources(flat, s.staging->path(), &s.error))
            return false;
        Group g;
        g.cwd = s.staging->path();
        g.followed = true;
        QSet<QString> top;
        for (const auto &f : flat) {
            top.insert(f.name.section(QLatin1Char('/'), 0, 0));
            if (!f.isDir) ++g.files;
        }
        g.names = QStringList(top.begin(), top.end());
        s.groups.append(g);
    }
    for (const Group &g : std::as_const(s.groups))
        s.fileCount += g.files;
    return true;
}

QStringList addSwitches(const CompressionOptions &o, bool inPlace, QStringList &warnings, bool forNewArchive)
{
    QStringList a;
    if (o.level >= 0)
        a << QStringLiteral("-m%1").arg(rarMethodForLevel(o.level));
    // An existing archive keeps its format; -ma only applies to new archives.
    if (forNewArchive)
        a << (o.method == QLatin1String("rar4") ? QStringLiteral("-ma4") : QStringLiteral("-ma5"));
    a << (o.solid ? QStringLiteral("-s") : QStringLiteral("-s-"));
    if (o.threads > 0)
        a << QStringLiteral("-mt%1").arg(o.threads);
    if (o.storeSymlinks && inPlace)
        a << QStringLiteral("-ol");
    else if (o.storeSymlinks)
        warnings << QStringLiteral("Symbolic links were stored as copies of their targets.");
    if (o.volumeSize > 0)
        a << QStringLiteral("-v%1b").arg(o.volumeSize);
    if (!o.encryptionMethod.isEmpty() && o.encryptionMethod != QLatin1String("aes256"))
        warnings << QStringLiteral("RAR always uses AES encryption; \"%1\" was ignored.").arg(o.encryptionMethod);
    a << QStringLiteral("-r");
    return a;
}

void removeVolumes(const QString &archivePath)
{
    const QFileInfo fi(archivePath);
    const QString base = fi.completeBaseName();
    for (const QString &f : fi.dir().entryList({ base + QStringLiteral(".part*.rar") }, QDir::Files))
        QFile::remove(fi.dir().filePath(f));
}

} // namespace

Result createWithRar(const QString &rarProgram, const CreateRequest &req, OperationContext &ctx)
{
    ctx.setPhase(QStringLiteral("Compressing"));
    Sources src;
    if (!prepareSources(req.items, {}, src))
        return Result::failure(Status::Failed, src.error);
    if (src.groups.isEmpty())
        return Result::failure(Status::Failed, QStringLiteral("Nothing to add."));
    const CompressionOptions &o = req.options;
    Result result;
    result.warnings = src.warnings;
    if (o.encryptHeaders && o.password.isEmpty())
        result.warnings << QStringLiteral("Header encryption needs a password; it was ignored.");

    std::unique_ptr<QTemporaryFile> commentFile;
    QString commentArg;
    if (!o.comment.isEmpty()) {
        commentFile = std::make_unique<QTemporaryFile>();
        if (commentFile->open()) {
            commentFile->write(o.comment.toUtf8());
            commentFile->flush();
            commentArg = QStringLiteral("-z") + commentFile->fileName();
        }
    }
    // rar appends ".rar" when the name has no extension and names volumes itself,
    // so the temp name keeps the .rar suffix and volume sets are written in place.
    const bool volumes = o.volumeSize > 0;
    const QString target = volumes ? req.archivePath : legacy::tempSibling(req.archivePath, QStringLiteral(".tmp.rar"));
    auto cleanup = [&]() { if (volumes) removeVolumes(req.archivePath); else QFile::remove(target); };

    bool rar4Fallback = false;
    Result last;
    for (const Group &g : std::as_const(src.groups)) {
        QStringList args { QStringLiteral("a") };
        args << commonSwitches(o.password, o.encryptHeaders && !o.password.isEmpty());
        args << addSwitches(o, !g.followed, result.warnings, true);
        if (!commentArg.isEmpty()) args << commentArg;
        if (!g.prefix.isEmpty()) args << QStringLiteral("-ap") + g.prefix;
        args << QStringLiteral("--") << target << g.names;
        Result r = runRar(rarProgram, args, g.cwd, ctx, !o.password.isEmpty(), src.fileCount);
        if (!r.ok() && r.status == Status::Failed && o.method == QLatin1String("rar4")
            && r.details.contains(QLatin1String("Unknown option"))) {
            // AGENT-NOTE: rar 7.x removed -ma4 (RAR 4 creation); fall back to RAR 5 and say so.
            const int i = args.indexOf(QStringLiteral("-ma4"));
            if (i >= 0) args[i] = QStringLiteral("-ma5");
            rar4Fallback = true;
            r = runRar(rarProgram, args, g.cwd, ctx, !o.password.isEmpty(), src.fileCount);
        }
        if (!r.ok()) {
            cleanup();
            return r;
        }
        result.warnings << r.warnings;
        last = r;
    }
    if (rar4Fallback)
        result.warnings << QStringLiteral("This rar version cannot create RAR 4 archives; a RAR 5 archive was created.");
    if (!volumes && !QFile::rename(target, req.archivePath)) {
        QFile::remove(target);
        return Result::failure(Status::Failed, QStringLiteral("Could not move the new archive into place."));
    }
    result.details = last.details;
    return result;
}

Result updateWithRar(const QString &rarProgram, const UpdateRequest &req, OperationContext &ctx)
{
    const QString arc = req.archive.path;
    const bool pw = !req.password.isEmpty();
    Result result;
    auto step = [&](const QStringList &cmd, const QString &cwd, int total) {
        // the command letter goes first, then the common switches, then the rest
        const QStringList args = cmd.mid(0, 1) + commonSwitches(req.password, false) + cmd.mid(1);
        Result r = runRar(rarProgram, args, cwd, ctx, pw, total);
        result.warnings << r.warnings;
        result.details = r.details;
        return r;
    };
    ctx.setPhase(QStringLiteral("Updating archive"));
    // 1. deletes (folders delete their subtree)
    if (!req.deletes.isEmpty()) {
        QStringList names;
        for (const QString &d : req.deletes)
            names << normalizeEntryPath(d) << normalizeEntryPath(d) + QStringLiteral("/*");
        const Result r = step(QStringList { QStringLiteral("d"), QStringLiteral("-r"), QStringLiteral("--"), arc } + names,
                              QFileInfo(arc).absolutePath(), 0);
        if (!r.ok()) return r;
    }
    // 2. renames
    if (!req.renames.isEmpty()) {
        QStringList cmd { QStringLiteral("rn"), QStringLiteral("--"), arc };
        for (const auto &p : req.renames)
            cmd << normalizeEntryPath(p.first) << normalizeEntryPath(p.second);
        const Result r = step(cmd, QFileInfo(arc).absolutePath(), 0);
        if (!r.ok()) return r;
    }
    // 3. new folders and 4. adds
    if (!req.newFolders.isEmpty() || !req.adds.isEmpty()) {
        Sources src;
        if (!prepareSources(req.adds, req.newFolders, src))
            return Result::failure(Status::Failed, src.error);
        result.warnings << src.warnings;
        for (const Group &g : std::as_const(src.groups)) {
            QStringList cmd { QStringLiteral("a") };
            cmd << addSwitches(req.options, !g.followed, result.warnings, false);
            if (!g.prefix.isEmpty()) cmd << QStringLiteral("-ap") + g.prefix;
            cmd << QStringLiteral("--") << arc << g.names;
            const Result r = step(cmd, g.cwd, src.fileCount);
            if (!r.ok()) return r;
        }
    }
    return result;
}

} // namespace qa::rar
