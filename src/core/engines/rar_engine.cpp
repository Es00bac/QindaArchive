// SPDX-License-Identifier: LGPL-3.0-or-later
// STUB — replaced by the real backend.
#include "engine_factories.h"

namespace qa {

namespace {
class StubEngine final : public Engine {
public:
    QString id() const override { return QStringLiteral("rar"); }
    QString displayName() const override { return QStringLiteral("RAR (unrar / rar)"); }
    EngineStatus probe() const override { EngineStatus s; s.missingHint = QStringLiteral("not implemented yet"); return s; }
    Capabilities capabilities(const QString &) const override { return Capability::None; }
    Result list(const ArchiveRef &, const QString &, OperationContext &, ArchiveListing &) override
    { return Result::failure(Status::Unsupported, QStringLiteral("stub")); }
    Result extract(const ExtractRequest &, OperationContext &) override
    { return Result::failure(Status::Unsupported, QStringLiteral("stub")); }
};
} // namespace

std::unique_ptr<Engine> createRarEngine()
{
    return std::make_unique<StubEngine>();
}

} // namespace qa
