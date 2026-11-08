// SPDX-License-Identifier: LGPL-3.0-or-later
// SquashFS / AppImage engine on squashfs-tools (unsquashfs + mksquashfs 4.7.x).
//
// AGENT-NOTE: `unsquashfs -lln` prefixes every path with the extraction dir
// name ("squashfs-root" by default); the parser strips it. -UTC and
// -full-precision give stable second-resolution UTC times.
// AGENT-NOTE: AppImage (type 2) = ELF runtime + squashfs. The payload offset
// is computed from the ELF header (end of section header table) and passed as
// `-o`; the AppImage itself is NEVER executed (`--appimage-offset` would run it).
// AGENT-NOTE: mksquashfs with ONE directory source puts that directory's
// CONTENTS at the image root; `-keep-as-directory` keeps the directory name,
// which is what an archive manager wants.
// AGENT-NOTE: appending (Add) always works on a copy of the image that is then
// renamed over the original, and `-no-recovery` is passed so mksquashfs does not
// drop recovery files into $HOME. mksquashfs renames clashing names ("x_1") instead of
// merging, so when an added top-level name already exists the image is unpacked, merged
// and re-packed with its own compressor/block size (a warning says ownership/xattrs/device
// nodes are lost by that path). Delete and rename are not offered.
// AGENT-NOTE: there is no `unsquashfs --test`; Test extracts into a temporary
// directory (xattrs off) and removes it again.
// Archive paths with a folder prefix are produced by mirroring the sources
// into a staging directory (hard links, copy fallback) before mksquashfs.
#include "special_common.h"
#include "special_parsers.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimeZone>
#include <cstring>

namespace qa::special {
namespace {

const QString kSquash = QStringLiteral("squashfs");
const QString kAppImage = QStringLiteral("appimage");

// Compressors this mksquashfs was built with (empty when the help text could not be parsed).
QStringList mksquashfsCompressors(const QString &mk)
{
    static std::once_flag once;
    static QStringList list;
    std::call_once(once, [&] {
        OperationContext ctx;
        ProcessSpec spec;
        spec.program = mk;
        spec.args = { QStringLiteral("-help-all"), QStringLiteral("-no-pager") };
        spec.timeoutMs = 10000;
        const ProcessResult pr = runProcess(spec, ctx);
        const QStringList lines = QString::fromUtf8(pr.stdoutData + pr.stderrData).split(QLatin1Char('\n'));
        static const QRegularExpression item(QStringLiteral("^\\s+(\\w+)(?: \\(default\\))?\\s*$"));
        bool in = false;
        for (const QString &line : lines) {
            if (line.contains(QStringLiteral("Compressors available:"))) {
                in = true;
                continue;
            }
            if (!in)
                continue;
            const QRegularExpressionMatch m = item.match(line);
            if (!m.hasMatch())
                break;
            list << m.captured(1);
        }
    });
    return list;
}

Result classify(const ProcessResult &pr, const QString &fallback)
{
    const QString text = QString::fromUtf8(pr.stderrData) + QString::fromUtf8(pr.stdoutData);
    if (text.contains(QStringLiteral("Can't find a valid SQUASHFS superblock")) || text.contains(QStringLiteral("is unsupported by this version"))
        || text.contains(QStringLiteral("Can't find a SQUASHFS superblock")))
        return Result::failure(Status::Unsupported, QStringLiteral("Not a readable SquashFS image."), pr.tail());
    if (text.contains(QStringLiteral("No such file or directory")) && text.contains(QStringLiteral("Could not open")))
        return Result::failure(Status::NotFound, QStringLiteral("The image does not exist."), pr.tail());
    if (text.contains(QStringLiteral("failed to read")) || text.contains(QStringLiteral("Failed to read"))
        || text.contains(QStringLiteral("uncompress failed")) || text.contains(QStringLiteral("corrupt"), Qt::CaseInsensitive)
        || text.contains(QStringLiteral("FATAL ERROR: Data queue")))
        return Result::failure(Status::Corrupt, QStringLiteral("The image is damaged."), pr.tail());
    return Result::failure(Status::Failed, fallback, pr.tail());
}

class SquashEngine : public Engine {
public:
    QString id() const override { return QStringLiteral("squashfs"); }
    QString displayName() const override { return QStringLiteral("SquashFS (squashfs-tools)"); }

    EngineStatus probe() const override
    {
        std::call_once(m_probe.once, [this] {
            EngineStatus &s = m_probe.status;
            const QString un = programPath(QStringLiteral("unsquashfs"));
            const QString mk = programPath(QStringLiteral("mksquashfs"));
            s.available = !un.isEmpty();
            if (!s.available) {
                s.missingHint = QStringLiteral("Install sys-fs/squashfs-tools");
                return;
            }
            s.programs = { un };
            if (!mk.isEmpty())
                s.programs << mk;
            s.version = probeVersion(un, { QStringLiteral("-version") }, QStringLiteral("version ([0-9.]+)"));
            s.notes = QStringLiteral("Images cannot be edited in place: Add appends (never replaces), no delete/rename. "
                                     "AppImages (type 2) are read-only.");
        });
        return m_probe.status;
    }

    Capabilities capabilities(const QString &formatId) const override
    {
        if (!probe().available)
            return Capability::None;
        const bool haveMk = probe().programs.size() > 1;
        if (formatId == kSquash) {
            Capabilities c = Capability::List | Capability::Extract | Capability::Test;
            if (haveMk)
                c |= Capability::Create | Capability::Add;
            return c;
        }
        if (formatId == kAppImage)
            return Capability::List | Capability::Extract | Capability::Test;
        return Capability::None;
    }

    Result list(const ArchiveRef &archive, const QString &, OperationContext &ctx, ArchiveListing &out) override
    {
        const QString un = programPath(QStringLiteral("unsquashfs"));
        if (un.isEmpty())
            return toolMissing(QStringLiteral("unsquashfs"), QStringLiteral("sys-fs/squashfs-tools"));
        QStringList off;
        Result r = offsetArgs(archive, &off);
        if (!r.ok())
            return r;
        ProcessSpec spec;
        spec.program = un;
        spec.args = { QStringLiteral("-lln"), QStringLiteral("-UTC"), QStringLiteral("-full-precision"), QStringLiteral("-no-progress") };
        spec.args << off << archive.path;
        const ProcessResult pr = runProcess(spec, ctx);
        r = processProblem(pr, QStringLiteral("unsquashfs"));
        if (!r.ok())
            return r;
        if (pr.exitCode != 0 && pr.exitCode != 2)
            return classify(pr, QStringLiteral("Could not read the image."));
        out.entries = parseSquashfsListing(QString::fromUtf8(pr.stdoutData));
        out.info.formatId = archive.formatId.isEmpty() ? kSquash : archive.formatId;
        out.info.formatName = out.info.formatId == kAppImage ? QStringLiteral("AppImage (SquashFS)") : QStringLiteral("SquashFS");
        out.info.engineId = id();
        out.info.physicalSize = QFileInfo(archive.path).size();
        ProcessSpec st;
        st.program = un;
        st.args = { QStringLiteral("-stat") };
        st.args << off << archive.path;
        const ProcessResult sp = runProcess(st, ctx);
        const QString stat = QString::fromUtf8(sp.stdoutData);
        QRegularExpressionMatch m = QRegularExpression(QStringLiteral("^Compression (\\S+)"), QRegularExpression::MultilineOption).match(stat);
        if (m.hasMatch())
            out.info.method = m.captured(1);
        m = QRegularExpression(QStringLiteral("^Block size (\\d+)"), QRegularExpression::MultilineOption).match(stat);
        if (m.hasMatch())
            out.info.extra.insert(QStringLiteral("blockSize"), m.captured(1).toLongLong());
        m = QRegularExpression(QStringLiteral("^Creation or last append time (.+)$"), QRegularExpression::MultilineOption).match(stat);
        if (m.hasMatch())
            out.info.extra.insert(QStringLiteral("created"), m.captured(1).trimmed());
        if (!off.isEmpty())
            out.info.extra.insert(QStringLiteral("payloadOffset"), off.last().toLongLong());
        return Result::success();
    }

    Result extract(const ExtractRequest &req, OperationContext &ctx) override
    {
        const QString un = programPath(QStringLiteral("unsquashfs"));
        if (un.isEmpty())
            return toolMissing(QStringLiteral("unsquashfs"), QStringLiteral("sys-fs/squashfs-tools"));
        return doExtract(un, req.archive, req.destination, req.entries, ctx, req.preserveTimes);
    }

    Result test(const ArchiveRef &archive, const QString &, OperationContext &ctx) override
    {
        const QString un = programPath(QStringLiteral("unsquashfs"));
        if (un.isEmpty())
            return toolMissing(QStringLiteral("unsquashfs"), QStringLiteral("sys-fs/squashfs-tools"));
        QTemporaryDir tmp;
        if (!tmp.isValid())
            return Result::failure(Status::Failed, QStringLiteral("Could not create a temporary directory."));
        ctx.setPhase(QStringLiteral("Testing"));
        return doExtract(un, archive, tmp.path(), {}, ctx, false);
    }

    Result create(const CreateRequest &req, OperationContext &ctx) override
    {
        if (req.formatId != kSquash)
            return Result::failure(Status::Unsupported, QStringLiteral("squashfs-tools only writes SquashFS images."));
        const QString mk = programPath(QStringLiteral("mksquashfs"));
        if (mk.isEmpty())
            return toolMissing(QStringLiteral("mksquashfs"), QStringLiteral("sys-fs/squashfs-tools"));
        if (!req.options.password.isEmpty())
            return Result::failure(Status::Unsupported, QStringLiteral("SquashFS images cannot be password protected."));
        ctx.setPhase(QStringLiteral("Preparing"));
        SourcePlan plan = planSources(req.items, ctx);
        if (!plan.ok())
            return ctx.isCancelled() ? Result::failure(Status::Cancelled, QStringLiteral("Cancelled.")) : Result::failure(Status::Failed, plan.error);
        const QString tmp = tempSiblingPath(req.archivePath, QStringLiteral(".sqfs"));
        QStringList warnings;
        const QStringList supported = mksquashfsCompressors(mk);
        if (!req.options.method.isEmpty() && !supported.isEmpty() && !supported.contains(req.options.method))
            return Result::failure(Status::Unsupported, QStringLiteral("This mksquashfs was built without %1 compression (available: %2).")
                                                           .arg(req.options.method, supported.join(QLatin1String(", "))));
        QStringList args;
        for (const QString &n : plan.names)
            args << plan.workDir + QLatin1Char('/') + n;
        args << tmp << QStringLiteral("-noappend") << QStringLiteral("-no-recovery") << QStringLiteral("-percentage")
             << QStringLiteral("-keep-as-directory");
        args << compressionArgs(req.options, &warnings);
        Result r = runMk(mk, args, ctx);
        if (!r.ok()) {
            QFile::remove(tmp);
            return r;
        }
        QString err;
        if (!commitTemp(tmp, req.archivePath, &err)) {
            QFile::remove(tmp);
            return Result::failure(Status::Failed, err);
        }
        r.warnings = warnings;
        return r;
    }

    Result update(const UpdateRequest &req, OperationContext &ctx) override
    {
        if (!req.deletes.isEmpty() || !req.renames.isEmpty())
            return Result::failure(Status::Unsupported, QStringLiteral("SquashFS images cannot delete or rename entries."));
        const QString mk = programPath(QStringLiteral("mksquashfs"));
        if (mk.isEmpty())
            return toolMissing(QStringLiteral("mksquashfs"), QStringLiteral("sys-fs/squashfs-tools"));
        ArchiveListing existing;
        Result lr = list(req.archive, {}, ctx, existing);
        if (!lr.ok())
            return lr;
        QSet<QString> top;
        for (const ArchiveEntry &e : existing.entries)
            if (!e.path.contains(QLatin1Char('/')))
                top.insert(e.path);
        std::vector<SourcePlan> plans;
        if (!req.newFolders.isEmpty())
            plans.push_back(planFolders(req.newFolders));
        if (!req.adds.isEmpty())
            plans.push_back(planSources(req.adds, ctx));
        bool clash = false;
        for (SourcePlan &plan : plans) {
            if (!plan.ok())
                return Result::failure(Status::Failed, plan.error);
            for (const QString &n : plan.names)
                clash = clash || top.contains(n);
        }
        const QString tmp = tempSiblingPath(req.archive.path, QStringLiteral(".sqfs"));
        Result ok;
        if (clash) {
            // mksquashfs appends by renaming clashing names ("docs_1") instead of merging, so a clash
            // is handled by unpacking, merging and re-packing with the image's own compressor.
            Result rr = rewriteWithAdditions(existing, req.archive, plans, tmp, ctx);
            if (!rr.ok()) {
                QFile::remove(tmp);
                return rr;
            }
            ok.warnings = rr.warnings;
        } else {
            if (!QFile::copy(req.archive.path, tmp))
                return Result::failure(Status::Failed, QStringLiteral("Could not copy the image for appending."));
            for (SourcePlan &plan : plans) {
                QStringList args;
                for (const QString &n : plan.names)
                    args << plan.workDir + QLatin1Char('/') + n;
                args << tmp << QStringLiteral("-no-recovery") << QStringLiteral("-percentage") << QStringLiteral("-keep-as-directory");
                Result r = runMk(mk, args, ctx);
                if (!r.ok()) {
                    QFile::remove(tmp);
                    return r;
                }
            }
        }
        QString err;
        if (!commitTemp(tmp, req.archive.path, &err)) {
            QFile::remove(tmp);
            return Result::failure(Status::Failed, err);
        }
        if (req.options.level >= 0 || !req.options.method.isEmpty())
            ok.warnings << QStringLiteral("Appended data uses the image's existing compressor; compression options ignored.");
        return ok;
    }

private:
    // Unpack + merge + re-pack with the original compressor and block size.
    Result rewriteWithAdditions(const ArchiveListing &existing, const ArchiveRef &archive, std::vector<SourcePlan> &plans,
                                const QString &tmpImage, OperationContext &ctx) const
    {
        const QString un = programPath(QStringLiteral("unsquashfs"));
        const QString mk = programPath(QStringLiteral("mksquashfs"));
        const QString parent = QFileInfo(archive.path).absolutePath();
        QTemporaryDir tree(parent + QStringLiteral("/.qa-rewrite-XXXXXX"));
        if (!tree.isValid())
            return Result::failure(Status::Failed, QStringLiteral("Could not create a work directory next to the image."));
        tree.setAutoRemove(false);
        struct Cleanup { QString p; ~Cleanup() { removeTreeForce(p); } } cleanup { tree.path() };
        ctx.setPhase(QStringLiteral("Unpacking"));
        Result r = doExtract(un, archive, tree.path(), {}, ctx, true);
        if (!r.ok())
            return r;
        QString err;
        for (const SourcePlan &plan : plans)
            if (!mergeInto(plan, tree.path(), ctx, &err))
                return ctx.isCancelled() ? Result::failure(Status::Cancelled, QStringLiteral("Cancelled.")) : Result::failure(Status::Failed, err);
        QStringList args = { tree.path(), tmpImage, QStringLiteral("-noappend"), QStringLiteral("-no-recovery"), QStringLiteral("-percentage") };
        if (!existing.info.method.isEmpty())
            args << QStringLiteral("-comp") << existing.info.method;
        if (const qint64 bs = existing.info.extra.value(QStringLiteral("blockSize")).toLongLong(); bs > 0)
            args << QStringLiteral("-b") << QString::number(bs);
        Result mr = runMk(mk, args, ctx);
        if (mr.ok())
            mr.warnings << QStringLiteral("The image was rewritten (an added name already existed). Ownership of files, "
                                          "extended attributes and device nodes are not preserved by this step.")
                        << r.warnings;
        return mr;
    }

    static Result offsetArgs(const ArchiveRef &archive, QStringList *out)
    {
        if (archive.formatId == kAppImage) {
            const qint64 off = appImageOffset(archive.path);
            if (off < 0)
                return Result::failure(Status::Unsupported, QStringLiteral("Not a type 2 AppImage (no SquashFS payload found)."));
            *out = { QStringLiteral("-offset"), QString::number(off) };
        }
        return Result::success();
    }

    Result doExtract(const QString &un, const ArchiveRef &archive, const QString &dest, const QStringList &entries,
                     OperationContext &ctx, bool preserveTimes) const
    {
        Q_UNUSED(preserveTimes)  // unsquashfs always restores mtimes
        QStringList off;
        Result r = offsetArgs(archive, &off);
        if (!r.ok())
            return r;
        std::unique_ptr<TempListFile> list;
        QStringList args = { QStringLiteral("-force"), QStringLiteral("-dest"), dest, QStringLiteral("-percentage") };
        if (!entries.isEmpty()) {
            list = std::make_unique<TempListFile>(entries);
            if (!list->isValid())
                return Result::failure(Status::Failed, QStringLiteral("Could not create a temporary list file."));
            args << QStringLiteral("-no-wildcards") << QStringLiteral("-extract-file") << list->path();
        }
        args << off << archive.path;
        ctx.setPhase(QStringLiteral("Extracting"));
        ProcessSpec spec;
        spec.program = un;
        spec.args = args;
        spec.onLine = [&](const QString &line, bool) {
            static const QRegularExpression pct(QStringLiteral("^\\s*(\\d{1,3})\\s*$"));
            const QRegularExpressionMatch m = pct.match(line);
            if (m.hasMatch())
                ctx.setFraction(qMin(1.0, m.captured(1).toInt() / 100.0));
        };
        const ProcessResult pr = runProcess(spec, ctx);
        r = processProblem(pr, QStringLiteral("unsquashfs"));
        if (!r.ok())
            return r;
        if (pr.exitCode == 1)
            return classify(pr, QStringLiteral("Extraction failed."));
        Result ok;
        if (pr.exitCode == 2)
            ok.warnings << QStringLiteral("Some attributes (ownership, xattrs or special files) could not be restored.");
        ctx.setFraction(1.0);
        return ok;
    }

    static QStringList compressionArgs(const CompressionOptions &o, QStringList *warnings)
    {
        QString comp = o.method.isEmpty() ? QStringLiteral("xz") : o.method;
        static const QStringList known = { "xz", "zstd", "gzip", "lz4", "lzo", "lzma" };
        if (!known.contains(comp)) {
            *warnings << QStringLiteral("Unknown compressor \"%1\"; using xz.").arg(comp);
            comp = QStringLiteral("xz");
        }
        QStringList a = { QStringLiteral("-comp"), comp };
        if (o.level == 0) {
            a << QStringLiteral("-noD") << QStringLiteral("-noF") << QStringLiteral("-noI");
        } else if (o.level > 0) {
            if (comp == QLatin1String("gzip"))
                a << QStringLiteral("-Xcompression-level") << QString::number(mapLevel(o.level, 1, 9, 9));
            else if (comp == QLatin1String("zstd"))
                a << QStringLiteral("-Xcompression-level") << QString::number(mapLevel(o.level, 1, 22, 15));
            else if (comp == QLatin1String("lz4") && o.level >= 5)
                a << QStringLiteral("-Xhc");
            else if (comp == QLatin1String("xz") || comp == QLatin1String("lzma") || comp == QLatin1String("lzo"))
                *warnings << QStringLiteral("%1 has no compression level setting in squashfs-tools; level ignored.").arg(comp);
        }
        if (o.threads > 0)
            a << QStringLiteral("-processors") << QString::number(o.threads);
        if (!o.storeSymlinks)
            a << QStringLiteral("-follow-symlinks");
        if (o.volumeSize > 0)
            *warnings << QStringLiteral("SquashFS cannot be split into volumes; option ignored.");
        if (!o.comment.isEmpty())
            *warnings << QStringLiteral("SquashFS has no archive comment; comment ignored.");
        return a;
    }

    static Result runMk(const QString &mk, const QStringList &args, OperationContext &ctx)
    {
        ctx.setPhase(QStringLiteral("Compressing"));
        ProcessSpec spec;
        spec.program = mk;
        spec.args = args;
        spec.onLine = [&](const QString &line, bool) {
            static const QRegularExpression pct(QStringLiteral("^\\s*(\\d{1,3})\\s*$"));
            const QRegularExpressionMatch m = pct.match(line);
            if (m.hasMatch())
                ctx.setFraction(qMin(1.0, m.captured(1).toInt() / 100.0));
        };
        const ProcessResult pr = runProcess(spec, ctx);
        Result r = processProblem(pr, QStringLiteral("mksquashfs"));
        if (!r.ok())
            return r;
        if (pr.exitCode != 0)
            return Result::failure(Status::Failed, QStringLiteral("mksquashfs failed."), pr.tail());
        ctx.setFraction(1.0);
        return Result::success();
    }

    mutable ProbeCache m_probe;
};

} // namespace

std::unique_ptr<Engine> createSquashfsEngine() { return std::make_unique<SquashEngine>(); }

} // namespace qa::special
