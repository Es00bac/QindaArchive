// SPDX-License-Identifier: LGPL-3.0-or-later
// Probing of the 7-Zip binary and the per-format capability table.
#include "sevenzip_internal.h"
#include <QMutex>
#include <QRegularExpression>

namespace qa::sz {

namespace {

ToolInfo probeTool()
{
    ToolInfo info;
    info.program = findProgram({ QStringLiteral("7zz"), QStringLiteral("7z"), QStringLiteral("7za") });
    if (info.program.isEmpty())
        return info;
    OperationContext ctx;
    ProcessSpec spec;
    spec.program = info.program;
    spec.args = { QStringLiteral("i") };
    spec.timeoutMs = 20000;
    const ProcessResult r = runProcess(spec, ctx);
    if (!r.started || r.exitCode != 0)
        return info;
    info.available = true;
    enum { None, Formats, Codecs } section = None;
    static const QRegularExpression banner(QStringLiteral("7-Zip[^\\d\\n]*(\\d+(?:\\.\\d+)+)"));
    const QString text = QString::fromUtf8(r.stdoutData);
    const auto bm = banner.match(text);
    if (bm.hasMatch())
        info.version = bm.captured(1);
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line == QLatin1String("Formats:")) { section = Formats; continue; }
        if (line == QLatin1String("Codecs:")) { section = Codecs; continue; }
        if (line.endsWith(QLatin1Char(':')) && !line.contains(QLatin1Char(' '))) { section = None; continue; }
        const QStringList tok = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (section == Formats && tok.size() >= 2) {
            // "<flags> <Name> <extensions...>"
            info.formats.insert(tok.at(1).toLower());
        } else if (section == Codecs && tok.size() >= 2) {
            const QString name = tok.last().toLower();
            if (name.startsWith(QLatin1String("rar")))
                info.rarCodec = true;
            if (name.contains(QLatin1String("zstd")) || name.contains(QLatin1String("zstandard")))
                info.zstdCodec = true;
        }
    }
    return info;
}

struct FormatEntry {
    const char *id;
    const char *types;   // comma separated lower-case 7-Zip format names; any one present is enough
    bool password;       // ReadPassword
};

// Registry format id -> 7-Zip handlers. tar.* compounds are not listed on
// purpose: 7-Zip needs two passes for them, other engines own them.
const FormatEntry kFormats[] = {
    { "zip", "zip", true }, { "7z", "7z", true }, { "rar", "rar,rar5", false }, { "tar", "tar", false },
    { "gz", "gzip", false }, { "bz2", "bzip2", false }, { "xz", "xz", false }, { "lzma", "lzma", false },
    { "zst", "zstd", false }, { "Z", "z", false }, { "cpio", "cpio", false }, { "ar", "ar", false },
    { "deb", "ar", false }, { "rpm", "rpm", false }, { "xar", "xar", false }, { "cab", "cab", false },
    { "msi", "compound", false }, { "compound", "compound", false }, { "exe", "pe,7z,zip,rar,cab", false },
    { "nsis", "nsis", false }, { "wim", "wim", false }, { "chm", "chm", false }, { "arj", "arj", false },
    { "lha", "lzh", false }, { "iso", "iso", false }, { "udf", "udf", false }, { "dmg", "dmg", false },
    { "squashfs", "squashfs", false }, { "cramfs", "cramfs", false }, { "vhd", "vhd", false },
    { "vhdx", "vhdx", false }, { "vmdk", "vmdk", false }, { "vdi", "vdi", false }, { "qcow2", "qcow", false },
    { "ext", "ext", false }, { "fat", "fat", false }, { "ntfs", "ntfs", false }, { "hfs", "hfs", false },
    { "apfs", "apfs", false }, { "gpt", "gpt", false }, { "mbr", "mbr", false }, { "img", "iso,fat,ntfs,ext", false },
    // AGENT-NOTE: AppImage (ELF + appended squashfs) is not opened by 7-Zip's
    // SquashFS handler (no offset scan), so "appimage" is deliberately absent.
};

const FormatEntry *findFormat(const QString &id)
{
    for (const FormatEntry &f : kFormats)
        if (id == QLatin1String(f.id))
            return &f;
    return nullptr;
}

} // namespace

const ToolInfo &toolInfo()
{
    static const ToolInfo info = probeTool();
    return info;
}

QString writeTypeFor(const QString &id)
{
    static const QHash<QString, QString> types {
        { QStringLiteral("7z"), QStringLiteral("7z") }, { QStringLiteral("zip"), QStringLiteral("zip") },
        { QStringLiteral("tar"), QStringLiteral("tar") }, { QStringLiteral("wim"), QStringLiteral("wim") },
        { QStringLiteral("gz"), QStringLiteral("gzip") }, { QStringLiteral("bz2"), QStringLiteral("bzip2") },
        { QStringLiteral("xz"), QStringLiteral("xz") },
    };
    return types.value(id);
}

bool isSingleStream(const QString &id)
{
    return id == QLatin1String("gz") || id == QLatin1String("bz2") || id == QLatin1String("xz");
}

bool isUpdatableType(const QString &t)
{
    const QString l = t.toLower();
    return l == QLatin1String("7z") || l == QLatin1String("zip") || l == QLatin1String("tar")
        || l == QLatin1String("wim");
}

Capabilities capabilitiesFor(const QString &formatId)
{
    const ToolInfo &tool = toolInfo();
    const FormatEntry *f = findFormat(formatId);
    if (!tool.available || !f)
        return Capability::None;
    bool present = false;
    for (const QString &t : QString::fromLatin1(f->types).split(QLatin1Char(',')))
        present = present || tool.formats.contains(t);
    if (!present)
        return Capability::None;
    Capabilities caps = Capability::List | Capability::Extract | Capability::Test;
    if (f->password)
        caps |= Capability::ReadPassword;
    if (formatId == QLatin1String("rar")) {
        // AGENT-NOTE: 7zz built with USE=-rar lists RAR but cannot decode it.
        if (!tool.rarCodec)
            return Capability::List;
        caps |= Capability::ReadPassword;
    }
    if (formatId == QLatin1String("zst") && !tool.zstdCodec)
        return Capability::None;
    if (formatId == QLatin1String("exe") || formatId == QLatin1String("nsis"))
        caps.setFlag(Capability::ReadPassword, false);
    if (formatId == QLatin1String("7z"))
        caps |= Capability::Create | Capability::Add | Capability::Delete | Capability::Rename
              | Capability::Encrypt | Capability::EncryptHeaders | Capability::Volumes | Capability::Solid;
    else if (formatId == QLatin1String("zip"))
        caps |= Capability::Create | Capability::Add | Capability::Delete | Capability::Rename
              | Capability::Encrypt | Capability::Volumes;
    else if (formatId == QLatin1String("tar") || formatId == QLatin1String("wim"))
        caps |= Capability::Create | Capability::Add | Capability::Delete | Capability::Rename
              | Capability::Volumes;
    else if (isSingleStream(formatId))
        caps |= Capability::Create;
    return caps;
}

} // namespace qa::sz
