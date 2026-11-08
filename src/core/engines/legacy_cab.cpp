// SPDX-License-Identifier: LGPL-3.0-or-later
// Cabinet engines. "cabextract" lists/extracts/tests; "gcab" creates (and can
// also list/extract). Behaviour notes (checked with cabextract 1.11, gcab 1.6):
//  * gcab -c stores the relative names it is given (with '\' separators), so a
//    directory argument keeps its tree; --nopath is NOT used. Empty folders
//    cannot be stored and symlinks are stored as copies of their target.
//  * gcab writes UTF-8 names (flag 0x80 in the attributes), spaces are fine.
//  * gcab records UTC times, cabextract prints them as stored, so a cabinet
//    made by gcab shows shifted times in cabextract (zone-less format).
//  * No encryption, volumes, comments or compression levels exist in gcab:
//    only MSZIP (-z) or stored.
#include "legacy_common.h"
#include "legacy_internal.h"
#include "../path_safety.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QSet>
#include <QTemporaryDir>

namespace qa::legacy {

namespace {

constexpr int kMaxSelectionChars = 100000;

class CabEngineBase : public Engine {
public:
    EngineStatus probe() const override
    {
        QMutexLocker lock(&m_mutex);
        if (!m_probed) {
            m_probed = true;
            m_prog = findProgram({ programName() });
            m_status.available = !m_prog.isEmpty();
            if (m_status.available) {
                m_status.programs << m_prog;
                m_status.version = versionLine(m_prog, { QStringLiteral("--version") });
                m_status.notes = notes();
            } else {
                m_status.missingHint = QStringLiteral("Install %1").arg(package());
            }
        }
        return m_status;
    }

protected:
    virtual QString programName() const = 0;
    virtual QString package() const = 0;
    virtual QString notes() const = 0;
    bool usable(Result *r, const QString &archive) const
    {
        probe();
        if (m_prog.isEmpty()) {
            *r = Result::failure(Status::ToolMissing, QStringLiteral("%1 is not installed.").arg(programName()));
            return false;
        }
        if (!archive.isEmpty() && !QFileInfo::exists(archive)) {
            *r = Result::failure(Status::NotFound, QStringLiteral("The archive does not exist."));
            return false;
        }
        return true;
    }
    Result runList(const QString &archive, const QStringList &args, OperationContext &ctx, ProcessResult *pr)
    {
        ctx.setPhase(QStringLiteral("Reading"));
        ProcessSpec spec;
        spec.program = m_prog;
        spec.args = args;
        *pr = runProcess(spec, ctx);
        Q_UNUSED(archive)
        return startFailure(*pr, programName());
    }
    static void fillInfo(ArchiveListing &out, const QString &id, const QString &path, const ParsedList &p)
    {
        out.entries = p.entries;
        out.info = ArchiveInfo();
        out.info.formatId = QStringLiteral("cab");
        out.info.formatName = QStringLiteral("Microsoft Cabinet");
        out.info.engineId = id;
        out.info.physicalSize = QFileInfo(path).size();
        out.info.volumes = { path };
    }

    mutable QMutex m_mutex;
    mutable bool m_probed = false;
    mutable EngineStatus m_status;
    mutable QString m_prog;
};

class CabextractEngine final : public CabEngineBase {
public:
    QString id() const override { return QStringLiteral("cabextract"); }
    QString displayName() const override { return QStringLiteral("cabextract"); }

    Capabilities capabilities(const QString &formatId) const override
    {
        probe();
        if (formatId != QLatin1String("cab") || m_prog.isEmpty())
            return Capability::None;
        return Capability::List | Capability::Extract | Capability::Test;
    }

    Result list(const ArchiveRef &archive, const QString &, OperationContext &ctx, ArchiveListing &out) override
    {
        Result res;
        if (!usable(&res, archive.path)) return res;
        ProcessResult pr;
        if (const Result f = runList(archive.path, { QStringLiteral("-l"), archive.path }, ctx, &pr); !f.ok())
            return f;
        const QString text = QString::fromUtf8(pr.stdoutData + pr.stderrData);
        const Result m = mapCabOutput(pr.exitCode, text, QStringLiteral("cabextract"), pr.tail());
        if (!m.ok()) return m;
        fillInfo(out, id(), archive.path, parseCabextractListing(text));
        return Result::success();
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        ArchiveListing listing;
        const Result lr = list(req.archive, req.password, ctx, listing);
        if (!lr.ok()) return lr;
        QStringList args { QStringLiteral("-d"), req.destination };
        QSet<QString> keep;
        int total = int(listing.entries.size());
        bool prune = false;
        if (!req.entries.isEmpty()) {
            const QSet<QString> wanted(req.entries.begin(), req.entries.end());
            QStringList patterns;
            int chars = 0;
            for (const ArchiveEntry &e : std::as_const(listing.entries)) {
                if (!wanted.contains(e.path)) continue;
                keep.insert(e.path);
                patterns << QStringLiteral("-F") << escapeGlob(e.path);
                chars += int(e.path.size()) + 4;
            }
            if (keep.isEmpty())
                return Result::failure(Status::NotFound, QStringLiteral("None of the requested entries exist in the archive."));
            total = int(keep.size());
            if (chars > kMaxSelectionChars) prune = true;   // too long for argv: extract all, then prune
            else args << patterns;
        }
        args << req.archive.path;
        ctx.setPhase(QStringLiteral("Extracting"));
        int done = 0;
        ProcessSpec spec;
        spec.program = m_prog;
        spec.args = args;
        spec.onLine = [&](const QString &line, bool) {
            ctx.log(line);
            const QString t = line.trimmed();
            if (t.startsWith(QLatin1String("extracting "))) {
                ++done;
                ctx.setCurrentItem(t.mid(11));
                if (total > 0) ctx.setFraction(qMin(1.0, double(done) / total));
            }
        };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("cabextract")); !f.ok())
            return f;
        const Result m = mapCabOutput(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData),
                                      QStringLiteral("cabextract"), r.tail());
        if (m.ok() && prune) pruneTree(req.destination, keep);
        return m;
    }

    Result test(const ArchiveRef &archive, const QString &, OperationContext &ctx) override
    {
        Result res;
        if (!usable(&res, archive.path)) return res;
        ctx.setPhase(QStringLiteral("Testing"));
        ProcessSpec spec;
        spec.program = m_prog;
        spec.args = { QStringLiteral("-t"), archive.path };
        spec.onLine = [&](const QString &line, bool) { ctx.log(line); };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("cabextract")); !f.ok())
            return f;
        return mapCabOutput(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData),
                            QStringLiteral("cabextract"), r.tail());
    }

protected:
    QString programName() const override { return QStringLiteral("cabextract"); }
    QString package() const override { return QStringLiteral("app-arch/cabextract"); }
    QString notes() const override { return QStringLiteral("Read-only. Multi-cabinet sets are followed automatically."); }
};

class GcabEngine final : public CabEngineBase {
public:
    QString id() const override { return QStringLiteral("gcab"); }
    QString displayName() const override { return QStringLiteral("gcab"); }

    Capabilities capabilities(const QString &formatId) const override
    {
        probe();
        if (formatId != QLatin1String("cab") || m_prog.isEmpty())
            return Capability::None;
        return Capability::List | Capability::Extract | Capability::Create;
    }

    Result list(const ArchiveRef &archive, const QString &, OperationContext &ctx, ArchiveListing &out) override
    {
        return listRaw(archive, ctx, out, nullptr);
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        ArchiveListing listing;
        const Result lr = listRaw(req.archive, ctx, listing, nullptr);
        if (!lr.ok()) return lr;
        // AGENT-NOTE: gcab 1.6 -x always extracts the whole cabinet and ignores file arguments,
        // so a selection is extracted completely and the destination is pruned afterwards.
        QStringList args { QStringLiteral("-x"), QStringLiteral("-C"), req.destination, req.archive.path };
        QSet<QString> keep;
        const bool prune = !req.entries.isEmpty();
        if (prune) {
            const QSet<QString> wanted(req.entries.begin(), req.entries.end());
            for (const ArchiveEntry &e : std::as_const(listing.entries))
                if (wanted.contains(e.path)) keep.insert(e.path);
            if (keep.isEmpty())
                return Result::failure(Status::NotFound, QStringLiteral("None of the requested entries exist in the archive."));
        }
        ctx.setPhase(QStringLiteral("Extracting"));
        ProcessSpec spec;
        spec.program = m_prog;
        spec.args = args;
        spec.onLine = [&](const QString &line, bool) { ctx.log(line); };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("gcab")); !f.ok())
            return f;
        const Result m = mapCabOutput(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData),
                                      QStringLiteral("gcab"), r.tail());
        if (m.ok() && prune) pruneTree(req.destination, keep);
        if (m.ok()) ctx.setFraction(1.0);
        return m;
    }

    Result create(const CreateRequest &req, OperationContext &ctx) override
    {
        Result res;
        if (!usable(&res, QString())) return res;
        QTemporaryDir tree;
        if (!tree.isValid())
            return Result::failure(Status::Failed, QStringLiteral("Cannot create a staging folder."));
        Result result;
        const QList<FlatItem> flat = flattenSources(req.items, result.warnings);
        QString err;
        if (!stageSources(flat, tree.path(), &err))
            return Result::failure(Status::Failed, err);
        QSet<QString> top;
        bool emptyDir = false;
        for (const FlatItem &f : flat) {
            top.insert(f.name.section(QLatin1Char('/'), 0, 0));
            if (f.isDir && QDir(f.real).isEmpty()) emptyDir = true;
        }
        if (emptyDir) result.warnings << QStringLiteral("Cabinets cannot store empty folders; they were left out.");
        const CompressionOptions &o = req.options;
        if (!o.password.isEmpty()) result.warnings << QStringLiteral("Cabinets cannot be encrypted; the password was ignored.");
        if (o.volumeSize > 0) result.warnings << QStringLiteral("gcab cannot split cabinets; the volume size was ignored.");
        if (!o.comment.isEmpty()) result.warnings << QStringLiteral("gcab cannot store a comment; it was ignored.");
        const bool store = o.method == QLatin1String("none") || o.level == 0;
        QStringList names(top.begin(), top.end());
        names.sort();
        const QString tmp = tempSibling(req.archivePath, QStringLiteral(".tmp.cab"));
        QStringList args { QStringLiteral("-c") };
        if (!store) args << QStringLiteral("-z");
        args << tmp << names;
        ctx.setPhase(QStringLiteral("Compressing"));
        ProcessSpec spec;
        spec.program = m_prog;
        spec.args = args;
        spec.workingDirectory = tree.path();
        spec.onLine = [&](const QString &line, bool) { ctx.log(line); };
        const ProcessResult r = runProcess(spec, ctx);
        if (const Result f = startFailure(r, QStringLiteral("gcab")); !f.ok()) {
            QFile::remove(tmp);
            return f;
        }
        const Result m = mapCabOutput(r.exitCode, QString::fromUtf8(r.stdoutData + r.stderrData),
                                      QStringLiteral("gcab"), r.tail());
        if (!m.ok()) { QFile::remove(tmp); return m; }
        if (!QFile::rename(tmp, req.archivePath)) {
            QFile::remove(tmp);
            return Result::failure(Status::Failed, QStringLiteral("Could not move the new archive into place."));
        }
        ctx.setFraction(1.0);
        result.details = r.tail();
        return result;
    }

protected:
    QString programName() const override { return QStringLiteral("gcab"); }
    QString package() const override { return QStringLiteral("dev-util/gcab"); }
    QString notes() const override
    {
        return QStringLiteral("Creates MSZIP or stored cabinets only; no encryption, volumes or comments; empty folders are dropped.");
    }

private:
    Result listRaw(const ArchiveRef &archive, OperationContext &ctx, ArchiveListing &out, QStringList *raw)
    {
        Result res;
        if (!usable(&res, archive.path)) return res;
        ProcessResult pr;
        if (const Result f = runList(archive.path, { QStringLiteral("-l"), archive.path }, ctx, &pr); !f.ok())
            return f;
        const QString text = QString::fromUtf8(pr.stdoutData + pr.stderrData);
        const Result m = mapCabOutput(pr.exitCode, text, QStringLiteral("gcab"), pr.tail());
        if (!m.ok()) return m;
        fillInfo(out, id(), archive.path, parseGcabListing(text, raw));
        return Result::success();
    }
};

} // namespace

std::unique_ptr<Engine> createCabextractEngine() { return std::make_unique<CabextractEngine>(); }
std::unique_ptr<Engine> createGcabEngine() { return std::make_unique<GcabEngine>(); }

} // namespace qa::legacy
