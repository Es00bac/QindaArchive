// SPDX-License-Identifier: LGPL-3.0-or-later
// Parsers of the squashfs engine: unsquashfs listing and the AppImage payload offset.
// AGENT-NOTE: `unsquashfs -lln` prefixes every path with the extraction dir name
// ("squashfs-root" by default); the parser strips it. -UTC and -full-precision give
// stable second-resolution UTC times.
#include "special_common.h"
#include "special_parsers.h"
#include <QFile>
#include <QTimeZone>

namespace qa::special {
namespace {

quint32 modeFrom(const QString &type, const QString &perms)
{
    quint32 mode = 0;
    for (int i = 0; i < 9; ++i)
        if (perms.at(i) != QLatin1Char('-'))
            mode |= 1u << (8 - i);
    if (perms.at(2) == QLatin1Char('s') || perms.at(2) == QLatin1Char('S')) mode |= 04000;
    if (perms.at(5) == QLatin1Char('s') || perms.at(5) == QLatin1Char('S')) mode |= 02000;
    if (perms.at(8) == QLatin1Char('t') || perms.at(8) == QLatin1Char('T')) mode |= 01000;
    switch (type.at(0).toLatin1()) {
    case 'd': mode |= 0040000; break;
    case 'l': mode |= 0120000; break;
    case 'c': mode |= 0020000; break;
    case 'b': mode |= 0060000; break;
    case 'p': mode |= 0010000; break;
    case 's': mode |= 0140000; break;
    default: mode |= 0100000; break;
    }
    return mode;
}

} // namespace

QList<ArchiveEntry> parseSquashfsListing(const QString &text, const QString &rootPrefix)
{
    static const QRegularExpression re(QStringLiteral(
        "^([-dlcbps])([-rwxsStT]{9})\\s+(\\S+)/(\\S+)\\s+(\\d+(?:,\\s*\\d+)?)\\s+(\\d{4}-\\d\\d-\\d\\d \\d\\d:\\d\\d(?::\\d\\d)?)\\s(.*)$"));
    QList<ArchiveEntry> entries;
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const QRegularExpressionMatch m = re.match(line);
        if (!m.hasMatch())
            continue;
        QString name = m.captured(7);
        const QString type = m.captured(1);
        ArchiveEntry e;
        if (type == QLatin1String("l")) {
            const int arrow = name.indexOf(QStringLiteral(" -> "));
            if (arrow > 0) {
                e.linkTarget = name.mid(arrow + 4);
                name = name.left(arrow);
            }
            e.isSymlink = true;
        }
        if (name == rootPrefix)
            continue;
        if (name.startsWith(rootPrefix + QLatin1Char('/')))
            name = name.mid(rootPrefix.size() + 1);
        e.path = safeEntryPath(name);
        if (e.path.isEmpty())
            continue;
        e.isDir = type == QLatin1String("d");
        e.mode = modeFrom(type, m.captured(2));
        e.user = m.captured(3);
        e.group = m.captured(4);
        e.size = type == QLatin1String("-") ? m.captured(5).toLongLong() : 0;
        const QString ts = m.captured(6);
        QDateTime t = QDateTime::fromString(ts, ts.size() > 16 ? QStringLiteral("yyyy-MM-dd HH:mm:ss") : QStringLiteral("yyyy-MM-dd HH:mm"));
        t.setTimeZone(QTimeZone::UTC);
        e.modified = t;
        entries << e;
    }
    return entries;
}

qint64 appImageOffset(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return -1;
    const QByteArray h = f.read(64);
    if (h.size() < 52 || h.left(4) != QByteArray("\x7f" "ELF", 4))
        return -1;
    const bool is64 = h.at(4) == 2;
    const bool little = h.at(5) == 1;
    auto rd = [&](int off, int bytes) {
        quint64 v = 0;
        for (int i = 0; i < bytes; ++i) {
            const quint8 b = quint8(h.at(off + (little ? i : bytes - 1 - i)));
            v |= quint64(b) << (8 * i);
        }
        return v;
    };
    if (is64 && h.size() < 64)
        return -1;
    const quint64 shoff = is64 ? rd(0x28, 8) : rd(0x20, 4);
    const quint64 shentsize = is64 ? rd(0x3A, 2) : rd(0x2E, 2);
    const quint64 shnum = is64 ? rd(0x3C, 2) : rd(0x30, 2);
    const qint64 start = qint64(shoff + shentsize * shnum);
    // AGENT-NOTE: verify the squashfs magic ("hsqs", version 4) at the computed end; if the ELF
    // tail has padding, scan forward a little (and finally the whole file) for the magic.
    auto isSquash = [&](qint64 pos) {
        if (!f.seek(pos))
            return false;
        const QByteArray sb = f.read(32);
        return sb.size() == 32 && sb.left(4) == QByteArray("hsqs") && quint8(sb.at(28)) == 4 && sb.at(29) == 0;
    };
    if (start > 0 && isSquash(start))
        return start;
    for (qint64 pos = qMax<qint64>(start, 0); pos < f.size(); ) {
        if (!f.seek(pos))
            break;
        const QByteArray chunk = f.read(1 << 20);
        if (chunk.isEmpty())
            break;
        for (qsizetype i = chunk.indexOf("hsqs"); i >= 0; i = chunk.indexOf("hsqs", i + 1))
            if (isSquash(pos + i))
                return pos + i;
        pos += chunk.size() - 3;
    }
    return -1;
}

} // namespace qa::special
