# ReShade effects: GTAO and SSS

The effect files this describes (`reshade/GTAO.fx`, `reshade/SSS.fx`) are no
longer in this repository. The document is kept as the record behind
`docs/ENGINE-LEVEL-DECISION.md`, which explains why the 2D route was dropped.

> ## WARNING: SUPERSEDED, AND THE SENTENCE BELOW IS NOW FACTUALLY FALSE. DO NOT RE-INSTALL.
>
> **Retired 2026-10-05.** `docs/ENGINE-LEVEL-DECISION.md` section 7 retires the 2D route
> in favour of engine-level D3D12 passes. Kept as history, like the rest of the
> ReShade docs.
>
> **The sentence immediately below this box is wrong, and is the reason the box
> exists.** It says these two shaders are *"installed into the game folder and
> wired into `ReShadePreset.ini`"*. **They are not.** Both tokens were removed from
> `Techniques=` **and** `TechniqueSorting=`, both `.fx` files were deleted from the
> deployed `reshade-shaders\Shaders\`, and the three installers that could put
> them back were deleted. Gate **G-g** in `tools/check_pso_substitution.py` fails
> if either token returns to the deployed preset or either file returns to disk.
>
> **The measured reason.** Both debug views hit the `depthUnavailable` branch:
> `GTAO.fx` uniformly white, `SSS.fx` uniformly black. ReShade never obtains a
> usable depth buffer in this game, so no tuning parameter can reach the code
> behind the guard. Separately, a 2D pass cannot reach the engine's AO at all: it
> runs in `PreDraw` after the G-buffer and feeds the lighting shader.
>
> **Still worth reading below:** the depth-configuration investigation (why no
> `RESHADE_DEPTH_INPUT_*` setting helps) and the compile-time evidence: every
> technique did compile, which was never the failure. **Not an acceptance claim
> for this build.**

Two shaders written for WWE 2K23 on 2026-10-03, in `reshade/`, installed into
the game folder and wired into `ReShadePreset.ini`.

**The evidence is one game session, 2026-10-04, and it covered the builds as
they stood then, not the `GTAO.fx` on disk now.** The log carries exactly one
`Initializing crosire's ReShade`, starting
**07:41:48**; the newest timestamp inside it that counts as evidence is
**07:41:52**, four seconds in. Every technique the preset asks for compiled:
`GTAO.fx` in 0.211 s, `SSS.fx` in 0.1080 s, and the user's own
`PD80_01B_RT_Correct_Color.fx` in 0.118 s. Zero `unknown technique` warnings,
zero failure lines naming any of ours. `reshade_log_report.py` exits **0** with
`VERDICT: ACCEPTED. ReShade compiled every technique the preset asks for.`, and
`tools/final_audit.py` prints **`AUDIT-OK`**: all of it measured on the
2026-10-04 07:41:52 session, which is the session this file's acceptance claims
are bounded to.

**The fact that made that verdict sound is the ordering, and the ordering held
for the builds as they stood then.** Both shaders on disk were **older** than
the evidence that compiled them: `GTAO.fx` superseded `34fa916254fd14d0`,
mtime 2026-10-03 07:17:32 local, about **24.4 h older** than the 2026-10-04
07:41:52 evidence; `SSS.fx` superseded `988f64fdad342922`, mtime
2026-10-03 21:06:19 local, about **10.6 h older**.
Acceptance requires the evidence to be newer than the bytes it compiled: the
tool refuses otherwise, so this is the condition that made that verdict sound,
not a detail alongside it. The anchor residual, the log's exit line against the
log's own mtime, is **+0 s** against a +/-7200 s tolerance, so the log's clock
reconciles with the file that holds it and no timestamp is shifted. Repo and
deployed copies of each shader differed in mtime (+8 s for `GTAO.fx`, +341 s
for `SSS.fx`) and the bytes were identical in both cases, so the difference did
not affect the verdict.

**Neither build is the one on disk now, and that is the current state.**
`reshade/GTAO.fx` changed after that session: a structural fix, described in
the status table below, and is now `6e15f46c9bfba3b7` / 25,673 B / 586 lines,
mtime 2026-10-04 19:47:33 local (Iran Standard Time, UTC+03:30), about
**12.1 h newer** than that evidence. **The 07:41:52 acceptance therefore does
not cover the `GTAO.fx` on disk, and one launch re-earns it**; the same
exit-**2** shape the `SSS.fx` bundle edit produced. `reshade/SSS.fx` is
unchanged at `02ca31997e314a46`.

**This is a new session earning a new claim. It is not the reinstatement of an
old one.** What the previous session's record said is kept below as history,
because the withdrawal was not a formality.

**The 2026-10-03 05:58 session, its verdict, and why that verdict was
withdrawn.** That session also compiled all three preset techniques: `GTAO.fx`
in 0.006 s, `SSS.fx` in 0.0960 s, and the user's colour correction: with zero
`unknown technique` warnings and zero failure lines, and an earlier version of
this file reported `VERDICT: ACCEPTED` for it. That claim was measured on the
2026-10-03 05:58:46 session and is withdrawn below. The claim was withdrawn for a
reason that has nothing to do with either shader. The log writes `HH:MM:SS`
with no date and no zone, so its own mtime is the only absolute instant
available to place the evidence, and the two disagreed by **17.50 h** against a
+/-7200 s tolerance. That unexplained residual **was** the entire margin
between ACCEPTED and REFUSED, and it was never measured. Separately, every
ordering margin that session produced was **thinner than that residual**.
`SSS.fx` +11.53 h, `GTAO.fx` -2.19 h, so the sign of each gap was a property of
an unmeasured zone rather than a fact about the builds, and the refusal carried
the conclusion. **The withdrawal was correct for that log and it stands.** That
session's log no longer exists at all: ReShade **rewrites** `ReShade.log` at
each launch, so the 05:58 record survives only in these documents. The
**2026-10-04 07:41:52** session is the one that now carries the claim, and the
boot is archived at `analysis/boots/2026-10-04-0741-w18-boot.log`.

Accepted means loaded, and it does not mean seen. It is **not warning-free**:
eleven FXC `X4000` diagnostics are listed below and in the Warnings section,
and nothing here has been confirmed visible on screen. Compiling is not
rendering, and the on-screen check remains open.

This file says what they are, what they cost, what is verified, and
what is not.

## Warnings

`SSS.fx` compiles with three FXC `X4000: use of potentially uninitialized
variable` diagnostics, on the same `Successfully compiled ... with warnings:`
line:

```
Shader@0x...(66,2):  X4000 (F__EffectiveSearchSteps)
Shader@0x...(86,2):  X4000 (F__EffectiveTapsPerRadius)
Shader@0x...(179,2): X4000 (F__SkinGate)
```

The parenthetical names are **functions**, not variables: `F__` is the
compiler's mangling prefix. They resolve to `EffectiveSearchSteps`,
`EffectiveTapsPerRadius` and `SkinGate`, all three of which are still in the
current build and still have the same shape: each has exactly one function
declaration and no variable declaration of that name, every return path assigns a
value, and every local is declared `const` with an initialiser. Re-checked against
the current file on 2026-10-04 after the session below reported all three again. The line numbers
are offsets into ReShade's combined preprocessed source, not into this file. So
the source contains no uninitialized variable; these are compiler diagnostics
about the functions, not a proven runtime hazard.

**They are therefore expected to recur, not to disappear.** An earlier note here
implied the current build might come back clean because the mangled names do not
appear literally in it, which was reasoning from a spelling rather than from the
code. The three functions are present and unchanged, so the same three `X4000`s
are the predicted outcome of the next compile. They are benign and they do not
change the verdict; they are recorded so that a reader who sees them knows they
were anticipated rather than discovered.

### `GTAO.fx`: eight, first recorded 2026-10-04

`GTAO.fx` compiles with **eight** FXC `X4000` diagnostics of the same kind, on
its own `Successfully compiled ... with warnings:` line. These are **newly
observed**: the 2026-10-03 05:58 record carried GTAO as a clean compile, so
unlike SSS's three these were not predicted.

```
Shader@0x...(62,2):  X4000 (F__EffectiveSliceCount)       x3 permutations
Shader@0x...(82,2):  X4000 (F__EffectiveStepCount)        x2 permutations
Shader@0x...(102,2): X4000 (F__EffectiveDenoiseStrength)  x1
Shader@0x...(279,2): X4000 (F__ComputeGTAOVisibility)     x2 permutations
```

Eight diagnostic lines from **four** distinct functions, because ReShade
compiles one permutation per quality/debug combination and the same function is
re-compiled for each. The framing is the same as for SSS above, and it was
checked the same way: `EffectiveSliceCount`, `EffectiveStepCount`,
`EffectiveDenoiseStrength` and `ComputeGTAOVisibility` each have exactly **one**
function declaration and no variable declaration of that name in
`reshade/GTAO.fx`, so the `F__` names are the compiler's mangled **functions**,
not uninitialised variables, and they are benign. They do not change the
verdict, which covers loading only.

**So the accepted build is accepted, and it is not warning-free.** Three from
`SSS.fx`, eight from `GTAO.fx`, eleven in total, every one an FXC diagnostic
printed on a success line. The report prints the group as "Compiled WITH
compiler warnings (11): accepted, not clean", and a reader must not take the
ACCEPTED verdict as a clean bill of health.

Whether the current build compiles clean was NOT settled offline. FXC is present
on this machine, but reproducing ReShade's compile offline means emulating its
preprocessor: it strips `ui_*` annotation blocks and maps the DX9 intrinsic
`tex2Dlod`, and a compile that skips either step fails or, worse, reports a
clean result that ReShade would not. An unfaithful compile producing "no
warnings" would be a false clean bill of health, so the game run remains the
authority.

**That was then attempted, and it is a documented dead end.** `fxc.exe` is
present (Windows Kits 10.0.26100.0), and the compile was taken far enough to
record exactly why it cannot stand in for ReShade. Each step below is a
difference between the offline invocation and the real one; the last one puts
the error *inside the shader being measured*, which is where it stops being
evidence about anything:

| step | what the offline invocation had to fake |
|---|---|
| 1 | `/D __RESHADE__=60300`, plus screen size, plus the 9 authoritative `RESHADE_*` values read from the live `ReShade.ini` `[PreprocessorDefinitions]` |
| 2 | strip the 14 `<... ui_* ...>` annotation blocks ReShade's preprocessor removes |
| 3 | `/D __RESHADE_FXC__`: this does NOT remap legacy intrinsics; it only swaps the `AspectRatio`/`PixelSize`/`ScreenSize` macro bodies at `ReShade.fxh:59-65` |
| 4 | rewrite `ReShade.fxh:101` `tex2Dlod(DepthBuffer, ...)` to `SampleLevel`, but `sampler` is a `SamplerState` in SM5 and has no methods, so its declarations at `:75` and `:78` must be rewritten too |
| 5 | **the error moves to `SSS.fx:488`, `tex2D(ReShade::BackBuffer, texcoord)`**: a DX9 intrinsic in the shader under test |

There is no `/enable-legacy-intrinsics` flag; `fxc /?` has no such option
(`/Gec` "backwards compatibility mode" was tried and changed nothing). Once the
host header is rewritten four times over, a green result would be a statement
about the patched header rather than about ReShade, and each layer moves the
result further from what the game will actually do.

Note also that the `/enable-legacy-intrinsics` suggestion and the
"line 66/86/179, read those macros" suggestion both arrive from outside the
repo and neither survived contact with it: the first names a flag that does not
exist, and the second treats `F__` as a macro expansion at source line numbers
that are offsets into ReShade's combined preprocessed source, not into this
file. `EffectiveSearchSteps`, `EffectiveTapsPerRadius` and `SkinGate` are
functions in this file, and the three of them have no uninitialised state.

**How the scoping gate for these claims works, and a hole it had.** Every
acceptance claim must name the build it was measured on, or say the current one
is unverified. That was checked per BLOCK, so a bound anywhere in a paragraph
exempted any claim in it. Correct for markdown, and a live hole once the gate was
pointed at a shader source file, where one blank-line-separated block is an
arbitrary run of code:

Three consecutive lines, no blank line between them, are ONE
blank-line-separated block: a comment bounding a different function, and a claim
that bounds nothing. The gate returned **rc=0**: an unbounded claim exempted by a
comment about a different function. It is measured, not reasoned about: the first
version of the mutation case meant to catch this had a blank line in it, which
`paragraphs()` splits, so the case was passing for the trivial reason and its
comment claimed a risk that was never tested.

Scoping is now forward-scan: from the claim, walk sentence by sentence and accept
a bound found **within 1200 characters**. Both orderings of the budget check were
wrong first: budget-before-search flags correct prose, because `SSS.fx:884`'s
bound is the very next sentence; search-before-budget accepts a bound inside one
oversized "sentence" however far away it is. `S5` plants the camouflage and `S10`
plants the distant bound, so neither error can come back. The 1200 is set from
measurement, not taste: the longest correctly scoped claim has its bound 583
characters forward at the fourth sentence, and the tree stays green down to 700.
It is deliberately not the minimum: it keeps headroom for future prose while
staying far below a whole-paragraph sweep, which is the property that matters.

They are recorded rather than suppressed, because ReShade logs a warning on the
same line as a success: a check keyed on "Successfully compiled" alone reports
an identical verdict for a clean build and for this one. `reshade_log_report.py`
now prints them.

## What "accepted" covers

`tools/reshade_log_report.py` reads the expected set from
`ReShadePreset.ini`'s `Techniques=` line rather than a hardcoded list, so
acceptance is measured over **every** technique the preset loads. It used to check
three, so a broken colour correction read as a pass; and a hardcoded list goes
stale on the next effect added.

The preset carried **four** techniques while `DisplayDepth.fx` was still enabled
: GTAO, SSS, DisplayDepth, and the user's own colour correction
`PD80_01B_RT_Correct_Color.fx`. `DisplayDepth.fx` has since been removed from the
preset as a debug visualiser (see the section below), so the current set is
**three**, and the 2026-10-04 07:41:52 session compiled exactly those three. If the preset cannot be read the tool falls back to our three and says so
in its output rather than quietly narrowing the claim.


## Status, stated plainly

| | GTAO | SSS |
|---|---|---|
| File | `reshade/GTAO.fx` | `reshade/SSS.fx` |
| Size / lines | 25,673 B / 586 | 47,171 B / 921 |
| sha256[:16] | `6e15f46c9bfba3b7` | `02ca31997e314a46` |
| Installed | **NO: removed from the deployed install 2026-10-05.** Token gone from `Techniques=` **and** `TechniqueSorting=`; `.fx` deleted from `reshade-shaders\Shaders\`. Repo source kept as history. | **NO: removed from the deployed install 2026-10-05**, same removal. Repo source kept as history. |
| Structural check | 8/8 | 15/15 |
| **Compiles in-game** | **NO: not covered; one launch re-earns it.** The build is `6e15f46c9bfba3b7`, mtime 2026-10-04 19:47:33 local, Iran Standard Time (UTC+03:30), **NEWER** than the 2026-10-04 07:41:52 evidence by about **12.1 h**, so the tool cannot certify it until the game is launched again. **It does not matter either way:** see Visible on screen. | **NO: not covered; one launch re-earns it.** The acceptance that exists was measured on the 2026-10-04 07:41:52 session and covered the build as it stood before this file's three prose fixes (0.1080 s, three expected `X4000`s). The build on disk now is the post-bundle `02ca31997e314a46`, which is NEWER than that evidence, so `reshade_log_report.py` exits non-zero until the game is launched again. |
| **Visible on screen** | **NO: checked 2026-10-05, and the debug view is the depth-loss sentinel.** `GTAO.fx` with `bGTAOEnableDebug` on rendered **uniformly white**, which is the `depthUnavailable` branch at `GTAO.fx:458-463` replacing the frame. It does not render, and no tuning reaches it. | **NO: checked 2026-10-05, and the debug view is the depth-loss sentinel.** `SSS.fx` with `bSSSDebugMask` on rendered **uniformly black**, the other colour of that same guard. It does not render, and no tuning reaches it. |
| Toggle | ReShade effect checkbox (Home key) | ReShade effect checkbox (Home key) |

**These two shaders are being retired, and the decision is recorded elsewhere.**
The 2D ReShade route is being abandoned in favour of engine-level D3D12
compute passes, because ReShade never obtains a usable depth buffer in this
game (both debug views returned the depth-loss sentinel on 2026-10-05) and the
engine's AO runs in a `PreDraw` pass *after* the G-buffer, which a 2D
post-process cannot reach. **`docs/ENGINE-LEVEL-DECISION.md` is the decision
record**: what was measured, which alternatives were ruled out and why
(LumaFramework, ShenLong, Special K, DXIL replacement), what infrastructure
already exists, and the one thing still missing. This file is **kept**, not
deleted: it is the record of what was tried, what it cost and why it failed,
which is the convention for this repository's abandoned routes.

A structural check proves the file is well-formed. It says nothing about whether
ReShade will load it: `namespace ReShade`, the `DEPTH` texture semantic,
`PostProcessVS` and the `technique` block are all **host-provided** constructs
that no offline tool can resolve. That is why both say so in their own headers.

**The live `ReShade.log` is the single 2026-10-04 07:41:48 session, and it names
both of our effects on `Successfully compiled` lines at 07:41:52, with zero
`unknown technique` warnings and zero failure lines naming either.** All of that
is in the file and none of it is in dispute.

It **was** compile evidence for the builds it compiled: both predated that
evidence, GTAO by about 24.4 h and SSS by about 10.6 h, so the ordering the
tool could not establish for the previous log was established here with margins
many times the +/-7200 s tolerance. `reshade_log_report.py` exited **0** with
`VERDICT: ACCEPTED`, and `final_audit.py` printed `AUDIT-OK`: measured on the
2026-10-04 07:41:52 session. **It is no longer compile evidence for the
`GTAO.fx` on disk**, which is newer than that session's evidence; see the
status table above.

This is a change of log, not a change of wording. ReShade **rewrites** the log at
each launch, so the 2026-10-03 05:58 session, and the earlier 03:00 session that
proved a superseded 45,580 B `SSS.fx`: are no longer in the file at all.
Anything below that quotes them is quoting what those sessions showed, not what
the log now contains. `reshade_log_report.py` is the authority on the present
state, and **against that log it would no longer certify the current
`GTAO.fx`**: it has not been re-run here, and the mtime comparison above is
what that row asserts.

That 07:41:52 compile of `SSS.fx` carried the same three `X4000` warnings; see
Warnings above, where they were predicted and are now confirmed recurring. It is
the first record in which `GTAO.fx` came back with warnings of its own.

## Why no WPatch INI key

The obvious design is a `GTAOEnabled=` key in `WPatch.ini`. Three verified
reasons against it:

1. The game folder is under `Program Files` and is not writable without an
   elevated shell (`tools/deploy.sh:64-66`), so a runtime write from the plugin
   would fail. The toggle would have to be applied at deploy time.
2. ReShade **owns** `ReShadePreset.ini`, rewrites it on save, and already gives
   every loaded effect an enable checkbox in its own UI. That checkbox *is* the
   option: it is per-effect, it persists, and it needs no new code.
3. A new key breaks three gates even when it is correct:
   `tools/check_ini_prose.py:282-287` (pinned INI snapshot needs `--repin`),
   `tools/check_deploy_state.py:258` (template-vs-deployed divergence), and G18
   `check_doc_artifacts.py` (the `ini_keys` count moves). Paying all three to
   reimplement a checkbox that already ships is not a trade worth making.

`enabled=` appears **zero** times in this preset, including inside blocks ReShade
itself wrote. That format does not use it, and it was not invented.

## GTAO: ground-truth ambient occlusion

Jimenez et al. 2016, *Practical Realtime Strategies for Accurate Indirect
Occlusion* (JCGT 5(4)). Thin-slice horizon integration in 3D view space, bent
normal from depth derivatives, two azimuthal directions per slice,
cosine-weighted slice integral, depth-aware edge-aware spatial denoise.

**Not SSAO and not a replacement for the engine's AO.** 2K23 already applies
HBAO / HBAO+ / CACAO in `PreDraw_AO` (`ComputeHBAO` at `0x316dfa8`,
`hbaoPlus` at `0x3170330`) with no user-facing toggle. This augments it.
Intensity defaults to 0.5 for that reason. Contact areas will over-darken until
it is tuned down.

**No temporal reprojection**, so residual shimmer on fast motion is expected and
stated in the shader header and tooltip rather than hidden.

### Cost

Per-pixel depth fetches, counted from the loop structure:

| | Low | Medium | High |
|---|---|---|---|
| fetches/px | 28 | 276 | 636 |
| @1920x1080 | 58M | 572M | 1.32G |
| @3840x2160 | 232M | 2.29G | **5.27G** |

Medium is the intended default. **High is not viable at 4K.**

> These figures were wrong when first written: the header claimed 600/px and
> "4K = 2.1G", and 2.1G is 1440p's pixel count. Corrected in three places after
> recomputing from the loop. The per-pixel figure omitted the bent-normal taps,
> the availability probes and the denoise taps; the notes' own breakdown gave 636
> and the header had been wrong. `docs/GTAO-NOTES.md` was right throughout.

## SSS: separable subsurface scattering

Jimenez et al. 2015, *Separable Subsurface Scattering* (JCGT 4(2)), per-channel
radius model: red scatters furthest, blue least.

**This is display-referred SSS, and the distinction is not cosmetic.** The
Jimenez route proper is a diffusion-profile scatter computed *before* tone
mapping against HDR radiance. That is blocked and cannot be unblocked in this
architecture: see below. What ships here reproduces the *look* of SSS on
already tone-mapped, already gamma-encoded pixels. It must never be described
as "the SSS" without that qualification.

2K23 ships **no** diffusion SSS. 67/67 canonical terms measure zero across
208 MiB, the 45-node render graph names `PreDraw_AO` but no scattering pass, and
none of the 100 character material parameters is a scatter slot. What it does
have is a wrap-diffuse translucency term (`t_Translucency`, twelve per-region
`*_translucency` masks, `t_BRDF_Translucent_Mix`). **So this stacks on top of
the engine's translucency**; intensity defaults conservative for that reason.

### The skin gate: the thing that decides whether this looks right

The RE report lists what an SSS pass could ideally consume: the `*_translucency`
masks, `BODY_VEIN`, `g_bloodCol*`. **Every one of those is an engine SRV or
engine global, and ReShade FX cannot bind them.** The entire reachable surface
is `ReShade::BackBuffer` and `ReShade::DepthBuffer`.

That matters because `*_translucency` is what confined the effect to skin.
Thickness derived from depth alone removes that confinement, and a depth-driven
diffusion has no way to know it is on skin: it will bleed across ring ropes,
the mat, the crowd and the opponent. In a wrestling game that is most of the
screen, so an ungated version reads on first launch as a general screen-space
blur defect rather than as SSS.

`fSSSSkinTone` / `fSSSSkinTolerance` are a chroma gate standing in for those
masks. **It is a crude approximation**: it keys on colour, not on actual body
thinness, so anything else in frame sharing skin hue is admitted. Tick
`bSSSDebugMask` first to see what the gate actually selects.

### Colour space

`ReShade.log:66` reports `DXGI_FORMAT_R8G8B8A8_UNORM`: 8-bit UNORM, so the
engine has already tone-mapped *and* sRGB-encoded before any `.fx` runs.
Averaging gamma-encoded values decays perceptually wrong and drifts toward mud,
which reads as a broken shader rather than a subtle one. The back buffer is
decoded to linear before the blur and re-encoded after. `ReShade.fxh` provides no
`SRGBToLinear` helper (it is a depth-only header) so the transfer functions
are local and use `pow(c, 2.2)`, an approximation of the piecewise sRGB curve.

If the chain is actually HDR the decode becomes effectively a no-op and only the
falloff needs retuning. The format above is read from a log line, not assumed.

### Cost

`6 + S + 6T` fetches per pixel: guard 5, depth search S, centre colour 1, scatter
taps 3 radii x T taps x (depth reject + colour). The far fade reuses the centre
depth; the gate and the gamma decode are pure ALU.

| | Low | Medium | High |
|---|---|---|---|
| fetches/px | 32 | 58 | 86 |
| @1920x1080 | 66M | 120M | 178M |
| @2560x1440 | 118M | 214M | 317M |
| @3840x2160 | 265M | 481M | 713M |

At 60 Hz Medium is ~7.2 / ~12.8 / ~28.9 G fetches per second.

### Why single-pass, when ReShade 6.7.x supports multi-pass

It does support it. A technique may hold multiple sequential passes with
`RenderTarget=` ping-pong, `RenderTarget0-7` for MRT and `ComputeShader` /
`DispatchSize` for compute: the claim that ReShade effects are single-pass only
is **false for 6.7.x** (`analysis/re/research-gtao/NOTES.md:370`). The true
two-pass separable form is available and would be materially better: one
horizontal and one vertical sample set instead of an interleaved cross.

This is single-pass **deliberately**, for verification risk rather than
capability. Acceptance for the single-pass form is established for the build
the 2026-10-03 03:00:24 compiles covered; `GTAO.fx` as shipped, `SSS.fx` as it
stood then, and adding ping-pong `RenderTarget` binding would introduce a
second host-provided binding path with its own format and lifetime rules; a new
surface that no offline check can verify and that would have to be re-accepted
in-game. The quality cost is real and stated. Converting is the documented
upgrade path.

## What is blocked, and why that is not the same as unavailable

**Pre-tonemap diffusion-profile SSS.** It needs an HDR colour target plus an
engine-level injection point.

- `[FACT]` ReShade FX has no HDR surface: `ReShade.fxh:74-75` declares exactly
  `BackBufferTex : COLOR` and `DepthBufferTex : DEPTH`.
- `[FACT]` The swapchain is 8-bit UNORM, so values above 1.0 no longer exist to
  scatter, and real SSS is strongest exactly there: in bright backlight on thin
  geometry. The effect is weakest in the case it is meant to sell, and no tuning
  fixes that from here. That is a property of the architecture, not of this code.
- `[FACT]` A sweep of 79 bind-space names across 6,208 bytes of `.rdata` finds
  zero named HDR / RGB10 / RGB16 / FLOAT / scRGB / tonemap targets.
- `[INFERENCE, deliberately not claimed]` The renderer almost certainly *has* an
  HDR intermediate: a pipeline that tone-maps must accumulate radiance first,
  and it may simply not be named suggestively. **A name sweep cannot prove it
  absent**; formats live in descriptor creation, not the string table. Confirming
  it needs a frame capture.

Closing it needs a RenderDoc frame capture (read the character pixel shader's
DXIL and its bound SRVs) or Oodle decompression of the shader-bearing `.caks`.

## Tuning order, first launch

**GTAO**: intensity, then radius, then power. Start Medium, intensity 0.5, debug
on so AO is visible before blending.

**SSS**: intensity first, then `fSSSSkinTolerance` (too tight and ears are
missed; too loose and the ring ropes bleed), then scatter radius. **Tick
`bSSSDebugMask` before blending anything**, if the gate is selecting the crowd,
no amount of intensity tuning will fix it.

## The one step that closes this

Launch the game once, then run:

```
python tools/reshade_log_report.py
```

That prints the compile evidence and any failure naming GTAO, SSS or
DisplayDepth, and nothing else it can justify. Exit codes: **0** every technique
the preset asks for compiled, **1** a failure naming one of them was reported,
**2** the tool will not certify the current build, either the newest timestamp
inside the log that counts as evidence predates a shader on disk, or the log's own
clock cannot be reconciled with its own mtime within +/-7200 s, in which case it
prints **no** evidence timestamp at all; **3** no `Successfully compiled` line
for them.

**That log earned exit 0**, with `VERDICT: ACCEPTED. ReShade
compiled every technique the preset asks for.` and the evidence timestamp
**2026-10-04 07:41:52**: measured on the 2026-10-04 07:41:52 session, against
the builds as they stood then. **It does not certify the `GTAO.fx` on disk,
whose mtime is newer than that evidence**; the report has not been re-run here
and this paragraph asserts only the recorded verdict plus that measured mtime.
It refuses in two other states, and both are real: when
the newest in-log evidence timestamp predates a shader on disk (`VERDICT: THE
LOG'S EVIDENCE PREDATES SSS.fx.`; this file recorded that exit **2** against an
older log, and **0 would have been the wrong answer then**), and when the log's
own clock cannot be reconciled with its own mtime within +/-7200 s, in which
case it prints **no** evidence timestamp at all.

**That second refusal is what the 2026-10-03 05:58 log earned, and it was the
wrong answer for it.** That answer came from grafting a calendar date onto the
log's bare `HH:MM:SS` and then absorbing a ~17.5 h residual: an unexplained
clock mismatch that was never measured and that turned out to be the whole
margin between ACCEPTED and REFUSED. A file's content cannot be written after
its own mtime, which pins the log's own date; it does not place that evidence
against a shader, because doing so needs the zone the residual leaves
unresolved. **The tool no longer guesses which way round they fall, and neither
does this file.**

**What would cost the claim:** a launch that leaves the log's clock off its own
mtime again, or an edit to either shader after 07:41:52, which would make the
evidence older than the bytes. The boot behind this verdict is archived at
`analysis/boots/2026-10-04-0741-w18-boot.log`.

**Accepted is not the same as seen.** Compilation proves the shader was built and
bound; it says nothing about what reached the screen. That is still confirmed by
eye, per the next section. It has to be one-sided on failure, because of what
ReShade 6.7.3 actually writes:

| | |
|---|---|
| **Failures**: logged loudly, naming the file | `Failed to create pipeline layout for effect file '%s'!`, `Failed to create texture descriptor table for effect file '%s'!`, `error: effect permutation defines different technique` |
| **Successes**: `Successfully compiled '<path>' in <secs>`, one per accepted effect, and **zero** `unknown technique` warnings when every preset entry resolves |

**Result of the 2026-10-04 07:41:52 session: ReShade ACCEPTED all three preset
techniques**; `GTAO.fx` in 0.211 s, `SSS.fx` in 0.1080 s, the user's
`PD80_01B_RT_Correct_Color.fx` in 0.118 s; with zero unknown-technique
warnings, meaning every `Techniques=` entry resolved to a file under the search
path. That run compiled the bytes as they stood at the time.

**Scope: this verdict covered the `SSS.fx` and `GTAO.fx` as they stood on
2026-10-04**, measured on the 2026-10-04 07:41:52 session, and it is a loading
verdict. **The current `GTAO.fx` is not covered by it**: see the status table.
The 2026-10-03 05:58 `ACCEPTED` this file used to report for that older session
stays withdrawn: the tool could not order that session against the bytes on
disk and refused rather than guess, and the ordering margins it did produce were
thinner than the residual it was trying to measure. See above.

An earlier session, quoted in this file's history, gave the same verdict while
covering a superseded build. That one is history too, and so is this one: the
build on disk has since moved on.

> This corrects a claim made earlier in the same session: that "ReShade logs
> failures loudly and successes not at all." That was inferred from a log in which
> **every effect had failed to compile**, so of course there were no success
> lines; absence of evidence read as absence of the event. Launching the game
> disproved it. A conclusion drawn from a uniformly broken instrument is not
> evidence about the instrument.

**Compiling is not rendering, and on 2026-10-05 the screen half was checked
and it failed.** The log proved only that the build it compiled loaded. The
screen check asked for both effects listed **and** ticked with the image
visibly responding; what came back instead was the depth-loss sentinel in both
debug views: GTAO uniformly white, SSS uniformly black. That is a negative
result about the architecture, not a missing observation, and it is why this
route is being retired rather than tuned.

> `ReShade.ini` sets **`SkipLoadingDisabledEffects=1`**, so an *unchecked*
> effect is silently skipped, never loaded, and still appears in the tree.
> **Being listed is not being loaded.** Both must be **ticked**, and the slider
> test below is the real check. This is the likeliest way the whole exercise
> looks like it works while doing nothing at all.

1. ReShade's own window (**Home** key) lists GTAO and SSS as loaded.
2. GTAO visible at Quality Medium, intensity 0.5, debug on.
3. SSS: tick **`bSSSDebugMask` first**. If the gate is selecting the crowd rather
   than skin, stop and retune it, no intensity setting fixes that.
4. Moving GTAO's intensity slider visibly changes the image. An effect that loads
   but does nothing otherwise looks exactly like one that works.

Its verdict branches are covered by 8 fixtures (gate G38) asserting both exit
code and verdict text, including the case that caused the bug above.

Nothing offline substitutes for the run. `namespace ReShade`, the `DEPTH`
semantic, `PostProcessVS` and the `technique` block are host-provided; no
offline check can resolve them. What this does is make the one observation that
*can* settle it cheap.

## Two things about the preset worth knowing

**No `[SSS.fx]` block exists, deliberately.** `Techniques=` selects which effects
load; `[%s]` sections hold per-effect *overrides*. An effect listed with no
section loads on the defaults declared in its own shader, which
`tools/sss_syntax_check.py` already audits. ReShade writes a correct block on
first save. One was not hand-generated: the extraction dropped 4 of 13 uniforms
(the `float3`s and a bool its regex never captured) and emitted every `int` as a
float (`iSSSQuality=1.000000` where GTAO's block has `iGTAOQuality=1`) which
would have pinned wrong-typed values and silently lost four. That is the same
class of parse-and-emit error this session kept hitting, and the fix is not to
write it more carefully but not to write it.

**Both preset keys carry SSS, and that took a fix.** `Techniques=` selects what
is *active*; `TechniqueSorting=` is what the Home tree lists and orders. The
first version of `install_sss.py` appended to `Techniques` only, and then
reported success, because its own content gate required *"lines other than
`Techniques` byte-identical"*, which **forbade** the very line that had to
change. The shipped preset therefore had SSS active but absent from the sorting
list: an effect that loads without appearing where you would tick it.

Two things now prevent a repeat: the installer repairs *either* key and names
which key carried the entry and which lost it, and G37 fails if the two keys ever
disagree. G39 exercises the installer against scratch copies only, and the
installer takes `WPATCH_SSS_PRESET` so no test needs to touch the live config,
which is not hypothetical, since a probe that mutated the real preset and
crashed before restoring it left SSS missing from `Techniques` entirely.

**`SkipLoadingDisabledEffects=1` is set in `ReShade.ini`.** An unchecked effect
is skipped at load time and still shows in the tree. This is why the acceptance
check above demands *ticked*, not *listed*.

## Files

| | |
|---|---|
| `reshade/GTAO.fx` | the AO effect |
| `reshade/SSS.fx` | the SSS effect |
| `tools/gtao_syntax_check.py` | 8 structural checks |
| `tools/sss_syntax_check.py` | 15 structural checks |
| `tools/install_sss.py` | ast-gated, idempotent preset installer |
| `docs/GTAO-NOTES.md` | GTAO analysis and per-frame targets |
| `tools/reshade_log_report.py` | the one-command acceptance check (the step below) |
| `tools/check_doc_artifacts_shaders.py` | gate G37: fails if any doc quotes a superseded size/hash/line count |
| `tools/test_reshade_log_report.py` | gate G38: 9 fixtures covering every verdict branch of the acceptance check |
| `tools/test_install_sss.py` | gate G39: 7 cases against scratch copies; fails if the live preset moves |
| `tools/install_gtao.py` | the GTAO preset installer: moved here from `~/tmp`; it already handled `TechniqueSorting` correctly, which is why SSS regressed by not copying it |
| `tools/check_doc_artifacts_shaders.py` | gate G37: honours `WPATCH_SSS_PRESET`, so its failure branches are proven against scratch copies |
| `analysis/re/NAME-TO-RESOURCE.md` section 20a | the HDR prerequisite, stated |
| `analysis/re/re-sss/REPORT.md` | the SSS reverse-engineering result |

## The preset shipped a debug visualiser enabled (2026-10-04)

**What the player saw.** A 3840x2160 screenshot with a hard edge at exactly
x=1920: `#8080ff` across the left half, `#ffffff` across the right. Four distinct
colours in 8.3M pixels: the other two are ~16k single-odd-channel dither pixels,
every one of them at x>=1920, i.e. the right half only.

**Which half is which.** Line 386 evaluates `step(BUFFER_WIDTH * 0.5, position.x)`,
which returns 1 for `x >= 1920`, selecting `depth` there and `normal` everywhere
left of it. So **left is the normal map, right is the depth map.** The dither
corroborates it independently: `dither_shift_RGB` is added to `depth` alone at
line 379, and the flat pixels are all on the right. `#8080ff` is a decoded normal
of (0, 0, 1): straight up, the identity normal.

**What it does NOT prove.** Both halves are uniform, so this frame shows **no scene
geometry at all**, and that cuts both ways. A depth buffer that is cleared and has
never had a frame drawn into it also reads a constant 1.0 and renders exactly
this way. The game ran 02:48:26 to 02:49:18 (52 seconds, boot window) and
`WPatch.log` shows it alive and busy (5402 slot advances, heartbeats at t=40s and
t=50s), so the process was healthy while the capture came back empty. **Whether
`RESHADE_DEPTH_INPUT_*` is correct is still unmeasured.** The decisive check is a
capture taken mid-match, where a working depth read shows structure, plus the
`RESHADE_DEPTH_INPUT_*` values in `ReShade.ini` themselves. Do not infer depth
config from this frame in either direction.

**What it was.** `DisplayDepth.fx`, ReShade's depth debug visualiser, enabled in
the shipping preset with `iUIPresentType=2`, whose own `ui_items` read
`Depth map\Normal map\Show both (Vertical 50/50)`. Its source, line 386:

```hlsl
color = lerp(normal, depth, step(BUFFER_WIDTH * 0.5, position.x));
```

`BUFFER_WIDTH * 0.5` at 3840 wide is 1920: the split in the screenshot, to the
pixel. It does not blend the game; it **replaces** the frame with its output.

**Why it was there.** It is a one-shot calibration tool for the
`RESHADE_DEPTH_INPUT_*` globals: run once to confirm the depth buffer is being
read upright and unreversed, then removed. It was never ours and was never meant
to ship; it arrived with the preset and stayed in the enabled chain.

**It was not a dependency of our work.** `GTAO.fx:229` and `SSS.fx:504` both read
`ReShade::GetLinearizedDepth(uv) * RESHADE_DEPTH_LINEARIZATION_FAR_PLANE`
directly. Neither references `DisplayDepth`. Removing it costs nothing.

**One consequence for GTAO and SSS, stated honestly.** Both read depth
independently and both need it working. If depth input is misconfigured, GTAO has
nothing to march and SSS's depth gate and tolerance are dead, and removing
DisplayDepth will not make either visible. That is unresolved here, not fixed.
Run DisplayDepth once **in a match**, confirm structure rather than a flat field,
set the globals if needed, remove it again, and only then do the GTAO intensity
0 -> 1 test: otherwise "the slider did nothing" cannot be told apart from "there
is no depth". `GTAO-NOTES.md` section prescribes this.

**Why 49 gates missed it.** Every one of them was answering a different
question. The compile evidence said all four techniques compiled: true, it
compiled perfectly. The preset gate said `Techniques` and `TechniqueSorting`
agreed and all four were enabled: true. The hash gate said no doc cited a
superseded build: true. **A technique that works exactly as written, doing
exactly what it is for, is indistinguishable from a working effect to every
check that asks whether it loaded.** `audit` said `AUDIT-OK` with the debug
overlay covering the screen.

New gate **G41**, `tools/check_shipping_preset.py`. It reads each enabled
technique's own source and refuses anything whose text marks it as a
visualiser/debug overlay: by shape, not by one hardcoded filename, so the next
diagnostic added to the chain is caught the same way. Proven by restoring the
exact preset that shipped: `rc=1`, naming `DisplayDepth.fx`. On the fixed
preset: `rc=0`.
