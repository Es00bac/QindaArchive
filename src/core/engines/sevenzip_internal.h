// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Shared declarations of the 7-Zip engine (sevenzip_*.cpp). Not a public API.
#include "../archive_types.h"
#include "../operation_context.h"
#include "../process_runner.h"
#include <QSet>
#include <QStringList>
#include <memory>

class QTemporaryDir;

namespace qa::sz {

// ---- tool probing (sevenzip_probe.cpp) ------------------------------------
struct ToolInfo {
    bool available = false;
    QString program, version;
    QSet<QString> formats;     // lower-case 7-Zip format names ("zip", "rar5", "compound")
    bool rarCodec = false;     // Rar1/2/3/5 decoder present (extract/test of RAR possible)
    bool zstdCodec = false;
};
const ToolInfo &toolInfo();                       // runs `7zz i` once
Capabilities capabilitiesFor(const QString &formatId);
QString writeTypeFor(const QString &formatId);    // 7-Zip -t type when formatId can be created ("7z", "gzip"), else ""
bool isSingleStream(const QString &formatId);     // gz / bz2 / xz: exactly one regular file
bool isUpdatableType(const QString &sevenZipType);// 7z zip tar wim

// ---- running (sevenzip_parse.cpp) ------------------------------------------
struct RunOutput {
    ProcessResult proc;
    QStringList diag;          // non-progress output lines (bounded)
    QStringList tail;          // last lines of any output
    QString stdoutText;        // only when RunOptions::captureStdout
    QString details() const { return tail.join(QLatin1Char('\n')); }
};
struct RunOptions {
    QString cwd;
    QByteArray stdinData;
    bool captureStdout = false;
    bool progress = true;      // feed "NN%" / "- path" lines to the context
};
RunOutput runSevenZip(const QStringList &args, const RunOptions &opt, OperationContext &ctx);

// Read-side password switches: a real password goes through stdin (never on
// the command line); none gives a dummy that cannot succeed.
void readPasswordArgs(const QString &password, QStringList &args, RunOptions &opt);

// Maps a finished run to a Result (Ok + warnings for exit code 1).
Result finishRun(const RunOutput &out, const QString &password);

// ---- listing (sevenzip_parse.cpp) -----------------------------------------
// Parses `7zz l -slt` output. Returns false when no archive header was found.
// fallbackName names an entry the tool lists without Path (xz, bz2).
bool parseListing(const QString &text, ArchiveListing &out, const QString &fallbackName = {});
// Mode bits and DOS flags from "A -rw-r--r--" style strings.
void applyAttributes(ArchiveEntry &entry, const QString &attr);
QString dummyPassword();

// ---- adding files (sevenzip_args.cpp) ---------------------------------------
// Where `7zz a` must run and which names to hand it. Direct mode runs inside
// the common parent of the sources; staging mode builds a mirror directory
// (hard links, else copies) so archive paths with folder prefixes work.
struct AddPlan {
    QString cwd;
    QStringList names;                      // relative to cwd
    std::unique_ptr<QTemporaryDir> stage;   // alive until the run is finished
    Result error;                           // not ok when planning failed
    AddPlan();
    ~AddPlan();
};
std::unique_ptr<AddPlan> planAdds(const QList<SourceItem> &items, const QStringList &emptyFolders,
                                  const QString &stageParent, OperationContext &ctx);
// Compression switches for `a` (type = 7z, zip, tar, ...). Appends to warnings.
QStringList compressionArgs(const QString &type, const CompressionOptions &o, QStringList &warnings);
// Renames "<tmp>.001..." to "<target>.001...". Returns false on failure.
bool renameVolumes(const QString &tmpBase, const QString &target);
void removeVolumes(const QString &tmpBase);
QString tempSibling(const QString &target);

// List an archive (sevenzip_engine.cpp); used by update to learn the archive's state.
Result listArchive(const ArchiveRef &archive, const QString &password, OperationContext &ctx,
                   ArchiveListing &out);

// ---- operations (sevenzip_create.cpp / sevenzip_update.cpp) ----------------
Result createArchive(const CreateRequest &request, OperationContext &ctx);
Result updateArchive(const UpdateRequest &request, OperationContext &ctx);

} // namespace qa::sz
