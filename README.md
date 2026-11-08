<!-- SPDX-License-Identifier: LGPL-3.0-or-later -->
# QindaArchive

A native QindaTK (Qt 6 / QML) archive manager for the QindaQt desktop. It
opens, browses, tests, extracts, creates and modifies archives of nearly every
kind by driving libarchive and a set of external tools behind one interface.

## Features

- Browse archive contents in a tree/list, extract all or a selection, add and remove entries.
- Create archives with per-format compression level and method.
- Password-protected archives (asks when needed), multi-volume sets, integrity testing.
- Smart-subfolder extraction, overwrite handling, path-traversal protection.
- Batch actions from the command line and from file managers.
- Format detection by content and by extension.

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
| rar (create RAR) | app-arch/rar, proprietary trialware | `rar-create` |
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

## File-manager integration

- `org.qinda.QindaArchive.desktop` registers every archive MIME type and a "New Archive" action.
- `packaging/servicemenus/` installs KDE/Dolphin service menus to
  `share/kio/servicemenus`: Extract here, Extract to..., Compress..., Compress to ZIP / 7z / tar.gz.

## License

LGPL-3.0-or-later (see COPYING and COPYING.LESSER).
