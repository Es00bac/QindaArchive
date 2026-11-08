// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Moves a staged extraction into its destination with per-item conflict
// resolution. Staging lives inside the destination, so every move is a
// same-file-system rename (a whole new folder moves in O(1)).
// AGENT-GUARD: merge never descends into an existing symlink (a link in the
// destination is treated as a file-level conflict), so an archive cannot
// write through a pre-existing "dir -> /elsewhere" link.
#include "archive_service.h"

namespace qa {

struct MergeStats {
    QStringList topLevel;
    int written = 0;
    int skipped = 0;
    int renamed = 0;
    QStringList warnings;
    bool cancelled = false;
};

// Moves the children of `stagedRoot` into `destination`.
MergeStats mergeStaged(const QString &stagedRoot, const QString &destination, OverwritePolicy policy,
                       const Interaction &ui, OperationContext &ctx);
// Moves each (absolute staged path, name in destination) pair.
MergeStats mergeStagedItems(const QList<QPair<QString, QString>> &items, const QString &destination,
                            OverwritePolicy policy, const Interaction &ui, OperationContext &ctx);

// Creates a hidden staging folder inside `destination` (created if missing).
// Empty string on failure.
QString makeStagingDir(const QString &destination, const QString &tag = QStringLiteral("extract"));
// Deletes a staging folder even when tools left read-only folders in it.
void removeStagingDir(const QString &path);
// Empties a staging folder for another engine attempt.
void clearStagingDir(const QString &path);

} // namespace qa
