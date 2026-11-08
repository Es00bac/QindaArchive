// SPDX-License-Identifier: LGPL-3.0-or-later
// ArchiveService: create, update, convert and the "Extract here" heuristic.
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

Engine *pickEngine(EngineRegistry *registry, const QString &formatId, Capabilities needed, Capability primary)
{
    for (Engine *e : registry->enginesFor(formatId, primary))
        if ((e->capabilities(formatId) & needed) == needed)
            return e;
    return nullptr;
}

QString capabilityWords(Capabilities caps)
{
    QStringList words;
    if (caps.testFlag(Capability::Encrypt)) words << QStringLiteral("password protection");
    if (caps.testFlag(Capability::EncryptHeaders)) words << QStringLiteral("encrypted file names");
    if (caps.testFlag(Capability::Volumes)) words << QStringLiteral("split volumes");
    if (caps.testFlag(Capability::Delete)) words << QStringLiteral("deleting");
    if (caps.testFlag(Capability::Rename)) words << QStringLiteral("renaming");
    if (caps.testFlag(Capability::Add)) words << QStringLiteral("adding files");
    return words.join(QStringLiteral(", "));
}

} // namespace

Result ArchiveService::create(const CreateRequest &request, bool replaceExisting, OperationContext &ctx)
{
    const FormatSpec *spec = FormatRegistry::instance().byId(request.formatId);
    if (!spec)
        return Result::failure(Status::Unsupported, QStringLiteral("Unknown format %1.").arg(request.formatId));
    if (request.items.isEmpty())
        return Result::failure(Status::Failed, QStringLiteral("Nothing to compress."));
    if (spec->singleFile) {
        if (request.items.size() != 1 || QFileInfo(request.items.first().sourcePath).isDir())
            return Result::failure(Status::Failed,
                QStringLiteral("%1 compresses one file. Use Tar + %1 for folders or several files.").arg(spec->name));
    }
    for (const SourceItem &item : request.items)
        if (!QFileInfo::exists(item.sourcePath) && !QFileInfo(item.sourcePath).isSymLink())
            return Result::failure(Status::NotFound, QStringLiteral("%1 does not exist.").arg(item.sourcePath));
    Capabilities needed = Capability::Create;
    if (!request.options.password.isEmpty()) needed |= Capability::Encrypt;
    if (request.options.encryptHeaders) needed |= Capability::EncryptHeaders;
    if (request.options.volumeSize > 0) needed |= Capability::Volumes;
    Engine *engine = pickEngine(m_registry, request.formatId, needed, Capability::Create);
    if (!engine) {
        const Capabilities missing = needed & ~m_registry->capabilitiesFor(request.formatId);
        if (missing.testFlag(Capability::Create))
            return Result::failure(Status::ToolMissing, QStringLiteral("No installed backend can create %1 archives.")
                                                            .arg(spec->name));
        return Result::failure(Status::Unsupported, QStringLiteral("%1 archives cannot use %2 with the installed backends.")
                                                        .arg(spec->name, capabilityWords(missing)));
    }
    const QString target = QFileInfo(request.archivePath).absoluteFilePath();
    QString backup;
    if (QFileInfo::exists(target)) {
        if (!replaceExisting)
            return Result::failure(Status::Failed, QStringLiteral("%1 already exists.").arg(target));
        backup = QFileInfo(target).absolutePath() + QStringLiteral("/.") + QFileInfo(target).fileName()
            + QStringLiteral(".qindaarchive-old");
        QFile::remove(backup);
        if (!QFile::rename(target, backup))
            return Result::failure(Status::Failed, QStringLiteral("Cannot replace %1.").arg(target));
    }
    for (const SourceItem &item : request.items) {
        if (QFileInfo(item.sourcePath).absoluteFilePath() == target)
            return Result::failure(Status::Failed, QStringLiteral("An archive cannot contain itself."));
    }
    CreateRequest req = request;
    req.archivePath = target;
    for (SourceItem &item : req.items)
        item.archivePath = normalizeEntryPath(item.archivePath);
    ctx.setPhase(QStringLiteral("Compressing"));
    Result r = engine->create(req, ctx);
    if (!backup.isEmpty()) {
        if (r.ok())
            QFile::remove(backup);
        else {
            QFile::remove(target);
            QFile::rename(backup, target);
        }
    }
    return r;
}

Result ArchiveService::update(const UpdateRequest &request, OperationContext &ctx, const Interaction &ui)
{
    Capabilities needed;
    if (!request.deletes.isEmpty()) needed |= Capability::Delete;
    if (!request.renames.isEmpty()) needed |= Capability::Rename;
    if (!request.adds.isEmpty() || !request.newFolders.isEmpty()) needed |= Capability::Add;
    if (!request.options.password.isEmpty() && !request.adds.isEmpty()) needed |= Capability::Encrypt;
    if (!needed)
        return Result::success();
    const Capability primary = needed.testFlag(Capability::Add) ? Capability::Add
        : needed.testFlag(Capability::Delete) ? Capability::Delete : Capability::Rename;
    Engine *engine = pickEngine(m_registry, request.archive.formatId, needed, primary);
    if (!engine) {
        const FormatSpec *spec = FormatRegistry::instance().byId(request.archive.formatId);
        return Result::failure(Status::Unsupported, QStringLiteral("%1 archives do not support %2 with the installed backends.")
                                                        .arg(spec ? spec->name : request.archive.formatId,
                                                             capabilityWords(needed)));
    }
    for (const auto &rename : request.renames)
        if (!isSafeRelativePath(normalizeEntryPath(rename.second)))
            return Result::failure(Status::Failed, QStringLiteral("“%1” is not a valid name.").arg(rename.second));
    UpdateRequest req = request;
    for (QString &d : req.deletes) d = normalizeEntryPath(d);
    for (QString &f : req.newFolders) f = normalizeEntryPath(f);
    for (auto &r : req.renames) { r.first = normalizeEntryPath(r.first); r.second = normalizeEntryPath(r.second); }
    for (SourceItem &a : req.adds) a.archivePath = normalizeEntryPath(a.archivePath);
    ctx.setPhase(QStringLiteral("Updating"));
    QString password = req.password;
    bool retry = false;
    for (;;) {
        req.password = password;
        // "Encrypt added files with the archive's password" follows a re-entered password.
        if (!request.options.password.isEmpty() && request.options.password == request.password)
            req.options.password = password;
        Result r = engine->update(req, ctx);
        if ((r.status == Status::PasswordRequired || r.status == Status::WrongPassword) && ui.askPassword) {
            const auto answer = ui.askPassword(QFileInfo(request.archive.path).fileName(),
                                               retry || r.status == Status::WrongPassword);
            if (!answer)
                return Result::failure(Status::Cancelled, QStringLiteral("No password given."));
            password = *answer;
            retry = true;
            continue;
        }
        return r;
    }
}

Result ArchiveService::convert(const ArchiveRef &source, const QString &sourcePassword,
                               const CreateRequest &request, bool replaceExisting,
                               OperationContext &ctx, const Interaction &ui)
{
    const QString targetDir = QFileInfo(request.archivePath).absolutePath();
    const QString work = makeStagingDir(targetDir, QStringLiteral("convert"));
    if (work.isEmpty())
        return Result::failure(Status::Failed, QStringLiteral("Cannot write to %1.").arg(targetDir));
    OpenResult opened = open(source.path, ctx, ui, sourcePassword);
    if (!opened.result.ok()) {
        removeStagingDir(work);
        return opened.result;
    }
    ExtractPlan plan;
    plan.archive = { opened.listing.info.volumes.value(0, source.path), opened.listing.info.formatId };
    plan.password = opened.password;
    plan.destination = work + QStringLiteral("/content");
    plan.overwrite = OverwritePolicy::Overwrite;
    ExtractOutcome extracted = extract(plan, opened.listing, ctx, ui);
    if (!extracted.result.ok()) {
        removeStagingDir(work);
        return extracted.result;
    }
    CreateRequest req = request;
    req.items.clear();
    const QDir content(plan.destination);
    for (const QString &name : content.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
        req.items << SourceItem { content.absoluteFilePath(name), name };
    Result r = create(req, replaceExisting, ctx);
    r.warnings = extracted.result.warnings + r.warnings;
    removeStagingDir(work);
    return r;
}

QString ArchiveService::smartDestination(const ArchiveListing &listing, const QString &archivePath,
                                         const QString &parentDir, bool *createsSubfolder)
{
    QSet<QString> top;
    for (const ArchiveEntry &e : listing.entries) {
        const QString p = normalizeEntryPath(e.path);
        if (p.isEmpty())
            continue;
        const int slash = p.indexOf(QLatin1Char('/'));
        top.insert(slash < 0 ? p : p.left(slash));
        if (top.size() > 1)
            break;
    }
    if (top.size() == 1) {
        if (createsSubfolder)
            *createsSubfolder = false;
        return parentDir;
    }
    if (createsSubfolder)
        *createsSubfolder = true;
    QString name = FormatRegistry::instance().baseName(archivePath);
    if (name.isEmpty())
        name = QStringLiteral("Extracted");
    return uniqueFileSystemName(QDir(parentDir).absoluteFilePath(name));
}

} // namespace qa
