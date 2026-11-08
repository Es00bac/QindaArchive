// SPDX-License-Identifier: LGPL-3.0-or-later
#include "test_support.h"
#include "path_safety.h"
#include "process_runner.h"
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>

namespace qa::test {

namespace {

void writeFile(const QString &path, const QByteArray &data, QFile::Permissions extra = {})
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(data);
    f.close();
    if (extra)
        f.setPermissions(f.permissions() | extra);
}

QByteArray pseudoRandom(qsizetype size, quint32 seed)
{
    QRandomGenerator gen(seed);
    QByteArray data(size, Qt::Uninitialized);
    for (qsizetype i = 0; i < size; ++i)
        data[i] = char(gen.bounded(256));
    return data;
}

QMap<QString, QFileInfo> scan(const QString &root)
{
    QMap<QString, QFileInfo> out;
    QDirIterator it(root, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    const QDir base(root);
    while (it.hasNext()) {
        it.next();
        out.insert(base.relativeFilePath(it.filePath()), it.fileInfo());
    }
    return out;
}

} // namespace

QStringList makeSampleTree(const QString &root, const TreeOptions &o)
{
    QDir().mkpath(root);
    QStringList created;
    auto file = [&](const QString &rel, const QByteArray &data, QFile::Permissions extra = {}) {
        writeFile(root + QLatin1Char('/') + rel, data, extra);
        created << rel;
    };
    file(QStringLiteral("hello.txt"), "Hello, archive!\n");
    file(QStringLiteral("docs/readme.md"), "# Readme\n\nQindaArchive test fixture.\n");
    file(QStringLiteral("docs/nested/deep/data.bin"), pseudoRandom(64 * 1024, 7));
    file(QStringLiteral("docs/nested/notes.txt"), QByteArray(10000, 'x'));
    created << QStringLiteral("docs") << QStringLiteral("docs/nested") << QStringLiteral("docs/nested/deep");
    if (o.spaces)
        file(QStringLiteral("with space.txt"), "spaces in names\n");
    if (o.unicode)
        file(QString::fromUtf8("ünïcødé ✓.txt"), "unicode name\n");
    if (o.execBit)
        file(QStringLiteral("script.sh"), "#!/bin/sh\necho hi\n",
             QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther);
    if (o.emptyDir) {
        QDir().mkpath(root + QStringLiteral("/empty-dir"));
        created << QStringLiteral("empty-dir");
    }
    if (o.largeFile)
        file(QStringLiteral("big.bin"), pseudoRandom(3 * 1024 * 1024, 11));
    if (o.symlink) {
        QFile::link(QStringLiteral("hello.txt"), root + QStringLiteral("/link-to-hello"));
        created << QStringLiteral("link-to-hello");
    }
    created.sort();
    return created;
}

QString compareTrees(const QString &expected, const QString &actual, const CompareOptions &o)
{
    const auto want = scan(expected);
    const auto got = scan(actual);
    for (auto it = want.cbegin(); it != want.cend(); ++it) {
        const QString &rel = it.key();
        const QFileInfo &w = it.value();
        if (w.isSymLink() && !o.symlinks)
            continue;
        if (w.isDir() && !w.isSymLink() && !o.emptyDirs && QDir(w.filePath()).isEmpty())
            continue;
        if (!got.contains(rel))
            return QStringLiteral("missing: %1").arg(rel);
        const QFileInfo &g = got.value(rel);
        if (w.isSymLink()) {
            if (!g.isSymLink())
                return QStringLiteral("not a symlink: %1").arg(rel);
            if (w.symLinkTarget() != g.symLinkTarget()
                && QFile::symLinkTarget(w.filePath()) != QFile::symLinkTarget(g.filePath())) {
                // compare raw targets
                const QString wt = QFileInfo(w.filePath()).readSymLink();
                const QString gt = QFileInfo(g.filePath()).readSymLink();
                if (wt != gt)
                    return QStringLiteral("symlink target differs: %1 (%2 vs %3)").arg(rel, wt, gt);
            }
            continue;
        }
        if (w.isDir() != g.isDir())
            return QStringLiteral("type differs: %1").arg(rel);
        if (w.isFile()) {
            QFile a(w.filePath()), b(g.filePath());
            if (!a.open(QIODevice::ReadOnly) || !b.open(QIODevice::ReadOnly))
                return QStringLiteral("unreadable: %1").arg(rel);
            if (a.readAll() != b.readAll())
                return QStringLiteral("content differs: %1").arg(rel);
            if (o.execBit && (w.permissions() & QFile::ExeOwner) != (g.permissions() & QFile::ExeOwner))
                return QStringLiteral("exec bit differs: %1").arg(rel);
            if (o.times && qAbs(w.lastModified().secsTo(g.lastModified())) > 2)
                return QStringLiteral("mtime differs: %1").arg(rel);
        }
    }
    for (auto it = got.cbegin(); it != got.cend(); ++it)
        if (!want.contains(it.key()))
            return QStringLiteral("unexpected: %1").arg(it.key());
    return {};
}

QSet<QString> listingPaths(const ArchiveListing &listing)
{
    QSet<QString> out;
    for (const ArchiveEntry &e : listing.entries)
        out.insert(normalizeEntryPath(e.path));
    return out;
}

void removeTree(const QString &path)
{
    // make read-only dirs writable first (some tools extract 0555 dirs)
    QDirIterator it(path, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        QFile::setPermissions(it.filePath(), QFile::permissions(it.filePath()) | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadOwner);
    }
    QDir(path).removeRecursively();
}

QString tool(const QString &name) { return findProgram({ name }); }

} // namespace qa::test
