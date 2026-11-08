// SPDX-License-Identifier: LGPL-3.0-or-later
#include "rar_internal.h"
#include "../path_safety.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <sys/stat.h>

namespace qa::rar {

namespace {

// "-rwxr-xr-x" / "drwxr-xr-x" / "lrwxrwxrwx" -> st_mode, 0 when not Unix style.
quint32 modeFromUnixString(const QString &s)
{
    static const QRegularExpression re(QStringLiteral("^([dl-])([r-][w-][xsStT-])([r-][w-][xsStT-])([r-][w-][xsStT-])$"));
    const auto m = re.match(s);
    if (!m.hasMatch())
        return 0;
    quint32 mode = m.captured(1) == QLatin1String("d") ? S_IFDIR
                 : m.captured(1) == QLatin1String("l") ? S_IFLNK : S_IFREG;
    for (int g = 0; g < 3; ++g) {
        const QString t = m.captured(2 + g);
        const int shift = (2 - g) * 3;
        if (t[0] == QLatin1Char('r')) mode |= 04u << shift;
        if (t[1] == QLatin1Char('w')) mode |= 02u << shift;
        if (t[2] == QLatin1Char('x') || t[2] == QLatin1Char('s') || t[2] == QLatin1Char('t')) mode |= 01u << shift;
    }
    return mode;
}

QDateTime parseTime(QString v)
{
    // "2023-11-14 15:13:20,000000000" (local time)
    const int comma = v.indexOf(QLatin1Char(','));
    if (comma > 0)
        v.truncate(comma);
    return QDateTime::fromString(v.trimmed(), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

void applyDetails(const QString &value, ArchiveInfo &info)
{
    for (QString part : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        part = part.trimmed();
        const QString low = part.toLower();
        if (low.startsWith(QLatin1String("rar")))
            info.formatName = part;
        else if (low == QLatin1String("sfx"))
            info.isSfx = true;
        else if (low.contains(QLatin1String("volume")))
            info.multiVolume = true;
        else if (low.contains(QLatin1String("solid")))
            info.solid = true;
        else if (low.contains(QLatin1String("recovery")))
            info.hasRecoveryRecord = true;
        else if (low.contains(QLatin1String("encrypted")) && low.contains(QLatin1String("header")))
            info.encryptedHeaders = true;
        else if (low.contains(QLatin1String("lock")))
            info.extra.insert(QStringLiteral("Locked"), true);
        else if (low.contains(QLatin1String("authenticity")))
            info.extra.insert(QStringLiteral("Authenticity verification"), true);
    }
}

} // namespace

ParsedListing parseTechnicalListing(const QString &text)
{
    ParsedListing out;
    ArchiveEntry cur;
    bool inFile = false;
    bool inService = false;
    bool isService = false;
    bool inComment = false;
    QStringList commentLines;
    int serviceRR = 0;

    auto flush = [&]() {
        // AGENT-NOTE: `lta` also prints service blocks as "Name: CMT/QO/RR/ACL/STM" with "Type: Service".
        if (inFile && !cur.path.isEmpty() && !isService) {
            if (cur.isDir && cur.size < 0)
                cur.size = 0;
            out.entries.append(cur);
        }
        if (inFile && isService && (cur.path == QLatin1String("RR")))
            ++serviceRR;
        cur = ArchiveEntry();
        inFile = false;
        isService = false;
    };

    static const QRegularExpression kv(QStringLiteral("^\\s*([A-Za-z0-9 ]+?):\\s?(.*)$"));
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        if (line.trimmed().isEmpty()) {
            continue;
        }
        if (line.startsWith(QLatin1String("Archive comment:"))) {
            inComment = true;
            continue;
        }
        if (inComment) {
            if (line.startsWith(QLatin1String("Archive:")))
                inComment = false;
            else {
                commentLines << line;
                continue;
            }
        }
        const auto m = kv.match(line);
        if (!m.hasMatch()) {
            continue;
        }
        const QString key = m.captured(1).trimmed();
        const QString val = m.captured(2).trimmed();
        if (key == QLatin1String("Name")) {
            flush();
            inService = false;
            inFile = true;
            cur.path = normalizeEntryPath(val);
            continue;
        }
        if (key == QLatin1String("Service")) {
            flush();
            inService = true;
            if (val == QLatin1String("RR"))
                ++serviceRR;
            continue;
        }
        if (key == QLatin1String("Archive")) {
            continue;
        }
        if (key == QLatin1String("Details")) {
            applyDetails(val, out.info);
            continue;
        }
        if (inService) {
            if (key == QLatin1String("Name") || key == QLatin1String("Size"))
                continue;
            continue;
        }
        if (!inFile) {
            continue;
        }
        if (key == QLatin1String("Type")) {
            const QString low = val.toLower();
            isService = low == QLatin1String("service");
            cur.isDir = low.contains(QLatin1String("director"));
            if (low.contains(QLatin1String("hard")))
                cur.isHardlink = true;
            else if (low.contains(QLatin1String("link")))
                cur.isSymlink = true;
        } else if (key == QLatin1String("Size")) {
            cur.size = val.toLongLong();
        } else if (key == QLatin1String("Packed size")) {
            cur.packedSize = val.toLongLong();
        } else if (key == QLatin1String("mtime")) {
            cur.modified = parseTime(val);
        } else if (key == QLatin1String("Attributes")) {
            const quint32 mode = modeFromUnixString(val);
            if (mode) {
                cur.mode = mode;
                if (cur.isDir) cur.mode = (cur.mode & ~quint32(S_IFMT)) | S_IFDIR;
            } else {
                cur.attributes = val;
            }
        } else if (key.startsWith(QLatin1String("CRC32")) || key.startsWith(QLatin1String("BLAKE2"))) {
            if (cur.crc.isEmpty())
                cur.crc = val;
        } else if (key == QLatin1String("Compression")) {
            cur.method = val;
        } else if (key == QLatin1String("Flags")) {
            if (val.toLower().contains(QLatin1String("encrypted")))
                cur.encrypted = true;
        } else if (key.toLower().contains(QLatin1String("target")) || key == QLatin1String("Link")) {
            cur.linkTarget = val;
        } else if (key == QLatin1String("Encryption")) {
            cur.encrypted = true;
        }
    }
    flush();

    if (serviceRR > 0)
        out.info.hasRecoveryRecord = true;
    if (!commentLines.isEmpty())
        out.info.comment = commentLines.join(QLatin1Char('\n'));
    for (const ArchiveEntry &e : out.entries) {
        if (e.encrypted)
            out.info.encryptedEntries = true;
        if (!e.isDir && out.info.method.isEmpty())
            out.info.method = e.method;
    }
    return out;
}

int percentOf(const QString &line)
{
    static const QRegularExpression re(QStringLiteral("(\\d{1,3})%"));
    const auto m = re.match(line);
    return m.hasMatch() ? qBound(0, m.captured(1).toInt(), 100) : -1;
}

Result mapExit(int exitCode, const QString &output, bool passwordGiven, const QString &details)
{
    const QString low = output.toLower();
    // AGENT-NOTE: unrar exit codes: 0 ok, 1 warning, 2 fatal, 3 CRC/bad password (RAR4),
    // 4 locked, 5 write error, 6 open error, 7 command line, 8 memory, 9 create error,
    // 10 no files matched, 11 wrong/missing password, 255 user break.
    const bool pwMessage = low.contains(QLatin1String("incorrect password"))
        || low.contains(QLatin1String("password is incorrect")) || low.contains(QLatin1String("wrong password"))
        || low.contains(QLatin1String("enter password")) || exitCode == 11;
    // AGENT-NOTE: unrar exits 0 for "x is not RAR archive" when listing, so look at the text first.
    if (low.contains(QLatin1String("is not rar archive")))
        return Result::failure(Status::Unsupported, QStringLiteral("Not a RAR archive."), details);
    if (exitCode == 0)
        return Result::success();
    if (exitCode == 1) {
        Result r;
        r.message = QStringLiteral("unrar reported a non-fatal warning.");
        r.warnings << r.message;
        r.details = details;
        return r;
    }
    if (pwMessage || (low.contains(QLatin1String("encrypted")) && !passwordGiven && exitCode != 0))
        return passwordGiven
            ? Result::failure(Status::WrongPassword, QStringLiteral("The password is incorrect."), details)
            : Result::failure(Status::PasswordRequired, QStringLiteral("This archive needs a password."), details);
    if (low.contains(QLatin1String("is not rar archive")) || low.contains(QLatin1String("not a rar")))
        return Result::failure(Status::Unsupported, QStringLiteral("Not a RAR archive."), details);
    if (exitCode == 3 || low.contains(QLatin1String("crc failed")) || low.contains(QLatin1String("checksum error"))
        || low.contains(QLatin1String("unexpected end of archive")) || low.contains(QLatin1String("corrupt"))) {
        if (passwordGiven && low.contains(QLatin1String("encrypted")))
            return Result::failure(Status::WrongPassword, QStringLiteral("Wrong password or corrupt data."), details);
        return Result::failure(Status::Corrupt, QStringLiteral("The archive is damaged (checksum or data error)."), details);
    }
    if (exitCode == 6 || low.contains(QLatin1String("no such file")))
        return Result::failure(Status::NotFound, QStringLiteral("The archive could not be opened."), details);
    if (exitCode == 10)
        return Result::failure(Status::NotFound, QStringLiteral("No matching entries in the archive."), details);
    if (exitCode == 255)
        return Result::failure(Status::Cancelled, QStringLiteral("Cancelled."), details);
    if (exitCode == 5 || exitCode == 9)
        return Result::failure(Status::Failed, QStringLiteral("Writing failed (disk full or no permission)."), details);
    return Result::failure(Status::Failed, QStringLiteral("unrar failed (exit code %1).").arg(exitCode), details);
}

QStringList volumeSet(const QString &firstVolume)
{
    const QFileInfo fi(firstVolume);
    const QDir dir = fi.dir();
    const QString name = fi.fileName();
    QStringList found;
    static const QRegularExpression part(QStringLiteral("^(.*)\\.part0*1\\.rar$"), QRegularExpression::CaseInsensitiveOption);
    const auto pm = part.match(name);
    if (pm.hasMatch()) {
        const QRegularExpression sib(QRegularExpression::escape(pm.captured(1))
                                     + QStringLiteral("\\.part\\d+\\.rar$"), QRegularExpression::CaseInsensitiveOption);
        for (const QString &f : dir.entryList(QDir::Files, QDir::Name))
            if (sib.match(f).hasMatch()) found << dir.filePath(f);
    } else if (name.endsWith(QLatin1String(".rar"), Qt::CaseInsensitive)) {
        const QString base = name.left(name.size() - 4);
        found << fi.absoluteFilePath();
        const QRegularExpression sib(QRegularExpression::escape(base) + QStringLiteral("\\.(r\\d\\d|s\\d\\d)$"),
                                     QRegularExpression::CaseInsensitiveOption);
        for (const QString &f : dir.entryList(QDir::Files, QDir::Name))
            if (sib.match(f).hasMatch()) found << dir.filePath(f);
    }
    if (found.isEmpty())
        found << fi.absoluteFilePath();
    return found;
}

int rarMethodForLevel(int level)
{
    if (level <= 0) return 0;
    if (level == 1) return 1;
    if (level <= 3) return 2;
    if (level <= 5) return 3;
    if (level <= 7) return 4;
    return 5;
}

} // namespace qa::rar
