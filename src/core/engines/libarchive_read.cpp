// SPDX-License-Identifier: LGPL-3.0-or-later
// libarchive engine: opening, listing, extracting and testing.
#include "libarchive_internal.h"
#include "../format_detector.h"
#include "../path_safety.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace qa::la {

namespace {

constexpr size_t kBlock = 128 * 1024;

bool looksCorrupt(const QString &low)
{
    static const char *words[] = { "crc", "checksum", "corrupt", "truncat", "bad ", "invalid", "malformed",
                                   "damaged", "premature", "unexpected end", "incorrect data", "inflate",
                                   "decompress", "too short", "mismatch", "zlib", "data error", "unexpected eof" };
    for (const char *w : words)
        if (low.contains(QLatin1String(w)))
            return true;
    return false;
}

QString entryName(archive_entry *e)
{
    const char *p = archive_entry_pathname(e);
    return p ? QString::fromUtf8(p) : QString();
}

} // namespace

Result mapMessage(const QString &message, bool hasPassword, bool encryptedSeen, const QString &where)
{
    const QString low = message.toLower();
    const QString text = where.isEmpty() ? message : where + QStringLiteral(": ") + message;
    if (low.contains(QLatin1String("passphrase required")) || low.contains(QLatin1String("passphrase is required")))
        return Result::failure(hasPassword ? Status::WrongPassword : Status::PasswordRequired, text, message);
    if (low.contains(QLatin1String("incorrect passphrase")))
        return Result::failure(hasPassword ? Status::WrongPassword : Status::PasswordRequired, text, message);
    if (low.contains(QLatin1String("encrypt")) || low.contains(QLatin1String("unrecognized archive format"))
        || low.contains(QLatin1String("unsupported")) || low.contains(QLatin1String("not supported"))
        || low.contains(QLatin1String("unknown compression")) || low.contains(QLatin1String("lack of crypto")))
        return Result::failure(Status::Unsupported, text, message);
    if (looksCorrupt(low))
        return Result::failure(hasPassword && encryptedSeen ? Status::WrongPassword : Status::Corrupt, text, message);
    return Result::failure(Status::Failed, text, message);
}

// AGENT-GUARD: archive_read_has_encrypted_entries() dereferences the
// selected format; before a successful open there is none and it crashes.
bool hasEncryptedEntries(struct archive *a)
{
    return a && archive_format(a) != 0 && archive_read_has_encrypted_entries(a) > 0;
}

Result readError(const ReadHandle &h, const QString &where)
{
    const char *err = h.a ? archive_error_string(h.a) : nullptr;
    const QString msg = err ? QString::fromUtf8(err) : QStringLiteral("unknown libarchive error");
    return mapMessage(msg, h.hasPassword, hasEncryptedEntries(h.a), where);
}

// Every real archive reader libarchive has, minus mtree.
void supportArchiveFormats(struct archive *a)
{
    archive_read_support_format_7zip(a);
    archive_read_support_format_ar(a);
    archive_read_support_format_cab(a);
    archive_read_support_format_cpio(a);
    archive_read_support_format_iso9660(a);
    archive_read_support_format_lha(a);
    archive_read_support_format_rar(a);
    archive_read_support_format_rar5(a);
    archive_read_support_format_tar(a);
    archive_read_support_format_warc(a);
    archive_read_support_format_xar(a);
    archive_read_support_format_zip(a);
}

Result openRead(const ArchiveRef &ref, const QString &password, ReadHandle &h)
{
    if (!QFileInfo::exists(ref.path))
        return Result::failure(Status::NotFound, QStringLiteral("Archive not found: %1").arg(ref.path));
    h.fmt = formatInfo(ref.formatId);
    h.hasPassword = !password.isEmpty();
    h.volumes = FormatDetector::discoverVolumes(ref.path);
    if (h.volumes.size() < 2 || h.volumes.first() != ref.path)
        h.volumes = { ref.path };
    for (const QString &v : std::as_const(h.volumes))
        h.totalBytes += QFileInfo(v).size();
    h.rawName = FormatRegistry::instance().baseName(QFileInfo(ref.path).fileName());
    if (h.rawName.isEmpty())
        h.rawName = QStringLiteral("data");

    h.a = archive_read_new();
    const QString comp = h.fmt.compressor;
    if (comp == QLatin1String("brotli") || comp == QLatin1String("bzip3")) {
        const QString prog = compressorProgram(comp);
        if (prog.isEmpty())
            return Result::failure(Status::ToolMissing, QStringLiteral("%1 is not installed.").arg(comp));
        archive_read_support_filter_program(h.a, QStringLiteral("\"%1\" -dc").arg(prog).toUtf8().constData());
    } else {
        if (!compressorUsable(comp))
            return Result::failure(Status::ToolMissing, QStringLiteral("%1 is not installed.").arg(comp));
        archive_read_support_filter_all(h.a);
    }
    if (h.fmt.kind == Kind::Stream) {
        archive_read_support_format_raw(h.a);
    } else {
        // AGENT-GUARD: format_all includes the mtree reader, which accepts
        // plain text ("1\n2\n3…" became 5000 entries); listArchive rejects an
        // mtree result. uuencoded input uses the explicit list, so its decoded
        // text falls through to raw instead.
        if (h.fmt.id == QLatin1String("uu"))
            supportArchiveFormats(h.a);
        else
            archive_read_support_format_all(h.a);
        if (h.fmt.id == QLatin1String("uu"))
            archive_read_support_format_raw(h.a);
    }
    if (h.hasPassword)
        archive_read_add_passphrase(h.a, password.toUtf8().constData());

    int rc;
    if (h.volumes.size() > 1) {
        QList<QByteArray> names;
        for (const QString &v : std::as_const(h.volumes))
            names << fsName(v);
        std::vector<const char *> ptrs;
        for (const QByteArray &n : names)
            ptrs.push_back(n.constData());
        ptrs.push_back(nullptr);
        rc = archive_read_open_filenames(h.a, ptrs.data(), kBlock);
    } else {
        rc = archive_read_open_filename(h.a, fsName(ref.path).constData(), kBlock);
    }
    if (rc < ARCHIVE_WARN)
        return readError(h, QStringLiteral("Cannot open archive"));
    return {};
}

QString entryPathOf(const ReadHandle &h, archive_entry *e)
{
    if (h.isRaw())
        return h.rawName;
    return normalizeEntryPath(entryName(e));
}

ArchiveEntry toArchiveEntry(const ReadHandle &h, archive_entry *e)
{
    ArchiveEntry out;
    out.path = entryPathOf(h, e);
    const mode_t ft = archive_entry_filetype(e);
    out.isDir = ft == AE_IFDIR;
    out.isSymlink = ft == AE_IFLNK;
    if (const char *hl = archive_entry_hardlink(e)) {
        out.isHardlink = true;
        out.linkTarget = QString::fromUtf8(hl);
    }
    if (out.isSymlink)
        if (const char *sl = archive_entry_symlink(e))
            out.linkTarget = QString::fromUtf8(sl);
    out.size = archive_entry_size_is_set(e) && !h.isRaw() ? qint64(archive_entry_size(e)) : -1;
    if (archive_entry_mtime_is_set(e))
        out.modified = QDateTime::fromSecsSinceEpoch(archive_entry_mtime(e));
    out.mode = ft ? quint32(archive_entry_mode(e)) : 0;
    if (const char *u = archive_entry_uname(e)) out.user = QString::fromUtf8(u);
    if (const char *g = archive_entry_gname(e)) out.group = QString::fromUtf8(g);
    out.encrypted = archive_entry_is_encrypted(e) != 0;
    return out;
}

Result listArchive(const ArchiveRef &ref, const QString &password, OperationContext &ctx, ArchiveListing &out)
{
    ScopedUtf8Locale locale;
    ReadHandle h;
    if (Result r = openRead(ref, password, h); !r.ok())
        return r;
    ctx.setPhase(QStringLiteral("Reading"));
    out = {};
    QStringList warnings;
    Result result;
    for (;;) {
        if (ctx.isCancelled())
            return Result::failure(Status::Cancelled, QStringLiteral("Cancelled"));
        archive_entry *e = nullptr;
        const int rc = archive_read_next_header(h.a, &e);
        if (rc == ARCHIVE_EOF)
            break;
        if (rc < ARCHIVE_WARN)
            return readError(h, QStringLiteral("Cannot read archive"));
        if (rc == ARCHIVE_WARN)
            warnings << QString::fromUtf8(archive_error_string(h.a));
        if (out.entries.isEmpty() && (archive_format(h.a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_MTREE)
            return Result::failure(Status::Unsupported, QStringLiteral("Not an archive (looks like a plain text file)."));
        ArchiveEntry entry = toArchiveEntry(h, e);
        if (entry.path.isEmpty())
            continue;
        entry.index = out.entries.size();
        if (entry.encrypted)
            out.info.encryptedEntries = true;
        ctx.setCurrentItem(entry.path);
        out.entries << entry;
        archive_read_data_skip(h.a);
        ctx.setBytes(archive_filter_bytes(h.a, -1), h.totalBytes);
    }
    ArchiveInfo &info = out.info;
    info.formatId = ref.formatId;
    info.engineId = QStringLiteral("libarchive");
    info.formatName = QString::fromUtf8(archive_format_name(h.a));
    info.volumes = h.volumes;
    info.multiVolume = h.volumes.size() > 1;
    info.physicalSize = h.totalBytes;
    info.isSfx = ref.formatId == QLatin1String("exe");
    info.solid = h.fmt.kind == Kind::Tar || h.fmt.kind == Kind::SevenZip;
    QStringList filters;
    for (int i = 0; i < archive_filter_count(h.a); ++i) {
        const QString n = QString::fromUtf8(archive_filter_name(h.a, i));
        if (n != QLatin1String("none"))
            filters << n;
    }
    info.method = filters.join(QLatin1String(" + "));
    if (hasEncryptedEntries(h.a))
        info.encryptedEntries = true;
    result.warnings = warnings;
    return result;
}

Result extractArchive(const ExtractRequest &req, OperationContext &ctx)
{
    ScopedUtf8Locale locale;
    ReadHandle h;
    if (Result r = openRead(req.archive, req.password, h); !r.ok())
        return r;
    const QString dest = QDir(req.destination).canonicalPath();
    if (dest.isEmpty())
        return Result::failure(Status::Failed, QStringLiteral("Destination folder does not exist."));

    QSet<QString> wanted;
    for (const QString &w : req.entries)
        wanted.insert(normalizeEntryPath(w));

    archive *disk = archive_write_disk_new();
    int flags = ARCHIVE_EXTRACT_SECURE_SYMLINKS | ARCHIVE_EXTRACT_SECURE_NODOTDOT;
    // AGENT-NOTE: SECURE_NOABSOLUTEPATHS cannot be combined with an absolute
    // destination (libarchive sees the rewritten path as absolute). Entry paths
    // are validated with isSafeRelativePath() instead, and the destination is
    // canonicalized so SECURE_SYMLINKS does not trip on symlinked parents.
    if (req.preservePermissions) flags |= ARCHIVE_EXTRACT_PERM;
    if (req.preserveTimes) flags |= ARCHIVE_EXTRACT_TIME;
    archive_write_disk_set_options(disk, flags);
    archive_write_disk_set_standard_lookup(disk);

    struct DiskGuard { archive *d; ~DiskGuard() { archive_write_free(d); } } guard { disk };
    ctx.setPhase(QStringLiteral("Extracting"));
    Result result;
    int matched = 0;
    for (;;) {
        if (ctx.isCancelled())
            return Result::failure(Status::Cancelled, QStringLiteral("Cancelled"));
        archive_entry *e = nullptr;
        int rc = archive_read_next_header(h.a, &e);
        if (rc == ARCHIVE_EOF)
            break;
        if (rc < ARCHIVE_WARN)
            return readError(h, QStringLiteral("Cannot read archive"));
        const QString path = entryPathOf(h, e);
        if (path.isEmpty())
            continue;
        if (!isSafeRelativePath(path)) {
            result.warnings << QStringLiteral("Skipped unsafe path: %1").arg(path);
            continue;
        }
        if (!wanted.isEmpty() && !wanted.contains(path))
            continue;
        ++matched;
        ctx.setCurrentItem(path);
        archive_entry_set_pathname(e, fsName(dest + QLatin1Char('/') + path).constData());
        if (const char *hl = archive_entry_hardlink(e)) {
            const QString target = normalizeEntryPath(QString::fromUtf8(hl));
            if (!isSafeRelativePath(target)) {
                result.warnings << QStringLiteral("Skipped unsafe hard link: %1").arg(path);
                continue;
            }
            archive_entry_set_hardlink(e, fsName(dest + QLatin1Char('/') + target).constData());
        }
        rc = archive_write_header(disk, e);
        if (rc < ARCHIVE_WARN) {
            result.warnings << QStringLiteral("%1: %2").arg(path, QString::fromUtf8(archive_error_string(disk)));
            continue;
        }
        if (archive_entry_filetype(e) == AE_IFREG) {
            const void *buf; size_t size; la_int64_t offset;
            for (;;) {
                if (ctx.isCancelled())
                    return Result::failure(Status::Cancelled, QStringLiteral("Cancelled"));
                rc = archive_read_data_block(h.a, &buf, &size, &offset);
                if (rc == ARCHIVE_EOF)
                    break;
                if (rc == ARCHIVE_WARN) {
                    result.warnings << QStringLiteral("%1: %2").arg(path, QString::fromUtf8(archive_error_string(h.a)));
                } else if (rc < ARCHIVE_WARN) {
                    return readError(h, path);
                }
                if (archive_write_data_block(disk, buf, size, offset) < ARCHIVE_OK)
                    return Result::failure(Status::Failed, QStringLiteral("%1: %2").arg(path,
                                           QString::fromUtf8(archive_error_string(disk))));
                ctx.setBytes(archive_filter_bytes(h.a, -1), h.totalBytes);
            }
        }
        archive_write_finish_entry(disk);
    }
    archive_write_close(disk);
    if (!wanted.isEmpty() && matched == 0)
        return Result::failure(Status::NotFound, QStringLiteral("The requested entries were not found in the archive."));
    return result;
}

Result testArchive(const ArchiveRef &ref, const QString &password, OperationContext &ctx)
{
    ScopedUtf8Locale locale;
    ReadHandle h;
    if (Result r = openRead(ref, password, h); !r.ok())
        return r;
    ctx.setPhase(QStringLiteral("Testing"));
    QString firstProblem;
    for (;;) {
        if (ctx.isCancelled())
            return Result::failure(Status::Cancelled, QStringLiteral("Cancelled"));
        archive_entry *e = nullptr;
        int rc = archive_read_next_header(h.a, &e);
        if (rc == ARCHIVE_EOF)
            break;
        if (rc < ARCHIVE_WARN)
            return readError(h, QStringLiteral("Cannot read archive"));
        const QString path = entryPathOf(h, e);
        ctx.setCurrentItem(path);
        const void *buf; size_t size; la_int64_t offset;
        for (;;) {
            if (ctx.isCancelled())
                return Result::failure(Status::Cancelled, QStringLiteral("Cancelled"));
            rc = archive_read_data_block(h.a, &buf, &size, &offset);
            if (rc == ARCHIVE_EOF)
                break;
            if (rc == ARCHIVE_WARN) {
                if (firstProblem.isEmpty())
                    firstProblem = path + QStringLiteral(": ") + QString::fromUtf8(archive_error_string(h.a));
            } else if (rc < ARCHIVE_WARN) {
                Result r = readError(h, path);
                if (r.status == Status::Failed)
                    r.status = Status::Corrupt;
                return r;
            }
            ctx.setBytes(archive_filter_bytes(h.a, -1), h.totalBytes);
        }
    }
    if (!firstProblem.isEmpty()) {
        Result r = mapMessage(firstProblem, h.hasPassword, hasEncryptedEntries(h.a), {});
        if (r.status == Status::Failed)
            r.status = Status::Corrupt;
        return r;
    }
    return {};
}

} // namespace qa::la
