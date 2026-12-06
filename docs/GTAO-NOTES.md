# GTAO.fx: Ground-Truth Ambient Occlusion for WWE 2K23 / ReShade

The effect file this describes is no longer in this repository. The document is
kept as the record behind `docs/ENGINE-LEVEL-DECISION.md`.

> ## WARNING: SUPERSEDED: THIS IS NOT THE DELIVERABLE. DO NOT INSTALL IT.
>
> **Retired 2026-10-05.** `docs/ENGINE-LEVEL-DECISION.md` section 7 retires this route in
> favour of engine-level D3D12 passes. Everything below is kept as history: the
> repo records what was tried and why it failed, but two things in it are now
> actively wrong:
>
>; **The `**Deliverable:**` line just below this banner names `GTAO.fx`.** It is
>   not. The deliverable is a
>   compute PSO substituted into the engine's own AO pass
>   (`src/d3d12/pso_substitute.*`, `shaders/gtao/gtao_cs.hlsl`).
>: **section 6 step 1 instructs installing `GTAO.fx` and enabling it in the preset.**
>   Do not. It was removed from the deployed install along with `SSS.fx`, and
>   three installers that could re-add them were deleted so that nothing puts
>   them back. `tools/check_pso_substitution.py` gate **G-g** fails if either
>   token reappears in `ReShadePreset.ini` or either `.fx` reappears on disk.
>
> **The measured reason it cannot work here.** The user ran both debug views:
> `GTAO.fx` returned **uniformly white** and `SSS.fx` **uniformly black**. That is
> the `depthUnavailable` branch: ReShade never obtains a usable depth buffer in
> this game. No radius, tolerance, intensity or power can change it, because the
> guard runs before any of them is read. A 2D pass also cannot reach the engine's
> AO at all: it runs in `PreDraw` after the G-buffer and is consumed by the
> lighting shader.
>
> **section 1.1 and the white-frame stop rule are still accurate** as a description of
> what a depth-based 2D effect would require. They are not instructions for this
> build.

**Deliverable:** `wpatch/reshade/GTAO.fx`
**Algorithm:** Jimenez, Sainz, Gutierrez, Doblado, Ghosh, Jimenez, Lobato,
Hitchen, Wyman: *Practical Realtime Strategies for Accurate Indirect Occlusion*,
JCGT vol. 5 no. 4, 2016. This is the GTAO formulation.
**Target:** ReShade 6.7.3, D3D12, injected via the `dxgi.dll` proxy.

> **This AUGMENTS the engine's AO. It does not replace it.**
> WWE 2K23 applies HBAO in its `PreDraw_AO` pass and exposes **no user-facing AO
> toggle**: AO rides the graphics quality/shadow setting. There is nothing to
> switch off, so this shader's occlusion **stacks on top of** the engine's.
> Contact areas (ring contact, gear against the apron, bodies in a grapple) can
> over-darken. The shipped default intensity is deliberately conservative
> (`0.5`) so the result stays distinguishable from engine HBAO.

---

## 1. Verification status: read this before trusting anything below

### 1.1 NOT verified against ReShade

**ReShade acceptance of this shader is UNVERIFIED.** Nothing in this repository
has loaded it. The only real validation is a `ReShade.log` line from the game
reporting the shader compiled when the preset loads. That has not happened yet.

Reason it is not checkable offline: ReShade FX is **not** standalone HLSL. The
following are supplied by ReShade's own preprocessor, not by an HLSL compiler:

| Host-provided construct | What provides it |
|---|---|
| `namespace ReShade` | `ReShade.fxh` |
| `texture BackBufferTex : COLOR; texture DepthBufferTex : DEPTH;` | `ReShade.fxh`: the `DEPTH` semantic is ReShade-specific |
| `PostProcessVS` | `ReShade.fxh` |
| `BUFFER_PIXEL_SIZE`, `BUFFER_WIDTH`, ... | ReShade's effect header |
| `uniform T N < ui_label = "..." > = V;` | ReShade's annotation preprocessor |
| `technique Name < ui_tooltip = "..." > { pass { ... } }` | ReShade's effect parser |

A compile that succeeds **because those were stubbed out** proves nothing about
ReShade acceptance. That is the standard applied to the FFX names earlier in
this project and it is applied here without exception.

### 1.2 What WAS run, and exactly what it does and does not prove

**Compiler availability.** `fxc.exe` and `dxc.exe` both exist at
`C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\`.

**`fxc.exe` is unusable here.** The build shipped in Windows Kits 10.0.26100.0
is the legacy DX9-era compiler. It rejects SM5 intrinsics: verified
independently with a two-line shader:

```hlsl
SamplerState S : register(s0);
float4 PS(float4 p : SV_Position) : SV_Target { return Sample(S, p.xy); }
```

```
$ fxc.exe /T ps_5_0 /E PS /nologo min.hlsl
min.hlsl(2,56-70): error X3004: undeclared identifier 'Sample'
compilation failed; no code produced
```

So `fxc` cannot compile this shader at all, regardless of stubbing. The original
brief's "an SM5 compile is a real syntax check" does not hold on this machine.

**`dxc.exe` body smoke test: what was actually run.** `tools/` contains a
harness at `C:/Users/Admin/tmp/gtao_fxc/` (temp only, **not** part of the
deliverable) that:

1. reads the real `GTAO.fx`,
2. strips the `technique { ... }` block (1,180 chars),
3. rewrites all 8 `uniform ... < ui_* >` annotations into plain `static` globals
   (4,200 chars),
4. replaces `#include "ReShade.fxh"` with a stub prelude that supplies
   `namespace ReShade`, `PostProcessVS`, the `BUFFER_*` macros, SM5
   `Texture2D`/`SamplerState` objects, and `tex2D`/`tex2Dlod` shims,
5. compiles the result as `ps_6_0`.

The shader's own math and control flow are **not** modified.

Exact command and result:

```
$ dxc.exe -T ps_6_0 -E PS_GTAO -Fo gtao_smoke.dxil gtao_smoke.hlsl
DXC_EXIT=0

$ dxc.exe -T ps_6_0 -E PS_GTAO -O3 -Fo gtao_smoke_o3.dxil gtao_smoke.hlsl
DXC_O3_EXIT=0
```

Exit code 0, **no errors and no warnings**, at both default and `-O3`. A disassembly
pass (`-Fc gtao.asm`) emitted 705 lines, confirming the body really compiled to
DXIL rather than being skipped.

**Label this precisely: a syntax/typing smoke test of the shader *body* against
stubbed host constructs. It is NOT a validation of ReShade acceptance, NOT a
validation that the `technique` block parses, and NOT a validation of the
`ui_*` annotations.** Roughly 5.4 KB of the 24 KB file was replaced before a
compiler would look at it. That is the cost of the shortcut, and it is why this
does not move the file from UNVERIFIED.

### 1.3 One real bug the smoke test caught

The harness found a genuine defect that the structural check could not:
`PS_GTAO` was declared `float4` with an `out float4 color : SV_Target` and
**no return-value semantic**, which is invalid HLSL for a function returning a
value (`error X3503: function return value missing semantics`). ReShade's own
`DisplayDepth.fx` uses `void PS_...(..., out float3 color : SV_Target)`. Fixed:
`PS_GTAO` is now `void` with three `return;` statements.

### 1.4 Structural self-check: verbatim output

`wpatch/tools/gtao_syntax_check.py`, run against the shipped file:

```
GTAO.fx structural self-check
shader: D:\DESKTOP\wwe23-mf\wpatch\reshade\GTAO.fx
NOTE: structural only. Not a validation of ReShade acceptance.

size: 24367 bytes, 574 lines

[PASS] balanced braces
[PASS] balanced parentheses
[PASS] technique block with PostProcessVS
[PASS] every uniform has a default
[PASS] includes limited to ReShade.fxh / Macros.fxh
[PASS] only approved ReShade:: symbols
[PASS] no forbidden SM5/compute tokens
[PASS] view<->UV projection round-trip

RESULT: 8/8 checks passed
EXIT=0
```

Eight checks, all passing. Note what this is **not**: it does not compile
anything and does not model ReShade's preprocessor. The
`view<->UV projection round-trip` check is the only one that validates actual
numerics: it proves the projection helpers are exact inverses, because if they
were not, every horizon sample would land at the wrong pixel and the AO would be
geometrically wrong while still looking plausible.

---

## 2. Cost budget

ReShade FX has **no compute shaders, no MRT and no mip chain**. A Jimenez slice
integration therefore runs per-pixel, per-frame, in the fragment pipeline. At
4K this can cost more than the game's own rendering: Intel's XeGTAO ReShade
builds were cut down hard for exactly this reason.

Per-pixel depth fetches, counted exactly:

| Preset | Slices | Steps | Denoise | Depth fetches/px |
|---|---|---|---|---|
| **Low** | 2 | 4 | off (1 tap) | **28** |
| **Medium** (default) | 3 | 8 | on (5 taps) | **276** |
| **High** | 5 | 12 | on (5 taps) | **636** |

Breakdown of the 276 (Medium): each `ComputeGTAOVisibility` does
`5 + slices * steps * 2` depth reads (1 centre + 4 for the bent normal + the
horizon march) = 53; x 5 denoise taps = 265; plus 5 availability probes, 1 for
the far-fade, 4 tap-gating depth reads and 1 back-buffer read = 276.

**Per-frame target** (analytic upper bound: assumes zero cache reuse between
taps, which is pessimistic):

| Resolution | Pixels | Low | Medium | High |
|---|---|---|---|---|
| 1920x1080 | 2.07 M | 58 M/frame (3.5 G/s @60) | 572 M (34 G/s) | 1.32 G (79 G/s) |
| 2560x1440 | 3.69 M | 103 M (6.2 G/s) | 1.02 G (61 G/s) | 2.34 G (141 G/s) |
| 3840x2160 | 8.29 M | 232 M (14 G/s) | **2.29 G (137 G/s)** | **5.28 G (317 G/s)** |

**Targets:** Medium at 1080p or 1440p is the intended operating point. High is
1080p-only on a high-end GPU. At 4K, Medium is already heavy and **High is not
viable**: use Low. These are analytic figures; **no GPU time has been measured.**

**Cost must be cuttable by uniform alone.** `iGTAOQuality` presets slice count,
step count and denoise together, so no shader edit is ever required to change
cost. `Custom` (index 3) hands control back to the individual
`iGTAOSliceCount` / `iGTAOStepCount` / `fGTAODenoiseStrength` sliders.

---

## 3. Depth range: nothing is baked in

There is deliberately **no hardcoded near/far distance** anywhere in the shader.

ReShade applies `RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN`, `_IS_REVERSED`,
`_IS_LOGARITHMIC`, `_IS_MIRRORED`, `_X_SCALE`, `_Y_SCALE`, `_MULTIPLIER` and
`RESHADE_DEPTH_LINEARIZATION_FAR_PLANE` as **global preprocessor definitions** to
every shader it loads. All of that preprocessing lives inside
`ReShade::GetLinearizedDepth`, which is the **only** depth accessor the shader
calls. `ReShade::DepthBuffer` is never read directly, because reading the raw
depth buffer would bypass every one of those definitions.

`GetLinearizedDepth` returns depth normalized to `[0, 1]` against
`RESHADE_DEPTH_LINEARIZATION_FAR_PLANE`. Exactly one line converts back to
metres, and it reads that same global definition:

```hlsl
float LinearDepthMetric(float2 uv)
{
    return ReShade::GetLinearizedDepth(uv) * RESHADE_DEPTH_LINEARIZATION_FAR_PLANE;
}
```

Change the far plane in ReShade's settings and this shader follows. The one
depth-relative constant, `GTAO_FAR_FADE_START = 0.90`, is expressed in
ReShade's **normalized** output, not in metres, so it is not a baked depth
range either.

The depth pipeline is partly configured already: 4 of those 9 global
definitions were present in `ReShade.ini` before this work touched it.

---

## 4. Algorithm: and why it is *ground truth*

### 4.1 The pipeline

1. **Reconstruct view-space position** `P` from linearized depth. View space is
   camera at origin looking down **+Z**, so `P.z` is the metric view distance
   and `P.xy` derive from the assumed projection scale.

2. **Bent normal from depth derivatives.** The cross product of the
   view-space `∂P/∂x` and `∂P/∂y`, taken across a **two-pixel** stencil.

   Why derivatives rather than a G-buffer normal or a face normal: the paper
   specifies it because sampling the depth gradient over a stencil yields a
   normal already *smoothed over that stencil* instead of flipping per triangle.
   That is what removes the faceting and per-triangle flicker that plague AO on
   low-poly arena geometry. The orientation is forced toward the camera (`z<0`).

3. **Thin slices perpendicular to the view direction.** `sliceCount` slices, each
   with normal `planeN = (cos φ, sin φ, 0)`: confined to the view-space XY
   plane, i.e. perpendicular to `+Z`, and tangent
   `planeT = cross(planeN, viewDir)`. Slice *i* owns an equal
   `2π/sliceCount` azimuthal sector.

4. **Per slice, march `stepCount` samples in each of two azimuthal directions**
   (`+planeT` and `-planeT`), out to `RADIUS` metres, tracking the maximum
   horizon angle independently in each direction (`+h`, `-h`). The horizon
   starts at the bent normal's projection `normalCos`, so a flat surface facing
   the camera produces exactly zero occlusion.

5. **Integrate per slice** with the cosine-weighted thin-slice integral, then
   average the two azimuthal halves, then average across slices.

6. **Multiply into the colour.** The swapchain is LDR
   `DXGI_FORMAT_R8G8B8A8_UNORM`, so a straight multiply is correct; no HDR
   colour target is assumed.

### 4.2 Why this is ground truth and not SSAO/HBAO

This is the substantive distinction, and it comes down to **where the horizon
angle comes from**.

- **SSAO** samples a hemisphere of directions per pixel and *estimates a
  distribution* of nearby depth. It is ground-truth in name only: it assumes
  depth is a reliable proxy for a hemispherical depth distribution it never
  actually observes, and it needs the world-space radius to be reconstructed
  from a *sampled* distribution. Its error comes from that sampling.
- **HBAO** projects sample depths onto the plane perpendicular to the view axis
  and looks for a maximum height angle. It is *view-aligned*, so it collapses to
  a 2D height-field problem and misses occlusion that varies along the view axis
: the classic failure where contact shadows smear or vanish at grazing angles.
- **GTAO** does neither. Per slice, it reconstructs the **actual world position
  of the real surface** at each sample's screen position, and computes the exact
  angle that surface subtends from `P`:

  ```hlsl
  const float realZ = LinearDepthMetric(sampleUV);          // where the surface IS
  const float band   = clamp(realZ - P.z, -sliceThickness, sliceThickness);
  const float3 Q     = float3(samplePoint.xy, P.z + band);  // true position
  float3 delta       = Q - P;
  const float cosH   = dot(planeN, delta / length(delta));  // exact horizon angle
  ```

  There is no sampled distribution to estimate and no error to accumulate. Once
  the horizon angle is known exactly, the cosine-weighted visibility is
  **analytic**, not sampled:

  ```hlsl
  // fraction of a cosine-weighted hemisphere visible past a horizon at angle α
  // is sin(α); with cosH = cos(α) that is sqrt(1 - cosH^2)
  float HorizonVisibility(float horizonCos)
  {
      float c = clamp(horizonCos, 0.0, 1.0);
      return sqrt(max(0.0, 1.0 - c * c));
  }
  ```

  The `clamp` at 0 caps α at 90 deg. This matters: past 90 deg the horizon is behind
  the surface, and unclamped `sqrt(1-c^2)` would start *rising* again; more
  occlusion reading as *more* visibility. That inversion is the single easiest
  way to write a ground-truth AO that is wrong.

  So the whole thing is: **exact horizon angles from exact geometry, times an
  analytic cosine integral, integrated over 3D slices.** No distribution is
  estimated, because it does not need to be.

### 4.3 Thin-slice band and slice weighting: one deliberate deviation

The paper's slice thickness is

```
sliceDepthExcess = (dot(-viewDir, sliceN) + 1) * 0.5 * radius - (P.z + radius) / sliceCount
sliceThickness   = sliceDepthExcess / ((sliceCount - 1) * 2 + 1)
```

Because these slices are perpendicular to the view direction, `sliceN.z == 0`, so
the first term is exactly `radius/2` **for every slice**. The band is therefore
identical across the fan, every slice owns an equal `2π/sliceCount` azimuthal
sector, and a **uniform average is the correct weighting**, which is what the
shader does.

The deviation is the `max(..., radius * GTAO_MIN_THICKNESS_FRAC)` floor, with
`GTAO_MIN_THICKNESS_FRAC = 0.02`. Unmodified, the paper's term reaches zero for
any surface nearer than `R*(sliceCount/2 - 1)`, which at the defaults
(`S=3, R=0.6`) is **0.3 m**: meaning the shader would emit *no occlusion at all*
across essentially the entire screen. Silently, and looking exactly like "the
shader does nothing". The floor restores occlusion at close range. **This is a
conscious departure from the paper and it is not empirically tuned.**

### 4.4 Foreground-preserving guard

Two distinct mechanisms, both required:

- **In the horizon march**: the depth difference is clamped into the slice's
  thin band. Geometry in front of the band occludes at full strength; geometry
  behind it occludes not at all. AO cannot bleed across a depth discontinuity
  in *either* direction. This is section 4.2's `band` line, and it is the same
  line that makes the result ground truth.
- **In the denoise**: each neighbour tap is rejected outright when its depth
  differs from centre by more than `max(z*0.05, 1e-3)` metres, which is what
  stops AO smearing across a silhouette. Without it the spatial blur would put a
  dark rim on every foreground edge.

### 4.5 Spatial denoise, and the missing temporal stage

A 5-tap (centre + 4 diagonals) depth-aware edge-preserving blur, weighted by
`1/(1 + Δz/tolerance)`, blended by `fGTAODenoiseStrength`. Because ReShade FX has
no MRT and no intermediate buffer, each tap **recomputes its own AO**, which is
why the denoise multiplies cost by 5 rather than being a cheap read.

> **Temporal reprojection is NOT implemented.** AO here is **purely spatial**.
> The in-UI tooltip says so, and so does this document. Expect residual
> shimmer on fast motion; the spatial blur is the only thing suppressing noise,
> and it cannot remove temporal aliasing, only spatial noise.

The per-pixel slice rotation is a **static** hash with no frame term, precisely
because there is no temporal stage: a per-frame seed would make the residual
noise crawl rather than average away.

---

## 5. Uniforms

| Uniform | Default | Range | Notes |
|---|---|---|---|
| `iGTAOQuality` | 1 (Medium) | Low/Medium/High/Custom | Presets slices + steps + denoise. **Change this to cut cost.** |
| `fGTAOIntensity` | **0.5** | 0 - 2 | Conservative: engine HBAO is already active |
| `fGTAOPower` | 1.5 | 1 - 4 | Exponent on visibility; concentrates AO in creases |
| `fGTAORadius` | 0.6 m | 0.05 - 3.0 | World-space metres; depends on the assumed FOV |
| `iGTAOSliceCount` | 3 | 1 - 8 | **Custom preset only** |
| `iGTAOStepCount` | 8 | 2 - 16 | **Custom preset only** |
| `fGTAODenoiseStrength` | 0.6 | 0 - 1 | 0 costs 1 tap, >0 costs 5 taps |
| `bGTAOEnableDebug` | false | bool | Raw AO as greyscale, before power and intensity |

### Tuning order

1. **Intensity** first: it is the one that fights the engine's existing HBAO.
   Raise until AO is visible, stop before contact areas go muddy.
2. **Radius** second: sets the scale of the effect in world space. 0.6 m suits
   character-scale contact; raise toward 1.0-1.5 m for arena-scale creases.
3. **Power** last, only to reshape the curve once scale and strength are right.
   Raise to concentrate AO in deep creases; lower to soften.

If the effect over-darkens, **drop intensity first**: the usual cause is
stacking on the engine's HBAO, not an excessive radius.

---

## 6. In-game verification steps

Run in this order. Steps 1-3 are the pass/fail gate; **if step 2 shows a
uniformly white frame, stop and fix depth before judging anything else.**

1. **Load it.** Install `GTAO.fx` into
   `C:\Program Files (x86)\Steam\steamapps\common\WWE 2K23\reshade-shaders\Shaders\`
   and enable it in the preset. **Then read `ReShade.log`** and confirm a line
   for this shader with no error. This is the only check that resolves
   section 1.1: everything below presumes it passed.

2. **Debug mode first.** Tick `Debug: show raw AO` (default preset **Medium**).
   Expect: white on open floor and walls, darkening in creases, a visible dark
   contact ring where a wrestler's body meets the mat, and darkening under the
   ring ropes and the apron edge.
   - **Uniformly white everywhere -> depth is unavailable.** The shader is
     deliberately emitting no occlusion rather than noise. Check `ReShade.log`
     for depth-buffer capture and confirm the `RESHADE_DEPTH_INPUT_*` globals.
   - **Coloured noise or garbage -> the depth globals are wrong.** Run the stock
     `DisplayDepth.fx` and use it to set `RESHADE_DEPTH_INPUT_*`.
   - **Black halo along the horizon/sky -> the far-plane fade needs a lower
     `GTAO_FAR_FADE_START`.**

3. **Measure performance before enabling the blend.** Compare frame time with
   the shader off / Low / Medium / High at the game's actual resolution.
   **At 4K do not try High.** Confirm the Medium frame-time hit is acceptable.

4. **Then enable the blend** (untick debug), Intensity `0.5`, and confirm the
   effect is visible but *distinguishable* from the engine's own AO. If contact
   areas go muddy or black, that is stacking on `PreDraw_AO`: reduce Intensity.

5. **A/B against engine AO.** Set graphics quality to its lowest level (minimal
   engine HBAO) and re-check. GTAO should remain visible; the difference between
   the two quality levels shows how much is engine vs. this shader.

6. **Check the radius is metres.** Stand at a known distance (e.g. ~2 m from the
   apron) and confirm the darkened band around contact points is roughly the
   configured radius. If contact darkening is far too tight or far too broad,
   `GTAO_TAN_HALF_FOV_Y` is wrong for this game's FOV: see section 7.

---

## 7. Assumptions that could NOT be tested

Every one of these is a real risk to the visual result, not a formality.

1. **ReShade acceptance: the big one.** Not tested. Needs a `ReShade.log` line
   from the game. Every "it compiles" claim in this document is scoped to the
   dxc *body* smoke test against stubs and nothing more.

2. **Vertical FOV = 60 deg (`GTAO_TAN_HALF_FOV_Y = 0.57735`).** ReShade exposes no
   camera or projection matrix, so the UV <-> view-space projection scale cannot
   be read. **If WWE 2K23's actual vertical FOV differs, `fGTAORadius` is in
   the wrong units**: the AO footprint is scaled by `tan(actual)/tan(30 deg)`, so
   at a 90 deg FOV the real footprint is ~1.55x the requested radius. This is the
   single most likely cause of "the radius feels wrong". Fixable by editing the
   constant, or by exposing it as a uniform.

3. **The `GTAO_MIN_THICKNESS_FRAC = 0.02` floor (section 4.3).** Not empirically tuned.
   It exists only to stop the shader emitting zero occlusion at the defaults. If
   contact areas look flat or hollow, this is the first thing to raise.

4. **Depth-availability guard false positives.** The guard treats *constant*
   depth as "unavailable". A large flat surface facing the camera at uniform
   depth also reads as constant. In that case AO = 1.0, which is *semantically
   almost correct* (a flat surface with nothing near it has no occlusion), so
   the practical cost is low, but it is a real false positive, and it would
   suppress legitimate AO on, e.g., a large flat panel.

5. **Depth precision at range.** A 32-bit float depth buffer keeps good
   precision, but the horizon march samples positions tens of centimetres apart
   at distance. **No banding or precision artifacts have been observed**, because
   nothing has been rendered. The footprint fade is a mitigation, not a
   measurement.

6. **Far-plane fade constant.** `GTAO_FAR_FADE_START = 0.90` is a guess.
   Whether it fires before or after the arena's visible geometry is unknown.

7. **`RESHADE_DEPTH_LINEARIZATION_FAR_PLANE = 1000.0`** is ReShade's default.
   Main's session confirmed 4 of the 9 depth globals were already present in
   `ReShade.ini`, but the far plane specifically has not been confirmed against
   the game's actual draw distance. If it is wrong, all metric distances, and
   therefore the radius: are wrong by the same factor.

8. **Every cost figure in section 2 is analytic**, derived from loop bounds and the
   literal fetch counts above. **No GPU time has been measured on any hardware.**

9. **Bent normal quality at silhouettes.** The 2-pixel derivative stencil
   straddles depth discontinuities at edges. There is a degenerate-length guard
   falling back to a camera-facing normal, but the *quality* of the normal in
   the 1-2 pixel band around an edge has not been inspected visually.

10. **Swapchain format.** LDR `R8G8B8A8_UNORM` is taken from the prior session's
    finding. The multiply assumes it; if the chain is actually HDR, the multiply
    is still correct but the AO curve may need retuning.

11. **The dxc smoke test used `ps_6_0`,** not the `ps_5_0` ReShade actually
    targets, because the `fxc` in this SDK cannot do SM5 at all (proven in
    section 1.2). SM6 is a superset here and nothing in the body depends on the
    difference, but it is not the exact profile ReShade uses.

---

## 8. Files

| Path | Bytes | What |
|---|---|---|
| `wpatch/reshade/GTAO.fx` | 24,367 | The shader |
| `wpatch/tools/gtao_syntax_check.py` | 8,414 | Structural self-check, 8/8 passing |
| `wpatch/docs/GTAO-NOTES.md` | - | This document |

Nothing outside `wpatch/` was modified. The game folder was not touched. No
repository gates or formatters were run.

The fxc/dxc harness lives in `C:/Users/Admin/tmp/gtao_fxc/` and is **not** part
of the deliverable.