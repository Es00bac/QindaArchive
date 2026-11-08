<!-- SPDX-License-Identifier: LGPL-3.0-or-later -->
# Supported formats

Generated from `src/core/format_registry.cpp`; run `qindaarchive --formats` to see what the installed backends can do right now. Engine order is the service's preference order; it falls back to the next engine on `Unsupported`.

Engines: `libarchive`, `7zip` (7-Zip), `rar` (unrar/rar), `unar` (The Unarchiver), and the single-purpose tools `unace`, `zoo`, `cabextract`, `gcab`, `lha`, `arj`, `zpaq`, `innoextract`, `unshield`, `squashfs`.

A "MIME" mark means the format's MIME types are registered in the desktop file and metainfo.

| Id | Name | Extensions | Kind | Read engines | Write engines | MIME | Notes |
|---|---|---|---|---|---|---|---|
| `zip` | ZIP | zip, zipx, jar, war, ear, aar, apk, aab, xapk, xpi, ipa, appx, msix, crx, whl, nupkg, vsix, kmz, cbz, epub, z01 | Archive | libarchive, 7zip, unar | 7zip, libarchive | yes | Includes ZIP-based containers (jar, apk, epub, cbz, ...). |
| `7z` | 7z | 7z, cb7 | Archive | 7zip, libarchive, unar | 7zip, libarchive | yes | Header encryption and AES-256 creation go through 7-Zip; libarchive cannot encrypt 7z. |
| `rar` | RAR | rar, cbr, r00, rev | Archive | rar, 7zip, libarchive, unar | rar | yes | Creating needs the proprietary `rar` (app-arch/rar, `rar-create` USE); reading works with unrar, 7-Zip or libarchive. |
| `tar` | Tar | tar, cbt, ova, gem | Archive | libarchive, 7zip, unar | libarchive, 7zip | yes | Uncompressed tape archive; keeps Unix permissions |
| `tar.gz` | Tar + gzip | tar.gz, tgz, tpz | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with gzip |
| `gz` | gzip | gz, gzip | Compressed file | libarchive, 7zip, unar | libarchive | yes | Single file compressed with gzip |
| `tar.bz2` | Tar + bzip2 | tar.bz2, tbz2, tbz, tb2 | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with bzip2 |
| `bz2` | bzip2 | bz2, bz, bzip2 | Compressed file | libarchive, 7zip, unar | libarchive | yes | Single file compressed with bzip2 |
| `tar.xz` | Tar + XZ | tar.xz, txz | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with XZ |
| `xz` | XZ | xz | Compressed file | libarchive, 7zip, unar | libarchive | yes | Single file compressed with XZ |
| `tar.zst` | Tar + Zstandard | tar.zst, tzst, tar.zstd | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with Zstandard |
| `zst` | Zstandard | zst, zstd | Compressed file | libarchive, 7zip | libarchive | yes | Single file compressed with Zstandard |
| `tar.lz4` | Tar + LZ4 | tar.lz4 | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with LZ4 |
| `lz4` | LZ4 | lz4 | Compressed file | libarchive | libarchive | yes | Single file compressed with LZ4 |
| `tar.lzma` | Tar + LZMA | tar.lzma, tlz | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with LZMA |
| `lzma` | LZMA | lzma | Compressed file | libarchive, 7zip | libarchive | yes | Single file compressed with LZMA |
| `tar.lz` | Tar + lzip | tar.lz | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with lzip |
| `lz` | lzip | lz | Compressed file | libarchive | libarchive | yes | Single file compressed with lzip |
| `tar.lzo` | Tar + lzop | tar.lzo, tzo | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with lzop |
| `lzo` | lzop | lzo | Compressed file | libarchive | libarchive | yes | Single file compressed with lzop |
| `tar.Z` | Tar + Unix compress | tar.z, taz | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with Unix compress |
| `Z` | Unix compress | z | Compressed file | libarchive, 7zip, unar | libarchive | yes | Single file compressed with Unix compress |
| `tar.br` | Tar + Brotli | tar.br | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with Brotli |
| `br` | Brotli | br | Compressed file | libarchive | libarchive | yes | Single file compressed with Brotli |
| `tar.lrz` | Tar + lrzip | tar.lrz, tlrz | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with lrzip |
| `lrz` | lrzip | lrz | Compressed file | libarchive | libarchive | yes | Single file compressed with lrzip |
| `tar.bz3` | Tar + bzip3 | tar.bz3 | Archive | libarchive, unar | libarchive | yes | Tar archive compressed with bzip3 |
| `bz3` | bzip3 | bz3 | Compressed file | libarchive | libarchive | yes | Single file compressed with bzip3 |
| `cpio` | cpio | cpio | Archive | libarchive, 7zip | libarchive | yes | Unix cpio archive (initramfs, RPM payloads) |
| `ar` | ar | a, ar, lib | Archive | libarchive, 7zip | libarchive | yes | Unix ar archive (static libraries) |
| `deb` | Debian package | deb, udeb, ddeb | Software package | libarchive, 7zip | - | yes | Debian/Ubuntu software package |
| `rpm` | RPM package | rpm, srpm | Software package | libarchive, 7zip | - | yes | Red Hat / Fedora / SUSE software package |
| `xar` | XAR | xar, pkg, xip | Archive | libarchive, 7zip | libarchive | yes | eXtensible ARchive (macOS installer packages) |
| `warc` | WARC | warc | Archive | libarchive | libarchive | yes | Web archive (ISO 28500) |
| `shar` | Shell archive | shar | Archive | - | libarchive | no | Create only; no MIME registration. |
| `cab` | Cabinet | cab | Archive | libarchive, 7zip, cabextract, unar | gcab | yes | Creating needs gcab (MSZIP or stored only). |
| `msi` | Windows Installer | msi, msp, msm | Installer / executable | 7zip | - | yes | MSI/MSP/MSM installer database |
| `compound` | OLE compound file | doc, xls, ppt, msg, aaf | Installer / executable | 7zip | - | no | Detected by content only. |
| `exe` | Windows executable | exe, dll, sys, sfx | Installer / executable | 7zip, rar, libarchive, unar | - | yes | Self-extracting archives, PE resources, installers |
| `nsis` | NSIS installer | exe | Installer / executable | 7zip | - | no | Detected by content only; no MIME registration. |
| `inno` | Inno Setup installer | exe | Installer / executable | innoextract, 7zip | - | no | Detected by content only; innoextract preferred. |
| `installshield` | InstallShield cabinet | cab, hdr | Installer / executable | unshield | - | no | Detected by content only; needs unshield. |
| `wim` | WIM | wim, swm, esd, ppkg | Archive | 7zip | 7zip | yes | Windows Imaging Format (install.wim, .esd) |
| `chm` | CHM | chm, chi, chq, chw | Archive | 7zip, unar | - | yes | Compiled HTML Help |
| `arj` | ARJ | arj | Archive | 7zip, arj, unar | arj | yes | Classic DOS archiver |
| `lha` | LHA / LZH | lzh, lha | Archive | libarchive, 7zip, lha, unar | lha | yes | Classic Japanese/Amiga archiver |
| `ace` | ACE | ace | Archive | unace, unar | - | yes | Extract only; hidden from the New Archive dialog. |
| `zoo` | Zoo | zoo | Archive | zoo, unar | zoo | yes | Classic Zoo archiver |
| `zpaq` | ZPAQ | zpaq | Archive | zpaq | zpaq | yes | Needs zpaq. |
| `sit` | StuffIt | sit, sitx, sea | Archive | unar | - | yes | Read only via The Unarchiver (`unar` USE). |
| `arc` | ARC | arc, ark, pak | Archive | unar, 7zip | - | yes | SEA ARC / PAK (DOS) |
| `alz` | ALZip | alz, egg | Archive | unar | - | yes | Read only via The Unarchiver (`unar` USE). |
| `cpt` | Compact Pro | cpt | Archive | unar | - | no | Read only via The Unarchiver (`unar` USE). |
| `lzx` | Amiga LZX | lzx | Archive | unar | - | no | Read only via The Unarchiver (`unar` USE). |
| `binhex` | BinHex | hqx | Archive | unar | - | no | Read only via The Unarchiver (`unar` USE). |
| `uu` | uuencode | uue, uu | Compressed file | libarchive, unar | - | no | Not registered as a MIME handler. |
| `iso` | ISO 9660 image | iso, iso9660 | Disk image | libarchive, 7zip, unar | libarchive | yes | CD/DVD/USB image |
| `udf` | UDF image | udf | Disk image | 7zip | - | no | Universal Disk Format image |
| `dmg` | Apple disk image | dmg | Disk image | 7zip | - | yes | macOS .dmg |
| `squashfs` | SquashFS | squashfs, sfs, sqsh, snap, sqfs | Disk image | 7zip, squashfs | squashfs | yes | Creating needs mksquashfs (squashfs-tools). |
| `appimage` | AppImage | appimage | Installer / executable | squashfs, 7zip | - | yes | Portable Linux application bundle |
| `cramfs` | CramFS | cramfs | Disk image | 7zip | - | no | Compressed ROM file system |
| `vhd` | VHD | vhd | Disk image | 7zip | - | no | Virtual PC / Hyper-V disk |
| `vhdx` | VHDX | vhdx | Disk image | 7zip | - | no | Hyper-V disk |
| `vmdk` | VMDK | vmdk | Disk image | 7zip | - | no | VMware disk |
| `vdi` | VDI | vdi | Disk image | 7zip | - | no | VirtualBox disk |
| `qcow2` | QCOW2 | qcow2, qcow | Disk image | 7zip | - | no | QEMU disk |
| `ext` | ext2/3/4 image | ext4, ext2, ext3 | Disk image | 7zip | - | no | Linux ext file system |
| `fat` | FAT image | fat | Disk image | 7zip | - | no | FAT12/16/32 file system |
| `ntfs` | NTFS image | ntfs | Disk image | 7zip | - | no | NTFS file system |
| `hfs` | HFS+ image | hfs | Disk image | 7zip | - | no | Apple HFS/HFS+ file system |
| `apfs` | APFS image | apfs | Disk image | 7zip | - | no | Apple File System |
| `gpt` | GPT disk | gpt | Disk image | 7zip | - | no | GUID partition table disk image |
| `mbr` | MBR disk | mbr | Disk image | 7zip | - | no | Master boot record disk image |
| `img` | Disk image | img, simg | Disk image | 7zip | - | no | Raw or sparse disk image |

Write column `-` means extract/list only.
