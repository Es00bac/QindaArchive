// SPDX-License-Identifier: LGPL-3.0-or-later
#include "format_registry.h"
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

namespace qa {

namespace {

using M = MethodSpec;

FormatSpec archive(const QString &id, const QString &name, const QString &description,
                   const QStringList &ext, const QStringList &mime,
                   const QStringList &read, const QStringList &write = {})
{
    FormatSpec f;
    f.id = id; f.name = name; f.description = description;
    f.kind = FormatKind::Archive;
    f.extensions = ext; f.mimeTypes = mime;
    f.readEngines = read; f.writeEngines = write;
    f.showInCreate = !write.isEmpty();
    return f;
}

FormatSpec withKind(FormatSpec f, FormatKind kind) { f.kind = kind; return f; }
FormatSpec noMime(FormatSpec f) { f.registerMime = false; return f; }
FormatSpec hidden(FormatSpec f) { f.showInCreate = false; return f; }
FormatSpec levels(FormatSpec f, int def, const QList<MethodSpec> &methods = {})
{
    f.hasLevels = true; f.defaultLevel = def; f.methods = methods; return f;
}

// A compressor gives two formats: "tar.<x>" and the bare stream "<x>".
void addCompressor(QList<FormatSpec> &out, const QString &streamId, const QString &compressor,
                   const QString &label, const QStringList &tarExt, const QStringList &tarMime,
                   const QStringList &streamExt, const QStringList &streamMime,
                   int defaultLevel, bool levelsMeaningful = true,
                   const QStringList &extraStreamReaders = {})
{
    FormatSpec tar;
    tar.id = QStringLiteral("tar.") + streamId;
    tar.name = QStringLiteral("Tar + ") + label;
    tar.description = QStringLiteral("Tar archive compressed with %1").arg(label);
    tar.kind = FormatKind::Archive;
    tar.extensions = tarExt; tar.mimeTypes = tarMime;
    tar.compressor = compressor; tar.tarCompound = true;
    tar.readEngines = { QStringLiteral("libarchive"), QStringLiteral("unar") };
    tar.writeEngines = { QStringLiteral("libarchive") };
    tar.showInCreate = true;
    tar.hasLevels = levelsMeaningful; tar.defaultLevel = defaultLevel;
    out << tar;

    FormatSpec s;
    s.id = streamId;
    s.name = label;
    s.description = QStringLiteral("Single file compressed with %1").arg(label);
    s.kind = FormatKind::Compressed;
    s.extensions = streamExt; s.mimeTypes = streamMime;
    s.compressor = compressor; s.singleFile = true;
    s.readEngines = QStringList { QStringLiteral("libarchive") } + extraStreamReaders;
    s.writeEngines = { QStringLiteral("libarchive") };
    s.showInCreate = true;
    s.hasLevels = levelsMeaningful; s.defaultLevel = defaultLevel;
    out << s;
}

QList<FormatSpec> buildTable()
{
    const QString la = QStringLiteral("libarchive"), sz = QStringLiteral("7zip"),
                  rar = QStringLiteral("rar"), unar = QStringLiteral("unar");
    QList<FormatSpec> t;

    // --- General purpose archives -------------------------------------------
    t << levels(archive("zip", "ZIP", "The universal archive; opens everywhere",
                        { "zip", "zipx", "jar", "war", "ear", "aar", "apk", "aab", "xapk", "xpi", "ipa",
                          "appx", "msix", "crx", "whl", "nupkg", "vsix", "kmz", "cbz", "epub", "z01" },
                        { "application/zip", "application/x-zip-compressed", "application/x-zip",
                          "application/java-archive", "application/x-java-archive",
                          "application/vnd.android.package-archive", "application/x-xpinstall",
                          "application/vnd.comicbook+zip", "application/x-cbz", "application/msix" },
                        { la, sz, unar }, { sz, la }),
                5, { M { "deflate", "Deflate" }, M { "deflate64", "Deflate64" }, M { "bzip2", "BZip2" },
                     M { "lzma", "LZMA" }, M { "ppmd", "PPMd" } });
    t << levels(archive("7z", "7z", "Highest ratio, strong AES-256 encryption",
                        { "7z", "cb7" }, { "application/x-7z-compressed", "application/x-cb7" },
                        { sz, la, unar }, { sz, la }),
                5, { M { "lzma2", "LZMA2" }, M { "lzma", "LZMA" }, M { "ppmd", "PPMd" },
                     M { "bzip2", "BZip2" }, M { "deflate", "Deflate" } });
    t << levels(archive("rar", "RAR", "WinRAR archive (creating needs the rar program)",
                        { "rar", "cbr", "r00", "rev" },
                        { "application/vnd.rar", "application/x-rar", "application/x-rar-compressed",
                          "application/vnd.comicbook-rar", "application/x-cbr" },
                        { rar, sz, la, unar }, { rar }),
                3, { M { "rar5", "RAR 5" } });   // rar 7.x can no longer write RAR 4
    t << archive("tar", "Tar", "Uncompressed tape archive; keeps Unix permissions",
                 { "tar", "cbt", "ova", "gem" }, { "application/x-tar", "application/x-ustar", "application/x-cbt" },
                 { la, sz, unar }, { la, sz });

    // --- Compressors (tar.X and bare X) --------------------------------------
    addCompressor(t, "gz", "gzip", "gzip", { "tar.gz", "tgz", "tpz" }, { "application/x-compressed-tar" },
                  { "gz", "gzip" }, { "application/gzip", "application/x-gzip" }, 6, true, { sz, unar });
    addCompressor(t, "bz2", "bzip2", "bzip2", { "tar.bz2", "tbz2", "tbz", "tb2" },
                  { "application/x-bzip2-compressed-tar", "application/x-bzip-compressed-tar", "application/x-bzip1-compressed-tar" },
                  { "bz2", "bz", "bzip2" }, { "application/x-bzip2", "application/x-bzip", "application/x-bzip1" }, 9, true, { sz, unar });
    addCompressor(t, "xz", "xz", "XZ", { "tar.xz", "txz" }, { "application/x-xz-compressed-tar" },
                  { "xz" }, { "application/x-xz" }, 6, true, { sz, unar });
    addCompressor(t, "zst", "zstd", "Zstandard", { "tar.zst", "tzst", "tar.zstd" }, { "application/x-zstd-compressed-tar" },
                  { "zst", "zstd" }, { "application/zstd", "application/x-zstd" }, 3, true, { sz });
    addCompressor(t, "lz4", "lz4", "LZ4", { "tar.lz4" }, { "application/x-lz4-compressed-tar" },
                  { "lz4" }, { "application/x-lz4" }, 1);
    addCompressor(t, "lzma", "lzma", "LZMA", { "tar.lzma", "tlz" }, { "application/x-lzma-compressed-tar" },
                  { "lzma" }, { "application/x-lzma" }, 6, true, { sz });
    addCompressor(t, "lz", "lzip", "lzip", { "tar.lz" }, { "application/x-lzip-compressed-tar" },
                  { "lz" }, { "application/x-lzip" }, 6);
    addCompressor(t, "lzo", "lzop", "lzop", { "tar.lzo", "tzo" }, { "application/x-tzo" },
                  { "lzo" }, { "application/x-lzop" }, 3);
    addCompressor(t, "Z", "compress", "Unix compress", { "tar.z", "taz" }, { "application/x-tarz" },
                  { "z" }, { "application/x-compress" }, -1, false, { sz, unar });
    addCompressor(t, "br", "brotli", "Brotli", { "tar.br" }, {}, { "br" }, { "application/x-brotli" }, 9);
    addCompressor(t, "lrz", "lrzip", "lrzip", { "tar.lrz", "tlrz" }, { "application/x-lrzip-compressed-tar" },
                  { "lrz" }, { "application/x-lrzip" }, 7);
    addCompressor(t, "bz3", "bzip3", "bzip3", { "tar.bz3" }, { "application/x-bzip3-compressed-tar" },
                  { "bz3" }, { "application/x-bzip3" }, -1, false);

    // --- Unix archives and packages ------------------------------------------
    t << archive("cpio", "cpio", "Unix cpio archive (initramfs, RPM payloads)",
                 { "cpio" }, { "application/x-cpio", "application/x-bcpio", "application/x-sv4cpio", "application/x-sv4crc" },
                 { la, sz }, { la });
    t << archive("ar", "ar", "Unix ar archive (static libraries)",
                 { "a", "ar", "lib" }, { "application/x-archive" }, { la, sz }, { la });
    t << withKind(archive("deb", "Debian package", "Debian/Ubuntu software package",
                          { "deb", "udeb", "ddeb" }, { "application/vnd.debian.binary-package", "application/x-deb" },
                          { la, sz }), FormatKind::Package);
    t << withKind(archive("rpm", "RPM package", "Red Hat / Fedora / SUSE software package",
                          { "rpm", "srpm" }, { "application/x-rpm", "application/x-source-rpm", "application/x-redhat-package-manager" },
                          { la, sz }), FormatKind::Package);
    t << archive("xar", "XAR", "eXtensible ARchive (macOS installer packages)",
                 { "xar", "pkg", "xip" }, { "application/x-xar" }, { la, sz }, { la });
    t << archive("warc", "WARC", "Web archive (ISO 28500)", { "warc" }, { "application/warc" }, { la }, { la });
    t << noMime(archive("shar", "Shell archive", "Self-extracting shell script (create only)",
                        { "shar" }, { "application/x-shar" }, {}, { la }));

    // --- Windows and DOS formats ---------------------------------------------
    t << levels(archive("cab", "Cabinet", "Microsoft Cabinet (.cab)",
                        { "cab" }, { "application/vnd.ms-cab-compressed" },
                        { la, sz, QStringLiteral("cabextract"), unar }, { QStringLiteral("gcab") }),
                -1, { M { "mszip", "MSZIP" }, M { "none", "Store" } });
    t << withKind(archive("msi", "Windows Installer", "MSI/MSP/MSM installer database",
                          { "msi", "msp", "msm" }, { "application/x-msi", "application/x-ole-storage" },
                          { sz }), FormatKind::Installer);
    t << noMime(withKind(archive("compound", "OLE compound file", "Microsoft compound document storage",
                                 { "doc", "xls", "ppt", "msg", "aaf" }, {}, { sz }), FormatKind::Installer));
    // AGENT-NOTE: no MIME registration for .exe — QindaArchive must not
    // offer itself as a handler for every Windows program.
    t << noMime(withKind(archive("exe", "Windows executable", "Self-extracting archives, PE resources, installers",
                          { "exe", "dll", "sys", "sfx" },
                          { "application/vnd.microsoft.portable-executable", "application/x-msdownload",
                            "application/x-ms-dos-executable" },
                          { sz, rar, la, unar }), FormatKind::Installer));
    {
        FormatSpec f = withKind(archive("nsis", "NSIS installer", "Nullsoft Scriptable Install System package",
                                        { "exe" }, {}, { sz }), FormatKind::Installer);
        t << noMime(f);
    }
    {
        FormatSpec f = withKind(archive("inno", "Inno Setup installer", "Inno Setup installer executable",
                                        { "exe" }, {}, { QStringLiteral("innoextract"), sz }), FormatKind::Installer);
        t << noMime(f);
    }
    t << noMime(withKind(archive("installshield", "InstallShield cabinet", "InstallShield data1.cab/.hdr set",
                                 { "cab", "hdr" }, {}, { QStringLiteral("unshield") }), FormatKind::Installer));
    t << levels(archive("wim", "WIM", "Windows Imaging Format (install.wim, .esd)",
                        { "wim", "swm", "esd", "ppkg" }, { "application/x-ms-wim" }, { sz }, { sz }),
                5, { M { "lzx", "LZX" }, M { "xpress", "XPRESS" } });
    t << archive("chm", "CHM", "Compiled HTML Help", { "chm", "chi", "chq", "chw" },
                 { "application/vnd.ms-htmlhelp", "application/x-chm" }, { sz, unar });
    t << levels(archive("arj", "ARJ", "Classic DOS archiver", { "arj" }, { "application/x-arj" },
                        { sz, QStringLiteral("arj"), unar }, { QStringLiteral("arj") }), 1);
    t << levels(archive("lha", "LHA / LZH", "Classic Japanese/Amiga archiver", { "lzh", "lha" },
                        { "application/x-lha", "application/x-lzh-compressed", "application/x-lhz" },
                        { la, sz, QStringLiteral("lha"), unar }, { QStringLiteral("lha") }),
                -1, { M { "lh5", "-lh5-" }, M { "lh6", "-lh6-" }, M { "lh7", "-lh7-" } });
    t << hidden(archive("ace", "ACE", "WinACE archive (extract only)", { "ace" }, { "application/x-ace" },
                        { QStringLiteral("unace"), unar }));
    t << archive("zoo", "Zoo", "Classic Zoo archiver", { "zoo" }, { "application/x-zoo" },
                 { QStringLiteral("zoo"), unar }, { QStringLiteral("zoo") });
    t << levels(archive("zpaq", "ZPAQ", "Journaling, deduplicating archiver with extreme ratios",
                        { "zpaq" }, { "application/x-zpaq" }, { QStringLiteral("zpaq") }, { QStringLiteral("zpaq") }),
                1, { M { "1", "Method 1 (fast)" }, M { "2", "Method 2" }, M { "3", "Method 3" },
                     M { "4", "Method 4" }, M { "5", "Method 5 (max)" } });

    // --- Mac and legacy exotics (The Unarchiver) -----------------------------
    t << archive("sit", "StuffIt", "Classic Mac StuffIt archive", { "sit", "sitx", "sea" },
                 { "application/x-stuffit", "application/x-stuffitx", "application/x-sit" }, { unar });
    t << archive("arc", "ARC", "SEA ARC / PAK (DOS)", { "arc", "ark", "pak" }, { "application/x-arc" }, { unar, sz });
    t << archive("alz", "ALZip", "ESTsoft ALZip", { "alz", "egg" }, { "application/x-alz" }, { unar });
    t << noMime(archive("cpt", "Compact Pro", "Classic Mac Compact Pro", { "cpt" }, {}, { unar }));
    t << noMime(archive("lzx", "Amiga LZX", "Amiga LZX archive", { "lzx" }, {}, { unar }));
    t << noMime(archive("binhex", "BinHex", "Mac BinHex 4.0 encoded file", { "hqx" }, { "application/mac-binhex40" }, { unar }));
    t << noMime(withKind(archive("uu", "uuencode", "uuencoded file", { "uue", "uu" }, { "text/x-uuencode" }, { la, unar }),
                         FormatKind::Compressed));

    // --- Disk and file-system images ----------------------------------------
    t << withKind(archive("iso", "ISO 9660 image", "CD/DVD/USB image",
                          { "iso", "iso9660" }, { "application/vnd.efi.iso", "application/x-cd-image", "application/x-iso9660-image" },
                          { la, sz, unar }, { la }), FormatKind::DiskImage);
    t << noMime(withKind(archive("udf", "UDF image", "Universal Disk Format image", { "udf" }, {}, { sz }), FormatKind::DiskImage));
    t << withKind(archive("dmg", "Apple disk image", "macOS .dmg", { "dmg" }, { "application/x-apple-diskimage" }, { sz }),
                  FormatKind::DiskImage);
    t << withKind(levels(archive("squashfs", "SquashFS", "Compressed read-only Linux file system (snaps, live media)",
                                 { "squashfs", "sfs", "sqsh", "snap", "sqfs" }, { "application/vnd.squashfs", "application/x-squashfs" },
                                 { sz, QStringLiteral("squashfs") }, { QStringLiteral("squashfs") }),
                         -1, { M { "xz", "XZ" }, M { "zstd", "Zstandard" }, M { "gzip", "gzip" },
                               M { "lz4", "LZ4" }, M { "lzo", "LZO" }, M { "lzma", "LZMA" } }),
                  FormatKind::DiskImage);
    t << withKind(archive("appimage", "AppImage", "Portable Linux application bundle",
                          { "appimage" }, { "application/vnd.appimage", "application/x-iso9660-appimage" },
                          { QStringLiteral("squashfs"), sz }), FormatKind::Installer);
    t << noMime(withKind(archive("cramfs", "CramFS", "Compressed ROM file system", { "cramfs" }, {}, { sz }), FormatKind::DiskImage));
    const struct { const char *id, *name, *desc, *ext, *mime; } images[] = {
        { "vhd", "VHD", "Virtual PC / Hyper-V disk", "vhd", "application/x-vhd-disk" },
        { "vhdx", "VHDX", "Hyper-V disk", "vhdx", "application/x-vhdx-disk" },
        { "vmdk", "VMDK", "VMware disk", "vmdk", "application/x-vmdk-disk" },
        { "vdi", "VDI", "VirtualBox disk", "vdi", "application/x-vdi-disk" },
        { "qcow2", "QCOW2", "QEMU disk", "qcow2", "application/x-qemu-disk" },
        { "ext", "ext2/3/4 image", "Linux ext file system", "ext4", "" },
        { "fat", "FAT image", "FAT12/16/32 file system", "fat", "" },
        { "ntfs", "NTFS image", "NTFS file system", "ntfs", "" },
        { "hfs", "HFS+ image", "Apple HFS/HFS+ file system", "hfs", "" },
        { "apfs", "APFS image", "Apple File System", "apfs", "" },
        { "gpt", "GPT disk", "GUID partition table disk image", "gpt", "" },
        { "mbr", "MBR disk", "Master boot record disk image", "mbr", "" },
        { "img", "Disk image", "Raw or sparse disk image", "img", "" },
    };
    for (const auto &im : images) {
        QStringList mime;
        if (*im.mime)
            mime << QString::fromLatin1(im.mime);
        QStringList ext { QString::fromLatin1(im.ext) };
        if (QLatin1String(im.id) == QLatin1String("ext"))
            ext << QStringLiteral("ext2") << QStringLiteral("ext3");
        if (QLatin1String(im.id) == QLatin1String("qcow2"))
            ext << QStringLiteral("qcow");
        if (QLatin1String(im.id) == QLatin1String("img"))
            ext << QStringLiteral("simg");
        t << noMime(withKind(archive(QString::fromLatin1(im.id), QString::fromLatin1(im.name),
                                     QString::fromLatin1(im.desc), ext, mime, { sz }),
                             FormatKind::DiskImage));
    }
    return t;
}

QString lower(const QString &s) { return s.toLower(); }

} // namespace

const FormatRegistry &FormatRegistry::instance()
{
    static const FormatRegistry registry;
    return registry;
}

FormatRegistry::FormatRegistry()
    : m_formats(buildTable())
{
}

const FormatSpec *FormatRegistry::byId(const QString &id) const
{
    for (const FormatSpec &f : m_formats)
        if (f.id == id)
            return &f;
    return nullptr;
}

QString FormatRegistry::idForFileName(const QString &fileName) const
{
    QString name = lower(QFileInfo(fileName).fileName());
    // Multi-volume suffixes: name.7z.001 / name.zip.001 / name.tar.gz.001 / name.part01.rar
    static const QRegularExpression numbered(QStringLiteral("^(.+)\\.(\\d{3})$"));
    const auto m = numbered.match(name);
    if (m.hasMatch()) {
        const QString inner = idForFileName(m.captured(1));
        return inner.isEmpty() ? QString() : inner;
    }
    static const QRegularExpression rarPart(QStringLiteral("^(.+)\\.part\\d+\\.rar$"));
    if (rarPart.match(name).hasMatch())
        return QStringLiteral("rar");
    static const QRegularExpression rarOld(QStringLiteral("^(.+)\\.[r-z]\\d{2}$"));
    const auto ro = rarOld.match(name);
    if (ro.hasMatch()) {
        if (name.endsWith(QLatin1String(".z01")) || name.at(name.size() - 3) == QLatin1Char('z'))
            return QStringLiteral("zip");
        return QStringLiteral("rar");
    }
    // Longest matching extension wins ("tar.gz" before "gz").
    QString best;
    int bestLen = 0;
    for (const FormatSpec &f : m_formats) {
        // Installer sub-kinds detected by content only.
        if (f.id == QLatin1String("nsis") || f.id == QLatin1String("inno")
            || f.id == QLatin1String("installshield") || f.id == QLatin1String("compound"))
            continue;
        for (const QString &ext : f.extensions) {
            if (ext.size() + 1 > bestLen && name.endsWith(QLatin1Char('.') + ext)
                && name.size() > ext.size() + 1) {
                best = f.id;
                bestLen = ext.size() + 1;
            }
        }
    }
    return best;
}

QString FormatRegistry::baseName(const QString &fileName) const
{
    QString name = QFileInfo(fileName).fileName();
    QString lowerName = lower(name);
    // Strip volume markers first.
    static const QRegularExpression partRar(QStringLiteral("\\.part\\d+\\.rar$"), QRegularExpression::CaseInsensitiveOption);
    auto pm = partRar.match(name);
    if (pm.hasMatch())
        return name.left(pm.capturedStart());
    static const QRegularExpression numbered(QStringLiteral("\\.\\d{3}$"));
    auto nm = numbered.match(name);
    if (nm.hasMatch()) {
        name = name.left(nm.capturedStart());
        lowerName = lower(name);
    }
    int bestLen = 0;
    for (const FormatSpec &f : m_formats)
        for (const QString &ext : f.extensions)
            if (ext.size() + 1 > bestLen && lowerName.endsWith(QLatin1Char('.') + ext)
                && lowerName.size() > ext.size() + 1)
                bestLen = ext.size() + 1;
    if (bestLen > 0)
        return name.left(name.size() - bestLen);
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    return dot > 0 ? name.left(dot) : name;
}

QString FormatRegistry::defaultSuffix(const QString &id) const
{
    const FormatSpec *f = byId(id);
    if (!f || f->extensions.isEmpty())
        return {};
    if (id == QLatin1String("Z"))
        return QStringLiteral(".Z");
    if (id == QLatin1String("tar.Z"))
        return QStringLiteral(".tar.Z");
    return QLatin1Char('.') + f->extensions.first();
}

QStringList FormatRegistry::allMimeTypes() const
{
    QStringList out;
    QSet<QString> seen;
    for (const FormatSpec &f : m_formats) {
        if (!f.registerMime)
            continue;
        for (const QString &m : f.mimeTypes)
            if (!seen.contains(m)) {
                seen.insert(m);
                out << m;
            }
    }
    return out;
}

QString formatKindName(FormatKind kind)
{
    switch (kind) {
    case FormatKind::Archive: return QStringLiteral("Archive");
    case FormatKind::Compressed: return QStringLiteral("Compressed file");
    case FormatKind::DiskImage: return QStringLiteral("Disk image");
    case FormatKind::Installer: return QStringLiteral("Installer / executable");
    case FormatKind::Package: return QStringLiteral("Software package");
    }
    return {};
}

} // namespace qa
