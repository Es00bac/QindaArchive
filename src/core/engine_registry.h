// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Owns every backend and answers "who can do X for format Y, in what order".
// Order: the format's readEngines/writeEngines preference list first, then
// any other available engine that claims the capability.
// QINDAARCHIVE_DISABLE_ENGINES=id,id hides engines (tests, troubleshooting).
#include "engine.h"
#include <memory>
#include <vector>

namespace qa {

class EngineRegistry {
public:
    static EngineRegistry &instance();
    explicit EngineRegistry(std::vector<std::unique_ptr<Engine>> engines);  // tests

    QList<Engine *> engines() const;           // all, including unavailable
    Engine *byId(const QString &id) const;
    bool isAvailable(const QString &id) const; // probe().available and not disabled
    QList<Engine *> enginesFor(const QString &formatId, Capability cap) const;
    Capabilities capabilitiesFor(const QString &formatId) const;   // union over available engines
    // Formats offered in the New Archive dialog right now (writable by some engine).
    QStringList creatableFormats() const;

private:
    std::vector<std::unique_ptr<Engine>> m_engines;
    QStringList m_disabled;
};

} // namespace qa
