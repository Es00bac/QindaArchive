// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Helpers shared by the RAR, unar and legacy-tool engines.
#include "../archive_types.h"
#include "../operation_context.h"
#include "../process_runner.h"
#include <QDir>
#include <QList>

namespace qa::legacy {

// First non-empty output line of `program args...` ("" when it fails).
QString versionLine(const QString &program, const QStringList &args);

// Result for a process that did not start / was cancelled; ok() result otherwise.
Result startFailure(const ProcessResult &r, const QString &programName);

// A source tree flattened into archive-name -> real file pairs.
struct FlatItem {
    QString real;      // absolute file or directory on disk
    QString name;      // normalized archive path
    bool isDir = false;
    bool isSymlink = false;   // real path is a symlink (to a file); content is used
};

// Walks every SourceItem. Nested symlinks to directories are not followed
// (warning added); a top-level source that is a symlink is followed.
QList<FlatItem> flattenSources(const QList<SourceItem> &items, QStringList &warnings);

// Mirrors the flat list below `stagingDir`: directories are created, files
// become symlinks to the real files. False (and *error) on failure.
bool stageSources(const QList<FlatItem> &items, const QString &stagingDir, QString *error);

// True when every item sits directly under one parent folder with
// archivePath == basename; then `cwd` and `names` can be used without staging.
bool inPlaceLayout(const QList<SourceItem> &items, QString *cwd, QStringList *names);

// Absolute path of a unique, not yet existing sibling of `target` with `suffix`.
QString tempSibling(const QString &target, const QString &suffix);

// Escapes fnmatch metacharacters ( * ? [ \ ) with a backslash.
QString escapeGlob(const QString &name);

// Removes every file below `root` whose relative path is not in `keep`
// (and empty directories left behind).
void pruneTree(const QString &root, const QSet<QString> &keep);

} // namespace qa::legacy
