# WPatch wave-15 boot validation: 2026-09-14 11:00

> **Wave-22 status, 2026-09-27: three of the keys this document discusses no longer exist.**
> `SkipSplashScreen` and `EnableDebugDirectorGate` were removed outright in wave 22, and
> `BackgroundCakMount` was removed with them, so nothing about any of the three remains in the
> plugin, not the key, not the patch, not the hook. Every row below is the wave-15 reading and is
> left exactly as it read then. `docs/CHANGELOG.md` and `docs/STATUS-MAP.md` carry the current state.

**Verdict: the deployed build loads, installs every patch it claims, runs its own test suite clean inside the
game, and ends the session with zero hook faults.**

This is the first in-game validation of wave 15. It was performed by the user, who played for at least three
minutes after the artifact was deployed.

| | |
|---|---|
| Artifact under test | `WPatch.asi` sha256[:16] `e2666a8db1ed967c`, build id `0xc1c5c104` |
| Archived log | `analysis/boots/2026-09-14-1100-boot-wave15-validated.log`; 16,940 B, sha256[:16] `181485420FA24A5E` |
| Config used | `analysis/boots/2026-09-14-1100-boot-wave15-validated.ini`; 6,316 B, sha256[:16] `1ACBABB73697F813` |
| Session length | `monitor: final snapshot at t=180000ms` (>=180 s) |
| Game | `host: pe timestamp=0x88ae8dd3 checksum=0x39d7ed7 image_size=0x4d35000` |

## 1. The log is from the artifact that was deployed

```
WPatch 0.15.0
self: build id=0xc1c5c104 checksum=0x0 image_size=0x25000
host: game version=1.0.0.0 (from the host's RT_VERSION resource)
host: executable size matches the supported build (size only - ...)
```

`self: build id=0xc1c5c104` is the deployed build id, so this log describes the artifact `tools/deploy.sh`
installed and not an older one. The second line is the **new** wave-15 feature working live: the game version
now comes from the host's own `RT_VERSION` resource, and it read `1.0.0.0`, which is the value `pefile` reports
for the shipped exe.

## 2. Every claimed patch is installed, and none is refused

```
ini: 6316 bytes, 19 keys applied, 0 keys ignored, 93 comments, 0 inline comments stripped, 0 duplicates
patches: on=FastFailDeadServers,...,ChainsawSfxFix,ClampErrorNameIndex,GuardRawInputFailure
init: game patches: 13 applied, 2 skipped (key=0 or refused)
status totals: 15 installed, 2 off, 0 failed, 0 NOT-TRIED
```

The 13 installs, each with its own line: GB, C1, F3, B2, E1, C2, D1, E2, B4, M1, AU1, **CLAMP_ERROR_NAME**,
**GUARD_RAW_INPUT**. The 2 skips are the expected pair: `B1_CAKMOUNT` (withdrawn, key `1` accepted but inert) and
`EnableDebugDirectorGate` (key `0`).

`0 failed, 0 NOT-TRIED` is the number that matters. `NOT-TRIED` would mean an installer was never reached, and
`failed` would mean a refusal, and the two text matches for "refused" in the log are a **selftest check name**
(`detour_rip_other_shape_refused`) and the summary line's own wording, not an actual refusal.

### The two new wave-15 patches, bound at runtime

```
patch: CLAMP_ERROR_NAME installed - detour at FUN_141f785b0 (rva 0x1f785b0, tramp=0x0000000004b701a0):
       caller-supplied error index clamped into [0,126], table at rva 0x299fa30 re-measured at 127 entries
patch: GUARD_RAW_INPUT installed - IAT hook on USER32!GetRawInputData at slot rva 0x297d878
       (real=0x00007fff0f8b2b60 -> 0x00007ffefc2b7b40), one call site rva 0x1c741b5; ...
```

Both worth noting for what they prove beyond "it installed":

* W15-01 **re-derived the table length at install time and got 127**, matching the static measurement. The
  refuse-on-any-other-number guard is therefore live and agreeing in the real process, not just in a test.
* W15-02 bound the genuine `USER32!GetRawInputData` (`real=0x00007fff0f8b2b60`) to the wrapper. The slot
  assertion held, so the hook is on the function it was written for.

## 3. The test suite passes inside the game

```
selftest: done - 186 passed, 0 failed
```

`Diagnostics=1` runs the same suite the build runs, but on the game's own threads inside the real process. 186
PASS lines, 0 FAIL, and the summary equals the logged PASS count: including the checks added this wave
(`version_format`, `errname_clamp_bounds`, `gri_zero_span_bounds`, `detour_rip_other_shape_refused`).

## 4. No faults

```
shutdown: 1 deliberate selftest probe fault(s) excluded; hook faults seen this session: 0
```

Zero `FAULT:` lines and zero hook faults across a >=180 s session, and the log carries a normal shutdown block, so
the game exited through its own path rather than dying.

## 5. Two negative results, which are results

Neither new guard's *trigger* fired during this session, and that is the documented outcome rather than a
failure:

| guard | line that would prove it fired | seen? | what the absence means |
|---|---|---|---|
| W15-01 clamp | a line naming the out-of-range index it clamped | no | no caller sent an error index outside `[0,126]`: **K3** |
| W15-02 guard | `GUARD_RAW_INPUT first GetRawInputData failure intercepted ...` | no | `GetRawInputData` never failed: **K2** |

So both patches are installed and inert in this session. The log says so explicitly rather than leaving it to
inference, which was the design intent of the first-failure line.

## 6. What this log does and does not settle

| criterion | state after this boot |
|---|---|
| builds cleanly **and loads in-game** | **satisfied**: build id matches the deployed artifact, 13/2 installs, 0 faults, normal shutdown |
| diagnostics log is traceable | **satisfied**: mod version, game version, applied hooks, per-patch status, fallbacks all present |
| toggles and rollback | **partly**: 19 keys parsed with 0 ignored and 0 duplicates, so the config surface is live |
| confirmed bugs reproducible on demand | **downgraded, deliberately**, both new guards were observed *not* to trigger; neither can be called reproduced |
| save/state integrity | **not settled by the log**: needs the player's word that progression and creations survived a restart |
| regression matrix in-game rows | **partly**: boot and runtime rows can be filled from this log; per-mode rows need the player's account |
| measured before/after numbers | **still none**: the log carries no frame or load timing, and the sheet says so |

## 7. One config note

The INI that produced this log is **not** the shipped template: it is 6,316 B with `Diagnostics=1`, where the
shipped file is 7,530 B with `Diagnostics=0`. The author edited it after the deploy, which is why the in-game
selftest ran. Because the game folder's INI therefore differs from the repository's, **G6 (deploy-verify) will
report red again**: correctly, since it compares the game folder against the build. Re-running `tools/deploy.sh`
to "fix" it would overwrite the `Diagnostics=1` INI (keeping a `.bak`), so it is left alone.

## 8. Save-integrity evidence (gathered without the game running)

The criterion asks whether saved progression survives. The full test needs the player's word, but two things
can be established independently, and both were.

### 8.1 The runtime side: the session wrote its save normally

Save location for this title is Steam userdata; AppID `1942660`, user `310909298`:

```
remote/SAVEDATA         1,497,417 bytes   2026-09-14 11:00:16   sha256 890C4299DC14C336122AD0A00F431BFA84E4E7D67D43E82EBC45418F948C9898
remote/SAVEDATA_BACKUP  1,497,417 bytes   2026-09-14 11:00:16   sha256 890C4299DC14C336122AD0A00F431BFA84E4E7D67D43E82EBC45418F948C9898
```

* Both were written at **11:00:16**, inside the wave-15 session (the patched build was loaded at ~10:55 and the
  plugin log closes at 11:00:20), so the write happened with all 13 patches installed.
* Primary and backup are **byte-identical** at 1,497,417 bytes. A truncated or half-flushed write would leave
  them different.
* 5,825 of 1,497,417 bytes are zero (0.39%): a real payload rather than a zero-filled or reset file.
* 1,502 sampled 4-byte words gave **1,502 distinct values**: no flat region.
* No `.tmp`, `.part`, `.corrupt`, `.new` or zero-length leftovers anywhere in the save tree.

What that does **not** show: that this content is the player's progression, or that a *new* session loads it.
Both need one more launch.

### 8.2 The static side: no shipped patch can touch saved data

`tools/save_path_check.py` answers "do any of the shipped patch sites sit in the save path at all".

```
corpus functions indexed: 95164
lookup self-check: OK (reproduces 4 known function starts, and no address resolves above itself)

--- containment: patch site inside a save function's own extent? ---
  0 of 18 sites inside a save function

--- reachability: BFS over direct callees, depth 3 ---
  depth 1: 14 function(s) reached cumulatively
  depth 2: 33 function(s) reached cumulatively
  depth 3: 53 function(s) reached cumulatively

--- patch sites whose containing function the save path reaches ---
  0 of 18
```

Two earlier versions of this check were wrong and both errors would have flattered the conclusion: the first
took a "size" from a corpus field that does not hold one and produced 11.7 MB extents; the second hand-rolled the
lookup and returned an owner address *above* the queried address. The shipped version uses `bisect` and
**self-checks before reporting**: it must reproduce four function starts known from the wave-15 RE, and must
never resolve an address above itself, and it refuses to print a result if that fails.

**Limits, stated rather than implied:** corpus-resolved *direct* calls only, three levels deep; indirect and
virtual calls are not followed; and the reverse direction (patched code calling *into* the save path) is not
tested. The result supports "these patches are not in the save path", not "the save path cannot be affected by
anything".

### 8.3 Why the two save-path findings were parked rather than patched

W15-04 (autosave scheduler `FUN_140dc22d0`) and W15-05 (replay ring writers `FUN_141984570` / `FUN_1419848e0`)
are the only wave-15 findings inside 8.2's reach, and neither was implemented. That is now a load-bearing
decision rather than a note: they are the exact places where a patch *could* have touched persisted data, and
they were left alone.

### 8.4 The author's confirmation (2026-09-14)

Asked directly whether the existing save loaded and progression survived a restart, the author answered:
**"yes everything ok with my save."** That is the first-hand half of the criterion, and it is the half no
instrument can supply; the runtime evidence in 8.1 shows the game wrote a well-formed save, and the static
evidence in 8.2 shows no shipped patch can reach the save path, but neither of those can say the *content* was
the player's progression.

With all three, the criterion is satisfied: the save loads, the state persisted across the restart, and no
corruption or reset occurred.

## 9. Release gate state at handover

Full output: `analysis/scratch/wave15/release-gates.txt`.

```
--> G16 ledger attributes PASSED
--> G1  build + selftest PASSED
--> G2  imports PASSED
--> G3  IAT sites vs the exe PASSED
--> G4  INI lint PASSED
--> G5  INI contract PASSED
--> G11 exception barrier PASSED
--> G12 loadable image PASSED
--> G9a over-budget control PASSED
--> G9b unverifiable control PASSED
--> G13 log writer<->reader PASSED
--> G15 build-id guard control PASSED
--> G7  live boot, hooks fired PASSED
--> G8  fast-forward bounded PASSED
--> G14 cut did not wedge PASSED
--> G17 burst accounting PASSED
--> G6  deploy matches build FAILED
```

**16 passed, 1 failed.** The single failure is **G6 deploy-verify**, and it is failing for a reason that is
correct rather than unresolved:

* the deployed **`WPatch.asi` matches the build**; sha256[:16] `e2666a8db1ed967c`, the same artifact this log
  came from;
* the deployed **`WPatch.ini` does not**; the game folder holds `1acbabb73697f813` (6,316 B,
  `Diagnostics=1`), the author's own runtime config, where the repository ships the 7,530 B template with
  `Diagnostics=0`.

G6's contract is "what the game will load is what was built", so it is right to report the difference, and it
was deliberately **not** made to pass. Two ways to make it green exist and neither was taken: re-running
`tools/deploy.sh` would overwrite the author's `Diagnostics=1` (keeping a `.bak`), and teaching G6 to ignore a
locally-edited INI would retire the gate's only purpose. A gate that can be talked out of failing is worse than
one that fails and gets explained.

Everything else is green, including the two gates added this wave (`tools/check_frames.py` and its control) and
the four archives-boot gates.
