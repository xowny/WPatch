# WPatch changelog: wave 15

> **Wave-22 status, 2026-09-27: three of the keys this document discusses no longer exist.**
> `SkipSplashScreen` and `EnableDebugDirectorGate` were removed outright in wave 22, and
> `BackgroundCakMount` was removed with them, so nothing about any of the three remains in the
> plugin, not the key, not the patch, not the hook. Every row below is the wave-15 reading and is
> left exactly as it read then. `docs/CHANGELOG.md` and `docs/STATUS-MAP.md` carry the current state.

## wave-15 (2026-09-14): "unblock, consolidate, extend"

Artifact: `build/WPatch.asi`; 86,528 bytes, sha256[:16] `e2666a8db1ed967c`, build id (PE timestamp) `0xc1c5c104`.
Previous reference artifact: `42d90fe26836c69c` (wave-14). **This artifact was deployed into the game install on 2026-09-14** by `tools/deploy.sh`, which printed `DEPLOY-MATCHES-BUILD`; the files it replaced are kept as `WPatch.asi.bak` and `WPatch.ini.bak`.

### Fixed: build/release integrity

* **The tree did not build.** `WPatch.ini` had three keys deliberately commented out by the author
  (`SkipIntroMovies`, `IntroWindowSeconds`, `SkipMovieNames`, disabled because the movie fast-forward is not
  working), while the shipped-INI contract block embedded in `src/selftest.cpp` still declared them, so
  `tools/ini_contract_check.sh` failed the build with
  `BUILD-FAILED (shipped INI drifted from the contract embedded in selftest.cpp)`.
  `tools/ini_contract_check.sh` now has an explicit, documented **exemption list** for intentionally-absent keys,
  and it checks that direction from both ends: a listed key must be marked `EXEMPT-ABSENT` in the contract block,
  every `EXEMPT-ABSENT` marker must be named in the list, and no exempted key may appear as a live key in
  `WPatch.ini`. The three movie keys were **not** re-enabled, that decision is the author's.
* **The shipped INI described a feature that no longer runs.** The `BackgroundCakMount` prose claimed the data
  files mount in the background. Patch B1 was withdrawn on 2026-09-13 after its worker raced the boot thread's
  TOC readers and crashed a boot; the key is accepted but inert. The prose now says so. Key name, value and line
  position unchanged.
* **`undefined symbol: __chkstk` on link.** `wp_selftest_run`'s frame reached `0x1018` = 4120 bytes, because the
  static `test_*` helpers are each called once and were inlined into it, adding their scratch buffers together.
  Above 4096 bytes clang emits `call __chkstk`, which does not exist in a freestanding image.
  Fixed structurally: the 14 test helpers are now `WP_NOINLINE`, so each keeps its own small frame and the
  4096 ceiling cannot be re-crossed by *adding* a test. Measured before: `mov eax,0x1018 / call __chkstk /
  sub rsp,rax`.
* **`WPATCH_VERSION` had outlived its own purpose.** It read `0.1.0` from the first build through
  wave 14, so a startup banner could not say which artifact produced a log: the one job it has. It is now
  `0.15.0`, with the middle number defined as the audit wave. Nothing parses this string as a contract:
  `tools/analyze_boot.py` asserts only that a banner exists, and `tools/check_log_contract.py` renders its own
  synthetic banner value, so its round-trip test cannot be confounded by the real version. The archived logs in
  `analysis/boots/` keep the version they shipped with.
* **The `__chkstk` frame failure had no guard.** `undefined symbol: __chkstk` names an intrinsic and an object,
  not the function that grew, so the 2026-09-14 occurrence cost a manual `llvm-objdump` to find
  `mov eax,0x1018` (4120 bytes, 24 over the 4096 limit) in `wp_selftest_run`. Added `tools/check_frames.py`,
  which reads the objects, finds every relocation naming `__chkstk`, and names the containing function: wired
  into `build.sh` before the link. `tools/check_frames_control.sh` **builds an object that must fail it** and
  stops the build if the checker ever passes that object: the first version of the checker assumed the ELF
  `Relocation { Offset: / Symbol: }` block form while `llvm-readobj` prints COFF relocations as one line inside
  a section block, so it matched nothing and reported `FRAMES-OK` on an object that referenced `__chkstk`
  outright. A guard for an invisible failure class that silently stops guarding is worse than none.
* **`bash build.sh` failed under Git Bash for a shell reason, not a plugin reason.** Git Bash rewrites
  `/nologo`, `/DLL`, `/Brepro`, `/DEBUG`, `/OUT:` into `C:/Program Files/Git/...`, so the link died with
  `could not open 'C:/Program Files/Git/nologo'`. `build.sh` now exports `MSYS_NO_PATHCONV=1`.

### Changed: architecture

* **The game-side key list is now declared once.** It used to be written out by hand in five places
  (`WpConfig` fields, the `ini.cpp` parse chain plus its per-key duplicate counters and defaults, the
  `patches.cpp` installer ladder, the `main.cpp` name array plus two hardcoded `12`s, and the contract block
  plus contract selftests in `selftest.cpp`). Adding a key meant five edits and the failure mode was silent:
  a hardcoded array bound of `11` once outlived the key it counted, the spare iteration read past the array,
  the access violation inside `DllMain` was swallowed by the ASI loader, and the game ran on unpatched
  (2026-09-13). All five sites are now generated from `src/patchkeys.h` (`WP_GAME_PATCH_KEYS(X)`), the length is
  derived and never typed, and `tools/ini_contract_check.sh` reads the same table as text. Adding a key is one row.
* **One additive detour-engine extension.** `wp_detour_at` refused every RIP-relative operand except the `/GS`
  cookie load, which made any function whose prologue contains `lea reg,[rip+disp32]` undetourable.
  It now relocates `48 8D 0D disp32` (`lea rcx,[rip+disp32]`) as `movabs rcx,<absolute target>`:
  same destination, writes only `rcx` (the register the original instruction wrote) and no flags. Every other
  RIP-relative shape still refuses, pinned by the new selftest `detour_rip_other_shape_refused`.

### Added: the startup log names the game version

* The handover contract asks the loader log to record **mod version, game version and applied patches**. The log
  carried the first and third; the host's PE timestamp/checksum/size identify a build exactly but are not a
  version anyone can compare against a patch note. `src/pe.cpp` gained `wp_host_file_version`, which walks
  `RT_VERSION -> VS_FIXEDFILEINFO` and logs `host: game version=1.0.0.0`. The `StringFileInfo` tree that holds the
  "FileVersion" string is deliberately not walked: four more nested structures and their padding rules, for the
  same four numbers already sitting at fixed offsets. Every step is bounded, the walk runs inside one barrier, and
  it degrades to `game version=unknown` rather than guessing. The pure formatter is pinned by selftest
  `version_format`, including that a buffer too small for the whole string still comes back terminated.
  Verified without the game: an independent Python walk over the real file returns
  `sig=0xfeef04bd ms=0x00010000 ls=0x00000000` -> `1.0.0.0`, the same value pefile reports.
* Fixed the one thing that addition broke: `pe.cpp` had never carried a barrier before, so it lacked the
  `-Wlanguage-extension-token` suppression every other barrier-bearing file has. The build went from clean to one
  warning; the pragma is now present and the build is clean again.

### Added: three new game-side patches, each independently config-gated

| INI key | id | site | what it changes | ships as |
|---|---|---|---|---|
| `ClampErrorNameIndex` | W15-01 | head detour at rva `0x1f785b0` | clamps an unclamped index into the 127-entry error-name table at `0x14299fa30`; in-range lookups are untouched | `1` |
| `GuardRawInputFailure` | W15-02 | IAT hook on `USER32!GetRawInputData`, slot rva `0x297d878` | on a failed call, zeroes the caller's output buffer so stale bytes cannot replay as mouse movement; the return value is passed through unchanged | `1` |
| `EnableDebugDirectorGate` | W15-07 | immediate at VA `0x14194d29b` | flips the constant-FALSE `DirectorCondition_GameType_IsDebug` body to TRUE so debug-gated director content can be evaluated | `0` (opt-in) |

`ClampErrorNameIndex` re-derives the table length at install time (127) and refuses on any other number, so a
future build cannot leave the clamp quietly cutting valid names off or quietly leaving the overrun open.

### Live validation: 2026-09-14 11:00

The artifact was deployed (`tools/deploy.sh` -> `DEPLOY-MATCHES-BUILD`) and then run by the author for a session of
at least three minutes. Full record: `docs/W15-BOOT-VALIDATION.md`; archived log
`analysis/boots/2026-09-14-1100-boot-wave15-validated.log` (16,940 B, sha256[:16] `181485420FA24A5E`).

```
WPatch 0.15.0
self: build id=0xc1c5c104 checksum=0x0 image_size=0x25000
host: game version=1.0.0.0 (from the host's RT_VERSION resource)
ini: 6316 bytes, 19 keys applied, 0 keys ignored, 93 comments, 0 inline comments stripped, 0 duplicates
patch: CLAMP_ERROR_NAME installed - ... table at rva 0x299fa30 re-measured at 127 entries
patch: GUARD_RAW_INPUT installed - IAT hook on USER32!GetRawInputData at slot rva 0x297d878
       (real=0x00007fff0f8b2b60 -> 0x00007ffefc2b7b40), one call site rva 0x1c741b5
init: game patches: 13 applied, 2 skipped (key=0 or refused)
status totals: 15 installed, 2 off, 0 failed, 0 NOT-TRIED
selftest: done - 186 passed, 0 failed
shutdown: 1 deliberate selftest probe fault(s) excluded; hook faults seen this session: 0
au1: chainsaw event Play_sfx_CS6255_chainsaw blocked
```

`self: build id=0xc1c5c104` matches the deployed build id, so that log describes the artifact this wave built.
Both new patches bound at runtime, the in-game copy of the suite passed 186/186 on the game's own threads, and a
session of >=180 s ended with zero hook faults and a normal shutdown block. The two new guards were armed but
never triggered: `GetRawInputData` never failed, and no out-of-range error index arrived. Those are results, not
gaps, and in the second case the install line independently confirms the clamp is live with the table
re-measured at 127 entries.

### Verification

| check | before | after |
|---|---|---|
| `bash build.sh` | `BUILD-FAILED (shipped INI drifted...)` | `BUILD-OK` |
| selftest | 176 passed / 0 failed | **186 passed / 0 failed** (+9) |
| `tools/run_gates.sh` | not reachable (build failed) | **17 passed, 0 failed** |
| INI contract | drift failure | `INI-CONTRACT-OK (19 keys agree, 3 intentionally absent)` |
| SEH barriers | 15 | 18, all real handlers |
| imports | KERNEL32 | KERNEL32 (unchanged) |
| reproducibility | - | `REPRODUCIBLE-OK`, relink byte-identical |
| loadable image | - | `LOADABLE-OK` |

All seventeen gates pass, including **G6 deploy-verify**, which compares `build/` against the files in the Steam install and can only pass once they match. It went green the moment the user asked for the deploy: `tools/deploy.sh` -> `deploy: WPatch.asi matches the build (e2666a8db1ed967c)` / `deploy: WPatch.ini matches the build (9253fcdb9cdd4ce2)` -> `DEPLOY-MATCHES-BUILD`.
