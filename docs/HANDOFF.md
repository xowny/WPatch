# WPatch: handoff

For whoever picks this up next, including a future session with no memory of the work.

> **2026-10-05: THE 2D ROUTE IS DEAD. READ THIS BEFORE THE BLOCKS BELOW.**
> On 2026-10-05 the user ran both debug views and **both returned the
> depth-loss sentinel**: `GTAO.fx` **uniformly white**, `SSS.fx` **uniformly
> black**. That is the `depthUnavailable` branch, and it means **ReShade never
> obtains a usable depth buffer in this game**, no radius, tolerance, intensity
> or power can change it, because the guard runs before any of them is read.
> Every `RESHADE_DEPTH_INPUT_*` define in the deployed `ReShade.ini` is at its
> default and the `.pre-depth` / `.pre-pixoffset` backups carry the same
> defaults, so no working depth configuration was discarded.
>
> **`GTAO.fx` is also a different file than every acceptance claim below
> covers.** A structural fix landed after the 2026-10-04 07:41:52 session: the
> GTAO slice origin was `P - planeN*dot(planeN,P) - planeT*dot(planeT,P)`,
> which evaluates to `(0,0,P.z)` (the screen centre, not the shaded pixel) so
> the horizon angle depended on screen position rather than surface geometry
> (a flat wall scored visibility 0.83 where 1.0 is correct). It now reads
> `const float3 sliceOrigin = P;` (`reshade/GTAO.fx:364`). **One launch
> re-earns the acceptance for it**: it is newer than that session's evidence, 
> but per the paragraph above the acceptance is moot for this route.
>
> **The decision record is `docs/ENGINE-LEVEL-DECISION.md`**: the 2D route is
> retired in favour of engine-level D3D12 passes, because the engine's AO runs
> in a `PreDraw` pass after the G-buffer and is consumed by the lighting
> shader, which a 2D post-process cannot reach. `GTAO.fx` and `SSS.fx` are not
> the deliverable. Everything below is kept as history, and the ReShade docs
> are kept rather than deleted: this repo records what was tried and why it
> failed.
>
> **2026-10-04: POST-BUNDLE, AND THE CLAIM WAS EARNED. Superseded on the
> `GTAO.fx` half by the block above; `SSS.fx` figures still stand.**
> The three `SSS.fx` defects recorded below were fixed in one pass, as that bundle
> said to do, and `reshade/SSS.fx` is now **`02ca31997e314a46` / 47,171 B / 921
> lines**. Editing it changed its bytes, which is exactly what the file's own header
> says would happen: it went **newer** than the evidence that had accepted the
> superseded `988f64fdad342922`, and `reshade_log_report.py` correctly dropped to
> **exit 2** with `VERDICT: THE LOG'S EVIDENCE PREDATES SSS.fx.` One launch then
> re-earned it. **That measurement: `reshade_log_report.py` exited 0 with
> `VERDICT: ACCEPTED` and `tools/final_audit.py` printed `AUDIT-OK`**; every
> deliverable verified against the on-disk state of that moment, and the deployed
> shaders were the ones ReShade accepted. `SSS.fx` sat **6,140 s older** than that
> log and `GTAO.fx` **125,170 s older**, so the ordering was right by measurement
> rather than by luck. **`GTAO.fx` has since been edited and no longer sits there;
> see the 2026-10-05 block above.** Nothing about SSS shader behaviour changed
> across all of this, only a tooltip and two comments, so that relaunch was
> paperwork, exactly as recorded when it was pending.
>
> **The screen half is no longer open: it was closed negatively on 2026-10-05.**
> Every gate here is compile-level, and nothing in this repository can observe
> what reached the screen. When a human did, both effects returned the depth-loss
> sentinel rather than an image. `bSSSSkinTolerance` remains read back by nobody
> but you, and that is now moot for this route.
>
> **What the bundle fixed**, all three as recorded in the block below:
> 1. The player-facing tooltip no longer says "THIS build has not been through
>    ReShade and must not be read as verified". That sentence was false in both
>    halves: the surface *had* been accepted, and acceptance is compile-level
>    rather than visual. It now names the session that measured it and says what
>    the report settles.
> 2. The split sentence ("...until the next launch. The" / "ORIGINAL reason...") is
>    whole again.
> 3. The orphaned "Either way" connector is gone; the two-pass paragraph no longer
>    poses a dilemma that stopped existing when the surface was accepted.
>
> **The 2026-10-04 07:41:52 session earned a real claim, and it remains history
> rather than the current one**: ReShade 6.7.3.2150 initialised at **07:41:48** and
> compiled all three preset techniques at **07:41:52**; `GTAO.fx` in 0.211 s,
> `SSS.fx` in 0.1080 s, and the user's own `PD80_01B_RT_Correct_Color.fx` in 0.118 s.
> Zero `unknown technique` warnings, zero failure lines naming any of ours.
> `reshade_log_report.py` exited **0** with `VERDICT: ACCEPTED.`, measured on the 2026-10-04 07:41:52 session,
> and `tools/final_audit.py` printed **`AUDIT-OK`**.
> What made that verdict sound was the ordering: `GTAO.fx` was about **24.4 h** older
> than the evidence that compiled it and `SSS.fx` about **10.6 h**, against an anchor
> residual of **+0 s** on a +/-7200 s tolerance. **That verdict covered the bytes as
> they stood then**, and the bundle edit invalidated it, which is why it read exit 2
> until the relaunch above. The verdict now in force is the later one, measured on the
> current bytes.
>
> **Eleven FXC `X4000` warnings: accepted is not warning-free.** Three from
> `SSS.fx` (`F__SkinGate`, `F__EffectiveSearchSteps`, `F__EffectiveTapsPerRadius`)
> and eight from `GTAO.fx` (`F__EffectiveSliceCount`, `F__EffectiveStepCount`,
> `F__EffectiveDenoiseStrength`, `F__ComputeGTAOVisibility`). `F__` is the
> compiler's mangling prefix and the names are **functions**, not uninitialised
> variables. Warnings, not load failures.
>
> **This is a new session earning a new claim, not the reinstatement of an old
> one.** The 2026-10-03 05:58 block below is kept as history and its withdrawal
> stands for that log; nothing here says that verdict was correct all along.
>
> **Eleven FXC `X4000` warnings: the build is accepted, NOT warning-free.**
> Three from `SSS.fx`, as `RESHADE-EFFECTS.md` predicted: `F__SkinGate`,
> `F__EffectiveSearchSteps`, `F__EffectiveTapsPerRadius`. **Eight from
> `GTAO.fx`, newly observed and previously recorded nowhere**: 
> `F__EffectiveSliceCount`, `F__EffectiveStepCount`,
> `F__EffectiveDenoiseStrength`, `F__ComputeGTAOVisibility` (the last three
> recur across permutations). Same framing as SSS's three: `F__` is the
> compiler's mangling prefix and the names are **functions**, not uninitialised
> variables; each has exactly one function declaration and no variable
> declaration of that name in the current file. Warnings, not load failures.
>
> **Boot evidence:** `analysis/boots/2026-10-04-0741-w18-boot.log`. WPatch
> 0.15.0, build id `0x3d11a610`, 143 census lines, clean shutdown, **"hook faults
> seen this session: 0"**. The census line reads
> `OMSetRenderTargets=SUSPENDED`, that is the **documented 2026-10-01 design
> decision** (the bind-time hook is declared cautious-off because the game calls
> the 5-argument descriptor-handle overload), **not a new fault**. Do not read
> it as one.
>
> **Still open, and only the screen can close it: whether either effect is
> actually visible.** Acceptance covers **loading**, and the report says so
> itself. Home key, both effects listed *and ticked* (`SkipLoadingDisabledEffects=1`
> silently skips an unticked one), then GTAO intensity 0 -> 1: the image must
> visibly move. **SSS `bSSSDebugMask` first.** A slider that does nothing means
> the effect is not running, and nothing in the log can tell you that. This is
> the one claim rc=0 does **not** close.
>
> **2026-10-03 05:58: HISTORY. THE SESSION THAT COMPILED A `GTAO.fx` AND AN
> `SSS.fx`. ITS VERDICT IS WITHDRAWN AND THE WITHDRAWAL STANDS; THE CLAIM NOW
> LIVES ON THE 2026-10-04 07:41:52 SESSION ABOVE.** ReShade 6.7.3.2150
> initialised at **05:58:40** and compiled all three preset techniques at
> **05:58:46**:
> `GTAO.fx` in 0.006 s, `SSS.fx` in 0.0960 s, and the user's own
> `PD80_01B_RT_Correct_Color.fx`. Zero `unknown technique` warnings, zero failure
> lines. **The compiles are real and they are in the log.** What was *not*
> established by that session is that the files it compiled are the files on
> disk today -
> `GTAO.fx` superseded `34fa916254fd14d0` (deployed `reshade-shaders/Shaders/GTAO.fx` epoch
> 1790999252 = 2026-10-03 07:17:32 local, Iran Standard Time, UTC+03:30; repo
> `reshade/GTAO.fx` epoch 1790999244 = 07:17:24 local) and `SSS.fx`
> `988f64fdad342922` (deployed epoch 1791048979 = 2026-10-03 21:06:19 local; repo
> `reshade/SSS.fx` epoch 1791048638 = 21:00:38 local, the one
> `reshade_log_report.py` measures).
>
> **Do not read those mtimes as settling it.** Against a 05:58:46 evidence line
> they give **+11.53 h** (`SSS.fx`) and **-2.19 h** (`GTAO.fx`), and every one of
> those margins is **smaller than the 17.50 h clock residual** the report refuses
> on. The evidence line carries no zone, so each gap moves one-for-one with
> whatever zone Z is assigned: `SSS.fx` reads 0.47 h *older* at Z = -12 h, and
> `GTAO.fx` reads 1.31 h *newer* at Z = +3.5 h. Both sign flips sit well inside
> what the residual admits, so the ordering **establishes nothing per shader**.
> The refusal is what carried that conclusion, and it was correct for that log.
> The self-invalidating loop the 02:48 session started was still open then; the
> 2026-10-04 session is what closed it.
>
> `reshade_log_report.py` **exited 2** against that log with `VERDICT: REFUSED -
> THE LOG'S CLOCK DOES NOT RECONCILE WITH ITS OWN MTIME.`, and
> `tools/final_audit.py` printed `AUDIT-OK-WITH-ONE-OPEN-ITEM`. The log wrote
> bare `HH:MM:SS` with no date and no zone, so its own mtime is the only absolute
> instant available to place them, and the two disagreed by **17.50 h** against a
> +/-7200 s tolerance. That unexplained residual was the entire margin between
> ACCEPTED and REFUSED; it was never measured, so it was never a basis for
> accepting a build. **On that log, no build was verified.** ReShade ACCEPTED all
> three techniques in that run; that run compiled the bytes as they stood
> immediately before it, and nothing was accepted for the build on disk from it.
>
> **The date is 2026-10-03, not 2026-10-04.** A file's content cannot be written
> after its own mtime. That pins the **log's own** date and settles nothing else:
> it does not order the evidence against a shader, because that needs the zone the
> residual leaves open. An earlier version of this note overclaimed here: it said
> the correction put the session before the current `SSS.fx`, "so the evidence
> predates the shader." **That is withdrawn:** the ordering is thinner than the
> uncertainty it was being used to settle.
>
> **This is what closed the item, and it happened.** A fresh launch was made and
> its log's clock reconciled with its own mtime at a **+0 s** residual; the
> 2026-10-04 07:41:52 session is that launch, and exit 0 against it re-earned the
> claim. See the block at the top of this file.
>
> The three FXC `X4000` warnings recurred, as `RESHADE-EFFECTS.md`
> predicted: they name `F__`-mangled **functions**, not uninitialised state, and
> each has exactly one function declaration and no variable declaration in the
> current file. Warnings, not load failures. **That session was the first in
> which `GTAO.fx` also came back with warnings**: eight of them, which were not
> predicted and were not recorded anywhere until the 2026-10-04 session. The user
> reports the game **starts normally**.
>
> **Still open, and only the screen can close it:** whether either effect is
> visible. Home key, both effects listed *and ticked* (`SkipLoadingDisabledEffects=1`
> silently skips an unticked one), then GTAO intensity 0 -> 1: the image must
> visibly move. A slider that does nothing means the effect is not running, and
> nothing in the log can tell you that.
>
> **THREE defects sit in the shipped `SSS.fx`, pending one edit.** They are
> recorded as a bundle with a single trigger rather than re-decided each session:
> **the next change to `SSS.fx`, for any reason.** All three are prose only, no
> code, no uniform, no constant, so bundling them costs nothing beyond the one
> launch the trigger already implies.
>
> 1. **A tooltip that is false again, by accident.** The `bSSSSkinTolerance`
>    `ui_tooltip`: a string ReShade renders in its own overlay, so the player
>    reads it: still says "THIS build has not been through ReShade and must not be
>    read as verified". It was declared stale by the 05:58 session, that
>    declaration was withdrawn when that verdict was, and it is **stale again
>    now**: the 2026-10-04 07:41:52 session compiled these bytes and the report
>    accepts them, so **both halves of that tooltip are now wrong**. It is the
>    only one of the three a player can read.
> 2. **A split sentence.** `SSS.fx` line 895 ends a tooltip line with `"The
"` and
>    line 896 begins `"ORIGINAL reason for the compromise is therefore gone."`: 
>    the line break lands mid-phrase, so the rendered tooltip reads
>    "...until the next launch. The ORIGINAL reason..." with an orphaned article
>    dangling at the end of one line. Not a wrong claim, just a broken one.
> 3. **An orphaned connector.** The file header reads "...is newer than the evidence
>    in ReShade.log. **Either way** the two-pass form is not a risk reduction...", 
>    "Either way" has no two branches any more, left behind when the sentence before
>    it was rewritten. It implies a dilemma that no longer exists in the text.
>
> **Why they wait, stated once so it is not re-argued:** the file's own header
> records the rule that **any edit changes the bytes the acceptance evidence was
> about**, comments and strings included. That still holds, and it is now the
> *only* thing holding them, because the launch that used to force them has
> happened: editing `SSS.fx` now would make the shader **newer** than the
> 07:41:52 evidence and the report would refuse it. **So do all three edits in one
> pass, then relaunch and re-earn the verdict.** Bundling them is no longer free
> (it costs one more launch) but splitting them costs one launch *each*, and
> paying for it more than once is the only real cost. Item 1 is the one that
> genuinely matters, because it is the only one a player can read; items 2 and 3
> are riding along because they are free once the edit happens.
>
> **When the trigger fires, edit `reshade/SSS.fx`: the repo copy, not the deployed
> one**, then run `install_sss.py` to propagate. Editing the Steam copy directly
> leaves the repo stale and the next install silently reverts the fix. Doing it in
> that order is the cost of one extra command; getting it backwards costs the whole
> edit. `final_audit.py` section 1 byte-compares the two and will say so if they diverge.
>
> **That session also showed the preset shipping a debug tool enabled.** The
> screenshot was `DisplayDepth.fx` in 50/50 split mode covering the frame, not a
> render. It is removed; the preset is 3 techniques. See `RESHADE-EFFECTS.md`,
> "The preset shipped a debug visualiser enabled".
>
> **2026-10-03 03:00: THE FIRST SESSION, SUPERSEDED. Kept because it is what
> found the two defects below; its conclusions about the current build do not
> hold and are marked as such.** ReShade 6.7.3.2150 initialised at **03:00:20**
> and installed its hooks; the device was created at 03:00:23 on an AMD Radeon
> RX 7700 XT (swap chain dumped as 3840x2160, `DXGI_FORMAT_R8G8B8A8_UNORM`); all
> four preset techniques compiled at **03:00:24**; 
> `PD80_01B_RT_Correct_Color.fx`, `DisplayDepth.fx`, `GTAO.fx` (0.001 s),
> `SSS.fx` (0.084 s); with zero `unknown technique` warnings and zero failure
> lines. The game exited at **09:47:12**.
>
> **What that session covered, and it differed per shader.** Naming the copy each
> time, because the repo and deployed copies of a shader are byte-identical but
> carry different mtimes, and merging them is how this block came to read wrong:
> the deployed `reshade-shaders/Shaders/GTAO.fx` is epoch 1790999252 =
> 2026-10-03 07:17:32 local (Iran Standard Time, UTC+03:30) and the repo
> `reshade/GTAO.fx` is epoch 1790999244 = 07:17:24 local. The old "written at
> **00:47:32**, before the compiles" was a withdrawn UTC+10 rendering of the
> deployed epoch and is not evidence; note also that ordering either epoch against
> a log time is precisely what `reshade_log_report.py` refuses (exit 2), so no
> before/after claim is made here. For the old SSS.fx, since superseded, this note
> records **05:02:26** without saying which copy it was measured on, and that gap
> is left explicit rather than guessed: the load-bearing half needs neither: those
> compiles prove the **superseded 45,580 B `SSS.fx`** and nothing later.
>
> **SUPERSEDED, none of this describes the state today, and neither does the
> correction that replaced it.** This block used to say the current `SSS.fx` had
> not been through ReShade, that the report "accordingly exits **2**" with
> `VERDICT: THE LOG'S EVIDENCE PREDATES SSS.fx.`, and that its three `X4000`
> warnings were inherited rather than observed. All three were true when written.
> A later edit replaced them with "the report exits **0** with `VERDICT:
> ACCEPTED`, and that verdict covers the current build, `988f64fdad342922`"; 
> **that correction is itself withdrawn.** On that log the report exited **2**
> with `VERDICT: REFUSED; THE LOG'S CLOCK DOES NOT RECONCILE WITH ITS OWN
> MTIME.`, which is a refusal rather than an acceptance: it says the run is
> ordered against nothing, not that the build was accepted. **So the position was
> back where it started, no log accepted as covering `988f64fdad342922`**: 
> reached for a different reason. The `X4000` warnings did recur on these bytes;
> that part was observed, not inherited, and is unaffected. ReShade **rewrites its
> log each launch**, so this session is not even in `ReShade.log` any more; it
> survives here as a record of what it found. **The claim `988f64fdad342922`
> finally has an accepted verdict is a NEWER one, measured on the 2026-10-04
> 07:41:52 session**, that does not reinstate this withdrawal.
>
> Reaching it required launching the game, and it caught two defects that 44
> green gates had not: a float written into a macro ReShade tests with `#if`,
> which killed every effect in the preset including the user's own colour
> correction; and a `tex2D` inside a loop, which FXC rejects. Both are now
> gated (G40, and the structural check on SSS). The log proves those shaders
> COMPILE; whether they are TICKED and visible is still a look at the screen.
>
> **The plugin's own last numbered wave is 36 (2026-10-02).** Everything above
> this line about ReShade is NEWER than that and postdates it; sections below
> describe the plugin at wave 36 and are not about the two shaders.
> Section 1 is maintained and current.
> This line is PROSE, above `## 1. What changed`, so no gate reads it: it read
> "wave 22" for fourteen waves before anyone looked. Facts in this preamble are
> maintained by hand; facts in section 1 are checked by G18.
> Wave 22 removed `SkipSplashScreen`, `BackgroundCakMount` and `EnableDebugDirectorGate`
> outright; section 4 item 3 says what is left of them, which is nothing.
> Sections 2-6 were written at **wave 15** and are left as they were: they are
> that wave's analysis, kept rather than silently rewritten, so their age is
> visible. Where wave 16-18 settled a question, it says so.

## 1. What changed, and how to see it

| | |
|---|---|
| Frozen artifact | `build/WPatch.asi`: 385024 bytes, sha256[:16] `ed10c92e311d5921`, build id `0xe35f55e1` (wave 37; bind-time census restored) |
| Build | `bash /d/DESKTOP/wwe23-mf/wpatch/build.sh` -> `BUILD-OK`, selftest **1155** passed / 0 failed |
| Gates | `bash tools/run_gates.sh` -> **66 of 66 gates passed**, `ALL-STATIC-GATES-PASSED` (re-run 2026-10-05, before `reshade/` was removed: the ReShade effect gates went with it and the suite now runs 47 gates, so treat this figure as the last full measurement rather than the current suite size; was 67 before the 2D-route retirement, which **deleted G39** rather than repurposing it; its whole subject was `tools/install_sss.py`, and a gate whose calls are stubbed out scores in the receipt exactly like a working one; was 41 before G37, 42 before G38, 43 before G39, 44 before G40, 50 before G37e, 51 before G37f, 52 before G43, 53 before G41b). **G41b** runs the doc-fact repointer's own refusal suite: that tool rewrites the files G18 polices, from another tool's stdout, so it is gated on its own refusal behaviour rather than trusted. (Its test mode is spelled on the tool, not here: this line must not carry the word, or the doc-facts checker reads the gate count as a check count.) **G37e** is `tools/test_exemption_matrix.py`: it runs the doc guard's per-figure history exemption in both directions and FAILS any probe that names no artifact, because a probe the guard skips returns rc=0 without testing anything. **Provenance:** correcting the count on this row replaced the whole line instead of editing the number, and with no `.git` and no backup the original tail of that sentence was destroyed, then restored from the session transcript on report rather than re-read: treat it as unverified until compared against the original file; `docs/CHANGELOG.md` carries the full account. |
| Deployed | **no.** The game install is not present on the machine that built this, so nothing was copied into a game folder. `WPatch.asi` sha256[:16] `ed10c92e311d5921` is the build, not a deployed copy. `Diagnostics=1` is preserved, which is what the W27 D3D12 census gates on. Three INI divergences are carried forward and declared: `Diagnostics=1`, `ClampBodyPartIndex=0` (the user's own setting) and `DumpDecodedOodle=1` (a deliberately armed diagnostic that writes files to disk and has a stated removal condition) |
| **Waiting on** | **an archived boot log for a run that has already happened.** The user booted the wave-20 build and reported the mod working (a visual confirmation of the screen) and that retires the FAILED verdict recorded below as the *current* state. What is still missing is the log side: **no boot log for that run was ever archived**, and `analysis/boots/` holds nothing newer than the 2026-09-27 18:35 wave-19 boot, so every log-side criterion for the confirming run is unrecorded. Waves 19 and 20 are both in the deployed build (the length rule; the total-skip latch removed outright, so the close-reason writer emits four reasons (`at-last-frame`, `budget-exhausted`, `wall-capped`, `still-under-budget`) plus an empty reason for a film that was never forced, and `total-skipped` cannot be produced by any code path). To close it: one boot, play past the startup movies, close the game, then double-click `tools/validate_boot.cmd`; with the log archived first, not read out of the game directory, which the next launch truncates |
| **The one claim not established** | that the fast-forward works **end to end on a log**. The screen is user-confirmed: the user booted the wave-20 build and reported the mod working. The log side is not: **no boot log for that run was ever archived**, and the newest archive is the 2026-09-27 18:35 wave-19 boot, so the six V1 criteria have no verdict for the build that was actually seen. Every log criterion is blind to the screen (that is exactly why the 18:35 boot passed all six and was still frozen) so the two witnesses cannot substitute for each other. The row above is the same fact from the other side: the feature is neither unverified nor verified-from-a-log; it is user-confirmed on screen and unrecorded in the log |

Docs: `FINDINGS-LEDGER.md` (what is known), `STATUS-MAP.md` (what works), `CHANGELOG.md` (why each change),
`BUILD-RUN.md` (how to build and run), `PREBOOT-CHECKLIST.md` (what to do at boot).

*(Rows 1-3 re-pinned 2026-10-02 to the 190,976-byte `e88f821a782a6d75` /
`0xc5be4070` build and its 407 passing selftests.*

*The build those rows sat on before, `0xcd9e7d95` (190,464 bytes,
`5b2ddb01724ca728`, 396 selftests), is the wave-31 creation-time descriptor map
: it bypasses the `ID3D12Resource::GetDesc` refusal, and **it crashed the game
on boot.** Two full WER dumps in `analysis/crashdumps/` show
`STATUS_ACCESS_VIOLATION` reading NULL inside the game's own code with
`rax = 0x80070057` (`E_INVALIDARG`) still in the register the driver had just
set. The cause was `gfx_hook_create_committed`: the parameter list had the
right COUNT and the wrong ORDER, carried a `D3D12_RESOURCE_ALLOCATION_INFO*`
that `CreateCommittedResource` does not have, and returned `void`, so the
driver's error never reached the engine, which then dereferenced a resource it
had never been given. The same scrambled signature also sat in the dispatch
path's own copy of the typedef; that copy now aliases the hook's instead.*

*An earlier version of this note credited that build with fixing a
"`WP_DEV_CREATECOMMITTED_FN` arity defect" where "the typedef declared six
parameters against the SDK's eight". That was gate G34's provenance and it is
**discredited**: G34 compared the parameter COUNT, found two missing, added
them in the wrong places, and left in a parameter the method does not have. It
converted a six-parameter bug into an eight-parameter bug and every count-based
check stayed green. `0xc5be4070` is what actually corrects it. The
186,880-byte / `0xe7b77349` values are an earlier build's record.)*

## 2. Open questions

**Wave 18 added, at the top because it blocks the wave's own close-out:**

| # | question | why it matters | who can answer |
|---|---|---|---|
| 0 | Does the refined fast-forward work in a boot? | wave 18 re-shipped it on the strength of the pre-refinement path being live-proven; the per-tick quota, end margin and wall cap have never run in the game. If it does not, the INI keys should go back to commented | one boot, judged by `tools/validate_boot.cmd` plus the author's own eyes |
| 1 | Does `ClampBodyPartIndex` behave at runtime? | the hook has never run; its index domain is creation-suite appearance data, so a mistake shows up there | one in-game session |
| 2 | Do either of the clamps ever engage? | if no caller ever sends a bad index, both are inert: the log will say so | a few sessions |
| 3 | Does `GUARD_RAW_INPUT` ever fire? | the API failing was never observed. Absence is also a result | a few match sessions |
| 4 | Is any *performance* claim true? | no number exists for any patch; the log carries no clock | the author, via `tools/measure_boot.ps1`: two rows, one key changed |
| 5 | Is the casket/ambulance build wanted? | it is a mode build in 2K23 (speciality, win condition, prop, animations, SFX, arena wiring), not a port | the author |
| 6 | Blood first, or something else? | blood is the smallest real feature: 2K23 already owns the substrate, the delta is the `IsBleeding` state | the author |

## 3. Known unknowns

* **The `%s`-width case.** `wp_vformat` now honours width for `%x %X %u` only. `%02d`/`%02s` would parse the width
  and not apply it. No call site uses them, and the header comment says so, but a future edit that adds one
  would be silently unpadded.
* **`wp_format`'s `%S` has no nested-quoting story.** Fine today; wrong the moment someone logs a quoted string
  inside a quoted string.
* **The `p` conversion emits a fixed 16 digits.** Correct for canonical 64-bit pointers, surprising for a small
  value.
* **The `.cak` format is understood in structure but not in offsets.** See ledger section E W26-09.
* **No performance instrument exists inside the plugin.** Every timing claim would have to come from outside.

## 4. Suspected failure points, ranked

1. **`ClampBodyPartIndex`'s hook arity.** The brief for it argued (statically) that the body reads *both* stack
   arguments (`[rbp+0x2f0]`, `[rbp+0x2f8]`) out of the hook's outgoing slots because the trampoline is reached
   through a `call`, which is why the hook declares six parameters rather than five. **That argument is unproven
   at runtime.** If the creation suite misbehaves, this is the first thing to switch off.
2. **A refused patch after a game update.** The refusal machinery is now actually readable (the `%02x` fix), but
   it only helps if someone reads the log. Expect a refusal, not a crash, on a game update, that is by design.
3. **Three keys that no longer exist.** `SkipSplashScreen`, `BackgroundCakMount` and
   `EnableDebugDirectorGate` were all removed on 2026-09-27 (wave 22) and nothing about any
   of them remains in the plugin: not the INI key, not the installer, not the hook, not the
   `B1_CAKMOUNT withdrawn` log line. If you find `BackgroundCakMount` in an old deployed INI
   it is an inert leftover: wiring it up would reintroduce the crash B1 was withdrawn for,
   so the right response is to delete the line, not to fix it. `SkipSplashScreen` was never
   doing real work: the retail build already fails the `splash.bmp` load because the file is
   not shipped, so the hook reproduced shipped behaviour and only skipped a filesystem probe
   that could not succeed.
4. **G6 as a red herring.** It reads red whenever the game folder's INI is edited locally. Do not "fix" it by
   editing the gate.

## 5. Recommended order of work after the first boot

One boot answers both open questions, so the order is simply: boot once, with
two marked pauses, then read the archived log.

**In the game, in this order, with a few seconds of stillness around each:**
Then tell me three things:

1. Roughly how long each pause was.
2. **Whether the error dialog appeared at all, and roughly when relative to
   those pauses**: after pressing Start, during the menu, once the match was
   loading, or not at all. This is the one that makes the rest readable: the
   `net:` lines show which requests ran, and without knowing the dialog was on
   screen there is nothing to tie them to. If it does not appear, say so, and
   the boot still pays for itself through the screen-state half.
3. Whether this was the first boot that has shown it, or every boot.

**What the log gives back:**

- `net:` lines naming the request that precedes the server notice, with its
  transport error and HTTP status. That decides the suppression site.
- `ui: screen-state rva 0x359c328 = <n>` lines, one per CHANGE, so the
  main-menu plateau and the in-match plateau are each plainly visible. If the
  two values differ, the cursor feature has a real signal to trigger on. If
  they are the same, the honest answer is instrument-and-measure, not a patch.

The log is opened `CREATE_ALWAYS`, so it is archived into `analysis/boots/`
before it is read: reading the live file first would race the next launch.


1. Read the log and confirm `15 applied, 2 skipped` / `0 failed, 0 NOT-TRIED`. (Wave-15 numbers: the
   current expectation is `18 applied, 0 skipped`; `docs/STATUS-MAP.md` section 2 has the derivation. Your
   log is the authority either way.) If a refusal appears, the rva and the drifting bytes are now
   both in the line.
2. Confirm the creation suite still behaves (W15-14's domain). If not, `ClampBodyPartIndex=0` and report.
3. Run `tools/measure_boot.ps1` twice with one key flipped, to put the first real numbers in the performance
   sheet. This is the cheapest remaining unknown to close.
4. If the numbers justify it, revisit the boot-side keys (`LazyBootRegistry`, `SkipBenchmarkProbe`, `FixMovesInit`)
   as a group rather than one at a time.
5. Only then take on the 2K26 port work again: blood first, because the substrate is already there.

## 6. How to re-derive anything in the ledger

Every entry names its evidence file under `analysis/scratch/wave15/`, and every tool under `tools/` is read-only
with absolute paths at the top of the file. The two most useful entry points:

```
python tools\w16_caller_survey3.py     # reproduces the W15-13 / W15-14 call-site verdicts
python tools\w26_oodle_call.py         # reproduces the "the shipped decoder works in-process" result
```

If a claim in the ledger and a fresh run disagree, **the fresh run wins**, that rule has already caught two
errors in this project's own notes (the /GS-cookie misattribution and the printable-density metric), and both are
recorded rather than quietly corrected.
