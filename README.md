<!-- SPDX-License-Identifier: LGPL-3.0-or-later -->
# QindaArchive

A native QindaTK (Qt 6 / QML) archive manager for the QindaQt desktop. It
opens, browses, tests, extracts, creates and modifies archives of nearly every
kind by driving libarchive and a set of external tools behind one interface.

## Features

- Open several archives in tabs; browse folders with a path bar, sortable columns and
  multi-selection (click, Ctrl/Shift, keyboard, type-ahead); search the whole archive.
- Extract everything or a selection (flattened or with folder structure), "Extract here"
  with a smart subfolder, per-file conflict prompts (replace, skip, keep both, newer),
  zip-slip and symlink-escape protection through staged extraction.
- Drag files out to the desktop or a file manager; drop files in to add them.
- Create archives with format, level, method, solid, password, encrypted file names and
  split volumes as each backend allows; convert an archive to another format.
- Edit in place: add files and folders, delete, rename (files and folders), new folders.
- Open a file inside an archive with its default application; integrity test;
  properties with method, ratio, solid/encryption, volumes, comments.
- Content-first format detection (mislabelled files, self-extractors, split volumes).
- Batch actions for file managers and scripts; window-less `--list`, `--test`,
  `--formats`, `--backends`.

## Formats

By group (full table with extensions and engines in [docs/formats.md](docs/formats.md);
`qindaarchive --formats` shows what the installed backends can do):

- General: ZIP (and jar, apk, epub, cbz, ...), 7z, RAR, tar.
- Compressed tar and single streams: gzip, bzip2, XZ, Zstandard, LZ4, LZMA, lzip, lzop, compress, Brotli, lrzip, bzip3.
- Unix: cpio, ar, deb, rpm, xar, WARC, shar (create only).
- Windows/DOS: CAB, MSI, EXE/NSIS/Inno/InstallShield, WIM, CHM, ARJ, LHA, ACE, Zoo, ZPAQ.
- Mac/legacy exotics (via The Unarchiver): StuffIt, ARC, ALZip, Compact Pro, Amiga LZX, BinHex, uuencode.
- Disk images: ISO, UDF, DMG, SquashFS, AppImage, CramFS, VHD/VHDX/VMDK/VDI/QCOW2, ext/FAT/NTFS/HFS+/APFS/GPT/MBR/raw.

## Backends (Gentoo, `app-arch/qindaarchive`)

| Backend | Package | USE |
|---|---|---|
| libarchive | app-arch/libarchive | always |
| 7-Zip | app-arch/7zip | always |
| unrar | app-arch/unrar | `rar` |
| rar (create RAR) | app-arch/rar, proprietary trialware (on by default) | `rar-create` |
| LHA, ARJ, ACE, Zoo | app-arch/lha, arj, unace, zoo | `legacy` |
| CAB | app-arch/cabextract, gcab | `cab` |
| Installers | app-arch/innoextract, unshield | `installers` |
| SquashFS | sys-fs/squashfs-tools | `squashfs` |
| lzip, lzop, lrzip, Brotli, ZPAQ | app-arch/lzip, lzop, lrzip, brotli, zpaq | `compressors` |
| The Unarchiver | app-arch/unar (needs gcc[objc]) | `unar` |

`qindaarchive --backends` lists which tools were found. Missing tools only
disable the formats that need them.

## Command line

```
qindaarchive [options] [files...]
```

| Option | Meaning |
|---|---|
| `files...` | Archives to open, or files for a batch action |
| `--extract-here` | Extract each archive next to itself (smart subfolder) and exit |
| `--extract-to <dir>` | Extract each archive into `<dir>` (smart subfolder) and exit |
| `--extract` | Ask where to extract the archives, then exit |
| `--compress` | Show the New Archive dialog for the files, then exit |
| `--compress-as <format>` | Compress the files into a new archive next to them (zip, 7z, tar.gz, ...) and exit |
| `--add-to <archive>` | Add the files to `<archive>` and exit |
| `--list` | Print the archive's contents (no window) |
| `--test` | Test archive integrity (no window) |
| `--password <password>` | Password for `--list` / `--test` |
| `--formats` | Print every known format and what can read/write it (no window) |
| `--backends` | Print the backends and their status (no window) |
| `--smoke-test` | Load the interface and exit (CI) |
| `--screenshot <path>` | Save a window screenshot and exit |
| `-h`, `--help`, `-v`, `--version` | Standard options |

## Build and test

Needs Qt 6.8+, libarchive 3.6+ and QindaTK (`-DQINDAARCHIVE_APP=OFF` builds the core only).

```sh
cmake --preset dev
cmake --build build/dev
ctest --preset dev
```

Never pass `-j` or override MAKEOPTS. Tests run with `QT_QPA_PLATFORM=offscreen`
and skip (QSKIP) when a needed external tool is missing. Sources are globbed:
re-run cmake after adding a file.

## Architecture

```
engines  (src/core/engines: libarchive, 7zip, rar, unar, legacy/special tools)
   |  Engine contract: src/core/engine.h, docs/backend-brief.md
ArchiveService (src/core: picks an engine per format and operation, falls back
   |            on Unsupported, passwords, overwrite merge, staging)
app layer (src/app: AppController, ArchiveDocument, EntryModel, Job, CLI)
   |
QML UI (qml/, QindaTK: Main.qml, BatchWindow.qml, EntryList.qml)
```

`format_registry.cpp` is the single table of formats, extensions, MIME types
and engine preference order; `format_detector` identifies files by content.

## Desktop global menu

On the QindaQt desktop the menus appear in the panel's global menu, exported
through the desktop's AppShell (the same mechanism as QindaSnes9x). If the
export is not available the menu bar is shown inside the window instead.
Building therefore needs `gui-wm/qindaqt-desktop` for its AppShell headers
and libraries.

## File-manager integration

- `org.qinda.QindaArchive.desktop` registers every archive MIME type and a "New Archive" action.
- `packaging/servicemenus/` installs KDE/Dolphin service menus to
  `share/kio/servicemenus`: Extract here, Extract to..., Compress..., Compress to ZIP / 7z / tar.gz.

## License

LGPL-3.0-or-later (see COPYING and COPYING.LESSER).
