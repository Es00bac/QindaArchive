// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Listing parsers and engine factories of the special-tool engines. Exposed
// (internal header) so tests can feed captured tool output to the parsers.
#include "../engine.h"
#include <memory>

namespace qa::special {

// `lha vq` output (one line per entry).
QList<ArchiveEntry> parseLhaListing(const QString &text);
// `arj v` output (two lines per entry); fills ArchiveInfo comment/method/encrypted flags.
QList<ArchiveEntry> parseArjListing(const QString &text, ArchiveInfo *info);
// `zpaq l` output; times are UTC.
QList<ArchiveEntry> parseZpaqListing(const QString &text, ArchiveInfo *info);
// `innoextract --list --list-sizes` output.
QList<ArchiveEntry> parseInnoListing(const QString &text, ArchiveInfo *info);
// `unshield l` output.
QList<ArchiveEntry> parseUnshieldListing(const QString &text);
// `unsquashfs -lln -UTC -full-precision` output with the "squashfs-root" prefix stripped.
QList<ArchiveEntry> parseSquashfsListing(const QString &text, const QString &rootPrefix = QStringLiteral("squashfs-root"));
// Offset of the squashfs payload in an AppImage type 2 (end of the ELF image), -1 when not found.
qint64 appImageOffset(const QString &path);

std::unique_ptr<Engine> createLhaEngine();
std::unique_ptr<Engine> createArjEngine();
std::unique_ptr<Engine> createZpaqEngine();
std::unique_ptr<Engine> createInnoextractEngine();
std::unique_ptr<Engine> createUnshieldEngine();
std::unique_ptr<Engine> createSquashfsEngine();

} // namespace qa::special
