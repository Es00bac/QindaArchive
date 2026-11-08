// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Parsers and internals of the legacy tool engines (unace, zoo, cabextract,
// gcab), exposed for unit tests (tests/tst_engine_legacy.cpp).
#include "../archive_types.h"
#include "../engine.h"
#include <memory>

namespace qa::legacy {

struct ParsedList {
    QList<ArchiveEntry> entries;
    bool encrypted = false;
    bool sawHeader = false;       // the tool's table header was present (output looked like a listing)
    qint64 totalSize = -1;
};

// `zoo vCm <archive>`: "Length CF Size Now Date Time crc mode name".
ParsedList parseZooListing(const QString &text);
// `unace v <archive>`; AGENT-NOTE in legacy_parse.cpp: derived from the binary's format strings.
ParsedList parseUnaceListing(const QString &text);
// `cabextract -l <cab>`: "size | dd.mm.yyyy hh:mm:ss | name".
ParsedList parseCabextractListing(const QString &text);
// `gcab -l <cab>` (gcab 1.6): "name size yyyy-MM-dd hh:mm:ss 0xATTR", names use '\' separators.
// `rawNames` receives the stored spelling (backslashes) in entry order when not null.
ParsedList parseGcabListing(const QString &text, QStringList *rawNames = nullptr);

// Result for zoo output: "ERROR:"/"FATAL:" lines fail, the harmless 64-bit
// "Archive header failed consistency check" WARNING does not.
Result mapZooOutput(int exitCode, const QString &output, const QString &details);
// Result for unace output/exit code.
Result mapUnaceOutput(int exitCode, const QString &output, bool passwordGiven, const QString &details);
// Result for cabextract / gcab output.
Result mapCabOutput(int exitCode, const QString &output, const QString &tool, const QString &details);

std::unique_ptr<Engine> createUnaceEngine();        // legacy_unace.cpp
std::unique_ptr<Engine> createZooEngine();          // legacy_zoo.cpp
std::unique_ptr<Engine> createCabextractEngine();   // legacy_cab.cpp
std::unique_ptr<Engine> createGcabEngine();         // legacy_cab.cpp

} // namespace qa::legacy
