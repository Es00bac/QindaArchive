// SPDX-License-Identifier: LGPL-3.0-or-later
// Factory for the legacy tool engines: unace, zoo, cabextract, gcab.
#include "engine_factories.h"
#include "legacy_internal.h"

namespace qa {

std::vector<std::unique_ptr<Engine>> createLegacyToolEngines()
{
    std::vector<std::unique_ptr<Engine>> v;
    v.push_back(legacy::createUnaceEngine());
    v.push_back(legacy::createZooEngine());
    v.push_back(legacy::createCabextractEngine());
    v.push_back(legacy::createGcabEngine());
    return v;
}

} // namespace qa
