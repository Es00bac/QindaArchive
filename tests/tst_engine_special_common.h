// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Shared helpers of the tst_engine_special_* tests. Helpers return an error
// string (empty = success) so they can be used from any slot with QVERIFY2.
#include "archive_types.h"
#include "engine.h"
#include "operation_context.h"
#include "path_safety.h"
#include "test_support.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>
#include <thread>

namespace qa::test::sp {

// One SourceItem per top-level child of `root` (archivePath == basename).
inline QList<SourceItem> topItems(const QString &root)
{
    QList<SourceItem> items;
    const QDir d(root);
    for (const QString &n : d.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name))
        items << SourceItem { d.filePath(n), n };
    return items;
}

inline Result extractTo(Engine &e, const ArchiveRef &a, const QString &dest, const QStringList &entries = {},
                        const QString &pw = {})
{
    QDir().mkpath(dest);
    ExtractRequest r;
    r.archive = a;
    r.destination = dest;
    r.entries = entries;
    r.password = pw;
    OperationContext ctx;
    return e.extract(r, ctx);
}

inline Result listArchive(Engine &e, const ArchiveRef &a, ArchiveListing &out, const QString &pw = {})
{
    OperationContext ctx;
    return e.list(a, pw, ctx, out);
}

// Entry plus everything below it, as the service would pass a selected folder.
inline QStringList withDescendants(const ArchiveListing &l, const QString &folder)
{
    QStringList out;
    for (const ArchiveEntry &e : l.entries)
        if (isSameOrDescendant(e.path, folder))
            out << e.path;
    return out;
}

inline QString describe(const Result &r)
{
    return QStringLiteral("%1: %2 %3").arg(statusName(r.status), r.message, r.details);
}

inline const ArchiveEntry *findEntry(const ArchiveListing &l, const QString &path)
{
    for (const ArchiveEntry &e : l.entries)
        if (e.path == path)
            return &e;
    return nullptr;
}

inline QByteArray readAll(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

inline void writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(data);
}

// Runs `fn` on this thread while another thread cancels the context after `delayMs`.
template<class Fn>
Result runCancelledLater(int delayMs, Fn fn)
{
    OperationContext ctx;
    std::thread t([&] {
        QThread::msleep(delayMs);
        ctx.cancel();
    });
    Result r = fn(ctx);
    t.join();
    return r;
}

// Count entries of a directory tree (files + dirs, links not followed).
inline int countTree(const QString &root)
{
    int n = 0;
    QDirIterator it(root, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        ++n;
    }
    return n;
}


struct Suite {
    Engine *engine = nullptr;
    QString formatId;
    QString ext;                 // archive file extension without dot
    CompareOptions cmp;
    TreeOptions tree;
    CompressionOptions options;
    QString password;            // used for create + read when non-empty
    bool canDelete = true;
};

inline QString expectedMissing(const ArchiveListing &l, const QStringList &created, const Suite &s)
{
    const QSet<QString> got = listingPaths(l);
    for (const QString &p : created) {
        const bool isLink = QFileInfo(p).isSymLink();
        Q_UNUSED(isLink)
        if (p == QLatin1String("link-to-hello") && !s.cmp.symlinks)
            continue;
        if (p == QLatin1String("empty-dir") && !s.cmp.emptyDirs)
            continue;
        if (!got.contains(p)) {
            // formats that omit directories: only complain about files
            const bool isDirName = p == QLatin1String("docs") || p == QLatin1String("docs/nested") || p == QLatin1String("docs/nested/deep");
            if (isDirName)
                continue;
            return QStringLiteral("listing lacks %1").arg(p);
        }
    }
    return {};
}

// create -> list -> extract all -> compare; selected extraction; test().
inline QString suiteRoundTrip(const Suite &s, const QString &work, QString *archiveOut = nullptr)
{
    Engine &e = *s.engine;
    const QString src = work + QStringLiteral("/src");
    const QStringList created = makeSampleTree(src, s.tree);
    const QString archive = work + QStringLiteral("/a.") + s.ext;
    CreateRequest cr;
    cr.archivePath = archive;
    cr.formatId = s.formatId;
    cr.items = topItems(src);
    cr.options = s.options;
    cr.options.password = s.password;
    OperationContext ctx;
    Result r = e.create(cr, ctx);
    if (!r.ok())
        return QStringLiteral("create: ") + describe(r);
    if (!QFileInfo::exists(archive))
        return QStringLiteral("archive was not written");
    // no temp leftovers next to the archive
    const QStringList leftovers = QDir(work).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QString &n : leftovers)
        if (n.startsWith(QLatin1Char('.')) && n != QLatin1String("src"))
            return QStringLiteral("temp leftover: ") + n;
    if (archiveOut)
        *archiveOut = archive;
    const ArchiveRef ref { archive, s.formatId };
    ArchiveListing l;
    r = listArchive(e, ref, l, s.password);
    if (!r.ok())
        return QStringLiteral("list: ") + describe(r);
    if (const QString miss = expectedMissing(l, created, s); !miss.isEmpty())
        return miss;
    if (const ArchiveEntry *h = findEntry(l, QStringLiteral("hello.txt")); !h || h->size != 16 || h->isDir)
        return QStringLiteral("hello.txt entry wrong");
    if (const ArchiveEntry *d = findEntry(l, QStringLiteral("empty-dir")); s.tree.emptyDir && s.cmp.emptyDirs && (!d || !d->isDir))
        return QStringLiteral("empty-dir not flagged as directory");
    if (const ArchiveEntry *m = findEntry(l, QStringLiteral("docs/nested/notes.txt")); !m || m->size != 10000)
        return QStringLiteral("notes.txt size wrong");
    if (s.tree.symlink && s.cmp.symlinks) {
        const ArchiveEntry *k = findEntry(l, QStringLiteral("link-to-hello"));
        if (!k || !k->isSymlink || k->linkTarget != QLatin1String("hello.txt"))
            return QStringLiteral("symlink not reported");
    }
    const QString all = work + QStringLiteral("/all");
    r = extractTo(e, ref, all, {}, s.password);
    if (!r.ok())
        return QStringLiteral("extract: ") + describe(r);
    if (const QString diff = compareTrees(src, all, s.cmp); !diff.isEmpty())
        return QStringLiteral("round trip differs: ") + diff;
    const QString one = work + QStringLiteral("/one");
    r = extractTo(e, ref, one, { QStringLiteral("docs/readme.md") }, s.password);
    if (!r.ok())
        return QStringLiteral("selected extract: ") + describe(r);
    if (readAll(one + QStringLiteral("/docs/readme.md")) != readAll(src + QStringLiteral("/docs/readme.md")))
        return QStringLiteral("selected file missing or wrong");
    if (QFileInfo::exists(one + QStringLiteral("/hello.txt")) || QFileInfo::exists(one + QStringLiteral("/docs/nested")))
        return QStringLiteral("selected extract produced extra files");
    const QString folder = work + QStringLiteral("/folder");
    r = extractTo(e, ref, folder, withDescendants(l, QStringLiteral("docs/nested")), s.password);
    if (!r.ok())
        return QStringLiteral("folder extract: ") + describe(r);
    if (readAll(folder + QStringLiteral("/docs/nested/deep/data.bin")) != readAll(src + QStringLiteral("/docs/nested/deep/data.bin"))
        || QFileInfo::exists(folder + QStringLiteral("/hello.txt")) || QFileInfo::exists(folder + QStringLiteral("/docs/readme.md")))
        return QStringLiteral("folder extract wrong");
    OperationContext tctx;
    r = e.test(ref, s.password, tctx);
    if (!r.ok())
        return QStringLiteral("test: ") + describe(r);
    return {};
}

// Add/replace, prefixed add, new folder, delete on an archive made by suiteRoundTrip.
inline QString suiteUpdate(const Suite &s, const QString &work, const QString &archive)
{
    Engine &e = *s.engine;
    writeFile(work + QStringLiteral("/mod/hello.txt"), "changed hello, longer than before\n");
    writeFile(work + QStringLiteral("/mod/new file.txt"), "brand new\n");
    writeFile(work + QStringLiteral("/mod2/leaf.txt"), "prefixed\n");
    UpdateRequest u;
    u.archive = { archive, s.formatId };
    u.password = s.password;
    u.options = s.options;
    u.options.password = s.password;
    if (s.canDelete)
        u.deletes = { QStringLiteral("docs/nested"), QStringLiteral("with space.txt") };
    u.newFolders = { QStringLiteral("made/dir") };
    u.adds = { SourceItem { work + QStringLiteral("/mod/hello.txt"), QStringLiteral("hello.txt") },
               SourceItem { work + QStringLiteral("/mod/new file.txt"), QStringLiteral("new file.txt") },
               SourceItem { work + QStringLiteral("/mod2/leaf.txt"), QStringLiteral("pre/fix/leaf.txt") } };
    OperationContext ctx;
    Result r = e.update(u, ctx);
    if (!r.ok())
        return QStringLiteral("update: ") + describe(r);
    const ArchiveRef ref { archive, s.formatId };
    ArchiveListing l;
    r = listArchive(e, ref, l, s.password);
    if (!r.ok())
        return QStringLiteral("list after update: ") + describe(r);
    const QSet<QString> got = listingPaths(l);
    for (const QString &p : { QStringLiteral("new file.txt"), QStringLiteral("pre/fix/leaf.txt"), QStringLiteral("docs/readme.md"),
                              QStringLiteral("hello.txt"), QStringLiteral("made/dir") })
        if (!got.contains(p))
            return QStringLiteral("after update missing ") + p;
    if (s.canDelete)
        for (const QString &p : { QStringLiteral("docs/nested"), QStringLiteral("docs/nested/notes.txt"), QStringLiteral("with space.txt") })
            if (got.contains(p))
                return QStringLiteral("after update still present ") + p;
    const QString dest = work + QStringLiteral("/after");
    r = extractTo(e, ref, dest, {}, s.password);
    if (!r.ok())
        return QStringLiteral("extract after update: ") + describe(r);
    if (readAll(dest + QStringLiteral("/hello.txt")) != readAll(work + QStringLiteral("/mod/hello.txt")))
        return QStringLiteral("hello.txt was not replaced");
    if (readAll(dest + QStringLiteral("/pre/fix/leaf.txt")) != QByteArray("prefixed\n"))
        return QStringLiteral("prefixed add wrong");
    if (!QFileInfo(dest + QStringLiteral("/made/dir")).isDir())
        return QStringLiteral("new folder missing");
    if (readAll(dest + QStringLiteral("/docs/readme.md")).isEmpty())
        return QStringLiteral("untouched entry lost");
    return {};
}

// Prefixed create (archivePath with a folder) round trip.
inline QString suitePrefixCreate(const Suite &s, const QString &work)
{
    Engine &e = *s.engine;
    writeFile(work + QStringLiteral("/p/inner dir/file one.txt"), "one\n");
    writeFile(work + QStringLiteral("/p/lone.txt"), "lone\n");
    CreateRequest cr;
    cr.archivePath = work + QStringLiteral("/p.") + s.ext;
    cr.formatId = s.formatId;
    cr.items = { SourceItem { work + QStringLiteral("/p/inner dir"), QStringLiteral("top/sub/renamed") },
                 SourceItem { work + QStringLiteral("/p/lone.txt"), QStringLiteral("top/lone-renamed.txt") } };
    cr.options = s.options;
    cr.options.password = s.password;
    OperationContext ctx;
    Result r = e.create(cr, ctx);
    if (!r.ok())
        return QStringLiteral("prefixed create: ") + describe(r);
    const QString dest = work + QStringLiteral("/pd");
    r = extractTo(e, { cr.archivePath, s.formatId }, dest, {}, s.password);
    if (!r.ok())
        return QStringLiteral("prefixed extract: ") + describe(r);
    if (readAll(dest + QStringLiteral("/top/sub/renamed/file one.txt")) != QByteArray("one\n")
        || readAll(dest + QStringLiteral("/top/lone-renamed.txt")) != QByteArray("lone\n"))
        return QStringLiteral("prefixed layout wrong");
    return {};
}

// Pre-cancelled create/extract leave nothing behind.
inline QString suiteCancelled(const Suite &s, const QString &work, const QString &archive)
{
    Engine &e = *s.engine;
    const QString src = work + QStringLiteral("/csrc");
    makeSampleTree(src, s.tree);
    CreateRequest cr;
    cr.archivePath = work + QStringLiteral("/cancelled.") + s.ext;
    cr.formatId = s.formatId;
    cr.items = topItems(src);
    OperationContext ctx;
    ctx.cancel();
    Result r = e.create(cr, ctx);
    if (r.status != Status::Cancelled)
        return QStringLiteral("create not cancelled: ") + describe(r);
    if (QFileInfo::exists(cr.archivePath))
        return QStringLiteral("cancelled create left an archive");
    for (const QString &n : QDir(work).entryList(QDir::Files | QDir::Hidden))
        if (n.contains(QStringLiteral(".qa-")))
            return QStringLiteral("cancelled create left temp file ") + n;
    ExtractRequest xr;
    xr.archive = { archive, s.formatId };
    xr.destination = work + QStringLiteral("/cx");
    xr.password = s.password;
    QDir().mkpath(xr.destination);
    OperationContext c2;
    c2.cancel();
    r = e.extract(xr, c2);
    if (r.status != Status::Cancelled)
        return QStringLiteral("extract not cancelled: ") + describe(r);
    return {};
}

} // namespace qa::test::sp
