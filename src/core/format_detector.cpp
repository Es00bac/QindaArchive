// SPDX-License-Identifier: LGPL-3.0-or-later
#include "format_detector.h"
#include "format_registry.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <map>

namespace qa {

namespace {

constexpr qint64 kHeadBytes = 64 * 1024 + 4096;   // covers ISO/UDF descriptors at 32 KiB
constexpr qint64 kTailBytes = 64 * 1024 + 512;  // zip end-of-central-directory may trail a 64 KiB comment
constexpr qint64 kExeScanBytes = 16 * 1024 * 1024; // SFX/installer markers

bool at(const QByteArray &b, qsizetype offset, const char *sig, qsizetype len)
{
    return b.size() >= offset + len && memcmp(b.constData() + offset, sig, size_t(len)) == 0;
}

bool at(const QByteArray &b, qsizetype offset, const char *sig)
{
    return at(b, offset, sig, qsizetype(strlen(sig)));
}

QString lowerName(const QString &fileName) { return QFileInfo(fileName).fileName().toLower(); }

bool hasExt(const QString &fileName, std::initializer_list<const char *> exts)
{
    const QString n = lowerName(fileName);
    for (const char *e : exts)
        if (n.endsWith(QLatin1Char('.') + QLatin1String(e)))
            return true;
    return false;
}

// POSIX/v7 tar header checksum test on a 512-byte block.
bool looksLikeTarHeader(const QByteArray &block)
{
    if (block.size() < 512)
        return false;
    if (at(block, 257, "ustar"))
        return true;
    const auto *p = reinterpret_cast<const unsigned char *>(block.constData());
    if (p[0] == 0)
        return false;
    unsigned sum = 0;
    for (int i = 0; i < 512; ++i)
        sum += (i >= 148 && i < 156) ? ' ' : p[i];
    bool ok = false;
    const unsigned stored = QByteArray(block.constData() + 148, 8).trimmed().replace('\0', "").toUInt(&ok, 8);
    return ok && stored == sum && sum != 8 * ' ';
}

// Decompresses the first block of a compressed stream with libarchive and
// reports whether it is a tar archive.
bool compressedStreamHoldsTar(const QString &path)
{
    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_raw(a);
    bool tar = false;
    if (archive_read_open_filename(a, QFile::encodeName(path).constData(), 64 * 1024) == ARCHIVE_OK) {
        struct archive_entry *entry = nullptr;
        if (archive_read_next_header(a, &entry) == ARCHIVE_OK) {
            QByteArray block(512, '\0');
            qsizetype got = 0;
            while (got < 512) {
                const la_ssize_t n = archive_read_data(a, block.data() + got, size_t(512 - got));
                if (n <= 0)
                    break;
                got += n;
            }
            tar = got == 512 && looksLikeTarHeader(block);
        }
    }
    archive_read_free(a);
    return tar;
}

QString compressorId(const QByteArray &h)
{
    if (at(h, 0, "\x1f\x8b", 2)) return QStringLiteral("gz");
    if (at(h, 0, "BZh") && h.size() > 3 && h[3] >= '1' && h[3] <= '9') return QStringLiteral("bz2");
    if (at(h, 0, "\xfd" "7zXZ\x00", 6)) return QStringLiteral("xz");
    if (at(h, 0, "\x28\xb5\x2f\xfd", 4)) return QStringLiteral("zst");
    if (h.size() >= 4 && (uchar(h[0]) & 0xF0) == 0x50 && at(h, 1, "\x2a\x4d\x18", 3)) return QStringLiteral("zst"); // skippable frame
    if (at(h, 0, "\x04\x22\x4d\x18", 4) || at(h, 0, "\x02\x21\x4c\x18", 4)) return QStringLiteral("lz4");
    if (at(h, 0, "LZIP")) return QStringLiteral("lz");
    if (at(h, 0, "\x1f\x9d", 2)) return QStringLiteral("Z");
    if (at(h, 0, "\x89LZO\x00\r\n\x1a\n", 9)) return QStringLiteral("lzo");
    if (at(h, 0, "LRZI")) return QStringLiteral("lrz");
    if (at(h, 0, "BZ3v1")) return QStringLiteral("bz3");
    // LZMA-alone: properties byte 0x5D and a plausible dictionary, then either
    // a known size or the all-ones "unknown size" marker.
    if (h.size() >= 13 && uchar(h[0]) == 0x5D && h[1] == 0 && h[2] == 0) return QStringLiteral("lzma");
    return {};
}

// A zip central directory at the end of the file: self-extractors on any
// stub (Windows PE, Linux ELF from unzipsfx, shell scripts).
bool tailHasZipDirectory(const QByteArray &tail)
{
    return tail.lastIndexOf(QByteArray("PK\x05\x06", 4)) >= 0;
}

Detection make(const QString &id, const QString &note = {}, bool byContent = true)
{
    Detection d;
    d.formatId = id;
    d.note = note;
    d.byContent = byContent;
    return d;
}

Detection detectExecutable(const QByteArray &scan, const QString &fileName)
{
    // Installer generators first: they also embed archive signatures.
    if (scan.contains("Inno Setup Setup Data") || scan.contains("rDlPtS"))
        return make(QStringLiteral("inno"), QStringLiteral("Inno Setup installer"));
    if (scan.contains("\xef\xbe\xad\xde" "NullsoftInst"))
        return make(QStringLiteral("nsis"), QStringLiteral("NSIS installer"));
    struct Embedded { const char *sig; qsizetype len; const char *id; const char *note; };
    static const Embedded embedded[] = {
        { "7z\xbc\xaf\x27\x1c", 6, "7z", "self-extracting 7z" },
        { "Rar!\x1a\x07\x01\x00", 8, "rar", "self-extracting RAR 5" },
        { "Rar!\x1a\x07\x00", 7, "rar", "self-extracting RAR" },
    };
    for (const Embedded &e : embedded) {
        if (scan.indexOf(QByteArray(e.sig, e.len), 64) > 0) {
            Detection d = make(QString::fromLatin1(e.id), QString::fromLatin1(e.note));
            d.sfx = true;
            return d;
        }
    }
    // A zip SFX keeps its central directory at the end; local headers after the stub.
    const qsizetype pk = scan.indexOf(QByteArray("PK\x03\x04", 4), 1024);
    if (pk > 0 && !hasExt(fileName, { "dll", "sys" })) {
        Detection d = make(QStringLiteral("zip"), QStringLiteral("self-extracting ZIP"));
        d.sfx = true;
        return d;
    }
    if (scan.contains("MSCF\0\0\0\0"))
        return make(QStringLiteral("exe"), QStringLiteral("executable with embedded cabinet"));
    return make(QStringLiteral("exe"));
}

} // namespace

Detection FormatDetector::detectBytes(const QByteArray &h, const QByteArray &tail,
                                      const QString &fileName, qint64 fileSize)
{
    Q_UNUSED(fileSize)
    const QString byExt = FormatRegistry::instance().idForFileName(fileName);

    // --- Archives with leading signatures ------------------------------------
    if (at(h, 0, "7z\xbc\xaf\x27\x1c", 6)) return make(QStringLiteral("7z"));
    if (at(h, 0, "Rar!\x1a\x07\x01\x00", 8)) return make(QStringLiteral("rar"), QStringLiteral("RAR 5"));
    if (at(h, 0, "Rar!\x1a\x07\x00", 7)) return make(QStringLiteral("rar"), QStringLiteral("RAR 4"));
    if (at(h, 0, "RE~^")) return make(QStringLiteral("rar"), QStringLiteral("RAR 1.4"));
    if (at(h, 0, "PK\x03\x04", 4) || at(h, 0, "PK\x05\x06", 4) || at(h, 0, "PK\x07\x08", 4)
        || at(h, 0, "PK00PK", 6))
        return make(QStringLiteral("zip"));
    if (at(h, 0, "!<arch>\n")) {
        if (at(h, 8, "debian-binary"))
            return make(QStringLiteral("deb"));
        return make(QStringLiteral("ar"));
    }
    if (at(h, 0, "\xed\xab\xee\xdb", 4)) return make(QStringLiteral("rpm"));
    if (at(h, 0, "MSCF\0\0\0\0", 8)) return make(QStringLiteral("cab"));
    if (at(h, 0, "ISc(")) return make(QStringLiteral("installshield"));
    if (at(h, 0, "xar!")) return make(QStringLiteral("xar"));
    if (at(h, 0, "MSWIM\0\0\0", 8) || at(h, 0, "WLPWM\0\0\0", 8)) return make(QStringLiteral("wim"));
    if (at(h, 0, "ITSF")) return make(QStringLiteral("chm"));
    if (at(h, 0, "\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", 8))
        return make(hasExt(fileName, { "msi", "msp", "msm" }) ? QStringLiteral("msi") : QStringLiteral("compound"));
    if (at(h, 0, "070701") || at(h, 0, "070702") || at(h, 0, "070707")
        || at(h, 0, "\xc7\x71", 2) || at(h, 0, "\x71\xc7", 2))
        return make(QStringLiteral("cpio"));
    if (h.size() > 7 && h[2] == '-' && h[3] == 'l' && (h[4] == 'h' || h[4] == 'z') && h[6] == '-')
        return make(QStringLiteral("lha"));
    if (at(h, 0, "\x60\xea", 2)) return make(QStringLiteral("arj"));
    if (at(h, 7, "**ACE**")) return make(QStringLiteral("ace"));
    if (at(h, 0, "ZOO ") && at(h, 20, "\xdc\xa7\xc4\xfd", 4)) return make(QStringLiteral("zoo"));
    if (at(h, 0, "7kSt") || at(h, 0, "zPQ")) return make(QStringLiteral("zpaq"));
    if (at(h, 0, "SIT!") || at(h, 0, "StuffIt (c)1997") || at(h, 0, "StuffIt!")) return make(QStringLiteral("sit"));
    if (at(h, 0, "ALZ\x01", 4)) return make(QStringLiteral("alz"));
    if (h.startsWith("(This file must be converted with BinHex")) return make(QStringLiteral("binhex"));
    if (at(h, 0, "WARC/")) return make(QStringLiteral("warc"));
    if (at(h, 0, "hsqs") || at(h, 0, "sqsh")) return make(QStringLiteral("squashfs"));
    if (at(h, 0, "\x45\x3d\xcd\x28", 4) || at(h, 0, "\x28\xcd\x3d\x45", 4)) return make(QStringLiteral("cramfs"));
    if (at(h, 0, "QFI\xfb", 4)) return make(QStringLiteral("qcow2"));
    if (at(h, 0, "vhdxfile")) return make(QStringLiteral("vhdx"));
    if (at(h, 0, "KDMV") || at(h, 0, "# Disk DescriptorFile")) return make(QStringLiteral("vmdk"));
    if (at(h, 64, "\x7f\x10\xda\xbe", 4)) return make(QStringLiteral("vdi"));
    if (at(h, 0, "conectix")) return make(QStringLiteral("vhd"));
    if (at(h, 0, "\x3a\xff\x26\xed", 4)) return make(QStringLiteral("img"), QStringLiteral("Android sparse image"));

    // --- Executables -----------------------------------------------------------
    if (at(h, 0, "\x7f" "ELF", 4)) {
        if (at(h, 8, "AI\x02", 3)) return make(QStringLiteral("appimage"), QStringLiteral("AppImage type 2"));
        if (at(h, 8, "AI\x01", 3)) return make(QStringLiteral("appimage"), QStringLiteral("AppImage type 1 (ISO)"));
        if (tailHasZipDirectory(tail)) {
            Detection d = make(QStringLiteral("zip"), QStringLiteral("self-extracting ZIP"));
            d.sfx = true;
            return d;
        }
        return Detection {};
    }
    if (at(h, 0, "MZ")) {
        Detection d = detectExecutable(h, fileName);
        if (d.formatId == QLatin1String("exe") && tailHasZipDirectory(tail)) {
            d = make(QStringLiteral("zip"), QStringLiteral("self-extracting ZIP"));
            d.sfx = true;
        }
        return d;
    }

    // --- Images with signatures at fixed offsets ------------------------------
    if (at(h, 0x8001, "CD001") || at(h, 0x8801, "CD001") || at(h, 0x9001, "CD001"))
        return make(QStringLiteral("iso"));
    if (at(h, 0x8001, "BEA01") || at(h, 0x8001, "NSR02") || at(h, 0x8001, "NSR03"))
        return make(QStringLiteral("udf"));
    if (at(h, 1080, "\x53\xef", 2) && h.size() > 1100) return make(QStringLiteral("ext"));
    if (at(h, 3, "NTFS    ")) return make(QStringLiteral("ntfs"));
    if (at(h, 1024, "H+") || at(h, 1024, "HX") || at(h, 1024, "BD")) {
        if (at(h, 1024, "H+\x00\x04", 4) || at(h, 1024, "HX\x00\x05", 4) || at(h, 1024, "BD"))
            return make(QStringLiteral("hfs"));
    }
    if (at(h, 32, "NXSB")) return make(QStringLiteral("apfs"));
    if (at(h, 512, "EFI PART")) return make(QStringLiteral("gpt"));
    if (at(h, 510, "\x55\xaa", 2)) {
        if (at(h, 54, "FAT1") || at(h, 82, "FAT32"))
            return make(QStringLiteral("fat"));
        if (hasExt(fileName, { "img", "mbr", "bin", "raw" }))
            return make(QStringLiteral("mbr"));
    }

    // --- Trailers -------------------------------------------------------------
    if (tail.size() >= 512 && at(tail, tail.size() - 512, "koly")) return make(QStringLiteral("dmg"));
    if (tail.size() >= 512 && at(tail, tail.size() - 512, "conectix")) return make(QStringLiteral("vhd"));
    if (h.startsWith("#!") && tailHasZipDirectory(tail)) {
        Detection d = make(QStringLiteral("zip"), QStringLiteral("self-extracting ZIP"));
        d.sfx = true;
        return d;
    }

    // --- Plain tar ---------------------------------------------------------------
    if (looksLikeTarHeader(h.left(512)))
        return make(QStringLiteral("tar"));

    // --- Compressed streams (tar.X decided by the caller with a peek) ---------
    const QString comp = compressorId(h);
    if (!comp.isEmpty()) {
        // Without the file we trust the extension for tar-vs-stream.
        if (byExt == QStringLiteral("tar.") + comp)
            return make(byExt);
        return make(comp);
    }

    // --- Text encodings ---------------------------------------------------------
    if (h.startsWith("begin ") || h.startsWith("begin-base64 "))
        return make(QStringLiteral("uu"));

    // --- Signature-less: extension only ----------------------------------------
    if (!byExt.isEmpty()) {
        const FormatSpec *spec = FormatRegistry::instance().byId(byExt);
        // Only formats that truly lack magic numbers are trusted by name.
        static const QStringList nameOnly {
            QStringLiteral("br"), QStringLiteral("tar.br"), QStringLiteral("arc"), QStringLiteral("cpt"),
            QStringLiteral("lzx"), QStringLiteral("shar"), QStringLiteral("img"), QStringLiteral("sit")
        };
        if (spec && nameOnly.contains(byExt))
            return make(byExt, {}, false);
        // Unknown content but a recognised extension: let engines auto-detect.
        Detection d = make(byExt, QStringLiteral("detected by extension"), false);
        return d;
    }
    return Detection {};
}

Detection FormatDetector::detect(const QString &path)
{
    const QStringList volumes = discoverVolumes(path);
    const QString first = volumes.isEmpty() ? path : volumes.first();
    QFile file(first);
    if (!file.open(QIODevice::ReadOnly)) {
        Detection d;
        d.volumes = volumes;
        return d;
    }
    const qint64 size = file.size();
    QByteArray head = file.read(kHeadBytes);
    QByteArray tail;
    if (size > kTailBytes && file.seek(size - kTailBytes))
        tail = file.read(kTailBytes);
    else if (head.size() == size)
        tail = head;   // small file: the head is the whole file
    if (head.startsWith("MZ")) {
        file.seek(0);
        head = file.read(kExeScanBytes);
    }
    file.close();

    Detection d = detectBytes(head, tail, first, size);
    // Compressed stream: peek inside to tell "tar.X" from a single file.
    const FormatSpec *spec = FormatRegistry::instance().byId(d.formatId);
    if (d.byContent && spec && spec->kind == FormatKind::Compressed && spec->singleFile
        && d.formatId != QLatin1String("uu")) {
        if (compressedStreamHoldsTar(first))
            d.formatId = QStringLiteral("tar.") + d.formatId;
    }
    // Brotli has no magic: trust ".tar.br" vs ".br".
    d.volumes = volumes;
    return d;
}

QStringList FormatDetector::discoverVolumes(const QString &path)
{
    const QFileInfo info(path);
    const QDir dir = info.absoluteDir();
    const QString name = info.fileName();
    const QStringList siblings = dir.entryList(QDir::Files | QDir::Hidden, QDir::Name);
    auto collect = [&](const QRegularExpression &re, int numberGroup) {
        std::map<qlonglong, QString> parts;
        for (const QString &s : siblings) {
            const auto m = re.match(s);
            if (m.hasMatch())
                parts[m.captured(numberGroup).toLongLong()] = dir.absoluteFilePath(s);
        }
        QStringList out;
        for (const auto &p : parts)
            out << p.second;
        return out;
    };

    // name.part01.rar
    static const QRegularExpression partRar(QStringLiteral("^(.*)\\.part(\\d+)\\.rar$"), QRegularExpression::CaseInsensitiveOption);
    if (auto m = partRar.match(name); m.hasMatch()) {
        const QRegularExpression re(QStringLiteral("^%1\\.part(\\d+)\\.rar$").arg(QRegularExpression::escape(m.captured(1))),
                                    QRegularExpression::CaseInsensitiveOption);
        const QStringList parts = collect(re, 1);
        if (parts.size() > 1)
            return parts;
        return { info.absoluteFilePath() };
    }
    // name.ext.001
    static const QRegularExpression numbered(QStringLiteral("^(.*)\\.(\\d{3,})$"));
    if (auto m = numbered.match(name); m.hasMatch()) {
        const QRegularExpression re(QStringLiteral("^%1\\.(\\d{3,})$").arg(QRegularExpression::escape(m.captured(1))));
        const QStringList parts = collect(re, 1);
        if (!parts.isEmpty())
            return parts;
    }
    // name.rar + name.r00 / name.zip + name.z01 (also when opening a .rNN/.zNN)
    static const QRegularExpression oldStyle(QStringLiteral("^(.*)\\.(rar|zip|[r-z]\\d{2})$"), QRegularExpression::CaseInsensitiveOption);
    if (auto m = oldStyle.match(name); m.hasMatch()) {
        const QString stem = m.captured(1);
        const QString ext = m.captured(2).toLower();
        const bool zip = ext == QLatin1String("zip") || ext.startsWith(QLatin1Char('z'));
        const QString headName = stem + (zip ? QStringLiteral(".zip") : QStringLiteral(".rar"));
        QString headPath;
        for (const QString &s : siblings)
            if (s.compare(headName, Qt::CaseInsensitive) == 0)
                headPath = dir.absoluteFilePath(s);
        const QRegularExpression re(QStringLiteral("^%1\\.%2(\\d{2})$").arg(QRegularExpression::escape(stem),
                                                                          zip ? QStringLiteral("z") : QStringLiteral("[r-z]")),
                                    QRegularExpression::CaseInsensitiveOption);
        QStringList rest;
        // r00..r99 then s00..: sort by letter then number.
        std::map<QString, QString> ordered;
        for (const QString &s : siblings)
            if (re.match(s).hasMatch())
                ordered[s.right(3).toLower()] = dir.absoluteFilePath(s);
        for (const auto &p : ordered)
            rest << p.second;
        if (!rest.isEmpty()) {
            QStringList all;
            if (!headPath.isEmpty())
                all << headPath;
            all += rest;
            return all;
        }
    }
    return { info.absoluteFilePath() };
}

} // namespace qa
