// SPDX-License-Identifier: LGPL-3.0-or-later
#include "engine_registry.h"
#include "engines/engine_factories.h"
#include "format_registry.h"

namespace qa {

namespace {

std::vector<std::unique_ptr<Engine>> buildAll()
{
    std::vector<std::unique_ptr<Engine>> all;
    auto add = [&all](std::unique_ptr<Engine> e) { if (e) all.push_back(std::move(e)); };
    add(createLibArchiveEngine());
    add(createSevenZipEngine());
    add(createRarEngine());
    add(createUnarEngine());
    for (auto &e : createLegacyToolEngines())
        add(std::move(e));
    for (auto &e : createSpecialToolEngines())
        add(std::move(e));
    return all;
}

bool isWriteCapability(Capability cap)
{
    switch (cap) {
    case Capability::Create: case Capability::Add: case Capability::Delete: case Capability::Rename:
    case Capability::Encrypt: case Capability::EncryptHeaders: case Capability::Volumes:
    case Capability::Comment: case Capability::Solid:
        return true;
    default:
        return false;
    }
}

} // namespace

EngineRegistry &EngineRegistry::instance()
{
    static EngineRegistry registry(buildAll());
    return registry;
}

EngineRegistry::EngineRegistry(std::vector<std::unique_ptr<Engine>> engines)
    : m_engines(std::move(engines))
{
    const QString disabled = qEnvironmentVariable("QINDAARCHIVE_DISABLE_ENGINES");
    for (const QString &id : disabled.split(QLatin1Char(','), Qt::SkipEmptyParts))
        m_disabled << id.trimmed();
}

QList<Engine *> EngineRegistry::engines() const
{
    QList<Engine *> out;
    for (const auto &e : m_engines)
        out << e.get();
    return out;
}

Engine *EngineRegistry::byId(const QString &id) const
{
    for (const auto &e : m_engines)
        if (e->id() == id)
            return e.get();
    return nullptr;
}

bool EngineRegistry::isAvailable(const QString &id) const
{
    if (m_disabled.contains(id))
        return false;
    Engine *e = byId(id);
    return e && e->probe().available;
}

QList<Engine *> EngineRegistry::enginesFor(const QString &formatId, Capability cap) const
{
    QList<Engine *> out;
    const FormatSpec *spec = FormatRegistry::instance().byId(formatId);
    QStringList order;
    if (spec)
        order = isWriteCapability(cap) ? spec->writeEngines : spec->readEngines;
    auto consider = [&](Engine *e) {
        if (!e || out.contains(e) || !isAvailable(e->id()))
            return;
        if (e->capabilities(formatId).testFlag(cap))
            out << e;
    };
    for (const QString &id : order)
        consider(byId(id));
    for (const auto &e : m_engines)
        consider(e.get());
    return out;
}

Capabilities EngineRegistry::capabilitiesFor(const QString &formatId) const
{
    Capabilities caps;
    for (const auto &e : m_engines)
        if (isAvailable(e->id()))
            caps |= e->capabilities(formatId);
    return caps;
}

QStringList EngineRegistry::creatableFormats() const
{
    QStringList out;
    for (const FormatSpec &f : FormatRegistry::instance().formats())
        if (f.showInCreate && capabilitiesFor(f.id).testFlag(Capability::Create))
            out << f.id;
    return out;
}

} // namespace qa
