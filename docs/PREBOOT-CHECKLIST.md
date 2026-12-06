# WPatch: pre-boot checklist and freeze note

## Current state: wave 18 (2026-09-15). This supersedes every section below.

The build facts in this section are the current build's, restated from `build/build-receipt.txt` on 2026-09-27. The heading keeps its wave-18 wording because `tools/check_doc_artifacts.py` keys this region's start marker on this line.

Read this section first. The freeze note, the checklist table and the "what the
log should say" block further down all describe **wave 16** and will send you
looking for a build id this boot does not print. They are kept as that wave's
record, not restated, so their age stays visible.

| | |
|---|---|
| artifact | `build/WPatch.asi`: **385024 bytes**, sha256[:16] `ed10c92e311d5921`, build id **`0xe35f55e1`** |
| selftest | **1155 passed, 0 failed** |
| gates | **66 of 66 gates passed**, `ALL-STATIC-GATES-PASSED` (re-run 2026-10-05, after the 2D-route retirement dropped G39: see below). That number describes the last full run, before `reshade/` was removed; the ReShade effect gates went with it, so the suite now runs 47 gates and this receipt has not been regenerated. The count fell from 67 because `G39 sss installer against scratch copies` was **removed, not repurposed**: its entire subject was `tools/install_sss.py`, deleted with the other two fake installers, and keeping it with the installer calls stubbed would have scored in the receipt exactly like a working gate while inspecting nothing. |
| deployed | **no.** The game install is not present on the machine that built this, so nothing was copied into a game folder; `WPatch.asi` sha256[:16] `ed10c92e311d5921` is the build, not a deployed copy. **ONE** INI divergence is declared and intentional: `Diagnostics=1` (template ships `0`), and it is **required**, not a preference: `main.cpp:328` only calls `wp_patch_gfx_install` when it is on, so at 0 there is no census at all. `ClampBodyPartIndex` now reads `1` in BOTH files and `DumpDecodedOodle` reads `0` in both, so neither is a divergence any more. An earlier revision of this row claimed three divergences and asserted `ClampBodyPartIndex=0` with "the shipped file really does read `0`, so any note claiming it is now `1` is wrong", that assertion was true when written and is **false against both files today**; read the two files rather than this row. |
| movie keys | `SkipIntroMovies=1`, `IntroWindowSeconds=90`, `SkipMovieNames=None`: armed, and the reason for the next boot |

### What the next boot is for

**Two shipped things in this build have never run in the game.** "Deployed,
byte-identical" above is TRUE; it is a different claim from "confirmed working",
and neither of these is the latter:

| | what is unverified | why no test covers it |
|---|---|---|
| bind-time census | that the corrected 5-argument `OMSetRenderTargets` hook resolves real slots | the 2026-10-01 boot removed the device; only a real boot proves the fix |
| `namebind` hook, rva `0x1b43fc0` | **nothing about the ABI.** Settled statically on 2026-10-05: all four call sites disassembled and the declared seven-argument signature confirmed from the bytes (`analysis/re/NR-CALLSITES.md`) | what remains is the RESOURCE POINTERS those call sites evaluate to at runtime, which no static reading can produce |

**The crash-on-first-AO-pass hazard is RETIRED, and it was the right thing to
retire before the boot rather than after.** It was: a wrong seven-argument reading
meant the first real AO pass reading `nameA` as garbage and dereferencing it.
`analysis/re/NR-CALLSITES.md` settles it from the bytes: arguments 1-4 in
rcx/rdx/r8/r9, arguments 5/6/7 written by the caller at its [rsp+0x20]/[0x28]/[0x30]
and read at [rsp+0x50]/[0x58]/[0x60] across the -0x28 prologue displacement, which
is exactly where Win64 puts stack arguments five, six and seven. The 15-byte pin
never supported that; it only ever proved the bytes match.

**What the boot is actually for now, and it is narrower:** the RESOURCE POINTERS
the four call sites evaluate to at runtime. No static reading produces those. It
does not need `GBufferNormals` specifically: `0x1adca2f` is already known to be
the only site that binds it, statically, but it must be seen bound once to a
resource the census also describes. The boot's purpose is specifically to produce
real lines of this shape:

gfx: namebind res=<ptr> name=<NAME> namelen=<n> idx=<0..2> state=<first|added|changed|steady|removed> prev=<ptr>
gfx: namebind heartbeat calls=<n> pairs=<n> accepted=<n> ... | dropped: null=<n> unreadable=<n> unprintable=<n> ...

**What closes `G20`:** a line whose `name=` field reads `GBufferNormals`. Until one
does, `analysis/re/gbuffer-roles/REPORT.md` keeps that role UNRESOLVED and
`wp_gfx_dispatch` stays **unfired by design**: dispatching a compute pass against
an unidentified texture produces garbage, and shipping that is worse than
shipping nothing.

The startup-movie fast-forward is built and gated, but **its first live run
FAILED**. The 2026-09-27 16:56 boot froze the menu background and did not skip the
intro. Wave 16 shipped a variant that crashed a
boot and was reverted; wave 18 re-shipped the budget-force path with refined
bounds (per-tick quota, end margin, wall cap): the version that boot exercised and
rejected. Wave 19 changed three things: the length a film must cross to be skipped
(2000 -> 600 frames, so the 832-frame intro is inside the band and the 451-frame
clip is outside it), a terminal latch in `hook_BinkWait` (gated on the film's own
end, so it could not fire on the first forced advance), and the movie slot's state
reset on every open (so a close line cannot report the previous film's counters).
Wave 20 then removed that latch outright: `wp_movie_should_declare_finished`, the
`total_skipped` slot field and its branch in `hook_BinkWait` are gone. A close line
now carries one of four reasons: `at-last-frame`, `budget-exhausted`,
`wall-capped`, `still-under-budget`, or an empty reason for a film that was never
forced; `total-skipped` cannot be produced by any code path. **That build has never
booted.**

So this boot has a job beyond "does it start":

1. launch from Steam, play past the startup movies, close the game normally;
2. double-click `tools/validate_boot.cmd`;
3. **and look at the screen**: did the movies play as fast playback, did any
   frame stay frozen, did any movie end in a black or held frame. Every log
   criterion is blind to this, so a green result is not the whole answer.

If the movies look wrong even though the log is green, the refinement is wrong -
not the check. Then set `SkipIntroMovies=0` in the game folder's `WPatch.ini`,
which is the rollback for this one feature.

### What the log should show now

```
WPatch 0.15.0
self: build id=0xe35f55e1 ...                         <- the current build
selftest: done - 1155 passed, 0 failed
```

The refusal and fault checks in the blocks below still hold and are still the
fastest way to catch a broken deploy. The patch accounting in them does not: they
were written when two patches still declined, and the current build skips nothing,
so read that line from your own boot. `docs/STATUS-MAP.md` section 2 carries the derived
current one, `18 applied, 0 skipped`.

---

## Freeze note

The tree is **frozen** as of 2026-09-14, at the state below. No further code changes will be made until you say
the game is ready to boot. Nothing was deployed; nothing in the Steam install was touched.

| | |
|---|---|
| artifact | `D:\DESKTOP\wwe23-mf\wpatch\build\WPatch.asi` |
| size | **99,840 bytes** |
| sha256[:16] | **`87396e6dc73d6c25`** |
| build id | **`0x352f06ad`** |
| build | `BUILD-OK` |
| selftest | **192 passed, 0 failed** (accounting: 192 == 192) |
| gates | **16 passed, 1 failed**: G6 only, expected and explained below |
| game install | untouched; still holds `WPatch.asi` `e2666a8d` (wave 15) and your `Diagnostics=1` INI `1acbabb7` |
| repo state | not a Git repository, so there is no commit hash; the artifact hash above is the identity |
| outstanding processes | none: this session launched no game and left no background job running |

## WHAT THIS BOOT IS FOR: the engine's real root signature

This is the boot the substitution work has been waiting on, and it is a **capture** boot, not a
"does it look better" boot. Nothing is substituted and nothing should change on screen.

The replacement AO shader cannot be written yet, because a shader has to declare the exact
registers and spaces the engine's root signature uses, and writing one against an assumed
`t0/t1/u0/b0` layout compiles fine and then reads the wrong resources at runtime. That layout is
the only thing this boot measures.

**`Diagnostics=1` IS REQUIRED, and it is already set.** The whole capture hangs
off that key: `main.cpp:328` only calls `wp_patch_gfx_install` when it is on, so at 0
there is no device patch, no `CreateRootSignature` hook, no `pso record` rows and no
root-signature layouts, and the shutdown summary still prints `SUSPENDED` with zero
rows, which reads exactly like a healthy session that captured nothing. The build now
logs `gfx: engine-level capture NOT installed` at startup if you ever regress it, and
`deploy.sh` refuses an INI with it at 0.

**Before you send the log back, check these two lines yourself: five seconds, and
they turn a wasted boot into a caught one.** Open `WPatch.log` in the game folder:

* `gfx: census: pso record - slot ...` must appear at least once. **If it does not,
  the boot captured nothing: do not send the log, and do not re-boot blind.**
  Which of the two it was is distinguishable, and the two look different. A
  `Diagnostics=0` boot prints `gfx: engine-level capture NOT installed` and then
  carries on to the rest of the census. An `Enabled=0` boot returns at
  `main.cpp:274` **before** that line, so it prints only
  `cfg: Enabled=0 - no patches installed. Nothing further will be logged.` and
  stops: an instruction written before that ordering was checked would have
  told you to look for the capture line in both cases, and it is not there in
  the second.
* `gfx: census: rootsig layout blocks - N record(s) printed.` must report **N > 0**.
  The line's own wording separates the two failures: a non-zero capture count with
  zero blocks means every blob was captured and none could be walked; zero
  captures with zero blocks means the walk itself never ran.

Neither is a formality. `Diagnostics=1` is **deploy-time state, not a shipped
guarantee**: a fresh install, a restored `WPatch.ini`, or a copy of the template all
bring it back to `0`, and the resulting log still carries a census summary reading
`SUSPENDED` with zero rows, which is what a healthy-but-quiet session looks like.

**Nothing to enable.** `D3D12PsoSubstitute=0` is correct and should stay 0. The capture is not
behind that key; the key only arms *substitution*. Turning it on would not produce a layout any
faster, and it would arm a decision that has nothing to substitute yet.

**How long.** The device and its pipelines are created early, during startup. Reaching the main
menu is plenty; there is nothing to wait for later. Quit normally afterwards: the log is written
at exit and a killed process leaves it truncated.

**Two lines decide whether this boot was worth anything at all**, both near the top of the log:

* `gfx: hooked ID3D12Device::CreateRootSignature (slot 16)`: the capture is live. Its twin,
  a `NOT hooked` or `GUARD REFUSED` on the same line, means the layout was never captured and
  nothing further down the log matters.
* In `census: engine-level capture`, the **`dropped for want of table space` figure must be 0.**
  A dropped record is a root signature this boot captured and then threw away: it will never appear
  in the layout blocks, and no later boot recovers it. A non-zero drop is a silent hole in exactly
  the data this boot exists to produce, and it is the one number in that line worth failing on.

**Then look for the JOIN**, which is the line that answers the question this boot exists to ask:

```
gfx: census: pso record - slot 7, kind 5 (COMPUTE), entry point "GTAOMain", root signature 0x000001f2c48be100, bytecode 8564 bytes, ...
gfx: census: rootsig layout record - slot 3, root signature 0x000001f2c48be100, 5 parameter(s), flags 0x0
gfx:   rootsig slot 3 param 0 - type 0 (descriptor-table), register 0, space 0, count 4, ...
```

**The join key is the `root signature` pointer, and it appears on both lines.** Every `pso record`
row prints the `pRootSignature` that pipeline was created against, and every
`rootsig layout record` header prints the signature it describes. Match them: the pointer on the
COMPUTE row whose `entry point` names the pass you care about is the pointer to find in the layout
headers, and that block is the measured binding contract to author the shader against.

* **`kind 5` on every row, and that is guaranteed rather than incidental.** The module's only
  recorder into the PSO table is `wp_pso_record_compute`, reached from the
  `CreateComputePipelineState` hook: there is no `CreateGraphicsPipelineState` hook and no graphics
  recorder, so a non-compute row cannot appear. (An earlier draft of this file claimed vertex and
  graphics rows were printed alongside compute ones. They are not, and a reader looking for them
  would find none and conclude the capture was broken.) A row with any other `kind` therefore means
  the recorder had been extended, not that the engine made an unusual pipeline.
* **The `entry point` name is the substitution identity** and must be matched for exact equality.
  `GTAOMain` is not `GTAOMain2`, and substituting against a name that is not yours renders the wrong
  image with nothing in any log to say so. Quote it exactly in any report.
* If **no** row says `kind 5 (COMPUTE)`, the capture ran but the engine created no compute pipeline
  this session: say so rather than re-booting, because the answer will not change.

Then the layout blocks themselves. **Then look for these**, in the census summary:

```
gfx: census: rootsig layout record - slot 3, root signature 0x000001f2c48be100, 5 parameter(s), flags 0x0
gfx:   rootsig slot 3 param 0 - type 0 (descriptor-table), register 0, space 0, count 4, ...
gfx:   rootsig slot 3 param 1 - type 2 (cbv), register 1, space 0, count 1, ...
gfx: census: rootsig layout blocks - N record(s) printed.
```

Three things distinguish a useful boot from a useless one:

**The `root signature 0x...` pointer is NOT optional in that header line.** An earlier draft of this
section showed it shortened to `rootsig layout record - slot 3, 5 parameter(s), flags 0x0`, which is
a line the code cannot print: the format string emits `root signature %p` between the slot and the
parameter count, always. Matching the short form literally would find nothing and read as a failed
capture. The long form is what appears, twice in this document, and both copies agree.

* ### The boot owes TWO facts, not one

Arming the substitution needs the layout AND the engine's own entry-point name,
and this checklist used to ask for only the first. That was a real gap: the
selftest constant `T_ENGINE_ENTRY` reads `"GTAOMain"`, which is **our** shader's
name standing in for the engine's, so nothing in the tree knows what the engine
calls its AO pass, and `wp_pso_substitute_arm` compares `engine_entry` by EXACT
equality precisely because containment would also accept `GTAOMain2`.

So from the same `pso record` row, **the `entry point "..."` field of the engine's
own AO pipeline is a required output, not context.** It goes into the arming call
verbatim. Quote it exactly in your report; a decorated or truncated form is worse
than none, because the parser refuses a recovered name that is not a pure C
identifier.

Two facts, one boot, one line each:

* `entry point "..."`: what the engine calls the pass we replace
* the matching `rootsig layout record` block: what it binds there

**The block count must be non-zero.** Zero means no root signature was captured at all.
* **A `flags 0x... LAYOUT_UNAVAILABLE` record is a finding, not a failure**: it names the exact
  blob shape the parser declined, which is more useful than silence. Report it as it stands.
* **`param 0` being a `descriptor-table` at register 0 is expected** and is not the bug it used to
  be. A table's register lives in its first *range*; the record carries that, and says
  `FIRST range` on the line when the table has more than one.

If instead you see `REFUSED rootsig-capture` or `REFUSED rootsig-layout`, the log names which of the
fifteen causes it was and on how many of the engine's signatures. That is the same information in a
different shape: hand over the log either way, and do not re-run the boot hoping for a different
answer. The refusal names are deliberately distinct so the cause is legible without a repro.

**Do not count the rows.** The summary prints one `rootsig-layout refusal row` line per refusal
CAUSE, every cause whether it fired or not, and the census derives that list from the enum rather
than from anything written here. Read the names off the log; a number quoted in this document is a
number the enum can invalidate without anybody noticing, which is exactly the shape of the A1
drift recorded in the changelog.

**The one command to boot is not a command: launch the game from Steam.** The ASI loader picks the plugin up at
process start. There is nothing to run and no argument to pass.

## Pre-boot checklist

Walk this in order. Every line has a check you can see, not a feeling.

| # | check | how | expected |
|---|---|---|---|
| 1 | decide whether to deploy | the game folder currently has the **wave-15** ASI, not this one | if you want wave 16 live, run `bash tools/deploy.sh`; it backs up what it replaces as `.bak` |
| 2 | back up your INI first | `WPatch.ini` in the game folder has `Diagnostics=1` set by you | copy it aside; `deploy.sh` will overwrite it (keeping `WPatch.ini.bak`) |
| 3 | confirm the game build is the supported one | the build asserts sha256 `5f299830...ebd35eb4` at runtime | if the log says the size does not match, the plugin refuses every patch by name, that is by design, not a failure |
| 4 | launch | from Steam, normal launch | process starts; `WPatch.log` appears beside the executable |
| 5 | read the first block of the log | see section "what the log should say" | `WPatch 0.15.0`, `self: build id=0x352f06ad` |
| 6 | check the patch accounting | the `init:` and `status totals:` lines | `15 applied, 2 skipped` and `17 installed, 2 off, 0 failed, 0 NOT-TRIED`: **this row is the wave-16 count and it is stale. The current expectation is `18 applied, 0 skipped`; `docs/STATUS-MAP.md` section 2 carries the derivation** |
| 7 | check for refusals | search the log for `REFUSED` | none. If one appears it names the rva **and, since wave 16, the expected and found bytes** |
| 8 | check for faults | search for `FAULT:` | none |
| 9 | play, then close normally | any mode | the log ends with a `shutdown:` block |
| 10 | confirm the save | load an existing save on the next launch | progression intact |

## What the log should say, and what each line proves

```
WPatch 0.15.0                                              <- mod version
self: build id=0x352f06ad ...                              <- WHICH artifact this log is from
host: game version=1.0.0.0 (from the host's RT_VERSION ...) <- game version, read from the exe's own resource
ini: .... bytes, 20 keys applied, 0 keys ignored, 0 duplicates
patches: on=... ,ClampErrorNameIndex,GuardRawInputFailure,ClampBodyPartIndex
patch: CLAMP_BODY_PART installed - detour at FUN_1403051d0 (rva 0x3051d0 ...)
patch: GUARD_RAW_INPUT installed - IAT hook on USER32!GetRawInputData at slot rva 0x297d878
patch: CLAMP_ERROR_NAME installed - ... table at rva 0x299fa30 re-measured at 127 entries
init: game patches: 15 applied, 2 skipped (key=0 or refused)
status totals: 17 installed, 2 off, 0 failed, 0 NOT-TRIED
```

`0 failed` and `0 NOT-TRIED` are the two numbers that matter. `NOT-TRIED` means an installer was never reached;
`failed` means a refusal.

## The two skips are expected: WAVE-16 RECORD; BOTH KEYS REMOVED 2026-09-27 (wave 22)

| skipped | why |
|---|---|
| `BackgroundCakMount` | patch B1 was **withdrawn** after its worker raced the boot thread's TOC readers and crashed a boot. The key was accepted and inert, and the INI prose said so until the wave-22 rewrite deleted the key along with the patch |
| `EnableDebugDirectorGate` | shipped `0` on purpose. It flips a constant-FALSE director gate to TRUE; what the debug branches do to a match is unknown, so it is opt-in, on a throwaway save |

**Both keys in that table were removed on 2026-09-27 (wave 22), so the current expectation
is that neither skip exists.** `BackgroundCakMount` was withdrawn 2026-09-13 and inert
since; wave 22 took the key away as well, so nothing about it remains in the plugin.
`EnableDebugDirectorGate` flipped a constant-FALSE director gate to TRUE and shipped `0`;
what that enables downstream was never verified and it could break or hang a scene, so the
unproven opt-in was removed rather than kept. `docs/STATUS-MAP.md` section 2 carries the current
derived boot line, which is `init: game patches: 18 applied, 0 skipped`: the first time in
this project's history that nothing skips. The rows above are kept as the wave-16 reading.

## Three things the boot will settle that no amount of static work could

1. **`ClampBodyPartIndex`'s live behaviour.** The hook has never run. What to watch: the install line, and then
   that creation-suite editing still behaves (the index domain is appearance data; `Chest`, `Biceps`, `Nose`...).
   **Check the key's current value before acting on this.** The deployed `WPatch.ini` ships
   `ClampBodyPartIndex=0`, so the clamp is ALREADY off and setting it to `0` again is a
   no-op: following the old wording literally would change nothing and you would conclude
   the rollback failed. `1` enables the clamp; the rollback is `0`, and it only has work to
   do once something has set it to `1`.
2. **Whether `GUARD_RAW_INPUT` ever fires.** It logs the first `GetRawInputData` failure it intercepts. Its
   *absence* is also a result: the API never failed.
3. **Whether either clamp ever engages.** Neither has been observed clamping anything, and both log when they do.

## If something misbehaves at boot

1. **Read the key first** (`grep '^ClampBodyPartIndex' WPatch.ini`), then set it to `0` and relaunch, but only if it currently reads `1`. It ships at `0`, so the rollback is already in effect and re-setting it changes nothing. A no-op rollback that appears to fail is worse than a missing one, because it sends you looking for the wrong defect.
2. If it is not obviously one feature, set `Enabled=0`: everything off.
3. To undo a deploy: copy the game folder's `WPatch.asi.bak` back over `WPatch.asi`.
4. Send the log. The `init:`/`status totals:` pair plus any `REFUSED` or `FAULT:` line is enough to diagnose.

---

## Deploy record: 2026-09-14 19:26

The wave-16 artifact was **deployed** on the author's instruction, after a wave-15 boot was read and found healthy.
The freeze note above describes the pre-deploy state; this section supersedes it.

| | |
|---|---|
| deployed ASI | `87396e6dc73d6c25`: 99,840 bytes, the wave-16 build |
| deployed INI | `87396e6dc73d6c25`: 20 key lines, **`Diagnostics=1` restored deliberately** |
| `deploy.sh` output | `WPatch.asi matches the build (87396e6dc73d6c25)` / `WPatch.ini matches the build (87396e6dc73d6c25)` / `DEPLOY-MATCHES-BUILD` |
| previous ASI | preserved as `WPatch.asi.bak` (86,528 B, wave 15) |
| previous INI | preserved as `WPatch.ini.bak` (6,316 B, the author's `Diagnostics=1`) **and** copied to `backup\WPatch.ini.diagnostics1-20260914-1925` so it does not depend on the `.bak` rotation |

### Why the deployed INI differs from the shipped template

`deploy.sh` wrote the repository's `WPatch.ini` (`Diagnostics=0`), which would have dropped the author's
`Diagnostics=1`. That was then set back to `1`. The consequence is deliberate and expected: **G6 reports the INI
as differing from the build**, because it does.

Keeping `Diagnostics=1` buys something concrete: the in-game copy of the suite runs, so the next boot exercises
the wave-16 checks (`fmt_width_*`, `bodypart_clamp_bounds`) inside the real process rather than only in
`testhost.exe`. That is worth more than a green G6.

### What the next boot should show

```
WPatch 0.15.0
self: build id=0x352f06ad ...                         <- wave 16, not 0x352f06ad
ini: .... bytes, 20 keys applied, 0 keys ignored, 0 duplicates
patches: on=...,ClampBodyPartIndex                    <- the new key is last
patch: CLAMP_BODY_PART installed - detour at FUN_1403051d0 (rva 0x3051d0 ...)
selftest: done - 192 passed, 0 failed                 <- 186 was wave 15
init: game patches: 14 applied, 2 skipped             <- 13 was wave 15
status totals: ... 0 failed, 0 NOT-TRIED
shutdown: ... hook faults seen this session: 0
```

Anything other than `14 applied` and `192 passed` means a patch refused or a check failed, and since wave 16 the
refusal line prints the expected and found bytes, so the log will say which.

### Rollback

Copy `WPatch.asi.bak` back over `WPatch.asi` to return to wave 15, and `WPatch.ini.bak` over `WPatch.ini` to
return to the author's previous runtime config.

---

## The wave-15 boot that preceded this deploy

Read at 19:23, before deploying. It validated **wave 15**, not wave 16: the game folder still held
`87396e6dc73d6c25` at that point. Archived as
`analysis/boots/2026-09-14-1923-boot-wave15-confirm.log` (99,840 bytes, sha256[:16] `9AB61D1E3749B59F`).

| check | result |
|---|---|
| artifact identity | `self: build id=0x352f06ad` = the deployed wave-15 build |
| patches | `13 applied, 2 skipped`, `0 failed, 0 NOT-TRIED` |
| selftest in-game | **186 passed, 0 failed** |
| refusals | **none**: the two `REFUSED` text matches are a selftest *name* (`detour_rip_other_shape_refused`) and the summary line's own wording |
| faults | `hook faults seen this session: 0`, no `FAULT:` lines |
| shutdown | normal shutdown block present |
| game version line | `host: game version=1.0.0.0` |
| `ClampBodyPartIndex` | **absent**, as expected: wave 16 was not deployed yet |
| clamp engagement | none. Every "clamp" line is install text, a status row or a selftest name; neither clamp engaged |
| `GUARD_RAW_INPUT` failure | **never fired**: the API did not fail during the session |

So wave 15 is confirmed healthy in a second independent boot, and the negative results are recorded as results.
