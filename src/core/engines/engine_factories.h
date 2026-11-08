// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// One factory per backend source file. EngineRegistry calls all of them.
// AGENT-CONTRACT: a backend file owns exactly its factory; adding a backend
// means a new factory here plus one line in engine_registry.cpp.
#include "../engine.h"
#include <memory>
#include <vector>

namespace qa {

std::unique_ptr<Engine> createLibArchiveEngine();        // libarchive_engine.cpp
std::unique_ptr<Engine> createSevenZipEngine();          // sevenzip_engine.cpp
std::unique_ptr<Engine> createRarEngine();               // rar_engine.cpp   (unrar + rar)
std::unique_ptr<Engine> createUnarEngine();              // unar_engine.cpp  (lsar + unar)
std::vector<std::unique_ptr<Engine>> createLegacyToolEngines();    // legacy_tool_engines.cpp: unace, zoo, cabextract, gcab
std::vector<std::unique_ptr<Engine>> createSpecialToolEngines();   // special_tool_engines.cpp: lha, arj, zpaq, innoextract, unshield, squashfs

} // namespace qa
