// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Internal declarations shared by the libarchive_*.cpp files (not a public API).
#include "../archive_types.h"
#include "../format_registry.h"
#include "../operation_context.h"
#include <QHash>
#include <QSet>
#include <archive.h>
#include <archive_entry.h>
#include <locale.h>
#include <sys/stat.h>

namespace qa::la {

// AGENT-NOTE: libarchive converts header strings through the thread's LC_CTYPE.
// Under the "C" locale non-ASCII names fail to convert, so every operation
// runs with a thread-local UTF-8 locale (uselocale, glibc) when one exists.
class ScopedUtf8Locale {
public:
    ScopedUtf8Locale();
    ~ScopedUtf8Locale();
    ScopedUtf8Locale(const ScopedUtf8Locale &) = delete;
    ScopedUtf8Locale &operator=(const ScopedUtf8Locale &) = delete;
private:
    locale_t m_old = nullptr;
    bool m_active = false;
};

enum class Kind { Unknown, Zip, SevenZip, Rar, Tar, Cpio, Ar, Xar, Warc, Shar, Iso, Stream, ReadOnly };

struct FormatInfo {
    Kind kind = Kind::Unknown;
    QString id;
    QString compressor;     // registry compressor name ("gzip", "brotli", ...) or empty
    bool compound = false;  // tar inside compressor
};

FormatInfo formatInfo(const QString &formatId);
bool compressorUsable(const QString &compressor);
QString compressorProgram(const QString &compressor);   // external program path or empty
Capabilities formatCapabilities(const QString &formatId);
QByteArray fsName(const QString &path);

// ---- reading -------------------------------------------------------------
struct ReadHandle {
    archive *a = nullptr;
    FormatInfo fmt;
    QStringList volumes;
    qint64 totalBytes = 0;
    QString rawName;        // entry name used for single-stream (raw) archives
    bool hasPassword = false;
    ReadHandle() = default;
    ReadHandle(const ReadHandle &) = delete;
    ReadHandle &operator=(const ReadHandle &) = delete;
    ~ReadHandle() { if (a) archive_read_free(a); }
    bool isRaw() const { return a && archive_format(a) == ARCHIVE_FORMAT_RAW; }
};

Result openRead(const ArchiveRef &ref, const QString &password, ReadHandle &h);
// Maps the archive's last error to a Result (rc is the libarchive return code).
Result readError(const ReadHandle &h, const QString &where);
Result mapMessage(const QString &message, bool hasPassword, bool encryptedSeen, const QString &where);
// Normalized entry path; empty when the entry is the archive root ("./").
QString entryPathOf(const ReadHandle &h, archive_entry *e);
ArchiveEntry toArchiveEntry(const ReadHandle &h, archive_entry *e);

Result listArchive(const ArchiveRef &ref, const QString &password, OperationContext &ctx, ArchiveListing &out);
Result extractArchive(const ExtractRequest &req, OperationContext &ctx);
Result testArchive(const ArchiveRef &ref, const QString &password, OperationContext &ctx);

// ---- writing -------------------------------------------------------------
struct Node {
    QString abs;            // source path, empty for synthetic folders
    QString arch;           // path inside the archive
    struct stat st {};
    QString linkTarget;
    bool synthetic = false;
};

Result collectNodes(const QList<SourceItem> &items, bool storeSymlinks, OperationContext &ctx,
                    QList<Node> &nodes, qint64 &totalBytes, QStringList &warnings);

class ArchiveWriter {
public:
    ArchiveWriter() = default;
    ~ArchiveWriter();
    ArchiveWriter(const ArchiveWriter &) = delete;
    ArchiveWriter &operator=(const ArchiveWriter &) = delete;

    Result open(const QString &path, const FormatInfo &f, const CompressionOptions &o, QStringList &warnings);
    Result writeNode(const Node &n, OperationContext &ctx, qint64 &done, qint64 total, QStringList &warnings);
    Result writeFolder(const QString &archivePath);
    // Copies one entry (header already re-pathed) with its data from `reader`.
    Result copyEntry(archive_entry *entry, archive *reader, OperationContext &ctx);
    Result finish();         // flush + close
    void discard();          // free without finishing
private:
    Result error(const QString &what) const;
    archive *m_a = nullptr;
    QHash<uid_t, QByteArray> m_users;
    QHash<gid_t, QByteArray> m_groups;
    friend struct WriterAccess;
};

QString tempSiblingPath(const QString &target);
bool replaceFile(const QString &tmp, const QString &target);   // atomic rename(2)

Result createArchive(const CreateRequest &req, OperationContext &ctx);
Result updateArchive(const UpdateRequest &req, OperationContext &ctx);

} // namespace qa::la
