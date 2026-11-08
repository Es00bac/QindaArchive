// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// Window-less commands: --list, --test, --formats, --backends.
#include <QCommandLineParser>

int runHeadless(const QCommandLineParser &cli);
