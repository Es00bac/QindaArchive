// SPDX-License-Identifier: LGPL-3.0-or-later
#include "archive_service.h"
#include "engine_registry.h"
#include "format_registry.h"
#include "path_safety.h"
#include "staging_merge.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

namespace qa {

namespace {

bool isPasswordStatus(Status s) { return s == Status::PasswordRequired || s == Status::WrongPassword; }
bool isSoftFailure(Status s) { return s == Status::Unsupported || s == Status::ToolMissing; }

QString displayName(const QString &path) { return QFileInfo(path).fileName(); }

// Runs `fn` on each engine in order until one succeeds. Password problems
// ask the user and retry the same engine; other failures move on.
template<typename Fn>
Result tryEngines(const QList<Engine *> &chain, QString &password, const Interaction &ui,
                  const QString &archiveName, OperationContext &ctx, Fn &&fn, QString *usedEngine = nullptr)
{
    Result best;
    bool haveBest = false;
    bool retry = false;
    for (Engine *engine : chain) {
        for (;;) {
            if (ctx.isCancelled())
                return Result::failure(Status::Cancelled, QStringLiteral("Cancelled."));
            Result r = fn(engine, password);
            if (r.ok()) {
                if (usedEngine)
                    *usedEngine = engine->id();
                return r;
            }
            if (r.status == Status::Cancelled)
                return r;
            if (isPasswordStatus(r.status)) {
                if (!ui.askPassword)
                    return r;
                const auto answer = ui.askPassword(archiveName, retry || r.status == Status::WrongPassword);
                if (!answer)
                    return Result::failure(Status::Cancelled, QStringLiteral("No password given."));
                password = *answer;
                retry = true;
                continue;
            }
            ctx.log(QStringLiteral("%1: %2 (%3)").arg(engine->displayName(), r.message, statusName(r.status)));
            if (!haveBest || (isSoftFailure(best.status) && !isSoftFailure(r.status))) {
                best = r;
                haveBest = true;
            }
            break;
        }
    }
    if (!haveBest)
        best = Result::failure(Status::Unsupported, QStringLiteral("No installed backend can do this."));
    return best;
}

// Engines to try when the format is unknown: everything that auto-detects.
QList<Engine *> autodetectChain(EngineRegistry *registry)
{
    QList<Engine *> out;
    for (const QString &id : { QStringLiteral("libarchive"), QStringLiteral("7zip"), QStringLiteral("unar") })
        if (registry->isAvailable(id))
            out << registry->byId(id);
    return out;
}

QString missingBackendHint(EngineRegistry *registry, const QString &formatId, bool write)
{
    const FormatSpec *spec = FormatRegistry::instance().byId(formatId);
    if (!spec)
        return {};
    QStringList hints;
    for (const QString &id : write ? spec->writeEngines : spec->readEngines) {
        Engine *e = registry->byId(id);
        if (e && !registry->isAvailable(id) && !e->probe().missingHint.isEmpty())
            hints << e->probe().missingHint;
    }
    hints.removeDuplicates();
    return hints.join(QStringLiteral("; "));
}

Capabilities writeCaps()
{
    return Capabilities(Capability::Create) | Capability::Add | Capability::Delete | Capability::Rename
        | Capability::Encrypt | Capability::EncryptHeaders | Capability::Volumes | Capability::Comment
        | Capability::Solid;
}

} // namespace

ArchiveService::ArchiveService(EngineRegistry *registry)
    : m_registry(registry ? registry : &EngineRegistry::instance())
{
}

OpenResult ArchiveService::open(const QString &path, OperationContext &ctx, const Interaction &ui,
                                const QString &knownPassword)
{
    OpenResult out;
    const QFileInfo info(path);
    if (!info.exists()) {
        out.result = Result::failure(Status::NotFound, QStringLiteral("%1 does not exist.").arg(path));
        return out;
    }
    if (info.isDir()) {
        out.result = Result::failure(Status::Unsupported, QStringLiteral("%1 is a folder, not an archive.").arg(path));
        return out;
    }
    ctx.setPhase(QStringLiteral("Reading"));
    out.detection = FormatDetector::detect(info.absoluteFilePath());
    const QString first = out.detection.volumes.value(0, info.absoluteFilePath());
    const ArchiveRef ref { first, out.detection.formatId };
    QList<Engine *> chain = ref.formatId.isEmpty() ? autodetectChain(m_registry)
                                                   : m_registry->enginesFor(ref.formatId, Capability::List);
    if (chain.isEmpty()) {
        const FormatSpec *spec = FormatRegistry::instance().byId(ref.formatId);
        const QString hint = missingBackendHint(m_registry, ref.formatId, false);
        out.result = Result::failure(Status::ToolMissing,
            spec ? QStringLiteral("No installed backend can open %1 files.%2")
                       .arg(spec->name, hint.isEmpty() ? QString() : QStringLiteral(" ") + hint + QLatin1Char('.'))
                 : QStringLiteral("QindaArchive does not recognise this file as an archive."));
        return out;
    }
    QString password = knownPassword;
    ArchiveListing listing;
    out.result = tryEngines(chain, password, ui, displayName(path), ctx,
        [&](Engine *engine, const QString &pw) {
            listing = {};
            return engine->list(ref, pw, ctx, listing);
        }, &out.engineId);
    if (!out.result.ok()) {
        if (ref.formatId.isEmpty() && isSoftFailure(out.result.status))
            out.result.message = QStringLiteral("QindaArchive does not recognise this file as an archive.");
        return out;
    }
    for (ArchiveEntry &e : listing.entries)
        e.path = normalizeEntryPath(e.path);
    listing.info.engineId = out.engineId;
    if (listing.info.formatId.isEmpty())
        listing.info.formatId = ref.formatId;
    if (listing.info.volumes.isEmpty())
        listing.info.volumes = out.detection.volumes;
    if (listing.info.volumes.size() > 1)
        listing.info.multiVolume = true;
    if (out.detection.sfx)
        listing.info.isSfx = true;
    if (listing.info.physicalSize < 0) {
        qint64 total = 0;
        for (const QString &v : listing.info.volumes)
            total += QFileInfo(v).size();
        listing.info.physicalSize = total;
    }
    out.listing = listing;
    out.password = password;
    out.readOnly = !(capabilitiesFor(out) & (Capabilities(Capability::Add) | Capability::Delete | Capability::Rename));
    return out;
}

Capabilities ArchiveService::capabilitiesFor(const OpenResult &opened) const
{
    const ArchiveInfo &info = opened.listing.info;
    Capabilities caps = m_registry->capabilitiesFor(info.formatId);
    if (info.multiVolume || info.isSfx || opened.detection.sfx)
        caps &= ~writeCaps();
    const FormatSpec *spec = FormatRegistry::instance().byId(info.formatId);
    if (spec && spec->singleFile)
        caps &= ~(Capabilities(Capability::Add) | Capability::Delete | Capability::Rename);
    return caps;
}

QStringList ArchiveService::expandSelection(const ArchiveListing &listing, const QStringList &selection)
{
    if (selection.isEmpty())
        return {};
    QSet<QString> wanted;
    for (const QString &s : selection)
        wanted.insert(normalizeEntryPath(s));
    QStringList out;
    for (const ArchiveEntry &e : listing.entries) {
        QString p = e.path;
        for (;;) {
            if (wanted.contains(p)) {
                out << e.path;
                break;
            }
            const int slash = p.lastIndexOf(QLatin1Char('/'));
            if (slash < 0)
                break;
            p.truncate(slash);
        }
    }
    return out;
}

ExtractOutcome ArchiveService::extract(const ExtractPlan &plan, const ArchiveListing &listing,
                                       OperationContext &ctx, const Interaction &ui)
{
    ExtractOutcome out;
    out.password = plan.password;
    const QString destination = QDir::cleanPath(QDir(plan.destination).absolutePath());
    QStringList entries;
    if (!plan.entries.isEmpty()) {
        entries = expandSelection(listing, plan.entries);
        if (entries.isEmpty()) {
            out.result = Result::failure(Status::NotFound, QStringLiteral("The selected items are not in the archive."));
            return out;
        }
    }
    const QString formatId = plan.archive.formatId.isEmpty() ? listing.info.formatId : plan.archive.formatId;
    QList<Engine *> chain = formatId.isEmpty() ? autodetectChain(m_registry)
                                               : m_registry->enginesFor(formatId, Capability::Extract);
    // The engine that listed the archive is the safest first choice.
    if (Engine *lister = m_registry->byId(listing.info.engineId);
        lister && chain.contains(lister) && chain.first() != lister) {
        chain.removeAll(lister);
        chain.prepend(lister);
    }
    if (chain.isEmpty()) {
        out.result = Result::failure(Status::ToolMissing, QStringLiteral("No installed backend can extract this archive. %1")
                                                              .arg(missingBackendHint(m_registry, formatId, false)));
        return out;
    }
    const QString staging = makeStagingDir(destination);
    if (staging.isEmpty()) {
        out.result = Result::failure(Status::Failed, QStringLiteral("Cannot write to %1.").arg(destination));
        return out;
    }
    // Ask up front instead of letting the first engine fail.
    if (listing.info.encryptedEntries && out.password.isEmpty() && ui.askPassword) {
        bool needed = entries.isEmpty();
        if (!needed) {
            const QSet<QString> chosen(entries.cbegin(), entries.cend());
            for (const ArchiveEntry &e : listing.entries)
                if (e.encrypted && chosen.contains(e.path)) { needed = true; break; }
        }
        if (needed) {
            const auto answer = ui.askPassword(displayName(plan.archive.path), false);
            if (!answer) {
                removeStagingDir(staging);
                out.result = Result::failure(Status::Cancelled, QStringLiteral("No password given."));
                return out;
            }
            out.password = *answer;
        }
    }
    ctx.setPhase(QStringLiteral("Extracting"));
    const ArchiveRef ref { plan.archive.path, formatId };
    out.result = tryEngines(chain, out.password, ui, displayName(plan.archive.path), ctx,
        [&](Engine *engine, const QString &pw) {
            clearStagingDir(staging);
            ExtractRequest req;
            req.archive = ref;
            req.destination = staging;
            req.entries = entries;
            req.password = pw;
            req.preservePermissions = plan.preservePermissions;
            req.preserveTimes = plan.preserveTimes;
            return engine->extract(req, ctx);
        });
    if (!out.result.ok()) {
        removeStagingDir(staging);
        return out;
    }
    MergeStats stats;
    if (plan.flattenSelection && !plan.entries.isEmpty()) {
        // Keep only the outermost selected items; each lands under its own name.
        QStringList chosen;
        for (const QString &raw : plan.entries)
            chosen << normalizeEntryPath(raw);
        chosen.removeDuplicates();
        QList<QPair<QString, QString>> items;
        for (const QString &p : chosen) {
            bool nested = false;
            for (const QString &other : chosen)
                if (other != p && isSameOrDescendant(p, other))
                    nested = true;
            if (!nested && isSafeRelativePath(p))
                items << qMakePair(staging + QLatin1Char('/') + p, entryFileName(p));
        }
        stats = mergeStagedItems(items, destination, plan.overwrite, ui, ctx);
    } else {
        QString root = staging;
        const QString prefix = normalizeEntryPath(plan.stripPrefix);
        if (!prefix.isEmpty() && isSafeRelativePath(prefix))
            root = staging + QLatin1Char('/') + prefix;
        stats = mergeStaged(root, destination, plan.overwrite, ui, ctx);
    }
    removeStagingDir(staging);
    out.topLevel = stats.topLevel;
    out.written = stats.written;
    out.skipped = stats.skipped;
    out.renamed = stats.renamed;
    out.result.warnings += stats.warnings;
    if (stats.cancelled)
        out.result = Result::failure(Status::Cancelled, QStringLiteral("Extraction cancelled; files already moved were kept."));
    return out;
}

Result ArchiveService::test(const ArchiveRef &archive, QString &password, bool encrypted,
                            OperationContext &ctx, const Interaction &ui)
{
    QList<Engine *> chain = archive.formatId.isEmpty() ? autodetectChain(m_registry)
                                                       : m_registry->enginesFor(archive.formatId, Capability::Test);
    if (chain.isEmpty())
        return Result::failure(Status::Unsupported, QStringLiteral("No installed backend can test this format."));
    if (encrypted && password.isEmpty() && ui.askPassword) {
        const auto answer = ui.askPassword(displayName(archive.path), false);
        if (!answer)
            return Result::failure(Status::Cancelled, QStringLiteral("No password given."));
        password = *answer;
    }
    ctx.setPhase(QStringLiteral("Testing"));
    return tryEngines(chain, password, ui, displayName(archive.path), ctx,
                      [&](Engine *engine, const QString &pw) { return engine->test(archive, pw, ctx); });
}

} // namespace qa
