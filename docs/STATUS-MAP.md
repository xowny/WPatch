# WPatch: status map

> Sections 1-2 were written at **wave 16**. The startup-movie fast-forward row
> below was added at **wave 18** and restated at **waves 20 and 21**, and its state is the
> current one. **Wave 22 (2026-09-27)** removed three keys: `SkipSplashScreen`,
> `BackgroundCakMount` and `EnableDebugDirectorGate`, so section 2 carries three removal
> rows and the derived boot count is restated below.

Code state at the freeze point. Every "implemented" row names an artifact and the check that covers it. Every
"blocked" row names what blocks it. This file is meant to be compared against the tree, not read as history.

## 1. Plugin subsystems

| subsystem | state | artifact | covered by |
|---|---|---|---|
| loader / startup sequence | implemented | `src/main.cpp` | boot log lines; `selftest` |
| INI parse + key contract | implemented | `src/ini.cpp`, `src/patchkeys.h` | `ini_contract_check.sh`, `INI-CONTRACT-GUARDS-OK`, `contract_patch_keys_parser_live` |
| logging + status rows | implemented | `src/log.cpp` | `test_format` (12 checks after wave 16) |
| PE identity / version resource | implemented | `src/pe.cpp` | `version_format`; live log line `host: game version=` |
| exception barriers | implemented | `src/seh.cpp` | `check_seh.py`, 19 barriers |
| byte-patch engine + detour engine | implemented | `src/patches.cpp` | `detour_rip_other_shape_refused`; per-site expected-byte asserts |
| IAT hooking | implemented | `src/hooks.cpp`, `src/patches/input.cpp` | `verify_sites.py`; live `GUARD_RAW_INPUT` install line |
| selftest harness | implemented | `src/selftest.cpp` | 1155 checks, accounting enforced |
| stack-probe gate + its control | implemented | `tools/check_frames.py`, `tools/check_frames_control.sh` | `FRAMES-OK` / `FRAMES-CONTROL-OK` |
| network observation (**scaffolding, not a feature**) | implemented, ships **no** suppression | `src/patches/net.cpp` | `net_wide_to_ascii_bounds`, `net_request_line_shape`; live `net: observation installed` line, **only when `Diagnostics=1`** |
| D3D12 render-target census (**scaffolding, not a feature**) | implemented; observes and logs only, **dispatches nothing** | `src/d3d12/`, `src/patches/gfx.cpp` | 84 module selftests; `w27_check_generated.py` (`NO-HAND-TYPED-INDEX`); live `gfx:` lines, **only when `Diagnostics=1`** and **only after a boot that has not happened yet** |
| GTAO / SSS shaders | authored, compiled, embedded, **not dispatched** | `shaders/gtao/`, `shaders/sss/` | `w27_check_blobs.py` (`BLOBS-MATCH`); held back until the census reports the real G-buffer formats |
| generated vtable indices | generated | `tools/w27_vtable_index.py` -> `src/generated/w27_vtable_index.h` | `VTABLE-INDEX-OK`; pinned by **G29** (`w27_verify_dispatch_indices.py`, re-derives from the SDK) and **G30** (`w27_vtbl_oracle.py`, which asks the **compiler**: `sizeof` per struct, `offsetof` per method); **G31** plants four defects and requires G30 to catch them. The generator's own 8 `CONTROLS` are **self-consistency, not verification**: on 2026-10-01 they all re-ran the parser that produced the wrong indices and agreed with it |

## 2. Game-side patches

| key | site | state | live-verified |
|---|---|---|---|
| `FastFailDeadServers` | rva `0x35962c0` | implemented, shipped `1` | yes (boot log) |
| `FixMessagePump` | `0x1a4acd5`, `0x1a4acfe` | implemented, shipped `1` | yes |
| `DisableCrashUpload` | `0x3000cf0`, `0xde23e7` | implemented, shipped `1` | yes |
| `LazyBootRegistry` | `0x298c018` | implemented, shipped `1` | yes |
| `FixEventLeak` | detour `0x9e4190` | implemented, shipped `1` | yes |
| `CacheMarkerNames` | detour `0x2423a0` | implemented, shipped `1` | yes |
| `ParallelAssetDecompress` | detour `0x278af0` | implemented, shipped `1` | yes |
| `FixMovesInit` | `0x1634a69/75/b75/b81` | implemented, shipped `1` | yes |
| `SkipBenchmarkProbe` | `0x2340e9` | implemented, shipped `1` | yes |
| `SkipBinkSkipDecode` | `0x1c91334`, `0x1c91343` | implemented, shipped `1` | yes |
| **startup-movie fast-forward** (`SkipIntroMovies` / `IntroWindowSeconds` / `SkipMovieNames`) | `hook_BinkOpen` + `BinkWait`/`BinkShouldSkip`/`BinkNextFrame`/`BinkClose` | implemented, keys ship live, **user-confirmed on screen on the wave-20 build `0xbfde4952`, and unrecorded in the log**: the user booted that build and reported the mod working, which is a human visual confirmation of the screen. **No boot log for that run was ever archived**: `analysis/boots/` holds nothing newer than the 2026-09-27 18:35 wave-19 boot, so the six V1 log criteria have no verdict for the build that was actually seen and the feature is not verified end to end from a log. History, kept: the 2026-09-27 16:56 boot froze the menu background and did not skip the intro (wave 19's V1 REJECTED. Wave 19 changed three things) the skip threshold 2000 -> 600 frames, a terminal latch in `BinkWait` gated on the film's own end, and the movie slot's state reset on every open. Wave 20 removed that latch outright: `wp_movie_should_declare_finished`, `total_skipped` and its `hook_BinkWait` branch are gone, so the writer emits four close reasons (`at-last-frame`, `budget-exhausted`, `wall-capped`, `still-under-budget`) plus an empty one for a never-forced film, and `total-skipped` cannot be produced by any code path | **screen: yes**: the user booted `0xbfde4952` and reported the mod working. **log: no**, no boot log for that run was ever archived, so the log-side criteria remain unrecorded. Every log criterion is blind to the screen, which is why the 18:35 boot passed all six and was still frozen; neither witness substitutes for the other |
| `ChainsawSfxFix` | detour `0x18f75d0` | implemented, shipped `1` (tri-state) | yes: `au1: chainsaw event ... blocked` |
| `BackgroundCakMount` (B1) | `0x282bc0` | **removed in wave 22 (2026-09-27)**: withdrawn 2026-09-13 and inert since; the KEY is gone too, so nothing about it remains in the plugin: not the row, not the installer, not the `B1_CAKMOUNT withdrawn` log line | n/a; removed. Tombstone in `src/patches/boot.cpp`; the site is in `analysis/scratch/VERIFIED_SITES.md` |
| `ClampErrorNameIndex` | detour `0x1f785b0` | implemented, shipped `1`, **hardening** | installed; clamp never observed firing |
| `GuardRawInputFailure` | IAT slot `0x297d878` | implemented, shipped `1` | installed; API failure never observed |
| `EnableDebugDirectorGate` (W15-07) | rva `0x194d29b` | **removed in wave 22 (2026-09-27)**: it flipped the director condition `GameType.IsDebug` from a hardcoded FALSE to TRUE, what that enables downstream was never verified, and it could break or hang a scene, so an unproven opt-in was removed rather than kept | n/a: removed |
| `RecoverFactionLockouts` (G1-A3) | rva `0x1f7240d`, 13B `02`x13 -> `00`x13 | **removed in wave 21**: the MyFaction online service it existed for is gone; the game-side key table went 21 rows -> 20 and the INI key went with it. The removal rests on a premise that was partly wrong: 5 of the 13 codes it reclassified are generic command-execution preconditions, so this is a behaviour change rather than a provable dead-code deletion (the changelog's wave-21 section carries the full reading and the two bounds that cut the other way) | n/a; removed. `src/patches/oversight.cpp` carries the tombstone at the code's old home; `analysis/scratch/VERIFIED_SITES.md` carries the site |
| `ClampBodyPartIndex` | detour `0x3051d0` | implemented, shipped `1`, **hardening**, **deployed 19:26** | not yet live-verified: the wave-15 boot predates the deploy |

`SkipSplashScreen` has no row in that table because it is a `LoadImageA` hook, not a
game-side key, and it is **removed in wave 22 (2026-09-27)**. The honest reason is that
the retail build already fails the `splash.bmp` load, because the file is not shipped, so
the hook reproduced shipped behaviour and saved one filesystem probe that could only
fail. It was not a feature doing real work. The key and the hook are both gone.

`init: game patches: 18 applied, 0 skipped` is the expected line on the current
**18-row** key table, and it is the first time in this project's history that nothing is
skipped. It is derived, not observed, and a reader can check the arithmetic against
`src/patchkeys.h`: `WP_GAME_PATCH_KEYS` held 20 rows after wave 21, and wave 22 removed
two of them (`BackgroundCakMount` and `EnableDebugDirectorGate`), so it holds 18; count
the `X(...)` rows of the table itself, which is what `WP_GAME_PATCH_KEY_COUNT` counts.
All 18 remaining rows ship `1`, and the user has set `ClampBodyPartIndex=1` in their own
deployed INI, which was the last key sitting at `0` there, so nothing is left to skip.

The three skips this replaces were: the withdrawn `BackgroundCakMount`, whose installer
refused; `EnableDebugDirectorGate`, the only row shipping `0`; and `ClampBodyPartIndex`,
set to `0` in the user's own INI. The first two are off the table and the third is on, so
there are none now. Before the removal the line read `17 applied, 3 skipped` on the 20-row
table, and the 21-key builds before that logged `18 applied, 3 skipped` in every boot from
2026-09-15 onward.

Your own boot log is the authority: this line depends on the keys in the deployed INI, so a
different count means your INI differs from the one this was counted against, not that the
build is wrong. If it does differ, this line is what is stale: restate it from your log,
not from this one.

## 3. Analysis tooling

| tool group | state | files |
|---|---|---|
| frame/stack gate + control | implemented | `tools/check_frames.py`, `tools/check_frames_control.sh` |
| site verification, INI contract, SEH, loadable, log contract | implemented | `tools/*.py` as invoked by `build.sh` / `run_gates.sh` |
| call-site survey (unchecked-index findings) | implemented | `tools/w16_*.py` |
| 2K26 comparison probes | implemented, parked | `tools/w26_*.py` (13 tools) |
| archive (`.cak`) reader | **blocked** | see section 5 |

## 4. Repository-level art of record

| | |
|---|---|
| findings ledger | `docs/FINDINGS-LEDGER.md` (consolidated) |
| wave-15 findings detail | `docs/W15-FINDINGS.md` |
| changelog | `docs/CHANGELOG.md` |
| build/run | `docs/BUILD-RUN.md` |
| pre-boot checklist + freeze | `docs/PREBOOT-CHECKLIST.md` |
| handoff | `docs/HANDOFF.md` |
| raw evidence | `analysis/scratch/wave15/` (49 files), `analysis/boots/` |

## 5. Blocked, with the reason

| item | blocked by | next step |
|---|---|---|
| `.cak` archive reader -> roster diff | the container's payload is Oodle-compressed and the block offsets were not located. Six angles tried: header-as-offsets (falsified), printable scan (metric corrected), name-hash constant (falsified), header-transform (retracted), TOC-handler trace (progress), direct vendor decoding (harness works, no block found) | read the seek offset out of the loader's callees rather than searching for it |
| W15-13 clamp | not reachable; all 224 call sites pass constants in `[0,59)`. Shipping a detour on 224 sites for an unreachable defect is a worse trade than the defect | none; closed |
| performance numbers for any patch | no measurement instrument; the log carries no clock | `tools/measure_boot.ps1`, run by the author, two rows with one key changed |
| per-mode regression rows | needs the author's account of what was played | one boot on each mode |

## 6. Known defects accepted, not fixed

| id | what | why not fixed |
|---|---|---|
| - | `wp_format` had no field width, so `%02x` printed literally | **fixed in wave 16**: see changelog |
| - | `%s` inside a `%S`-quoted string | not a defect; `%S` escapes; no caller needs nested quoting |
| K9 | G6 reads red when the game folder's INI is edited locally | correct behaviour; the gate is right to report the difference |
