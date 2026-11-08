// SPDX-License-Identifier: LGPL-3.0-or-later
#include "legacy_internal.h"
#include "../path_safety.h"
#include <QDate>
#include <QRegularExpression>
#include <sys/stat.h>

namespace qa::legacy {

namespace {

int monthNumber(const QString &abbr)
{
    static const QStringList months { "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec" };
    return int(months.indexOf(abbr.toLower().left(3))) + 1;
}

int fullYear(int yy)
{
    if (yy >= 100) return yy;
    return yy < 80 ? 2000 + yy : 1900 + yy;
}

QStringList splitLines(const QString &text)
{
    QStringList lines = text.split(QLatin1Char('\n'));
    for (QString &l : lines)
        if (l.endsWith(QLatin1Char('\r'))) l.chop(1);
    return lines;
}

} // namespace

ParsedList parseZooListing(const QString &text)
{
    ParsedList out;
    static const QRegularExpression full(QStringLiteral(
        "^\\s*(\\d+)\\s+(\\d+)%\\s+(\\d+)\\s+(\\d{1,2}) (\\w{3}) (\\d{2,4})\\s+(\\d{1,2}):(\\d{2}):(\\d{2})"
        "\\s+([0-9a-f]{4})\\s+([0-7]{3,4})\\s+(.+)$"));
    static const QRegularExpression crcOnly(QStringLiteral(
        "^\\s*(\\d+)\\s+(\\d+)%\\s+(\\d+)\\s+(\\d{1,2}) (\\w{3}) (\\d{2,4})\\s+(\\d{1,2}):(\\d{2}):(\\d{2})"
        "\\s+([0-9a-f]{4})\\s+(.+)$"));
    static const QRegularExpression plain(QStringLiteral(
        "^\\s*(\\d+)\\s+(\\d+)%\\s+(\\d+)\\s+(\\d{1,2}) (\\w{3}) (\\d{2,4})\\s+(\\d{1,2}):(\\d{2}):(\\d{2})\\s+(.+)$"));
    for (const QString &line : splitLines(text)) {
        if (line.startsWith(QLatin1String("Length")))
            out.sawHeader = true;
        QRegularExpressionMatch m = full.match(line);
        int variant = 2;
        if (!m.hasMatch()) { m = crcOnly.match(line); variant = 1; }
        if (!m.hasMatch()) { m = plain.match(line); variant = 0; }
        if (!m.hasMatch())
            continue;
        ArchiveEntry e;
        e.size = m.captured(1).toLongLong();
        e.packedSize = m.captured(3).toLongLong();
        e.modified = QDateTime(QDate(fullYear(m.captured(6).toInt()), monthNumber(m.captured(5)), m.captured(4).toInt()),
                               QTime(m.captured(7).toInt(), m.captured(8).toInt(), m.captured(9).toInt()));
        int g = 10;
        if (variant >= 1) e.crc = m.captured(g++).toUpper();
        if (variant == 2) e.mode = S_IFREG | quint32(m.captured(g++).toUInt(nullptr, 8) & 07777);
        e.path = normalizeEntryPath(m.captured(g));
        e.method = m.captured(2).toInt() == 0 ? QStringLiteral("Stored") : QStringLiteral("LZH");
        if (!e.path.isEmpty())
            out.entries.append(e);
    }
    return out;
}

// AGENT-NOTE: no .ace file exists on this machine and ACE cannot be created, so this parser was
// written from the format strings in /usr/bin/unace 2.5
// ("%2d.%2d.%2d_%2d:%2d %c%c%s %s %4d%% %c%s" and the header
// "  Date    Time     Packed      Size  Ratio  File") and has only been run against
// hand-written sample text. A leading '*' before the packed size is read as "encrypted".
ParsedList parseUnaceListing(const QString &text)
{
    ParsedList out;
    static const QRegularExpression row(QStringLiteral(
        "^\\s*(\\d{1,2})\\.(\\d{1,2})\\.(\\d{2,4})[ _](\\d{1,2}):(\\d{2})\\s+([*+?!]?)\\s*(\\d+)\\s+(\\d+)\\s+(\\d+)%\\s*[*+?!]?\\s*(.+)$"));
    for (const QString &line : splitLines(text)) {
        if (line.contains(QLatin1String("Date")) && line.contains(QLatin1String("Ratio")))
            out.sawHeader = true;
        const auto m = row.match(line);
        if (!m.hasMatch())
            continue;
        ArchiveEntry e;
        e.modified = QDateTime(QDate(fullYear(m.captured(3).toInt()), m.captured(2).toInt(), m.captured(1).toInt()),
                               QTime(m.captured(4).toInt(), m.captured(5).toInt()));
        e.encrypted = !m.captured(6).isEmpty() && m.captured(6) != QLatin1String("+");
        e.packedSize = m.captured(7).toLongLong();
        e.size = m.captured(8).toLongLong();
        QString name = m.captured(10).trimmed();
        name.replace(QLatin1Char('\\'), QLatin1Char('/'));   // ACE stores DOS separators
        e.path = normalizeEntryPath(name);
        e.method = QStringLiteral("ACE");
        if (e.encrypted) out.encrypted = true;
        if (!e.path.isEmpty())
            out.entries.append(e);
    }
    return out;
}

ParsedList parseCabextractListing(const QString &text)
{
    ParsedList out;
    static const QRegularExpression row(QStringLiteral(
        "^\\s*(\\d+)\\s+\\|\\s+(\\d{2})\\.(\\d{2})\\.(\\d{4})\\s+(\\d{2}):(\\d{2}):(\\d{2})\\s+\\|\\s(.+)$"));
    for (const QString &line : splitLines(text)) {
        if (line.contains(QLatin1String("File size")))
            out.sawHeader = true;
        const auto m = row.match(line);
        if (!m.hasMatch())
            continue;
        ArchiveEntry e;
        e.size = m.captured(1).toLongLong();
        // AGENT-NOTE: CAB stores a zone-less local time; cabextract prints it as stored.
        e.modified = QDateTime(QDate(m.captured(4).toInt(), m.captured(3).toInt(), m.captured(2).toInt()),
                               QTime(m.captured(5).toInt(), m.captured(6).toInt(), m.captured(7).toInt()));
        QString name = m.captured(8);
        name.replace(QLatin1Char('\\'), QLatin1Char('/'));
        e.path = normalizeEntryPath(name);
        if (!e.path.isEmpty())
            out.entries.append(e);
    }
    out.sawHeader = out.sawHeader || !out.entries.isEmpty();
    return out;
}

ParsedList parseGcabListing(const QString &text, QStringList *rawNames)
{
    ParsedList out;
    static const QRegularExpression row(QStringLiteral(
        "^(.+) (\\d+) (\\d{4}-\\d{2}-\\d{2}) (\\d{2}:\\d{2}:\\d{2}) 0x([0-9A-Fa-f]+)$"));
    for (const QString &line : splitLines(text)) {
        const auto m = row.match(line);
        if (!m.hasMatch())
            continue;
        ArchiveEntry e;
        QString raw = m.captured(1);
        e.size = m.captured(2).toLongLong();
        e.modified = QDateTime::fromString(m.captured(3) + QLatin1Char(' ') + m.captured(4),
                                           QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        const uint attr = m.captured(5).toUInt(nullptr, 16);
        QString a;
        if (attr & 0x01) a += QLatin1Char('R');
        if (attr & 0x02) a += QLatin1Char('H');
        if (attr & 0x04) a += QLatin1Char('S');
        if (attr & 0x20) a += QLatin1Char('A');
        e.attributes = a;
        QString name = raw;
        name.replace(QLatin1Char('\\'), QLatin1Char('/'));
        e.path = normalizeEntryPath(name);
        if (e.path.isEmpty())
            continue;
        if (rawNames) rawNames->append(raw);
        out.entries.append(e);
    }
    out.sawHeader = true;
    return out;
}

Result mapZooOutput(int exitCode, const QString &output, const QString &details)
{
    // AGENT-NOTE: zoo 2.1 built for 64-bit prints "WARNING: Archive header failed consistency
    // check" on every read-only command (and exits 1) but still works. When it tries to MODIFY an
    // existing archive the same check is FATAL, so this engine never edits in place: it
    // extracts, edits the tree and creates a fresh archive with a single "zoo a".
    const QString low = output.toLower();
    if (low.contains(QLatin1String("could not open")))
        return Result::failure(Status::NotFound, QStringLiteral("The archive could not be opened."), details);
    if (low.contains(QLatin1String("invalid or corrupted archive")))
        return Result::failure(Status::Unsupported, QStringLiteral("Not a Zoo archive."), details);
    if (low.contains(QLatin1String("no files matched")))
        return Result::failure(Status::NotFound, QStringLiteral("No matching entries in the archive."), details);
    if (low.contains(QLatin1String("chain structure is corrupted")) || low.contains(QLatin1String("bad crc"))
        || low.contains(QLatin1String("crc error")) || low.contains(QLatin1String("insufficient disk space"))
        || low.contains(QLatin1String("corrupt")))
        return Result::failure(Status::Corrupt, QStringLiteral("The archive is damaged."), details);
    if (low.contains(QLatin1String("error:")) || low.contains(QLatin1String("fatal:")))
        return Result::failure(Status::Failed, QStringLiteral("zoo reported an error."), details);
    Q_UNUSED(exitCode)
    return Result::success();
}

Result mapUnaceOutput(int exitCode, const QString &output, bool passwordGiven, const QString &details)
{
    const QString low = output.toLower();
    if (low.contains(QLatin1String("crc check error")) || low.contains(QLatin1String("got crc")))
        return Result::failure(passwordGiven ? Status::WrongPassword : Status::Corrupt,
                               passwordGiven ? QStringLiteral("Wrong password or damaged data.")
                                             : QStringLiteral("The archive is damaged (CRC errors)."), details);
    if (low.contains(QLatin1String("password")))
        return Result::failure(passwordGiven ? Status::WrongPassword : Status::PasswordRequired,
                               passwordGiven ? QStringLiteral("The password is incorrect.")
                                             : QStringLiteral("This archive needs a password."), details);
    if (exitCode == 0)
        return Result::success();
    return Result::failure(Status::Failed, QStringLiteral("unace failed (exit code %1).").arg(exitCode), details);
}

Result mapCabOutput(int exitCode, const QString &output, const QString &tool, const QString &details)
{
    if (exitCode == 0)
        return Result::success();
    const QString low = output.toLower();
    if (low.contains(QLatin1String("no valid cabinets")) || low.contains(QLatin1String("not of cabinet format")))
        return Result::failure(Status::Unsupported, QStringLiteral("Not a valid Cabinet file."), details);
    if (low.contains(QLatin1String("can't open")) || low.contains(QLatin1String("no such file")))
        return Result::failure(Status::NotFound, QStringLiteral("The archive could not be opened."), details);
    if (low.contains(QLatin1String("crc")) || low.contains(QLatin1String("checksum")) || low.contains(QLatin1String("bad "))
        || low.contains(QLatin1String("truncated")) || low.contains(QLatin1String("corrupt")))
        return Result::failure(Status::Corrupt, QStringLiteral("The cabinet is damaged."), details);
    return Result::failure(Status::Failed, QStringLiteral("%1 failed (exit code %2).").arg(tool).arg(exitCode), details);
}

} // namespace qa::legacy
