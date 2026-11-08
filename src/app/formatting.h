// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Human-readable sizes, dates and durations shared by the models and jobs.
#include <QDateTime>
#include <QString>

namespace fmt {
QString size(qint64 bytes);                 // "1.4 MB", "" for < 0
QString dateTime(const QDateTime &dt);      // "2026-11-08 14:02", "" if invalid
QString duration(qint64 seconds);           // "1:05", "1:02:05"
QString ratio(qint64 packed, qint64 size);  // "37%", "" if unknown
QString permissions(quint32 mode);          // "drwxr-xr-x", "" if 0
} // namespace fmt
