// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
// QindaArchive's complete menu catalog: the single source for the global
// menu, the in-window fallback menu and keyboard shortcuts.
// AGENT-CONTRACT: ids are dispatched by qml/Main.qml dispatch() and enabled
// or checked by Main.qml's menuEnabled/menuChecked maps; keep all three in
// sync. Every entry needs a shortcut (ActionRegistry rejects empty ones) and
// ids must match ^[a-z][a-z0-9]*([._-][a-z0-9]+)*$.
#include <qindaqt/app_shell/app_shell_types.h>
#include <QList>
#include <QStringList>

inline constexpr int kMaxRecentActions = 6;

QList<QindaQt::AppShell::ActionSpec> buildArchiveActions(const QStringList &recentPaths);
