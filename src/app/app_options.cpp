// SPDX-License-Identifier: LGPL-3.0-or-later
#include "app_options.h"

qa::CompressionOptions compressionFromMap(const QVariantMap &map)
{
    qa::CompressionOptions o;
    o.level = map.value(QStringLiteral("level"), -1).toInt();
    o.method = map.value(QStringLiteral("method")).toString();
    o.solid = map.value(QStringLiteral("solid"), true).toBool();
    o.threads = map.value(QStringLiteral("threads"), 0).toInt();
    o.password = map.value(QStringLiteral("password")).toString();
    o.encryptHeaders = !o.password.isEmpty() && map.value(QStringLiteral("encryptHeaders")).toBool();
    o.encryptionMethod = map.value(QStringLiteral("encryptionMethod"), QStringLiteral("aes256")).toString();
    if (map.contains(QStringLiteral("volumeSize")))
        o.volumeSize = map.value(QStringLiteral("volumeSize")).toLongLong();
    else
        o.volumeSize = qint64(map.value(QStringLiteral("volumeSizeMB"), 0).toDouble() * 1024.0 * 1024.0);
    o.comment = map.value(QStringLiteral("comment")).toString();
    o.storeSymlinks = map.value(QStringLiteral("storeSymlinks"), true).toBool();
    return o;
}

qa::OverwritePolicy overwritePolicyFromString(const QString &value)
{
    if (value == QLatin1String("overwrite")) return qa::OverwritePolicy::Overwrite;
    if (value == QLatin1String("skip")) return qa::OverwritePolicy::Skip;
    if (value == QLatin1String("rename")) return qa::OverwritePolicy::Rename;
    if (value == QLatin1String("newer")) return qa::OverwritePolicy::UpdateNewer;
    return qa::OverwritePolicy::Ask;
}
