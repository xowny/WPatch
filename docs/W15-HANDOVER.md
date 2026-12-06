# WPatch handover: wave 15

> **Wave-22 status, 2026-09-27: three of the keys this document discusses no longer exist.**
> `SkipSplashScreen` and `EnableDebugDirectorGate` were removed outright in wave 22, and
> `BackgroundCakMount` was removed with them, so nothing about any of the three remains in the
> plugin, not the key, not the patch, not the hook. Every row below is the wave-15 reading and is
> left exactly as it read then. `docs/CHANGELOG.md` and `docs/STATUS-MAP.md` carry the current state.

For someone who did not do the work. Workspace `D:\DESKTOP\wwe23-mf\wpatch`.

## 1. What this is

WPatch is a freestanding x64 ASI plugin (no CRT, no STL, no RTTI, no exceptions) loaded by the Ultimate ASI
Loader (`dinput8.dll`) already present in the game directory. It applies **game-side** byte patches and inline
detours to `WWE2K23_x64.exe`, plus IAT hooks for a few library calls. Supported executable, asserted by the build:
size 60,611,944, sha256 `5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4`.

## 2. Architecture

```
src/wpatch.h        types, hand-declared KERNEL32 surface, WpConfig, log/status/barrier API
src/patchkeys.h     THE game-side key table: one row per key; everything else is generated from it
src/main.cpp        DllMain -> startup(): SEH init, host dir, log, INI, then wp_patches_install
src/ini.cpp         strict INI parser (unknown keys counted, first occurrence wins, inline comments stripped)
src/log.cpp         log + status rows; wp_status_set / wp_status_dump
src/pe.cpp          host base, module range, IAT slot location, PE identity
src/seh.cpp         resolves __C_specific_handler so every hook body has a real barrier
src/patches.cpp     byte-patch + detour engine (verified writes, conservative x64 length decoder)
src/patches/*.cpp   one module per feature family: render, boot, memory, hygiene, bink, audio, input, oversight
src/hooks.cpp       the Bink movie hooks (IAT) and the movie fast-forward logic
src/selftest.cpp    in-binary test suite; runs in testhost.exe at build time and in-game when Diagnostics=1
```

Two rules that cause a crash or a silent no-op if broken, both enforced rather than documented:

* **A barrier must contain a call.** clang emits an SEH handler only when the `__try` body contains a CALL. A
  purely load/store body compiles to *no* handler and nothing warns, so the source reads as protected while
  providing nothing. `tools/check_seh.py` fails the build if a barrier in the sources did not become a handler in
  the objects. Keep one barrier per function, that is what makes the count exact.
* **A frame must stay under 4096 bytes.** This image has no `__chkstk`. Cross the limit and the link fails with
  `undefined symbol: __chkstk` naming an intrinsic rather than the function. This is why the selftest helpers are
  `WP_NOINLINE` (see `src/selftest.cpp`).

## 3. Build

Use Git Bash (`"C:\Program Files\Git\bin\bash.exe"`). **Do not build from PowerShell**: under
`$ErrorActionPreference='Stop'`, PowerShell 5.1 turns a native command's stderr into a terminating error, so the
exit code after clang is never examined and every build dies with a misleading message.

```
bash /d/DESKTOP/wwe23-mf/wpatch/build.sh          # compiles, links, selftests, all static invariants
bash /d/DESKTOP/wwe23-mf/wpatch/tools/run_gates.sh # the gate suite
```

`build.sh` prints `BUILD-OK` only when every invariant holds: SEH barriers real, relink byte-identical
(`/Brepro`), image loadable, imports limited to KERNEL32/USER32, selftest clean, selftest summary equal to the
logged PASS count, the four named INI guards present, INI lint clean, and the shipped INI still matching the
contract the sources declare. Toolchain: LLVM at `C:/Program Files/LLVM/bin`, Win SDK libs at
`C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/um/x64`, pinned Python via `tools/py.sh`.

**Current state:** `BUILD-OK`, selftest **186 passed / 0 failed**, gates **17 passed / 0 failed**: `ALL-STATIC-GATES-PASSED`, and the artifact is deployed to the game install (see 7).
G6 only (see section 7).

## 4. Configuration

`WPatch.ini` sits next to the game executable; the plugin writes `WPatch.log` beside it. Every packed value is
strict: `0` or `1` (booleans), `0`/`1`/`2` for `ChainsawSfxFix`. Anything malformed keeps the compiled default,
which is **0 = off for every game-side key**, so a missing or unreadable INI installs nothing.

Global: `Enabled`, `Diagnostics`, `SkipSplashScreen`, `ConfigVersion`, plus the three movie keys
(`SkipIntroMovies`, `IntroWindowSeconds`, `SkipMovieNames`) which are **commented out** in the shipped file.

### The 15 game-side keys

| key | id | site (rva unless noted) | effect |
|---|---|---|---|
| `FastFailDeadServers` | GB | `0x35962c0` | 45,000 ms dead-server retry timeout -> 2,000 ms |
| `FixMessagePump` | C1 | `0x1a4acd5`, `0x1a4acfe` | removes two `Sleep(1)` calls around `PeekMessageW` |
| `DisableCrashUpload` | F3 | `0x3000cf0`, `0xde23e7` | upload URL -> loopback, handler arming NOPed; WER keeps local dumps |
| `LazyBootRegistry` | B2 | `0x298c018` | zeroes a family-2 initterm slot (695 x 5608 B of boot construction skipped) |
| `FixEventLeak` | E1 | detour `0x9e4190` | fixes the unbounded Tspe event-object leak |
| `CacheMarkerNames` | C2 | detour `0x2423a0` | 64-entry pointer-keyed marker-name widen cache |
| `ParallelAssetDecompress` | D1 | detour `0x278af0` | releases the global lock around Oodle decompress |
| `BackgroundCakMount` | B1 | `0x282bc0` | **INERT: withdrawn**; key accepted, mounts stay synchronous |
| `FixMovesInit` | E2 | `0x1634a69/75/b75/b81` | NOPs 4 ctor-loop calls; the trailing memset is the surviving pass |
| `SkipBenchmarkProbe` | B4 | `0x2340e9` | removes the `benchmark.dat` probe |
| `SkipBinkSkipDecode` | M1 | `0x1c91334`, `0x1c91343` | drops the decode+wait the Bink skip loop pays for discarded frames |
| `ChainsawSfxFix` | AU1 | detour `0x18f75d0` | tri-state: `0` off, `1` block 5 chainsaw event posts, `2` log only |
| `ClampErrorNameIndex` | **W15-01** | detour `0x1f785b0` | clamps the index into the 127-entry error-name table at `0x14299fa30` |
| `GuardRawInputFailure` | **W15-02** | IAT slot `0x297d878` | zeroes the raw-input buffer when `GetRawInputData` fails |
| `EnableDebugDirectorGate` | **W15-07** | VA `0x14194d29b` | flips the constant-FALSE IsDebug director gate; **ships 0** |

Adding a key: add **one row** to `WP_GAME_PATCH_KEYS(X)` in `src/patchkeys.h`, add the matching line to
`WPatch.ini` and to the contract block in `src/selftest.cpp`, and run the build. The WpConfig field, parse branch,
duplicate counter, installer dispatch, boot `patches: on=` entry and contract selftests are all generated.

## 5. Testing

* `build.sh` runs `testhost.exe` against the built ASI; the log is `testrun/WPatch.testhost.log`.
* `Diagnostics=1` in the INI runs the same suite inside the game: one extra line every 10 s for the first 3 min.
* `tools/analyze_boot.py` validates archived boots (G7/G8/G14/G17 read `analysis/boots/`, never the live log: 
  a live-file read silently turned four green gates red once).
* A new game-side patch should get: an exact expected-bytes window (so it refuses on drift), its own
  `wp_status_set` row, a log line naming the rva, and selftest coverage for any pure logic it introduces.

## 6. Diagnostics: reading a log

`init: game patches: N applied, M skipped`: the count is derived from the key table, never typed. A refused
patch names its rva. `status: <id> = installed|off|failed|<reason>` per feature. `FAULT:` lines are contained
hook faults (the barrier working). `host: game version=1.0.0.0`
is read from the host's own `RT_VERSION` resource by `wp_host_file_version`; a `verinfo:` line explains an
unreadable resource, and the field reads `unknown` rather than guessing. A patch whose key is `0` logs nothing but appears as `OFF (key=0)` in the dump.

## 7. Deployment and G6

`tools/deploy.sh` copies `build/WPatch.asi` and `WPatch.ini` into the Steam install
(`C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23`). G6 verifies the deployed copies match the build, so
**it can only pass after a deploy**. Wave 15 deployed on 2026-09-14: the game install now holds `e2666a8db1ed967c` (86,528 B), the previous files are kept as `WPatch.asi.bak` / `WPatch.ini.bak`, and G6 passes.

## 8. Analysis substrate

* `C:/Users/Admin/ghidra_exports/wwe2k23/<hexVA>.json`: 95,174 decompiled functions with `decompiled`,
  `callers`, `callees`, `data_refs`, `pcode`. Context only: **always** confirm an instruction-level claim against
  live exe bytes.
* `tools/rva.py`: PE section map, RVA<->file-offset, disassembly and xref helpers.
* `analysis/scratch/VERIFIED_SITES.md`: the byte-verified site ledger.
* `analysis/scratch/WPATCH_CANDIDATES_v1.md`: the standing candidate backlog (six audits).
* `analysis/scratch/wave15/`: this wave's raw evidence: `probe_leads_out.txt`, `verify_w15_sites.py` output,
  physics/CAW disassembly dumps.

## 9. Rollback

Keys off, or restore `backup/pre-re-2026-09-14/`. To undo the deploy itself, copy the game folder's `WPatch.asi.bak` back over `WPatch.asi`. The game install is
untouched.
