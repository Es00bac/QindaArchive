<!-- SPDX-License-Identifier: LGPL-3.0-or-later -->
# Backend brief (for engine work packages)

QindaArchive is a QindaTK (Qt 6 / QML) archive manager for the QindaQt
desktop. Archive work happens in **engines** behind one interface; a service
layer (`src/core/archive_service.*`, not yours) picks an engine per format and
operation, falls back to the next engine on `Status::Unsupported`, asks the
user for passwords, and handles overwrite conflicts itself.

Read first: `src/core/engine.h` (the contract), `src/core/archive_types.h`
(value types), `src/core/operation_context.h`, `src/core/process_runner.h`,
`src/core/format_registry.cpp` (format ids, which engines are listed for each),
`src/core/path_safety.h`, `tests/test_support.h`, `tests/tst_detector.cpp`
(test style).

## Rules

1. **Own only your files.** Edit only the engine source files and test files
   named in your task. Do not edit `engine.h`, `archive_types.h`,
   `engine_factories.h`, `format_registry.*`, `CMakeLists.txt` or anyone
   else's engine. If the contract truly needs a change, describe it in your
   final report instead.
2. **No sub-agents, no forks.**
3. **Builds:** use your own build dir:
   `cmake -S . -B build/<your-id> -G Ninja -DCMAKE_BUILD_TYPE=Debug -DQINDAARCHIVE_APP=OFF -DBUILD_TESTING=ON`
   then `cmake --build build/<your-id>` and `ctest --test-dir build/<your-id> -R <your tests> --output-on-failure`.
   Never pass `-j`/`--parallel` or change MAKEOPTS (user requirement). Re-run
   cmake after adding a file (sources are globbed). Other agents build in
   parallel; a compile error in someone else's file is not yours to fix —
   wait a minute and rebuild, or report it.
4. **Do not commit** and do not run git commands that change state.
5. **No installs.** Do not `emerge`, `pip install`, download binaries or edit
   `/etc`. Tools that are missing are tested with `QSKIP`.
6. Every file: `// SPDX-License-Identifier: LGPL-3.0-or-later` first line;
   ≤ 500 non-blank lines per file (split into `<engine>_parse.cpp` etc. —
   any `src/core/engines/*.cpp` you create is picked up by the glob).
7. C++20, Qt 6.11, namespace `qa`. Put helpers in an anonymous namespace.
   Use `AGENT-NOTE:` comments for surprising tool behaviour you discovered.

## Engine requirements

- **Paths:** every listed path goes through `normalizeEntryPath()`. Report
  directories as entries with `isDir = true` when the tool lists them.
- **Listing:** fill what the tool knows: size, packedSize, modified, mode
  (`S_IFDIR|0755` style bits when the tool gives Unix permissions),
  attributes, encrypted, method, crc, link target. Fill `ArchiveInfo`
  (formatName, solid, encryptedEntries/encryptedHeaders, multiVolume,
  comment, method, physicalSize, extra facts).
- **Passwords:** never let a tool prompt. Always pass the password argument
  (or a dummy that cannot succeed when none was given) and keep stdin
  closed. No password + encrypted → `PasswordRequired`; password given and
  rejected → `WrongPassword`. A data-encrypted archive must still *list*
  without a password when the format allows it.
- **Extract:** `ExtractRequest::destination` is an existing EMPTY directory.
  Extract there with full paths, overwriting freely (the service merges
  later). `entries` empty = everything; otherwise exactly those entry paths
  (folders are passed together with all their descendants). Large selections
  must not overflow the command line — use `TempListFile` (@listfile) when
  the tool supports it. Disable wildcard interpretation of names when the
  tool has a switch for it. Preserve permissions/mtimes and symlinks.
- **Progress & cancel:** call `ctx.setPhase()` once, then `setFraction()` or
  `setBytes()` and `setCurrentItem()`. `runProcess()` kills the child when
  `ctx.cancel()` is called; return `Status::Cancelled` and delete partial
  output you created (a half-written new archive or temp file).
- **Create:** `CreateRequest::items` are `{absolute source, archive path}`;
  a directory source contributes its whole tree under its archive path. The
  usual case is archivePath == source basename, all from one parent folder;
  also support archivePath with a folder prefix ("docs/report.pdf") — e.g.
  by running the tool inside a temp staging directory that mirrors the
  prefix, or by renaming inside the archive afterwards; document the
  method. Write to a temp name next to the target and rename on success.
  Honour `CompressionOptions` (level 0–9 scale mapped to the tool's scale,
  method id from the registry's `methods`, solid, threads, password,
  encryptHeaders, volumeSize, comment, storeSymlinks); add a warning to the
  Result for options the tool cannot honour.
- **Update:** deletes / renames / newFolders / adds on an existing archive,
  in that order. Prefer the tool's in-place commands; otherwise rewrite to a
  temp file and atomically replace. `capabilities()` must be honest per
  format — the UI enables Add/Delete/Rename buttons from it.
- **Errors:** map tool exit codes and messages to `Status` (Corrupt for
  CRC/data errors, NotFound, Failed with the tool's message). Put the tool's
  output tail (`ProcessResult::tail()`) in `Result::details`.
- **probe():** cache the result (thread-safe, e.g. `std::call_once` or a
  function-local static). `version` from the tool's banner, `programs` with
  resolved paths, `missingHint` naming the Gentoo package
  (e.g. "Install app-arch/unrar").

## Tests

Write `tests/tst_engine_<id>.cpp` (QtTest, `QTEST_GUILESS_MAIN`). Build fixtures
with `qa::test::makeSampleTree()` in a `QTemporaryDir`, and for read-only
engines create archives with the real tools via `QProcess` in the test.
Cover at least, per supported format: list (paths match, dirs flagged,
sizes), full extract + `compareTrees()`, selected-entry extract, encrypted
archives (missing / wrong / right password), test(), create round trip with
options, update operations, cancellation of a long operation
(`largeFile` or a pre-cancelled context), and Unicode/space names.
`QSKIP` when a tool is absent. Tests must finish in well under a minute.
