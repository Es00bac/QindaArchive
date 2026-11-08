// SPDX-License-Identifier: LGPL-3.0-or-later
// Zoo engine (/usr/bin/zoo 2.1).
// Limits (documented, honest capabilities): zoo stores regular files only (no
// directories, symlinks are stored as copies of their target), keeps Unix mode
// bits and mtime (2-digit-year dates, 1980..2079 here), accepts long names
// (68 characters tested) and UTF-8 names verbatim as bytes, has no encryption,
// volumes, solid mode or real archive comment support in this engine.
#include "legacy_common.h"
#include "legacy_internal.h"
#include "../path_safety.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QSet>
#include <QTemporaryDir>

namespace qa::legacy {

namespace {

class ZooEngine final : public Engine {
public:
    QString id() const override { return QStringLiteral("zoo"); }
    QString displayName() const override { return QStringLiteral("Zoo"); }

    EngineStatus probe() const override
    {
        QMutexLocker lock(&m_mutex);
        if (!m_probed) {
            m_probed = true;
            m_zoo = findProgram({ QStringLiteral("zoo") });
            m_status.available = !m_zoo.isEmpty();
            if (m_status.available) {
                m_status.programs << m_zoo;
                m_status.version = versionLine(m_zoo, { QStringLiteral("h") });
                m_status.notes = QStringLiteral("Stores regular files only: no empty folders, symlinks are stored as copies. "
                                                "Modifying rebuilds the archive (zoo 2.1 cannot edit 64-bit-written archives in place).");
            } else {
                m_status.missingHint = QStringLiteral("Install app-arch/zoo");
            }
        }
        return m_status;
    }

    Capabilities capabilities(const QString &formatId) const override
    {
        probe();
        if (formatId != QLatin1String("zoo") || m_zoo.isEmpty())
            return Capability::None;
        return Capability::List | Capability::Extract | Capability::Test | Capability::Create | Capability::Add
            | Capability::Delete | Capability::Rename;
    }

    Result list(const ArchiveRef &archive, const QString &, OperationContext &ctx, ArchiveListing &out) override
    {
        probe();
        if (m_zoo.isEmpty())
            return Result::failure(Status::ToolMissing, QStringLiteral("zoo is not installed."));
        if (!QFileInfo::exists(archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        ctx.setPhase(QStringLiteral("Reading"));
        ProcessSpec spec;
        spec.program = m_zoo;
        spec.args = { QStringLiteral("vCm"), archive.path };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("zoo")); !f.ok())
            return f;
        const QString text = QString::fromUtf8(r.stdoutData + r.stderrData);
        const Result mapped = mapZooOutput(r.exitCode, text, r.tail());
        if (!mapped.ok())
            return mapped;
        const ParsedList p = parseZooListing(text);
        if (!p.sawHeader)
            return Result::failure(Status::Unsupported, QStringLiteral("Not a Zoo archive."), r.tail());
        out.entries = p.entries;
        out.info = ArchiveInfo();
        out.info.formatId = QStringLiteral("zoo");
        out.info.formatName = QStringLiteral("Zoo");
        out.info.engineId = id();
        out.info.physicalSize = QFileInfo(archive.path).size();
        out.info.volumes = { archive.path };
        return Result::success();
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        ArchiveListing listing;
        const Result lr = list(req.archive, req.password, ctx, listing);
        if (!lr.ok())
            return lr;
        return extractTo(req.archive.path, req.destination, req.entries, listing, ctx);
    }

    Result test(const ArchiveRef &archive, const QString &, OperationContext &ctx) override
    {
        probe();
        if (m_zoo.isEmpty())
            return Result::failure(Status::ToolMissing, QStringLiteral("zoo is not installed."));
        if (!QFileInfo::exists(archive.path))
            return Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
        ctx.setPhase(QStringLiteral("Testing"));
        ProcessSpec spec;
        spec.program = m_zoo;
        spec.args = { QStringLiteral("-test"), archive.path };
        spec.onLine = [&](const QString &line, bool) { ctx.log(line); };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("zoo")); !f.ok())
            return f;
        const QString text = QString::fromUtf8(r.stdoutData + r.stderrData);
        Result m = mapZooOutput(r.exitCode, text, r.tail());
        if (m.ok() && !text.contains(QLatin1String("Archive seems OK")))
            return Result::failure(Status::Corrupt, QStringLiteral("zoo did not confirm the archive is intact."), r.tail());
        return m;
    }

    Result create(const CreateRequest &req, OperationContext &ctx) override
    {
        probe();
        if (m_zoo.isEmpty())
            return Result::failure(Status::ToolMissing, QStringLiteral("zoo is not installed."));
        QTemporaryDir tree;
        if (!tree.isValid())
            return Result::failure(Status::Failed, QStringLiteral("Cannot create a staging folder."));
        Result result;
        const QList<FlatItem> flat = flattenSources(req.items, result.warnings);
        QString err;
        if (!stageSources(flat, tree.path(), &err))
            return Result::failure(Status::Failed, err);
        warnOptions(req.options, result.warnings);
        const QString tmp = tempSibling(req.archivePath, QStringLiteral(".tmp.zoo"));
        const Result r = buildArchive(tree.path(), tmp, req.options, ctx, result.warnings);
        if (!r.ok()) return r;
        if (!QFile::rename(tmp, req.archivePath)) {
            QFile::remove(tmp);
            return Result::failure(Status::Failed, QStringLiteral("Could not move the new archive into place."));
        }
        result.details = r.details;
        return result;
    }

    Result update(const UpdateRequest &req, OperationContext &ctx) override
    {
        probe();
        if (m_zoo.isEmpty())
            return Result::failure(Status::ToolMissing, QStringLiteral("zoo is not installed."));
        if (!req.newFolders.isEmpty())
            return Result::failure(Status::Unsupported, QStringLiteral("Zoo cannot store empty folders."));
        ArchiveListing listing;
        Result lr = list(req.archive, req.password, ctx, listing);
        if (!lr.ok())
            return lr;
        QTemporaryDir tree;
        if (!tree.isValid())
            return Result::failure(Status::Failed, QStringLiteral("Cannot create a staging folder."));
        Result ex = extractTo(req.archive.path, tree.path(), {}, listing, ctx);
        if (!ex.ok()) return ex;
        Result result;
        QDir root(tree.path());
        // deletes
        for (const QString &d : req.deletes) {
            const QString p = normalizeEntryPath(d);
            const QString abs = root.filePath(p);
            if (QFileInfo(abs).isDir() && !QFileInfo(abs).isSymLink()) QDir(abs).removeRecursively();
            else QFile::remove(abs);
        }
        // renames (folders move their subtree)
        for (const auto &mv : req.renames) {
            const QString from = root.filePath(normalizeEntryPath(mv.first)), to = root.filePath(normalizeEntryPath(mv.second));
            QDir().mkpath(QFileInfo(to).absolutePath());
            if (!QDir().rename(from, to))
                return Result::failure(Status::Failed, QStringLiteral("Could not rename %1.").arg(mv.first));
        }
        // adds replace entries of the same name
        QStringList warn;
        const QList<FlatItem> flat = flattenSources(req.adds, warn);
        for (const FlatItem &f : flat) {
            const QString abs = root.filePath(f.name);
            if (f.isDir) { QDir().mkpath(abs); continue; }
            QDir().mkpath(QFileInfo(abs).absolutePath());
            QFile::remove(abs);
            if (!QFile::copy(f.real, abs))
                return Result::failure(Status::Failed, QStringLiteral("Could not stage %1.").arg(f.name));
        }
        result.warnings << warn;
        warnOptions(req.options, result.warnings);
        const QString tmp = tempSibling(req.archive.path, QStringLiteral(".tmp.zoo"));
        Result r = buildArchive(tree.path(), tmp, req.options, ctx, result.warnings);
        if (!r.ok()) return r;
        QFile::remove(req.archive.path + QStringLiteral(".qa-old"));
        if (!QFile::rename(req.archive.path, req.archive.path + QStringLiteral(".qa-old"))
            || !QFile::rename(tmp, req.archive.path)) {
            QFile::rename(req.archive.path + QStringLiteral(".qa-old"), req.archive.path);
            QFile::remove(tmp);
            return Result::failure(Status::Failed, QStringLiteral("Could not replace the archive."));
        }
        QFile::remove(req.archive.path + QStringLiteral(".qa-old"));
        result.details = r.details;
        return result;
    }

private:
    static void warnOptions(const CompressionOptions &o, QStringList &w)
    {
        if (!o.password.isEmpty()) w << QStringLiteral("Zoo cannot encrypt; the password was ignored.");
        if (o.volumeSize > 0) w << QStringLiteral("Zoo cannot split archives into volumes; the option was ignored.");
        if (!o.comment.isEmpty()) w << QStringLiteral("The archive comment was not stored.");
    }

    Result extractTo(const QString &archive, const QString &dest, const QStringList &entries,
                     const ArchiveListing &listing, OperationContext &ctx)
    {
        QStringList names;
        QSet<QString> keep;
        if (!entries.isEmpty()) {
            const QSet<QString> wanted(entries.begin(), entries.end());
            for (const ArchiveEntry &e : listing.entries)
                if (wanted.contains(e.path)) { names << e.path; keep.insert(e.path); }
            if (names.isEmpty())
                return Result::failure(Status::NotFound, QStringLiteral("None of the requested entries exist in the archive."));
            for (const QString &n : std::as_const(names))
                if (n.contains(QLatin1Char('*')) || n.contains(QLatin1Char('?')))
                    return Result::failure(Status::Unsupported, QStringLiteral("zoo treats * and ? in names as wildcards."));
        }
        const bool tooMany = names.join(QLatin1Char(' ')).size() > 100000;
        QStringList args { QStringLiteral("xO//"), archive };
        if (!tooMany) args << names;
        ctx.setPhase(QStringLiteral("Extracting"));
        const int total = entries.isEmpty() ? int(listing.entries.size()) : int(names.size());
        int done = 0;
        ProcessSpec spec;
        spec.program = m_zoo;
        spec.args = args;
        spec.workingDirectory = dest;
        spec.onLine = [&](const QString &line, bool) {
            ctx.log(line);
            const int p = line.indexOf(QLatin1String(" -- extracted"));
            if (p > 0) {
                ++done;
                ctx.setCurrentItem(line.mid(line.indexOf(QLatin1Char(':')) + 1, p - line.indexOf(QLatin1Char(':')) - 1).trimmed());
                if (total > 0) ctx.setFraction(qMin(1.0, double(done) / total));
            }
        };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("zoo")); !f.ok())
            return f;
        const Result m = mapZooOutput(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData), r.tail());
        if (m.ok() && tooMany) pruneTree(dest, keep);
        return m;
    }

    // Runs `zoo aI` inside `treeDir` with every file below it, writing `target`.
    Result buildArchive(const QString &treeDir, const QString &target, const CompressionOptions &o,
                        OperationContext &ctx, QStringList &warnings)
    {
        QStringList files;
        bool sawEmptyDir = false;
        const QDir root(treeDir);
        QDirIterator di(treeDir, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
        while (di.hasNext()) {
            di.next();
            const QFileInfo fi = di.fileInfo();
            if (fi.isDir() && !fi.isSymLink()) continue;
            files << root.relativeFilePath(fi.absoluteFilePath());
        }
        for (const QString &sub : QDir(treeDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (QDir(root.filePath(sub)).isEmpty()) sawEmptyDir = true;
        if (sawEmptyDir)
            warnings << QStringLiteral("Zoo cannot store empty folders; they were left out.");
        if (files.isEmpty())
            return Result::failure(Status::Failed, QStringLiteral("Zoo cannot create an archive without files."));
        files.sort();
        // "I" reads names from stdin; `target` always ends in .zoo (zoo would append it otherwise).
        const QString out = target;
        QString mods = QStringLiteral("aI");
        if (o.level == 0 || o.method == QLatin1String("none")) mods += QLatin1Char('f');
        else if (o.level >= 7) mods += QLatin1Char('h');
        ctx.setPhase(QStringLiteral("Compressing"));
        int done = 0;
        const int total = int(files.size());
        ProcessSpec spec;
        spec.program = m_zoo;
        spec.args = { mods, out };
        spec.workingDirectory = treeDir;
        spec.stdinData = files.join(QLatin1Char('\n')).toUtf8() + '\n';
        spec.onLine = [&](const QString &line, bool) {
            ctx.log(line);
            if (line.contains(QLatin1String(" added"))) {
                ++done;
                ctx.setFraction(qMin(1.0, double(done) / total));
            }
        };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("zoo")); !f.ok()) {
            QFile::remove(out);
            return f;
        }
        const Result m = mapZooOutput(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData), r.tail());
        if (!m.ok()) { QFile::remove(out); return m; }
        Result ok;
        ok.details = r.tail();
        return ok;
    }

    mutable QMutex m_mutex;
    mutable bool m_probed = false;
    mutable EngineStatus m_status;
    mutable QString m_zoo;
};

} // namespace

std::unique_ptr<Engine> createZooEngine() { return std::make_unique<ZooEngine>(); }

} // namespace qa::legacy
