<!-- SPDX-License-Identifier: LGPL-3.0-or-later -->
# Portage delivery

`app-arch/qindaarchive-0.1.0` installs the QindaTK GUI, the `qindaarchive`
CLI, desktop file, icon, AppStream metainfo, KDE service menus and docs.
It is `KEYWORDS="~amd64"` and fetch-restricted: the distfile is cut from this
tree, not downloaded.

## Cut the distfile

```sh
python3 tools/source-archive.py --output-dir /path/to/distfiles          # qindaarchive-0.1.0.tar.xz
python3 tools/source-archive.py --revision 1 --output-dir /path/to/distfiles
```

The archive comes from `git archive HEAD` (commit first), has root
`qindaarchive-0.1.0/` to match Portage's default `S`, and the script prints
its SHA-256 and size. The filename equals `${PF}.tar.xz`, so a changed
archive needs a new `--revision` and a matching ebuild `-rN`.

## Publish

Copy `app-arch/qindaarchive/` into the `qindaqt` overlay
(`~/work_SPaC3/QindaGentoo`, follow its README), regenerate the thin
Manifest with `ebuild ... manifest` against the distfile, and publish the
Manifest to qinda's overlay hub before the distfile. Never override MAKEOPTS.

## USE flags

| Flag | Default | Pulls in | Enables |
|---|---|---|---|
| `rar` | on | app-arch/unrar | read/test RAR |
| `rar-create` | on (since 0.1.0-r1) | app-arch/rar (proprietary trialware; licence needed after 40 days) | create/modify RAR |
| `legacy` | on | lha, arj, unace, zoo | LHA, ARJ, ACE, Zoo |
| `cab` | on | cabextract, gcab | CAB extract and create |
| `installers` | on | innoextract, unshield | Inno Setup, InstallShield |
| `squashfs` | on | sys-fs/squashfs-tools | SquashFS, AppImage |
| `compressors` | on | lzip, lzop, lrzip, brotli, zpaq | tar.lz, tar.lzo, tar.lrz, tar.br, ZPAQ |
| `unar` | off | app-arch/unar (needs gcc[objc]) | StuffIt and other exotics |
| `test` | off | | runs ctest offscreen |

Always installed: `qindatk`, Qt 6 (gui, widgets, concurrent, declarative),
`libarchive` (bzip2, lzma, lz4, zstd; zlib is built in) and `app-arch/7zip`.

```sh
sudo emerge -av app-arch/qindaarchive::qindaqt
```
