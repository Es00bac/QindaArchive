// SPDX-License-Identifier: LGPL-3.0-or-later
#include "path_safety.h"
#include <QFileInfo>

namespace qa {

QString normalizeEntryPath(const QString &raw)
{
    const QStringList parts = raw.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QStringList kept;
    kept.reserve(parts.size());
    for (const QString &p : parts) {
        if (p == QLatin1String("."))
            continue;
        kept << p;
    }
    return kept.join(QLatin1Char('/'));
}

bool isSafeRelativePath(const QString &path)
{
    if (path.isEmpty() || path.startsWith(QLatin1Char('/')))
        return false;
    for (const QString &p : path.split(QLatin1Char('/'))) {
        if (p.isEmpty() || p == QLatin1String(".") || p == QLatin1String(".."))
            return false;
        if (p.contains(QChar(0)))
            return false;
    }
    return true;
}

QString parentEntryPath(const QString &path)
{
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? QString() : path.left(slash);
}

QString entryFileName(const QString &path)
{
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? path : path.mid(slash + 1);
}

QString joinEntryPath(const QString &dir, const QString &name)
{
    if (dir.isEmpty())
        return name;
    if (name.isEmpty())
        return dir;
    return dir + QLatin1Char('/') + name;
}

bool isSameOrDescendant(const QString &path, const QString &ancestor)
{
    if (ancestor.isEmpty())
        return true;
    return path == ancestor || path.startsWith(ancestor + QLatin1Char('/'));
}

QString uniqueFileSystemName(const QString &absolutePath)
{
    const QFileInfo info(absolutePath);
    if (!info.exists() && !info.isSymLink())
        return absolutePath;
    const QString dir = info.absolutePath();
    QString stem = info.fileName();
    QString suffix;
    if (!info.isDir()) {
        // keep compound suffixes like ".tar.gz" together
        const int dot = stem.indexOf(QLatin1Char('.'), 1);
        if (dot > 0) {
            suffix = stem.mid(dot);
            stem = stem.left(dot);
        }
    }
    for (int n = 2; n < 100000; ++n) {
        const QString candidate = QStringLiteral("%1/%2 (%3)%4").arg(dir, stem).arg(n).arg(suffix);
        const QFileInfo c(candidate);
        if (!c.exists() && !c.isSymLink())
            return candidate;
    }
    return absolutePath;
}

} // namespace qa
