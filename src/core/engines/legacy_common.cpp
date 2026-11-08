// SPDX-License-Identifier: LGPL-3.0-or-later
#include "legacy_common.h"
#include "../path_safety.h"
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QUuid>

namespace qa::legacy {

QString versionLine(const QString &program, const QStringList &args)
{
    OperationContext ctx;
    ProcessSpec spec;
    spec.program = program;
    spec.args = args;
    spec.timeoutMs = 10000;
    const ProcessResult r = runProcess(spec, ctx);
    if (!r.started)
        return {};
    const QString text = QString::fromUtf8(r.stdoutData) + QLatin1Char('\n') + QString::fromUtf8(r.stderrData);
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        if (!line.trimmed().isEmpty())
            return line.trimmed();
    }
    return {};
}

Result startFailure(const ProcessResult &r, const QString &programName)
{
    if (r.cancelled)
        return Result::failure(Status::Cancelled, QStringLiteral("Cancelled."));
    if (!r.started)
        return Result::failure(Status::ToolMissing,
                               QStringLiteral("Could not start %1: %2").arg(programName, r.errorString));
    if (r.timedOut)
        return Result::failure(Status::Failed, QStringLiteral("%1 timed out.").arg(programName));
    if (r.crashed)
        return Result::failure(Status::Failed, QStringLiteral("%1 crashed.").arg(programName), r.tail());
    return Result::success();
}

QList<FlatItem> flattenSources(const QList<SourceItem> &items, QStringList &warnings)
{
    QList<FlatItem> out;
    QSet<QString> skippedLinks;
    for (const SourceItem &it : items) {
        const QFileInfo top(it.sourcePath);
        const QString base = normalizeEntryPath(it.archivePath);
        if (!top.isDir()) {
            out.append({ top.absoluteFilePath(), base, false, top.isSymLink() });
            continue;
        }
        out.append({ top.absoluteFilePath(), base, true, false });
        const QString root = top.canonicalFilePath().isEmpty() ? top.absoluteFilePath() : top.canonicalFilePath();
        QDirIterator di(root, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                        QDirIterator::Subdirectories);
        const QDir rootDir(root);
        while (di.hasNext()) {
            di.next();
            const QFileInfo fi = di.fileInfo();
            const QString rel = rootDir.relativeFilePath(fi.absoluteFilePath());
            const QString name = joinEntryPath(base, rel);
            if (fi.isSymLink() && fi.isDir()) {
                warnings << QStringLiteral("Symlink to a folder was skipped: %1").arg(name);
                continue;
            }
            if (fi.isDir())
                out.append({ fi.absoluteFilePath(), name, true, false });
            else if (fi.isFile())
                out.append({ fi.absoluteFilePath(), name, false, fi.isSymLink() });
            else
                warnings << QStringLiteral("Skipped (not a regular file): %1").arg(name);
        }
    }
    return out;
}

bool stageSources(const QList<FlatItem> &items, const QString &stagingDir, QString *error)
{
    QDir root(stagingDir);
    for (const FlatItem &f : items) {
        const QString dest = root.filePath(f.name);
        if (f.isDir) {
            if (!QDir().mkpath(dest)) {
                if (error) *error = QStringLiteral("Cannot create staging folder %1").arg(dest);
                return false;
            }
            continue;
        }
        QDir().mkpath(QFileInfo(dest).absolutePath());
        if (!QFile::link(f.real, dest)) {
            if (error) *error = QStringLiteral("Cannot stage %1").arg(f.name);
            return false;
        }
    }
    return true;
}

bool inPlaceLayout(const QList<SourceItem> &items, QString *cwd, QStringList *names)
{
    if (items.isEmpty())
        return false;
    QString parent;
    QStringList list;
    for (const SourceItem &it : items) {
        const QFileInfo fi(it.sourcePath);
        const QString name = normalizeEntryPath(it.archivePath);
        if (name != fi.fileName() || name.contains(QLatin1Char('/')))
            return false;
        if (fi.isSymLink() && fi.isDir())
            return false;
        const QString p = fi.absolutePath();
        if (parent.isEmpty())
            parent = p;
        else if (parent != p)
            return false;
        list << name;
    }
    if (cwd) *cwd = parent;
    if (names) *names = list;
    return true;
}

QString tempSibling(const QString &target, const QString &suffix)
{
    const QFileInfo fi(target);
    for (;;) {
        const QString cand = fi.absolutePath() + QStringLiteral("/.qa-")
            + QUuid::createUuid().toString(QUuid::Id128).left(8) + suffix;
        if (!QFileInfo::exists(cand))
            return cand;
    }
}

QString escapeGlob(const QString &name)
{
    QString out;
    for (const QChar c : name) {
        if (c == QLatin1Char('*') || c == QLatin1Char('?') || c == QLatin1Char('[') || c == QLatin1Char('\\'))
            out += QLatin1Char('\\');
        out += c;
    }
    return out;
}

void pruneTree(const QString &root, const QSet<QString> &keep)
{
    const QDir rootDir(root);
    QStringList dirs;
    QDirIterator di(root, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (di.hasNext()) {
        di.next();
        const QFileInfo fi = di.fileInfo();
        const QString rel = rootDir.relativeFilePath(fi.absoluteFilePath());
        if (fi.isDir() && !fi.isSymLink())
            dirs << fi.absoluteFilePath();
        else if (!keep.contains(rel))
            QFile::remove(fi.absoluteFilePath());
    }
    std::sort(dirs.begin(), dirs.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const QString &d : dirs) {
        if (!keep.contains(rootDir.relativeFilePath(d)))
            QDir().rmdir(d);   // only succeeds when empty
    }
}

} // namespace qa::legacy
