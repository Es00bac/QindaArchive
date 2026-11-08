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

Menus are not hand-written QML. `src/app/menu_catalog.cpp` lists every
command as a QindaQt AppShell `ActionSpec`; `MenuBridge` (`Menu` in QML)
owns the `ApplicationCoordinator`, exports it to the QindaQt global menu
(`composeFirstPartyMenuExport`, libraries from gui-wm/qindaqt-desktop) and
reports `inWindowMenuVisible` — `AppMenuBar.qml` renders the same catalog in
the window only while the export is not live. Keyboard shortcuts are
generated from the catalog too. Every path calls `Menu.activate(id)`;
`Main.qml` `dispatch(id)` runs it and `menuEnabled`/`menuChecked` keep state.
Adding a command = catalog entry (with a shortcut — the registry rejects
none) + dispatch case + state entry. Never add a QML-only `Tk.MenuItem`.
