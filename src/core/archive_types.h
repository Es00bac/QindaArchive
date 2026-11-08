// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Plain value types shared by every engine, the service layer and the UI.
// AGENT-CONTRACT: engines (src/core/engines/*) fill these; ArchiveService and
// the app (src/app/*) only read them. Paths inside an archive are always
// '/'-separated, relative, without a leading "./" or "/" and without a
// trailing '/' (normalizeEntryPath() in path_safety.h produces that form).
#include <QDateTime>
#include <QFlags>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVariantMap>

namespace qa {

enum class Status {
    Ok,
    Cancelled,
    PasswordRequired,   // nothing can be done without a password (encrypted headers or data)
    WrongPassword,      // a password was given and the tool rejected it
    Unsupported,        // this engine cannot do this for this archive/format — try the next engine
    ToolMissing,        // the engine's external program is not installed
    NotFound,           // the archive (or a requested entry) does not exist
    Corrupt,            // data/CRC/header error
    Failed,             // anything else; message explains
};

QString statusName(Status s);

struct Result {
    Status status = Status::Ok;
    QString message;          // one human sentence, no trailing newline
    QStringList warnings;     // non-fatal problems ("3 files skipped: unsupported method")
    QString details;          // raw tool output tail for an expandable "Details" box
    bool ok() const { return status == Status::Ok; }
    static Result success() { return {}; }
    static Result failure(Status s, const QString &message, const QString &details = {})
    {
        Result r; r.status = s; r.message = message; r.details = details; return r;
    }
};

// One entry of an archive listing.
struct ArchiveEntry {
    QString path;              // normalized, e.g. "docs/readme.txt"
    bool isDir = false;
    bool isSymlink = false;
    bool isHardlink = false;
    QString linkTarget;        // symlink/hardlink target as stored
    qint64 size = -1;          // uncompressed bytes, -1 unknown
    qint64 packedSize = -1;    // compressed bytes, -1 unknown (solid blocks: -1 or block share)
    QDateTime modified;        // invalid if unknown
    quint32 mode = 0;          // POSIX st_mode bits incl. type (0 = unknown)
    QString attributes;        // DOS/Windows attribute string as the tool shows it ("A", "D", "RHS"), optional
    QString user, group;       // owner names if stored
    bool encrypted = false;
    QString method;            // compression method as the tool names it ("Deflate", "LZMA2:24")
    QString crc;               // hex CRC32 (or other checksum the tool shows), empty if unknown
    QString comment;           // per-entry comment (zip)
    int index = -1;            // tool's own index, if it has one (unar -i, 7z)
};

// Facts about the archive as a whole.
struct ArchiveInfo {
    QString formatId;          // registry id, e.g. "zip", "tar.gz", "7z"
    QString formatName;        // name the engine reports ("ZIP", "7z", "GNU tar + gzip")
    QString engineId;          // engine that produced the listing
    bool encryptedEntries = false;  // at least one entry is encrypted
    bool encryptedHeaders = false;  // listing itself needed a password
    bool solid = false;
    bool multiVolume = false;
    bool isSfx = false;        // self-extracting executable wrapper
    bool hasRecoveryRecord = false;
    QString comment;           // archive comment
    QString method;            // summary of methods used
    QStringList volumes;       // all volume paths, first is the one opened
    qint64 physicalSize = -1;  // archive bytes on disk (sum of volumes)
    QVariantMap extra;         // engine-specific key/value facts shown in Properties
};

struct ArchiveListing {
    ArchiveInfo info;
    QList<ArchiveEntry> entries;  // directories may be missing; the UI synthesizes parents
};

// What an engine can do for one format.
enum class Capability : quint32 {
    None = 0,
    List = 1 << 0,
    Extract = 1 << 1,
    Test = 1 << 2,
    Create = 1 << 3,        // write a new archive
    Add = 1 << 4,           // add/replace entries in an existing archive
    Delete = 1 << 5,
    Rename = 1 << 6,        // rename/move entries inside the archive
    Encrypt = 1 << 7,       // create/add with a password (data encryption)
    EncryptHeaders = 1 << 8,// hide file names too
    Volumes = 1 << 9,       // create split/multi-volume archives
    Comment = 1 << 10,      // set archive comment
    Solid = 1 << 11,        // solid option is meaningful
    ReadPassword = 1 << 12, // can open/extract password protected archives
};
Q_DECLARE_FLAGS(Capabilities, Capability)
Q_DECLARE_OPERATORS_FOR_FLAGS(Capabilities)

// Compression options for Create/Add. Every field is optional; engines map
// what they support and ignore the rest (recording a warning when the user
// explicitly asked for something they cannot honour).
struct CompressionOptions {
    int level = -1;            // 0 store … 9 ultra, -1 format default
    QString method;            // format-specific method id from FormatSpec::methods ("lzma2", "deflate", "zstd")
    bool solid = true;
    int threads = 0;           // 0 = all cores
    QString password;          // empty = no encryption
    bool encryptHeaders = false;
    QString encryptionMethod;  // "aes256" (default) or "zipcrypto"
    qint64 volumeSize = 0;     // bytes per volume, 0 = single file
    QString comment;
    bool storeSymlinks = true; // store symlinks as links (not their targets)
};

// One file-system source placed into an archive. When sourcePath is a
// directory its whole tree goes under archivePath (recursively).
struct SourceItem {
    QString sourcePath;        // absolute
    QString archivePath;       // normalized path inside the archive (usually the basename)
};

struct ArchiveRef {
    QString path;              // absolute path of the (first volume of the) archive
    QString formatId;          // detected registry id ("" = unknown, engine may auto-detect)
};

struct ExtractRequest {
    ArchiveRef archive;
    QString destination;       // EMPTY directory the engine extracts into (ArchiveService stages)
    QStringList entries;       // exact entry paths to extract; empty = everything.
                               // ArchiveService expands folders to every descendant entry
                               // AND passes the folder entries themselves.
    QString password;
    bool preservePermissions = true;
    bool preserveTimes = true;
};

struct CreateRequest {
    QString archivePath;       // absolute output path (must not exist yet; service handles replace)
    QString formatId;          // registry id
    QList<SourceItem> items;
    CompressionOptions options;
};

// Modify an existing archive in place. ArchiveService only calls this when
// capabilities() covers every non-empty list. Order applied: deletes, renames,
// newFolders, adds.
struct UpdateRequest {
    ArchiveRef archive;
    QString password;          // password of the existing archive (also used for added data)
    QStringList deletes;       // entry paths; a folder deletes its whole subtree
    QList<QPair<QString, QString>> renames;  // from -> to (folder renames move the subtree)
    QStringList newFolders;    // empty folders to create
    QList<SourceItem> adds;    // replace entries with the same path
    CompressionOptions options;
};

// Engine availability as shown in Tools ▸ Backends.
struct EngineStatus {
    bool available = false;
    QString version;           // tool/library version string
    QStringList programs;      // resolved program paths in use
    QString missingHint;       // e.g. "Install app-arch/unrar"
    QString notes;             // limitations worth telling the user
};

} // namespace qa
