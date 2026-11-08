// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Content-first format detection. Signatures win over extensions, because
// mislabelled downloads ("file.zip" that is really a RAR) are common; the
// extension only breaks ties (zip-based documents, signature-less streams
// such as Brotli) and picks between sub-kinds.
#include <QString>
#include <QStringList>

namespace qa {

struct Detection {
    QString formatId;          // registry id, empty if unknown
    QString note;              // e.g. "RAR 5", "self-extracting 7z", "Inno Setup 6"
    bool byContent = false;    // true when a signature matched
    bool sfx = false;          // archive embedded in an executable (opened read-only)
    QStringList volumes;       // all volumes of a multi-volume set, first = opened path
};

class FormatDetector {
public:
    static Detection detect(const QString &path);
    // Detection from bytes only (tests): head = first bytes of the file,
    // tail = last bytes (dmg/vhd footers), fileName for extension hints.
    static Detection detectBytes(const QByteArray &head, const QByteArray &tail,
                                 const QString &fileName, qint64 fileSize);
    // Finds the sibling volumes of a multi-volume archive in its directory
    // (".7z.001…", ".part1.rar…", ".rar + .r00…", ".zip + .z01…", ".001…").
    // Returns just {path} for single-volume archives. The first element is the
    // volume to open (part1 / .001 / the .rar or .zip carrying the directory).
    static QStringList discoverVolumes(const QString &path);
};

} // namespace qa
