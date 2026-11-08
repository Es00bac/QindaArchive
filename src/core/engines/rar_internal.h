// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Internals of the RAR engine, exposed for unit tests (tests/tst_engine_rar.cpp).
#include "../archive_types.h"
#include "../operation_context.h"
#include <QString>

namespace qa::rar {

// Parses the output of `unrar lta` (technical listing).
struct ParsedListing {
    ArchiveInfo info;
    QList<ArchiveEntry> entries;
};
ParsedListing parseTechnicalListing(const QString &text);

// Maps an unrar/rar exit code + captured output to a Result (Ok for 0 and
// for the "warning" exit code 1, which adds a warning instead).
Result mapExit(int exitCode, const QString &output, bool passwordGiven, const QString &details);

// Percentage found in a progress line ("... 37%  OK"), -1 when none.
int percentOf(const QString &line);

// Paths of every volume of the set the first volume belongs to (sorted, first volume first).
QStringList volumeSet(const QString &firstVolume);

// -m0..-m5 for the registry's 0..9 level scale.
int rarMethodForLevel(int level);

// rar (creator) operations (rar_write.cpp).
Result createWithRar(const QString &rarProgram, const CreateRequest &request, OperationContext &ctx);
Result updateWithRar(const QString &rarProgram, const UpdateRequest &request, OperationContext &ctx);

} // namespace qa::rar
