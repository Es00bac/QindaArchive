// SPDX-License-Identifier: LGPL-3.0-or-later
// AGENT-NOTE: `lsar -j` prints one JSON document:
//   { "lsarFormatName": "Zip", "lsarEncrypted": 0|1|false|true,
//     "lsarContents": [ { "XADFileName", "XADFileSize", "XADCompressedSize",
//        "XADLastModificationDate", "XADIsDirectory", "XADIsEncrypted", "XADIsLink",
//        "XADLinkDestination", "XADIndex", "XADCompressionName", "XADPosixPermissions",
//        "XADPosixUser"/"XADPosixGroup"/"XADPosixUserName"/"XADPosixGroupName",
//        "XADCRC32"?, "XADComment"? } ... ], "lsarProperties": {...} }
// unar is not installed here, so the shape comes from the lsar/unar sources
// and is parsed defensively (booleans may be numbers, sizes may be strings).
#include "unar_internal.h"
#include "../path_safety.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTimeZone>
#include <sys/stat.h>

namespace qa::unar {

namespace {

bool asBool(const QJsonValue &v)
{
    if (v.isBool()) return v.toBool();
    if (v.isDouble()) return v.toDouble() != 0;
    if (v.isString()) return v.toString() == QLatin1String("1") || v.toString().toLower() == QLatin1String("true");
    return false;
}

qint64 asInt(const QJsonValue &v, qint64 def = -1)
{
    if (v.isDouble()) return qint64(v.toDouble());
    if (v.isString()) { bool ok = false; const qint64 n = v.toString().toLongLong(&ok); return ok ? n : def; }
    return def;
}

} // namespace

QDateTime parseLsarDate(const QString &textIn)
{
    const QString text = textIn.trimmed();
    if (text.isEmpty())
        return {};
    static const QRegularExpression re(QStringLiteral(
        "^(\\d{4})-(\\d{2})-(\\d{2})[ T](\\d{2}):(\\d{2}):(\\d{2})(?:\\.\\d+)?\\s*(Z|[+-]\\d{2}:?\\d{2})?$"));
    const auto m = re.match(text);
    if (!m.hasMatch())
        return QDateTime::fromString(text, Qt::ISODate);
    QDateTime dt(QDate(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt()),
                 QTime(m.captured(4).toInt(), m.captured(5).toInt(), m.captured(6).toInt()), QTimeZone::UTC);
    const QString tz = m.captured(7);
    if (tz.size() >= 5) {
        QString d = tz; d.remove(QLatin1Char(':'));
        const int secs = (d.mid(1, 2).toInt() * 3600 + d.mid(3, 2).toInt() * 60) * (d[0] == QLatin1Char('-') ? -1 : 1);
        dt = dt.addSecs(-secs);
    } else if (tz.isEmpty()) {
        dt = QDateTime(dt.date(), dt.time());   // no zone given: local time
    }
    return dt;
}

LsarListing parseLsarJson(const QByteArray &json)
{
    LsarListing out;
    QJsonParseError err;
    // lsar may print warnings before the document; start at the first '{'.
    const qsizetype brace = json.indexOf('{');
    const QJsonDocument doc = QJsonDocument::fromJson(brace > 0 ? json.mid(brace) : json, &err);
    if (!doc.isObject()) {
        out.error = QStringLiteral("lsar did not produce JSON: %1").arg(err.errorString());
        return out;
    }
    const QJsonObject root = doc.object();
    out.info.formatName = root.value(QStringLiteral("lsarFormatName")).toString();
    out.info.encryptedEntries = asBool(root.value(QStringLiteral("lsarEncrypted")));
    const QJsonObject props = root.value(QStringLiteral("lsarProperties")).toObject();
    for (auto it = props.begin(); it != props.end(); ++it) {
        if (it.key() == QLatin1String("XADCommentField") || it.key() == QLatin1String("XADComment"))
            out.info.comment = it.value().toString();
        else if (it.value().isString() || it.value().isDouble())
            out.info.extra.insert(it.key(), it.value().toVariant());
    }
    const QJsonArray contents = root.value(QStringLiteral("lsarContents")).toArray();
    for (const QJsonValue &cv : contents) {
        const QJsonObject o = cv.toObject();
        ArchiveEntry e;
        e.path = normalizeEntryPath(o.value(QStringLiteral("XADFileName")).toString());
        if (e.path.isEmpty())
            continue;
        e.isDir = asBool(o.value(QStringLiteral("XADIsDirectory")));
        e.isSymlink = asBool(o.value(QStringLiteral("XADIsLink")));
        e.isHardlink = asBool(o.value(QStringLiteral("XADIsHardLink")));
        e.linkTarget = o.value(QStringLiteral("XADLinkDestination")).toString();
        e.size = e.isDir ? 0 : asInt(o.value(QStringLiteral("XADFileSize")));
        e.packedSize = asInt(o.value(QStringLiteral("XADCompressedSize")));
        e.modified = parseLsarDate(o.value(QStringLiteral("XADLastModificationDate")).toString());
        e.encrypted = asBool(o.value(QStringLiteral("XADIsEncrypted")));
        e.method = o.value(QStringLiteral("XADCompressionName")).toString();
        e.index = int(asInt(o.value(QStringLiteral("XADIndex"))));
        e.user = o.value(QStringLiteral("XADPosixUserName")).toString();
        e.group = o.value(QStringLiteral("XADPosixGroupName")).toString();
        e.comment = o.value(QStringLiteral("XADComment")).toString();
        const qint64 perm = asInt(o.value(QStringLiteral("XADPosixPermissions")), 0);
        if (perm > 0) {
            quint32 mode = quint32(perm & 07777);
            mode |= e.isDir ? S_IFDIR : e.isSymlink ? S_IFLNK : S_IFREG;
            e.mode = mode;
        }
        if (o.contains(QStringLiteral("XADCRC32")))
            e.crc = QString::number(quint32(asInt(o.value(QStringLiteral("XADCRC32")), 0)), 16).toUpper();
        if (e.encrypted)
            out.info.encryptedEntries = true;
        out.entries.append(e);
    }
    out.valid = true;
    return out;
}

Result mapUnarFailure(int exitCode, const QString &output, bool passwordGiven, const QString &details)
{
    const QString low = output.toLower();
    if (low.contains(QLatin1String("password")) || low.contains(QLatin1String("encrypted"))) {
        // "Failed! (Wrong password?)" when -p was given; "needs a password" otherwise.
        if (passwordGiven && (low.contains(QLatin1String("wrong")) || low.contains(QLatin1String("incorrect"))
                              || low.contains(QLatin1String("failed"))))
            return Result::failure(Status::WrongPassword, QStringLiteral("The password is incorrect."), details);
        if (!passwordGiven)
            return Result::failure(Status::PasswordRequired, QStringLiteral("This archive needs a password."), details);
    }
    if (low.contains(QLatin1String("couldn't recognize")) || low.contains(QLatin1String("unknown format"))
        || low.contains(QLatin1String("no suitable")) || low.contains(QLatin1String("not an archive")))
        return Result::failure(Status::Unsupported, QStringLiteral("unar does not recognise this archive."), details);
    if (low.contains(QLatin1String("no such file")) || low.contains(QLatin1String("couldn't open file")))
        return Result::failure(Status::NotFound, QStringLiteral("The archive could not be opened."), details);
    if (low.contains(QLatin1String("checksum")) || low.contains(QLatin1String("crc")) || low.contains(QLatin1String("corrupt"))
        || low.contains(QLatin1String("damaged")) || low.contains(QLatin1String("unexpected end")))
        return Result::failure(Status::Corrupt, QStringLiteral("The archive is damaged (checksum or data error)."), details);
    return Result::failure(Status::Failed, QStringLiteral("unar failed (exit code %1).").arg(exitCode), details);
}

} // namespace qa::unar
