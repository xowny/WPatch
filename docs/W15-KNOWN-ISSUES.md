# WPatch known issues: after wave 15

> **Wave-22 status, 2026-09-27: three of the keys this document discusses no longer exist.**
> `SkipSplashScreen` and `EnableDebugDirectorGate` were removed outright in wave 22, and
> `BackgroundCakMount` was removed with them, so nothing about any of the three remains in the
> plugin, not the key, not the patch, not the hook. Every row below is the wave-15 reading and is
> left exactly as it read then. `docs/CHANGELOG.md` and `docs/STATUS-MAP.md` carry the current state.

Artifact under test: `build/WPatch.asi` sha256[:16] `e2666a8db1ed967c`, build id `0xc1c5c104`.

## Nothing below has been validated in-game

No game launch happened in this wave. Every item marked **pending** needs one boot by the user. That is not a
formality: the wave-14 lesson was that a patch can install cleanly, log correctly, and still be wrong.

| # | issue | why it is open | what closes it |
|---|---|---|---|
| K1 | ~~Boot validation pending~~: **closed 2026-09-14** | The plugin has now run with both new keys armed | `init: game patches: 13 applied, 2 skipped`, one `installed` line per new patch, `status totals: 15 installed, 2 off, 0 failed, 0 NOT-TRIED`. See `W15-BOOT-VALIDATION.md` |
| K2 | ~~`GuardRawInputFailure` trigger never observed~~: **closed, observed not to fire** | One real session produced no `GUARD_RAW_INPUT first ... failure intercepted` line, so `GetRawInputData` did not fail during it | nothing further: the patch is installed and inert, which is the documented outcome |
| K3 | ~~`ClampErrorNameIndex` never observed clamping~~; **closed, observed not to fire** | No line naming a clamped index appeared, so no caller sent an error index outside `[0,126]` in that session | nothing further: the install line confirms the clamp is armed and the table re-measured at 127 |
| K4 | `EnableDebugDirectorGate` effect unknown | Flipping the gate to TRUE enables director branches that were never exercised by design | Set to `1` **deliberately, alone**, in a throwaway save; record what changes. Default stays `0` |
| K5 | No perf numbers for anything | No instrument was run against the game this wave | `W15-PERF-SHEET.md` names the method; the numbers require the user's machine |
| K6 | ~~Save/state integrity untested~~: **closed 2026-09-14** | The author confirmed after the session that the save and progression were intact, and the evidence agrees: `remote/SAVEDATA` + an identical backup (1,497,417 B each, sha `890C4299...`) written inside the patched session, and 0 of 18 patch sites inside or reachable from the save path (`tools/save_path_check.py`) | nothing further |
| K7 | W15-04 autosave and W15-05 replay ring are **parked, not cleared** | A change there can alter persisted data and cannot be validated without a game run | A `Diagnostics=1` trace of autosave/replay call counts and bytes written, so any change has a baseline |
| K8 | ~~`WPATCH_VERSION` still `0.1.0`~~; **closed** | It had already landed as `0.15.0`; an earlier draft of this document claimed otherwise without re-reading the define, and that draft is the only place the wrong claim ever existed | nothing further; the artifact carries `0.15.0` |
| K9 | G6 (deploy-verify) reads red again after the boot | The author edited the game folder's `WPatch.ini` after the deploy (6,316 B, `Diagnostics=1`) so it no longer matches the shipped template (7,530 B, `Diagnostics=0`) | **Leave it.** G6 compares the game folder against the build and is right to report the difference; re-running `deploy.sh` would overwrite the author's Diagnostics setting |
| K10 | The `.unlazy/v0.1/GATES.md` ledger's G5 EVIDENCE line still quotes the old `INI-CONTRACT-OK (7 keys ...)` text | The `CHECK` command is unchanged so the ledger gate passes, but the quoted evidence is stale | Refresh the quoted evidence when the ledger is next touched |
| K11 | W15-13 / W15-14 are **unchecked-index candidates whose reachability is unproven** | The defect shape is byte-proven; whether any caller ever passes an out-of-range id was not established | A caller-value survey of `FUN_141418550`'s 240 callers, then the clamp reuses the W15-01 detour engine extension |
| K12 | The P2/P3/P4 sweep results (93/101/92 hits) are **untriaged** | Pattern matches, not findings; reporting them as defects would be the keyword-matching error this project has already paid for | Triage each class the way P1 was triaged, or leave them documented as unassessed |

## Rollback

Every change is reversible without code surgery:

1. **One feature at a time**: set that key to `0` in `WPatch.ini` and relaunch. `Enabled=0` turns everything off at once.
2. **Whole build**: restore `backup/pre-re-2026-09-14/` (39 files: `WPatch.ini`, `src/**`, `build.sh`, `tools/**`).
3. **Deployed copy**: the game install now holds this wave's artifact `e2666a8db1ed967c`. The files it replaced are preserved as `WPatch.asi.bak` and `WPatch.ini.bak` in the game folder; putting an older artifact back is a copy, not a rebuild.

## Standing behaviour worth remembering

* `BackgroundCakMount=1` is **inert**. B1 was withdrawn; the key is accepted and does nothing. This is intentional,
  and the INI now says so.
* `SkipIntroMovies`, `IntroWindowSeconds`, `SkipMovieNames` are **commented out** in the shipped INI. The movie
  fast-forward is off by default and the INI contract exempts those three keys explicitly rather than pretending
  they ship.
