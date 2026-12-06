# WPatch regression test matrix: wave 15

> **Wave-22 status, 2026-09-27: three of the keys this document discusses no longer exist.**
> `SkipSplashScreen` and `EnableDebugDirectorGate` were removed outright in wave 22, and
> `BackgroundCakMount` was removed with them, so nothing about any of the three remains in the
> plugin, not the key, not the patch, not the hook. Every row below is the wave-15 reading and is
> left exactly as it read then. `docs/CHANGELOG.md` and `docs/STATUS-MAP.md` carry the current state.

Artifact: `build/WPatch.asi` sha256[:16] `e2666a8db1ed967c`, build id `0xc1c5c104`.
Config set: shipped `WPatch.ini`; 13 game-side keys on, `BackgroundCakMount` inert, `EnableDebugDirectorGate=0`,
movie keys commented out, `Diagnostics=0`.

## Status legend

`static-pass` = verified without the game. `pending` = needs a user-run session. `n/a` = not applicable.
**No row in this matrix is currently marked passed from an in-game playthrough, because no playthrough was run.**

## A. Static / offline rows (verified this wave)

| # | area | check | how | result |
|---|---|---|---|---|
| S1 | build | clean compile, link, reproducible relink, loadable image, import allowlist | `bash build.sh` | **passed** (`BUILD-OK`, `REPRODUCIBLE-OK`, `LOADABLE-OK`) |
| S2 | selftest | 185 checks, summary equals logged PASS count | `build.sh` | **passed** (186 / 0) |
| S3 | INI contract | shipped INI vs the contract the sources declare; 3 keys intentionally absent | `tools/ini_contract_check.sh` | **passed** (19 keys agree) |
| S4 | INI lint | packed-value grammar, section placement | `tools/lint_ini.sh` | **passed** |
| S5 | SEH | 18 barriers in sources -> 17 real handlers in objects | `tools/check_seh.py` | **passed** |
| S6 | IAT sites | every hook's IAT slot still matches the pinned exe | `tools/verify_sites.py` | **passed** |
| S7 | log contract | every log line a reader parses is still written in that shape | `tools/check_log_contract.py` | **passed** |
| S8 | archived boot gates | G7 hooks fired, G8 budget respected, G14 no wedge, G17 burst accounting | `tools/analyze_boot.py` on `analysis/boots/2026-09-12-0750-boot-1c6fa7af.log` | **passed** |
| S9 | negative controls | over-budget, unverifiable-budget, wrong-build-id logs must all be rejected | `analyze_boot.py --expect-fail` | **passed** |
| S10 | new patch sites | `0x1f785b0` bytes, 127-entry table both ends, `0x1c741b5` -> slot `0x297d878`, IsDebug immediate `0x00` | independent re-read against live exe | **passed** |
| S11 | deploy parity | deployed copies match the build | `tools/deploy.sh` | **passed**: deployed 2026-09-14, `DEPLOY-MATCHES-BUILD` |

## B. In-game rows (all pending)

Boot with the shipped INI, then walk each mode. Record the log's `self: build id=` with every result.

| # | mode / path | what to exercise | expected | status |
|---|---|---|---|---|
| G1 | launch -> main menu | boot with all keys on | `init: game patches: 13 applied, 2 skipped`; one `installed` line per new patch; no `FAULT:`; no new crash | **passed 2026-09-14**: `W15-BOOT-VALIDATION.md` |
| G2 | main menu idle 5 min | menu videos, navigation | no stutter regression, no crash, log keeps growing | **passed (log)**: session ran to `t=180000ms` with 0 hook faults |
| G3 | Play Now -> singles match | full match, entrances, weapons | match plays; `AU1` blocks nothing but genuine chainsaw events; no phantom camera drift | pending |
| G4 | Play Now -> a match with a chainsaw-bearing entrance | entrance | chainsaw SFX present if legitimate; if it is lost, set `ChainsawSfxFix=0` and record it | pending |
| G5 | match with heavy camera movement | mouse-look / camera | no phantom movement when the input API is healthy; watch for `GUARD_RAW_INPUT` line (K2) | pending |
| G6 | long session 30 min | menus + matches | event-object growth absent; resident memory flat | pending |
| G7 | load a large mode entry | streaming | `ParallelAssetDecompress` no longer convoys; no asset stall regression | pending |
| G8 | existing save -> play -> restart | progression, roster, creations | save loads; changes persist across restart; no corruption or reset | **passed 2026-09-14**: author confirmed the save was intact after the session; runtime evidence `remote/SAVEDATA`+backup identical (sha `890C4299...`, 1,497,417 B); static evidence 0/18 patch sites in the save path |
| G9 | crash path | if the game crashes | minidump lands locally, nothing uploaded, WER owns the dump | **not triggered**, no crash occurred, so this row is untested rather than passed |
| G10 | every key set to `0` | rollback path | game behaves exactly as pre-WPatch on the same session | pending |
| G11 | `EnableDebugDirectorGate=1` alone | throwaway save | record what changes; revert to `0` | pending |

## What is genuinely unverified, stated plainly

* No in-game load, no save integrity, no rollback run, no playthrough.
* W15-02's failure trigger has never been observed firing (K2).
* W15-01's clamp has never been observed engaging (K3).
* Every performance number (`W15-PERF-SHEET.md`) is blank.
