// SPDX-License-Identifier: LGPL-3.0-or-later
// libarchive engine: source walking, the archive writer and create().
#include "libarchive_internal.h"
#include "../path_safety.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <unistd.h>
#include <cstdio>
#include <vector>

namespace qa::la {

namespace {

constexpr qsizetype kChunk = 64 * 1024;

// Maps the 0..9 UI scale onto each compressor's own range; -1 = leave default.
int mapLevel(const QString &comp, int level)
{
    if (level < 0)
        return -1;
    level = qMin(level, 9);
    if (comp == QLatin1String("zstd")) {
        static const int z[10] = { 1, 1, 2, 3, 5, 7, 9, 12, 15, 19 };
        return z[level];
    }
    if (comp == QLatin1String("brotli")) {
        static const int b[10] = { 0, 1, 2, 3, 4, 5, 6, 8, 10, 11 };
        return b[level];
    }
    if (comp == QLatin1String("bzip2") || comp == QLatin1String("lz4") || comp == QLatin1String("lrzip"))
        return qMax(1, level);
    return level;
}

QString quoted(const QString &s) { return QLatin1Char('"') + s + QLatin1Char('"'); }

} // namespace

QString tempSiblingPath(const QString &target)
{
    const QFileInfo fi(target);
    return fi.absolutePath() + QStringLiteral("/.") + fi.fileName()
           + QStringLiteral(".qa-tmp-") + QString::number(::getpid()) + QLatin1Char('-')
           + QString::number(quintptr(&fi) & 0xffff, 16);
}

bool replaceFile(const QString &tmp, const QString &target)
{
    return std::rename(fsName(tmp).constData(), fsName(target).constData()) == 0;
}

// ---- walking sources -------------------------------------------------------
namespace {

struct Walker {
    bool storeSymlinks;
    OperationContext &ctx;
    QList<Node> &nodes;
    QSet<QString> seen;
    QStringList &warnings;
    qint64 &total;
    QSet<QPair<quint64, quint64>> active;   // dev/ino of directories being walked (cycle guard)
    bool cancelled = false;

    void addSynthetic(const QString &arch)
    {
        if (seen.contains(arch))
            return;
        seen.insert(arch);
        Node n;
        n.arch = arch;
        n.synthetic = true;
        n.st.st_mode = S_IFDIR | 0755;
        n.st.st_mtim.tv_sec = QDateTime::currentSecsSinceEpoch();
        nodes << n;
    }

    void walk(const QString &abs, const QString &arch)
    {
        if (ctx.isCancelled()) { cancelled = true; return; }
        if (seen.contains(arch)) {
            warnings << QStringLiteral("Duplicate archive path skipped: %1").arg(arch);
            return;
        }
        Node n;
        n.abs = abs;
        n.arch = arch;
        const QByteArray enc = fsName(abs);
        if (::lstat(enc.constData(), &n.st) != 0) {
            warnings << QStringLiteral("Cannot read %1").arg(abs);
            return;
        }
        if (S_ISLNK(n.st.st_mode)) {
            if (storeSymlinks) {
                char buf[4096];
                const ssize_t len = ::readlink(enc.constData(), buf, sizeof buf);
                if (len < 0) { warnings << QStringLiteral("Cannot read link %1").arg(abs); return; }
                n.linkTarget = QString::fromUtf8(buf, int(len));
            } else if (::stat(enc.constData(), &n.st) != 0) {
                warnings << QStringLiteral("Skipped broken link %1").arg(abs);
                return;
            }
        }
        if (!S_ISREG(n.st.st_mode) && !S_ISDIR(n.st.st_mode) && !S_ISLNK(n.st.st_mode)) {
            warnings << QStringLiteral("Skipped special file %1").arg(abs);
            return;
        }
        seen.insert(arch);
        if (S_ISREG(n.st.st_mode))
            total += n.st.st_size;
        nodes << n;
        if (!S_ISDIR(n.st.st_mode))
            return;
        const auto key = qMakePair(quint64(n.st.st_dev), quint64(n.st.st_ino));
        if (active.contains(key))
            return;
        active.insert(key);
        const QStringList names = QDir(abs).entryList(
            QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &name : names) {
            walk(abs + QLatin1Char('/') + name, arch + QLatin1Char('/') + name);
            if (cancelled)
                break;
        }
        active.remove(key);
    }
};

} // namespace

Result collectNodes(const QList<SourceItem> &items, bool storeSymlinks, OperationContext &ctx,
                    QList<Node> &nodes, qint64 &totalBytes, QStringList &warnings)
{
    Walker w { storeSymlinks, ctx, nodes, {}, warnings, totalBytes, {} };
    for (const SourceItem &item : items) {
        const QString arch = normalizeEntryPath(item.archivePath);
        if (!isSafeRelativePath(arch))
            return Result::failure(Status::Failed, QStringLiteral("Invalid archive path: %1").arg(item.archivePath));
        QString prefix;
        const QStringList parts = arch.split(QLatin1Char('/'));
        for (int i = 0; i + 1 < parts.size(); ++i) {
            prefix = prefix.isEmpty() ? parts[i] : prefix + QLatin1Char('/') + parts[i];
            w.addSynthetic(prefix);
        }
        w.walk(item.sourcePath, arch);
        if (w.cancelled)
            return Result::failure(Status::Cancelled, QStringLiteral("Cancelled"));
    }
    return {};
}

// ---- the writer ---------------------------------------------------------------
ArchiveWriter::~ArchiveWriter() { discard(); }

void ArchiveWriter::discard()
{
    if (m_a) {
        archive_write_free(m_a);
        m_a = nullptr;
    }
}

Result ArchiveWriter::error(const QString &what) const
{
    const char *err = m_a ? archive_error_string(m_a) : nullptr;
    return Result::failure(Status::Failed, what + QStringLiteral(": ")
                           + (err ? QString::fromUtf8(err) : QStringLiteral("libarchive error")));
}

Result ArchiveWriter::open(const QString &path, const FormatInfo &f, const CompressionOptions &o,
                           QStringList &warnings)
{
    m_a = archive_write_new();
    archive_write_set_bytes_in_last_block(m_a, 1);
    const QString comp = f.compressor;
    const int level = mapLevel(comp, o.level);
    const int threads = o.threads > 0 ? o.threads : qMax(1, QThread::idealThreadCount());
    QStringList opts;
    auto levelOpt = [&](const char *module) {
        if (level >= 0)
            opts << QStringLiteral("%1:compression-level=%2").arg(QLatin1String(module)).arg(level);
    };
    int rc = ARCHIVE_OK;
    if (comp == QLatin1String("gzip")) { rc = archive_write_add_filter_gzip(m_a); levelOpt("gzip"); }
    else if (comp == QLatin1String("bzip2")) { rc = archive_write_add_filter_bzip2(m_a); levelOpt("bzip2"); }
    else if (comp == QLatin1String("xz")) {
        rc = archive_write_add_filter_xz(m_a); levelOpt("xz");
        opts << QStringLiteral("xz:threads=%1").arg(threads);
    } else if (comp == QLatin1String("lzma")) { rc = archive_write_add_filter_lzma(m_a); levelOpt("lzma"); }
    else if (comp == QLatin1String("lzip")) { rc = archive_write_add_filter_lzip(m_a); levelOpt("lzip"); }
    else if (comp == QLatin1String("zstd")) {
        rc = archive_write_add_filter_zstd(m_a); levelOpt("zstd");
        opts << QStringLiteral("zstd:threads=%1").arg(threads);
    } else if (comp == QLatin1String("lz4")) { rc = archive_write_add_filter_lz4(m_a); levelOpt("lz4"); }
    else if (comp == QLatin1String("compress")) rc = archive_write_add_filter_compress(m_a);
    else if (comp == QLatin1String("lzop")) rc = archive_write_add_filter_lzop(m_a);
    else if (comp == QLatin1String("lrzip")) { rc = archive_write_add_filter_lrzip(m_a); levelOpt("lrzip"); }
    else if (comp == QLatin1String("brotli") || comp == QLatin1String("bzip3")) {
        const QString prog = compressorProgram(comp);
        if (prog.isEmpty())
            return Result::failure(Status::ToolMissing, QStringLiteral("%1 is not installed.").arg(comp));
        QString cmd = quoted(prog) + QStringLiteral(" -c");
        if (comp == QLatin1String("brotli") && level >= 0)
            cmd += QStringLiteral(" -q %1").arg(level);
        rc = archive_write_add_filter_program(m_a, cmd.toUtf8().constData());
    }
    if (rc < ARCHIVE_WARN)
        return error(QStringLiteral("Cannot set up %1 compression").arg(comp));
    if (comp == QLatin1String("lzop") && o.level >= 0)
        warnings << QStringLiteral("lzop: compression level is not adjustable");

    switch (f.kind) {
    case Kind::Tar: rc = archive_write_set_format_pax_restricted(m_a); break;
    case Kind::Stream: rc = archive_write_set_format_raw(m_a); break;
    case Kind::Cpio: rc = archive_write_set_format_cpio_newc(m_a); break;
    case Kind::Ar: rc = archive_write_set_format_ar_bsd(m_a); break;
    case Kind::Xar: rc = archive_write_set_format_xar(m_a); break;
    case Kind::Warc: rc = archive_write_set_format_warc(m_a); break;
    case Kind::Shar: rc = archive_write_set_format_shar(m_a); break;
    case Kind::Iso:
        rc = archive_write_set_format_iso9660(m_a);
        opts << QStringLiteral("iso9660:rockridge") << QStringLiteral("iso9660:joliet");
        break;
    case Kind::Zip: {
        rc = archive_write_set_format_zip(m_a);
        opts << QStringLiteral("zip:hdrcharset=UTF-8");
        if (!o.method.isEmpty() && o.method != QLatin1String("deflate"))
            warnings << QStringLiteral("ZIP method \"%1\" is not available in libarchive; used Deflate.").arg(o.method);
        if (o.level == 0) opts << QStringLiteral("zip:compression=store");
        else {
            opts << QStringLiteral("zip:compression=deflate");
            if (o.level > 0) opts << QStringLiteral("zip:compression-level=%1").arg(o.level);
        }
        if (!o.password.isEmpty()) {
            const bool zipcrypto = o.encryptionMethod == QLatin1String("zipcrypto");
            opts << QStringLiteral("zip:encryption=") + (zipcrypto ? QStringLiteral("zipcrypt") : QStringLiteral("aes256"));
            archive_write_set_passphrase(m_a, o.password.toUtf8().constData());
        }
        break;
    }
    case Kind::SevenZip: {
        rc = archive_write_set_format_7zip(m_a);
        static const QHash<QString, QString> methods {
            { QStringLiteral("lzma2"), QStringLiteral("lzma2") }, { QStringLiteral("lzma"), QStringLiteral("lzma1") },
            { QStringLiteral("ppmd"), QStringLiteral("ppmd") }, { QStringLiteral("bzip2"), QStringLiteral("bzip2") },
            { QStringLiteral("deflate"), QStringLiteral("deflate") } };
        QString m = o.method.isEmpty() ? QStringLiteral("lzma2") : methods.value(o.method);
        if (m.isEmpty()) {
            warnings << QStringLiteral("7z method \"%1\" is not available in libarchive; used LZMA2.").arg(o.method);
            m = QStringLiteral("lzma2");
        }
        if (o.level == 0) m = QStringLiteral("copy");
        opts << QStringLiteral("7zip:compression=") + m;
        if (o.level > 0) opts << QStringLiteral("7zip:compression-level=%1").arg(o.level);
        break;
    }
    default:
        return Result::failure(Status::Unsupported, QStringLiteral("libarchive cannot write this format."));
    }
    if (rc < ARCHIVE_WARN)
        return error(QStringLiteral("Cannot select archive format"));
    for (const QString &opt : std::as_const(opts))
        archive_write_set_options(m_a, opt.toUtf8().constData());
    if (!o.comment.isEmpty())
        warnings << QStringLiteral("libarchive cannot store an archive comment.");
    if (o.volumeSize > 0)
        warnings << QStringLiteral("libarchive cannot split output into volumes.");
    if (o.encryptHeaders && f.kind == Kind::Zip)
        warnings << QStringLiteral("ZIP cannot encrypt file names.");
    if (archive_write_open_filename(m_a, fsName(path).constData()) < ARCHIVE_WARN)
        return error(QStringLiteral("Cannot create %1").arg(path));
    return {};
}

Result ArchiveWriter::writeFolder(const QString &archivePath)
{
    archive_entry *e = archive_entry_new();
    archive_entry_set_pathname(e, archivePath.toUtf8().constData());
    archive_entry_set_filetype(e, AE_IFDIR);
    archive_entry_set_perm(e, 0755);
    archive_entry_set_size(e, 0);
    archive_entry_set_mtime(e, QDateTime::currentSecsSinceEpoch(), 0);
    const int rc = archive_write_header(m_a, e);
    archive_entry_free(e);
    return rc < ARCHIVE_WARN ? error(QStringLiteral("Cannot add folder %1").arg(archivePath)) : Result();
}

Result ArchiveWriter::writeNode(const Node &n, OperationContext &ctx, qint64 &done, qint64 total,
                                QStringList &warnings)
{
    if (ctx.isCancelled())
        return Result::failure(Status::Cancelled, QStringLiteral("Cancelled"));
    ctx.setCurrentItem(n.arch);
    archive_entry *e = archive_entry_new();
    struct Free { archive_entry *e; ~Free() { archive_entry_free(e); } } guard { e };
    archive_entry_copy_stat(e, &n.st);
    archive_entry_set_pathname(e, n.arch.toUtf8().constData());
    if (!n.synthetic) {
        if (!m_users.contains(n.st.st_uid)) {
            passwd pw, *res = nullptr; char buf[1024];
            m_users[n.st.st_uid] = (::getpwuid_r(n.st.st_uid, &pw, buf, sizeof buf, &res) == 0 && res)
                                       ? QByteArray(pw.pw_name) : QByteArray();
        }
        if (!m_groups.contains(n.st.st_gid)) {
            group gr, *res = nullptr; char buf[1024];
            m_groups[n.st.st_gid] = (::getgrgid_r(n.st.st_gid, &gr, buf, sizeof buf, &res) == 0 && res)
                                        ? QByteArray(gr.gr_name) : QByteArray();
        }
        if (!m_users[n.st.st_uid].isEmpty()) archive_entry_set_uname(e, m_users[n.st.st_uid].constData());
        if (!m_groups[n.st.st_gid].isEmpty()) archive_entry_set_gname(e, m_groups[n.st.st_gid].constData());
    }
    const bool isReg = S_ISREG(n.st.st_mode);
    if (S_ISLNK(n.st.st_mode)) {
        archive_entry_set_symlink(e, n.linkTarget.toUtf8().constData());
        archive_entry_set_size(e, 0);
    } else if (!isReg) {
        archive_entry_set_size(e, 0);
    } else {
        archive_entry_set_nlink(e, 1);
    }
    const int rc = archive_write_header(m_a, e);
    if (rc < ARCHIVE_WARN) {
        if (rc == ARCHIVE_FAILED) {
            warnings << QStringLiteral("%1: %2").arg(n.arch, QString::fromUtf8(archive_error_string(m_a)));
            return {};
        }
        return error(QStringLiteral("Cannot add %1").arg(n.arch));
    }
    if (!isReg || n.st.st_size == 0)
        return {};
    const int fd = ::open(fsName(n.abs).constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        warnings << QStringLiteral("Cannot read %1; stored as zeros").arg(n.abs);
    }
    struct Close { int fd; ~Close() { if (fd >= 0) ::close(fd); } } closer { fd };
    QByteArray buf(kChunk, Qt::Uninitialized);
    qint64 remaining = n.st.st_size;
    bool short_ = false;
    while (remaining > 0) {
        if (ctx.isCancelled())
            return Result::failure(Status::Cancelled, QStringLiteral("Cancelled"));
        const qint64 want = qMin<qint64>(remaining, kChunk);
        ssize_t got = fd >= 0 && !short_ ? ::read(fd, buf.data(), size_t(want)) : 0;
        if (got <= 0) {
            short_ = true;
            memset(buf.data(), 0, size_t(want));
            got = want;
        }
        if (archive_write_data(m_a, buf.constData(), size_t(got)) < 0)
            return error(QStringLiteral("Cannot write %1").arg(n.arch));
        remaining -= got;
        done += got;
        ctx.setBytes(done, total);
    }
    if (short_)
        warnings << QStringLiteral("%1 changed while archiving; padded with zeros").arg(n.arch);
    return {};
}

Result ArchiveWriter::copyEntry(archive_entry *entry, archive *reader, OperationContext &ctx)
{
    int rc = archive_write_header(m_a, entry);
    if (rc < ARCHIVE_WARN)
        return error(QStringLiteral("Cannot write entry"));
    if (archive_entry_filetype(entry) != AE_IFREG || archive_entry_hardlink(entry))
        return {};
    const void *buf; size_t size; la_int64_t offset;
    for (;;) {
        if (ctx.isCancelled())
            return Result::failure(Status::Cancelled, QStringLiteral("Cancelled"));
        rc = archive_read_data_block(reader, &buf, &size, &offset);
        if (rc == ARCHIVE_EOF)
            return {};
        if (rc < ARCHIVE_WARN)
            return mapMessage(QString::fromUtf8(archive_error_string(reader)), false, false, QStringLiteral("Cannot read entry"));
        if (archive_write_data(m_a, buf, size) < 0)
            return error(QStringLiteral("Cannot write entry data"));
    }
}

Result ArchiveWriter::finish()
{
    const int rc = archive_write_close(m_a);
    Result r;
    if (rc < ARCHIVE_WARN)
        r = error(QStringLiteral("Cannot finish archive"));
    discard();
    return r;
}

// ---- create ------------------------------------------------------------------------
Result createArchive(const CreateRequest &req, OperationContext &ctx)
{
    ScopedUtf8Locale locale;
    const FormatInfo f = formatInfo(req.formatId);
    const bool creatable = f.kind != Kind::Unknown && f.kind != Kind::Rar && f.kind != Kind::ReadOnly;
    if (!creatable)
        return Result::failure(Status::Unsupported, QStringLiteral("libarchive cannot create this format."));
    if (!compressorUsable(f.compressor))
        return Result::failure(Status::ToolMissing, QStringLiteral("%1 is not installed.").arg(f.compressor));
    if (!req.options.password.isEmpty() && f.kind != Kind::Zip)
        return Result::failure(Status::Unsupported, QStringLiteral("libarchive cannot encrypt this format."));

    Result result;
    QList<Node> nodes;
    qint64 total = 0;
    ctx.setPhase(QStringLiteral("Compressing"));
    if (Result r = collectNodes(req.items, req.options.storeSymlinks, ctx, nodes, total, result.warnings); !r.ok())
        return r;
    if (f.kind == Kind::Stream) {
        if (nodes.size() != 1 || !S_ISREG(nodes.first().st.st_mode) || req.items.size() != 1)
            return Result::failure(Status::Failed, QStringLiteral(
                "A single-file format holds exactly one regular file; use a tar format for folders or several files."));
    }
    if (f.kind == Kind::Ar) {
        for (const Node &n : std::as_const(nodes))
            if (!S_ISREG(n.st.st_mode) || n.arch.contains(QLatin1Char('/')))
                return Result::failure(Status::Failed, QStringLiteral("ar archives hold only flat regular files."));
    }

    const QString tmp = tempSiblingPath(req.archivePath);
    ArchiveWriter w;
    if (Result r = w.open(tmp, f, req.options, result.warnings); !r.ok()) {
        QFile::remove(tmp);
        return r;
    }
    qint64 done = 0;
    for (const Node &n : std::as_const(nodes)) {
        Result r = n.synthetic ? w.writeFolder(n.arch) : w.writeNode(n, ctx, done, total, result.warnings);
        if (!r.ok()) {
            w.discard();
            QFile::remove(tmp);
            return r;
        }
    }
    if (Result r = w.finish(); !r.ok()) {
        QFile::remove(tmp);
        return r;
    }
    if (!replaceFile(tmp, req.archivePath)) {
        QFile::remove(tmp);
        return Result::failure(Status::Failed, QStringLiteral("Cannot move the new archive to %1").arg(req.archivePath));
    }
    return result;
}

} // namespace qa::la
