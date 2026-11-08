// SPDX-License-Identifier: LGPL-3.0-or-later
// Factory of the "special tool" engines: one Engine per external program,
// each in its own special_<tool>.cpp file.
#include "engine_factories.h"
#include "special_parsers.h"

namespace qa {

std::vector<std::unique_ptr<Engine>> createSpecialToolEngines()
{
    std::vector<std::unique_ptr<Engine>> engines;
    engines.push_back(special::createLhaEngine());
    engines.push_back(special::createArjEngine());
    engines.push_back(special::createZpaqEngine());
    engines.push_back(special::createInnoextractEngine());
    engines.push_back(special::createUnshieldEngine());
    engines.push_back(special::createSquashfsEngine());
    return engines;
}

} // namespace qa
