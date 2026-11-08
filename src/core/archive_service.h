// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// High-level archive operations over the engines: engine fallback, password
// retries, staged extraction with conflict resolution and zip-slip guards,
// safe replacement of existing archives, conversion.
// AGENT-CONTRACT: every function here is synchronous and runs on a worker
// thread. Interaction callbacks are invoked on that worker thread and block
// until the UI answers (see app/job.cpp). Tests pass plain lambdas.
#include "archive_types.h"
#include "engine.h"
#include "format_detector.h"
#include "operation_context.h"
#include <QDateTime>
#include <functional>
#include <optional>

namespace qa {

class EngineRegistry;

enum class OverwritePolicy { Ask, Overwrite, Skip, Rename, UpdateNewer };

struct ConflictInfo {
    QString relativePath;      // path relative to the destination
    QString existingPath;      // absolute path already on disk
    bool existingIsDir = false;
    qint64 existingSize = -1;
    QDateTime existingModified;
    bool incomingIsDir = false;
    qint64 incomingSize = -1;
    QDateTime incomingModified;
};

enum class ConflictChoice { Overwrite, Skip, Rename, OverwriteAll, SkipAll, RenameAll, Cancel };

struct Interaction {
    // Return the password, or nullopt to give up. `retry` is true after a wrong one.
    std::function<std::optional<QString>(const QString &archiveName, bool retry)> askPassword;
    std::function<ConflictChoice(const ConflictInfo &)> askConflict;
};

struct OpenResult {
    Result result;
    ArchiveListing listing;
    Detection detection;
    QString password;          // the password that worked (empty if none)
    QString engineId;
    bool readOnly = true;      // modifications impossible (SFX, multi-volume, no writer)
};

struct ExtractPlan {
    ArchiveRef archive;
    QString password;          // in: known password (from open); out via Outcome
    QString destination;       // final folder (created if missing)
    QStringList entries;       // selected entries (files or folders); empty = all
    QString stripPrefix;       // drop this leading folder from extracted paths
    bool flattenSelection = false; // each selected entry lands in destination by its own name
    OverwritePolicy overwrite = OverwritePolicy::Ask;
    bool preservePermissions = true;
    bool preserveTimes = true;
};

struct ExtractOutcome {
    Result result;
    QString password;          // password that worked
    QStringList topLevel;      // absolute paths of top-level items written
    int written = 0;
    int skipped = 0;
    int renamed = 0;
};

class ArchiveService {
public:
    explicit ArchiveService(EngineRegistry *registry = nullptr);  // nullptr = EngineRegistry::instance()

    OpenResult open(const QString &path, OperationContext &ctx, const Interaction &ui,
                    const QString &knownPassword = {});
    ExtractOutcome extract(const ExtractPlan &plan, const ArchiveListing &listing,
                           OperationContext &ctx, const Interaction &ui);
    Result test(const ArchiveRef &archive, QString &password, bool encrypted,
                OperationContext &ctx, const Interaction &ui);
    // replaceExisting: an existing target is kept until the new archive is
    // complete, then removed (restored on failure).
    Result create(const CreateRequest &request, bool replaceExisting, OperationContext &ctx);
    Result update(const UpdateRequest &request, OperationContext &ctx, const Interaction &ui);
    // Re-pack `source` as `request` (items ignored; filled from the source).
    Result convert(const ArchiveRef &source, const QString &sourcePassword,
                   const CreateRequest &request, bool replaceExisting,
                   OperationContext &ctx, const Interaction &ui);

    // Where "Extract here" should put an archive's contents: the parent
    // folder when the archive has a single top-level item, otherwise a new
    // (unique) subfolder named after the archive.
    static QString smartDestination(const ArchiveListing &listing, const QString &archivePath,
                                    const QString &parentDir, bool *createsSubfolder = nullptr);
    // Every entry path to hand an engine for a selection (folders expanded).
    static QStringList expandSelection(const ArchiveListing &listing, const QStringList &selection);
    // Capabilities the archive at hand supports (format caps minus
    // multi-volume / SFX / encrypted-headers restrictions).
    Capabilities capabilitiesFor(const OpenResult &opened) const;

private:
    EngineRegistry *m_registry;
};

} // namespace qa
