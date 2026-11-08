// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Helpers shared by the special-tool engines (lha, arj, zpaq, innoextract,
// unshield, squashfs). Not part of the public engine contract.
#include "../engine.h"
#include "../path_safety.h"
#include "../process_runner.h"
#include <QDateTime>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <memory>
#include <functional>
#include <mutex>
#include <vector>
#include <QSet>

namespace qa::special {

// Resolved program path or empty (QINDAARCHIVE_TOOL_<NAME> overrides apply).
QString programPath(const QString &name);
// First regex capture of `program args` output (stdout+stderr), or empty.
QString probeVersion(const QString &program, const QStringList &args, const QString &pattern);
Result toolMissing(const QString &tool, const QString &gentooPackage);
// Result for a cancelled/crashed/not started process; ok() result when the process finished.
// exit-code interpretation stays with the caller.
Result processProblem(const ProcessResult &pr, const QString &tool);

// Like runProcess(), but `stopWhen(line)` returning true kills the child early (sets *stopped).
// Cancellation of `outer` still wins (pr.cancelled with *stopped false).
ProcessResult runProcessStoppable(ProcessSpec spec, OperationContext &outer,
                                  const std::function<bool(const QString &)> &stopWhen, bool *stopped);

// Sibling temp name in the target's directory ("<dir>/.<name>.qa-XXXXXX<ext>"), not yet existing.
QString tempSiblingPath(const QString &finalPath, const QString &extension);
// Replace/move `tmp` onto `finalPath` (final must not matter: it is overwritten).
bool commitTemp(const QString &tmp, const QString &finalPath, QString *error);

// Splits a list into pieces of at most `size` items (command lines must not overflow).
QList<QStringList> chunked(const QStringList &items, int size = 1000);

// Where the tool must run so that archive paths come out right.
struct SourcePlan {
    QString workDir;                       // run the tool here
    QStringList names;                     // top-level names relative to workDir
    std::unique_ptr<QTemporaryDir> stage;  // non-null when sources were mirrored into a staging dir
    QString error;                         // non-empty on failure
    bool ok() const { return error.isEmpty(); }
};
// Direct mode (workDir = common parent, names = basenames) when every archivePath is the source
// basename and all sources share one parent; otherwise hard-links/copies (symlinks are re-created,
// mtimes and modes kept) everything into a staging dir that mirrors the archive paths.
SourcePlan planSources(const QList<SourceItem> &items, OperationContext &ctx);
// Merges plan.names (relative to plan.workDir) into dstRoot: directories merge, files/links replace.
bool mergeInto(const SourcePlan &plan, const QString &dstRoot, OperationContext &ctx, QString *error);
// Recursively deletes a tree, making read-only directories writable first.
void removeTreeForce(const QString &path);
// Stages `folders` (empty directories, archive paths) in a fresh staging dir.
SourcePlan planFolders(const QStringList &folders);
// Every entry below workDir/names (dirs first, symlinks not followed), as archive-relative paths.
QStringList enumerateTree(const QString &workDir, const QStringList &names);

// Maps registry level 0..9 (and -1 = default) onto [lo, hi]; -1 returns `def`.
int mapLevel(int level, int lo, int hi, int def);

// Last path component handling for listings: normalized path or empty when unusable.
QString safeEntryPath(const QString &raw);
// Two-digit-year ARJ style helper and month-name parsing live in the parsers.
QString humanSize(qint64 bytes);

// Per-engine cached probe.
struct ProbeCache {
    std::once_flag once;
    EngineStatus status;
};

} // namespace qa::special
