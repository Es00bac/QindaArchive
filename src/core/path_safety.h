// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Archive entry path helpers. Every path that crosses from a tool into
// QindaArchive goes through normalizeEntryPath(); every path that is about
// to touch the file system goes through isSafeRelativePath().
// AGENT-GUARD: extraction safety ("zip slip") depends on these two
// functions; ArchiveService::merge refuses any staged path that fails
// isSafeRelativePath() or resolves outside the destination.
#include <QString>
#include <QStringList>

namespace qa {

// "./a//b/" -> "a/b"; "/etc/x" -> "etc/x"; "" stays "".
QString normalizeEntryPath(const QString &raw);
// true for a non-empty relative path with no "." or ".." components.
bool isSafeRelativePath(const QString &path);
QString parentEntryPath(const QString &path);     // "a/b/c" -> "a/b"; "a" -> ""
QString entryFileName(const QString &path);       // "a/b/c" -> "c"
QString joinEntryPath(const QString &dir, const QString &name);
bool isSameOrDescendant(const QString &path, const QString &ancestor); // "a/b" in "a"
// Unique sibling name for a conflicting file: "x.txt" -> "x (2).txt".
QString uniqueFileSystemName(const QString &absolutePath);

} // namespace qa
