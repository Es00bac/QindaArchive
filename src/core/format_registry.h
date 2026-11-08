// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// The static catalogue of every format QindaArchive knows by name: ids,
// extensions, MIME types, creation options and the engine preference order.
// What actually works at runtime is the intersection of this table with the
// capabilities each available engine reports (EngineRegistry).
// AGENT-CONTRACT: format ids are stable strings used by engines'
// capabilities(), the detector, settings and the UI. Never rename one.
#include <QList>
#include <QString>
#include <QStringList>

namespace qa {

enum class FormatKind {
    Archive,      // many entries (zip, 7z, tar, rar, ...)
    Compressed,   // one compressed stream (gz, xz, zst, ...) -> one entry
    DiskImage,    // file-system or disk images (iso, dmg, vhd, squashfs, ...)
    Installer,    // installers and executables (msi, exe, nsis, inno, ...)
    Package,      // OS packages (deb, rpm)
};

struct MethodSpec {
    QString id;      // "lzma2"
    QString label;   // "LZMA2"
};

struct FormatSpec {
    QString id;                  // "zip", "7z", "tar.gz", "gz"
    QString name;                // "ZIP"
    QString description;         // one line
    FormatKind kind = FormatKind::Archive;
    QStringList extensions;      // lowercase without dot; compound first ("tar.gz", "tgz")
    QStringList mimeTypes;
    QString compressor;          // for tar.* and single-file streams: "gzip", "xz", ...
    bool tarCompound = false;    // tar inside `compressor`
    bool singleFile = false;     // a Compressed stream holds exactly one file
    QList<MethodSpec> methods;   // create-dialog choices, first = default
    bool hasLevels = false;      // compression level slider is meaningful
    int defaultLevel = -1;
    QStringList readEngines;     // engine ids, preferred first (list/extract/test)
    QStringList writeEngines;    // engine ids, preferred first (create/update)
    bool showInCreate = false;   // offered in the New Archive format list
    bool registerMime = true;    // advertise in the .desktop MimeType list
};

class FormatRegistry {
public:
    static const FormatRegistry &instance();

    const QList<FormatSpec> &formats() const { return m_formats; }
    const FormatSpec *byId(const QString &id) const;

    // Best format id for a file name by extension (handles compound
    // extensions such as ".tar.gz" and volumes such as ".7z.001",
    // ".part01.rar", ".r00", ".z01"). Empty when nothing matches.
    QString idForFileName(const QString &fileName) const;

    // Strip the format's extension from a file name ("photos.tar.gz" ->
    // "photos"); used for "extract to subfolder" and single-file outputs.
    QString baseName(const QString &fileName) const;

    // Preferred extension (first entry of extensions) with leading dot.
    QString defaultSuffix(const QString &id) const;

    QStringList allMimeTypes() const;  // for the .desktop file and dialogs

private:
    FormatRegistry();
    QList<FormatSpec> m_formats;
};

QString formatKindName(FormatKind kind);

} // namespace qa
