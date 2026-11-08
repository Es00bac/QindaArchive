<!-- SPDX-License-Identifier: LGPL-3.0-or-later -->
# QindaArchive — Agent Instructions

QindaArchive is a QindaTK (Qt 6 / QML) archive manager. Read `README.md` first.

## Rules

1. QML: `import QindaTK as Tk` and use `Tk.*` types everywhere; no unqualified toolkit names.
2. Theme roles only: colours, sizes, fonts, spacing, durations come from `Tk.Theme.*`. No literals in the UI.
3. Layout with `Tk.Flex` / `Tk.Box` (QindaTK), not `QtQuick.Layouts`. Controls come from QindaTK, not a QtQuick.Controls style.
4. Every file starts with an SPDX line `LGPL-3.0-or-later` in its comment syntax.
5. Files stay at or below 500 non-blank lines; split instead (sources are globbed).
6. Never pass `-j`/`--parallel` or override MAKEOPTS.
7. Engine contract: `src/core/engine.h` and `docs/backend-brief.md`. New formats go in `src/core/format_registry.cpp`; keep `docs/formats.md` and the desktop/metainfo MIME lists in sync.
8. Tests: `cmake --preset dev && cmake --build build/dev && ctest --preset dev`. Missing external tools mean `QSKIP`, not failure.
9. Packaging lives in `packaging/` (Gentoo ebuild in `packaging/gentoo/`); installs only through Portage, never to the home directory.
10. Do not commit unless asked.

## Menus and the desktop global menu

The menus are an ordinary `Tk.MenuBar` in `qml/Main.qml`. QindaTK publishes
every `Tk.MenuBar` to the QindaQt global menu and collapses it in the window
while the panel shows it (QindaTK D-361) — this app does nothing for that and
must not add its own export. Menu items, keyboard shortcuts and toolbar
buttons all call `dispatch(id)`; `menuEnabled` holds the enabled state.
Adding a command = a `Tk.MenuItem` (with its `shortcut` display text) + a
`dispatch` case + a `shortcutTable` entry when it has a key.
