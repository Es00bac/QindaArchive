// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Shared fixtures for engine and service tests.
// AGENT-CONTRACT: every engine test builds its inputs with makeSampleTree()
// and checks round trips with compareTrees(), so all backends are held to
// the same expectations (names with spaces/Unicode, nested and empty
// folders, binary data, the executable bit, symlinks where the format can).
#include "archive_types.h"
#include <QSet>
#include <QString>
#include <QStringList>

namespace qa::test {

struct TreeOptions {
    bool symlink = true;       // "link-to-hello" -> "hello.txt"
    bool emptyDir = true;      // "empty-dir/"
    bool execBit = true;       // "script.sh" mode 0755
    bool unicode = true;       // "ünïcødé ✓.txt"
    bool spaces = true;        // "with space.txt"
    bool largeFile = false;    // "big.bin" 3 MiB of pseudo-random bytes
};

// Builds the sample tree inside `root` (created if missing). Returns the
// list of relative entry paths it created (files, dirs and links; dirs
// without trailing slash), sorted.
QStringList makeSampleTree(const QString &root, const TreeOptions &options = {});

struct CompareOptions {
    bool execBit = true;
    bool symlinks = true;      // false: a symlink may come back as a regular copy or be missing
    bool emptyDirs = true;     // false: formats that drop empty folders
    bool times = false;        // compare mtimes to the second
};

// Empty string when `actual` matches `expected`; otherwise the first difference.
QString compareTrees(const QString &expected, const QString &actual, const CompareOptions &options = {});

// Paths of a listing as a set (entries normalized, directories included).
QSet<QString> listingPaths(const ArchiveListing &listing);

// Recursively deletes the directory (tests' cleanup helper).
void removeTree(const QString &path);

// Absolute path of a program or empty (honours QINDAARCHIVE_TOOL_* like the engines).
QString tool(const QString &name);

} // namespace qa::test
