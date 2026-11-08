// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// AGENT-CONTRACT: the backend interface. ArchiveService (archive_service.cpp)
// is the only caller. Every method runs on a WORKER thread, synchronously,
// and must:
//  * honour ctx.isCancelled() and return Status::Cancelled (killing children);
//  * never prompt: report Status::PasswordRequired / WrongPassword and let the
//    service ask the user and call again;
//  * never write outside the paths it was given (ExtractRequest::destination
//    is an empty staging directory; CreateRequest::archivePath a new file;
//    UpdateRequest rewrites archive.path, ideally via a temp file + rename);
//  * return Status::Unsupported (not Failed) when this engine simply cannot
//    handle this archive/variant, so the service falls back to the next one;
//  * return Status::ToolMissing when its external program is absent.
// Engines are stateless apart from cached probe results and must be safe to
// call from several worker threads at once.
#include "archive_types.h"
#include "operation_context.h"

namespace qa {

class Engine {
public:
    virtual ~Engine() = default;

    virtual QString id() const = 0;            // "libarchive", "7zip", "rar", "unar", ...
    virtual QString displayName() const = 0;   // "libarchive", "7-Zip", "RAR (unrar/rar)"
    virtual EngineStatus probe() const = 0;    // cheap after the first call (cache it)

    // What this engine can do for a registry format id (see format_registry.h).
    // Must return Capability::None for formats it does not handle at all.
    virtual Capabilities capabilities(const QString &formatId) const = 0;

    virtual Result list(const ArchiveRef &archive, const QString &password,
                        OperationContext &ctx, ArchiveListing &out) = 0;
    virtual Result extract(const ExtractRequest &request, OperationContext &ctx) = 0;
    virtual Result test(const ArchiveRef &archive, const QString &password, OperationContext &ctx)
    {
        Q_UNUSED(archive) Q_UNUSED(password) Q_UNUSED(ctx)
        return Result::failure(Status::Unsupported, QStringLiteral("Testing is not supported by this backend."));
    }
    virtual Result create(const CreateRequest &request, OperationContext &ctx)
    {
        Q_UNUSED(request) Q_UNUSED(ctx)
        return Result::failure(Status::Unsupported, QStringLiteral("Creating archives is not supported by this backend."));
    }
    virtual Result update(const UpdateRequest &request, OperationContext &ctx)
    {
        Q_UNUSED(request) Q_UNUSED(ctx)
        return Result::failure(Status::Unsupported, QStringLiteral("Modifying archives is not supported by this backend."));
    }
};

} // namespace qa
