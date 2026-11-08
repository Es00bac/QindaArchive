// SPDX-License-Identifier: LGPL-3.0-or-later
#include "formatting.h"
#include <QLocale>
#include <sys/stat.h>

namespace fmt {

QString size(qint64 bytes)
{
    if (bytes < 0)
        return {};
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    static const char *units[] = { "KB", "MB", "GB", "TB", "PB" };
    double value = double(bytes);
    int unit = -1;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    const int decimals = value < 10 ? 1 : 0;
    return QStringLiteral("%1 %2").arg(QLocale::system().toString(value, 'f', decimals), QLatin1String(units[unit]));
}

QString dateTime(const QDateTime &dt)
{
    if (!dt.isValid())
        return {};
    return dt.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QString duration(qint64 seconds)
{
    if (seconds < 0)
        seconds = 0;
    const qint64 h = seconds / 3600, m = (seconds % 3600) / 60, s = seconds % 60;
    if (h > 0)
        return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

QString ratio(qint64 packed, qint64 size)
{
    if (packed < 0 || size <= 0)
        return {};
    return QStringLiteral("%1%").arg(qRound(100.0 * double(packed) / double(size)));
}

QString permissions(quint32 mode)
{
    if (mode == 0)
        return {};
    QString s(10, QLatin1Char('-'));
    if (S_ISDIR(mode)) s[0] = QLatin1Char('d');
    else if (S_ISLNK(mode)) s[0] = QLatin1Char('l');
    const char *rwx = "rwxrwxrwx";
    for (int i = 0; i < 9; ++i)
        if (mode & (1u << (8 - i)))
            s[i + 1] = QLatin1Char(rwx[i]);
    if (mode & S_ISUID) s[3] = (mode & S_IXUSR) ? QLatin1Char('s') : QLatin1Char('S');
    if (mode & S_ISGID) s[6] = (mode & S_IXGRP) ? QLatin1Char('s') : QLatin1Char('S');
    if (mode & S_ISVTX) s[9] = (mode & S_IXOTH) ? QLatin1Char('t') : QLatin1Char('T');
    return s;
}

} // namespace fmt
