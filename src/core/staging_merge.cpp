// SPDX-License-Identifier: LGPL-3.0-or-later
#include "staging_merge.h"
#include "path_safety.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <filesystem>
#include <system_error>

namespace qa {

namespace fs = std::filesystem;

namespace {

fs::path fsPath(const QString &path) { return fs::path(QFile::encodeName(path).toStdString()); }

bool existsNoFollow(const QString &path)
{
    std::error_code ec;
    return fs::symlink_status(fsPath(path), ec).type() != fs::file_type::not_found && !ec;
}

bool isRealDir(const QString &path)
{
    std::error_code ec;
    return fs::symlink_status(fsPath(path), ec).type() == fs::file_type::directory;
}

bool moveItem(const QString &from, const QString &to, QString *error)
{
    std::error_code ec;
    fs::rename(fsPath(from), fsPath(to), ec);
    if (ec && error)
        *error = QString::fromStdString(ec.message());
    return !ec;
}

bool removeItem(const QString &path)
{
    std::error_code ec;
    if (isRealDir(path)) {
        removeStagingDir(path);
        return !existsNoFollow(path);
    }
    fs::remove(fsPath(path), ec);
    return !ec;
}

qint64 sizeOf(const QString &path, bool isDir)
{
    if (isDir)
        return -1;
    return QFileInfo(path).size();
}

struct Merger {
    OverwritePolicy policy;
    const Interaction &ui;
    OperationContext &ctx;
    MergeStats stats;

    // Returns false when the user cancelled.
    bool merge(const QString &src, const QString &target, const QString &rel, bool topLevel)
    {
        if (ctx.isCancelled()) {
            stats.cancelled = true;
            return false;
        }
        ctx.setCurrentItem(rel);
        const bool srcDir = isRealDir(src);
        if (!existsNoFollow(target)) {
            QString err;
            if (!moveItem(src, target, &err)) {
                stats.warnings << QStringLiteral("Could not write %1: %2").arg(rel, err);
                return true;
            }
            ++stats.written;
            if (topLevel)
                stats.topLevel << target;
            return true;
        }
        const bool targetDir = isRealDir(target);
        if (srcDir && targetDir) {
            if (topLevel)
                stats.topLevel << target;
            const QStringList children = QDir(src).entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                                             | QDir::NoDotAndDotDot);
            for (const QString &child : children)
                if (!merge(src + QLatin1Char('/') + child, target + QLatin1Char('/') + child,
                           joinEntryPath(rel, child), false))
                    return false;
            return true;
        }
        return resolve(src, target, rel, srcDir, targetDir, topLevel);
    }

    bool resolve(const QString &src, const QString &target, const QString &rel, bool srcDir, bool targetDir,
                 bool topLevel)
    {
        OverwritePolicy decision = policy;
        if (decision == OverwritePolicy::UpdateNewer) {
            const QDateTime incoming = QFileInfo(src).lastModified();
            const QDateTime existing = QFileInfo(target).lastModified();
            decision = incoming > existing ? OverwritePolicy::Overwrite : OverwritePolicy::Skip;
        }
        if (decision == OverwritePolicy::Ask) {
            if (!ui.askConflict) {
                decision = OverwritePolicy::Skip;
            } else {
                ConflictInfo info;
                info.relativePath = rel;
                info.existingPath = target;
                info.existingIsDir = targetDir;
                info.existingSize = sizeOf(target, targetDir);
                info.existingModified = QFileInfo(target).lastModified();
                info.incomingIsDir = srcDir;
                info.incomingSize = sizeOf(src, srcDir);
                info.incomingModified = QFileInfo(src).lastModified();
                switch (ui.askConflict(info)) {
                case ConflictChoice::Overwrite: decision = OverwritePolicy::Overwrite; break;
                case ConflictChoice::Skip: decision = OverwritePolicy::Skip; break;
                case ConflictChoice::Rename: decision = OverwritePolicy::Rename; break;
                case ConflictChoice::OverwriteAll: decision = policy = OverwritePolicy::Overwrite; break;
                case ConflictChoice::SkipAll: decision = policy = OverwritePolicy::Skip; break;
                case ConflictChoice::RenameAll: decision = policy = OverwritePolicy::Rename; break;
                case ConflictChoice::Cancel:
                    stats.cancelled = true;
                    return false;
                }
            }
        }
        if (decision == OverwritePolicy::Overwrite && targetDir && !srcDir) {
            // Never wipe a whole folder to place a file; keep both instead.
            stats.warnings << QStringLiteral("%1 is a folder on disk; the file was saved under a new name.").arg(rel);
            decision = OverwritePolicy::Rename;
        }
        QString err;
        switch (decision) {
        case OverwritePolicy::Skip:
            ++stats.skipped;
            return true;
        case OverwritePolicy::Rename: {
            const QString unique = uniqueFileSystemName(target);
            if (moveItem(src, unique, &err)) {
                ++stats.renamed;
                if (topLevel)
                    stats.topLevel << unique;
            } else {
                stats.warnings << QStringLiteral("Could not write %1: %2").arg(rel, err);
            }
            return true;
        }
        default: // Overwrite
            if (srcDir && !targetDir && !removeItem(target)) {
                stats.warnings << QStringLiteral("Could not replace %1").arg(rel);
                return true;
            }
            if (moveItem(src, target, &err)) {
                ++stats.written;
                if (topLevel)
                    stats.topLevel << target;
            } else {
                stats.warnings << QStringLiteral("Could not replace %1: %2").arg(rel, err);
            }
            return true;
        }
    }
};

} // namespace

MergeStats mergeStagedItems(const QList<QPair<QString, QString>> &items, const QString &destination,
                            OverwritePolicy policy, const Interaction &ui, OperationContext &ctx)
{
    Merger m { policy, ui, ctx, {} };
    ctx.setPhase(QStringLiteral("Moving files"));
    int done = 0;
    for (const auto &item : items) {
        if (!isSafeRelativePath(item.second) || !existsNoFollow(item.first))
            continue;
        if (!m.merge(item.first, destination + QLatin1Char('/') + item.second, item.second, true))
            break;
        ctx.setFraction(double(++done) / double(items.size()));
    }
    return m.stats;
}

MergeStats mergeStaged(const QString &stagedRoot, const QString &destination, OverwritePolicy policy,
                       const Interaction &ui, OperationContext &ctx)
{
    if (!isRealDir(stagedRoot))
        return {};
    QList<QPair<QString, QString>> items;
    const QStringList children = QDir(stagedRoot).entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                                            | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &child : children)
        items << qMakePair(stagedRoot + QLatin1Char('/') + child, child);
    return mergeStagedItems(items, destination, policy, ui, ctx);
}

QString makeStagingDir(const QString &destination, const QString &tag)
{
    if (!QDir().mkpath(destination))
        return {};
    QTemporaryDir dir(destination + QStringLiteral("/.qindaarchive-%1-XXXXXX").arg(tag));
    if (!dir.isValid())
        return {};
    dir.setAutoRemove(false);
    return dir.path();
}

void clearStagingDir(const QString &path)
{
    const QStringList children = QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                                      | QDir::NoDotAndDotDot);
    for (const QString &child : children)
        removeItem(path + QLatin1Char('/') + child);
}

void removeStagingDir(const QString &path)
{
    if (path.isEmpty())
        return;
    std::error_code ec;
    // Tools may extract read-only folders; make everything writable first.
    for (auto it = fs::recursive_directory_iterator(fsPath(path), fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code ignore;
        if (it->symlink_status(ignore).type() == fs::file_type::directory)
            fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, ignore);
    }
    std::error_code ignore;
    fs::permissions(fsPath(path), fs::perms::owner_all, fs::perm_options::add, ignore);
    fs::remove_all(fsPath(path), ignore);
}

} // namespace qa
