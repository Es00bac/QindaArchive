// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Internals of the unar engine, exposed for unit tests (tests/tst_engine_unar.cpp).
#include "../archive_types.h"

namespace qa::unar {

struct LsarListing {
    bool valid = false;
    QString error;
    ArchiveInfo info;
    QList<ArchiveEntry> entries;
};

// Parses the output of `lsar -j` (see the AGENT-NOTE in unar_parse.cpp).
LsarListing parseLsarJson(const QByteArray &json);

// "2008-05-12 11:23:44 +0000" and ISO variants; invalid QDateTime when unknown.
QDateTime parseLsarDate(const QString &text);

// Maps unar/lsar failure output to a Status.
Result mapUnarFailure(int exitCode, const QString &output, bool passwordGiven, const QString &details);

} // namespace qa::unar
