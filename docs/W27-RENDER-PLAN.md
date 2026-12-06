# W27: Rendering upgrade plan: GTAO, SSS, PBR for WWE 2K23

Date: 2026-10-01 ,  Scope: `D:/DESKTOP/wwe23-mf/wpatch` ,  Target build:
`WWE2K23_x64.exe`, sha256 `5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4`,
60,611,944 B, imagebase `0x140000000`, `.rdata` file->RVA delta `0x1600`.

This is the plan, written before implementation, as asked. Every claim is cited to a
re-runnable probe under `analysis/re/`. Inference is marked `[INFERENCE]`.

**Headline: two of the three requested features already ship in the game.** The RE below says
so with code-bound evidence, not string matching. The plan is built on what is actually
missing, not on what was assumed missing.

---

## 1. The three answers

### 1.1 Does the game use subsurface scattering?: **No.** Confidence 0.9.

`analysis/re/re-sss/REPORT.md`, 96/96 verification checks pass. 67/67 canonical SSS terms
measured at exactly zero across 218 MB, ASCII and UTF-16LE.

What ships instead is a *translucency* approximation: `t_Translucency` (RVA `0x0316A870`),
`t_Translucency_Anis` (`0x0316A880`) and 12 per-body-region masks feeding a 2D BRDF LUT
`t_BRDF_Translucent_Mix` (`0x02DE2238`). Mask-modulated transmission, not a diffusion profile.

The structural negative is the strong part, because it does not depend on strings: the render
graph is fully enumerable; 45 `enRenderContextSub_*` nodes, built by a 45-iteration loop at
`0x1A35C10` with a decoded 46-entry jump table at `0x1A36754`, and it contains **zero**
`*SSS` / `*Subsurface` / `*Scatter` node. The character parameter table (116 slots, `0x34`
stride) gives skin exactly four slots: `Skin Roughness`, `Skin Fresnel`, `Intensity Skin Power`,
`Intensity Skin Level`. Hair has `Hair Wrap`; skin has no wrap, translucency or scatter slot.

False positives that had to be ruled out first:

| Token | Actual meaning |
|---|---|
| `SSM_ENABLE`, `SSM_RECEIVER`, `SSM_TEXDATA_BG_SOFTSHADOWMASK` | **shadow mask** |
| `PCSS_SSSHW`, `PCSS_SSSHW2`, `yCPCSSS::RenderScreenShadow` | PCSS **soft-shadow** preset |
| `receivesSSR` + `irradianceBGMinR` | screen-space **reflection** |
| `thickness`, `PreIntegrat` | Havok fracture fields / `usePreIntegrationTransform` |

**The lead worth chasing first.** `g_show_sss` exists at `bakedfile51.cak` file offset
`0x011D12A2`, in the `yCS_skin` CAS `.mskininfo` field block beside `g_detailLobeSiz`. It is
**absent from the exe** while sibling debug vars (`g_fRoughness`, `g_bruise%01u`, `g_bloodColR`,
`g_refractBlood`) are each present. `[INFERENCE]` the skin shader was authored with an SSS
debug toggle, and that toggle does not appear to be reaching the runtime: a static result
only, unconfirmed by any cvar enumeration. If it can be raised, part of this work is
already inside the shipped shader and needs arming, not authoring. That is task **T3**.

### 1.2 What AO technique does the game use?: **Three, runtime-selected. Not "a simpler AO".**

`analysis/re/re-ao/REPORT.md`. Every claim below is backed by a `.text` instruction address, not
a string name. The engine registers **three peer AO implementations** through the same
registration API at `0x1AA9CF0`:

| Implementation | Pass key (RVA) | Registration site | CB size |
|---|---|---|---|
| Classic HBAO (GPUOpen) | `hbao` `0x0316F4B4` | `0x1ADC53D` | `0x330` |
| **HBAO+** (Salesforce 2016) | `hbaoPlus` `0x03171930` | `0x1B29A1D` | `0x0D0` |
| **NVIDIA CACAO** | `cacao` `0x03172B94` | `0x1B2C655` | `0x180` |

HBAO+ ships the Salesforce coarse-AO structure with all seven passes LIVE
(`LinearDepth_PS`, `DeinterleavedDepth_PS`, `DrawCoarseAO_PS`,
`DrawReinterleavedAOPreBlur_PS`, `DrawReinterleavedAO_PS`, `DrawBlurX_PS`, `DrawBlurY_PS`,
all bound at `0x1B2A209`-`0x1B2B264`). CACAO ships all four of its distinguishing features by
name: **importance map**, **edge-sensitive blur**, **load counter** / `Clear LoadCounter`, and
**`Generate High Quality Base Pass`**. 2K named the pipeline `cacao`; the word `SSAO` survives
only as the *pass name* `GenerateSSAO` and the targets `ao ssao ping/pong`.

**Where it runs.** One AO node, index **20** of 45, `enRenderContextSub_PreDraw_AO` (name
literal loaded at `0x1A35D3A`), between `PreDraw_GBuffer_Char` and the shadow-map nodes. So AO
is a **PreDraw** pass (after the G-buffer, before scene light shadow maps) not a post effect.
Half-res compute + bilateral upsample. And `AmbientOcclusion` is registered as a **TAA history
ping-pong buffer** at `0x1B16D3E`, so the AO result is temporally reprojected.

**Negative, definitive:** zero hits across the 628,507-string corpus for `gtao`, `hdao`, `xao`,
`sao2`, `rtao`, `groundtruth`, `ddgi`, `ssgi`, `vtao`, `csao`, `bent normal`, `stochastic ao`,
`horizon search`, `spirv`. Only `FFX Prepare Blue Noise` matched: AMD FSR2 dithering, not AO.

### 1.2b The actual gap: and it is exactly what the user suspected

> **There is no ambient-occlusion setting in WWE 2K23.** `settings_dump.py` reports
> `ambient-occlusion / ray-tracing keys present: NONE`. No `ambient_occlusion`, `occlusion`,
> `ao`, `ao_quality`, `ray_tracing` key anywhere in the settings table.

AO rides `quality` and `shadows`. So a player cannot turn 2K23's CACAO up, cannot choose between
the three implementations, and cannot see the AO the engine is capable of. The technique is not
simple: the *exposure* is missing. That is a real, addressable gap and it is what WPatch should
fix, rather than bolting a fourth technique onto a pipeline that already has three.

Which of the three actually runs on PC is chosen from
`Global/DeviceProfiles/AmbientOcclusion.jsfb` (108 B), which is Oodle-compressed. The pass keys
are lowercase while every render-target and shader name is mixed-case: they are **lookup
names** matched against the registry. Offline decode is closed (prior repo work, `d18`/`d21`).
So this is answerable only at runtime. That is task **T1**, and it is the single most valuable
thing this wave produces: it answers, with certainty, a question no static analysis can.

### 1.3 What is the PBR state?: **Already full metallic-roughness PBR.** `analysis/re/re-pbr/`.

Live shader-property registry: `Lit.NormalMap`, `Lit.Roughness`, `Lit.Metalness`,
`Lit.RoughMetalMap` (packed ORM), each with `.text` cross-references.

Live split-sum IBL: `ENVIRONMENT_BRDF` `0x0316E9D0`, `IRRADIANCE_SH_COEF` `0x0316E5B0` (SH9
probe irradiance), `IRRADIANCE_MAP_ARRAY`, `PREFILTER_ENV_ARRAY`, `CURVATURE_LUT_TEXTURE`
(preintegrated env BRDF), `BRDF_BUF`, `IrradianceVolume`, `preFilterEnvMap`, `ibl.json`,
`PreFltEnv.tex`, `irradiancevolume.tex`, plus CVars `IBL_LOCK_ENABLE_FORWARD_ONLY` /
`IBL_LOCK_NO_FORWARD_ONLY`.

The character shader is more advanced than plain PBR: `KS BRDF` (dichroic fibre, hair),
`Mip Map Level Roughness` (Toksvig-style), `Glitter Roughness`, `Cavity Specular Occlusion` and
`Cavity Diffuse Occlusion Min/Max` (Disney cavity), `Eye Fresnel` / `Eye Eta` (`n2/n1`) /
`Eye Snell Power` (Snell refraction), `Carbon IBL Roughness` / `Carbon IBL Fresnel`,
`metalMap` and `muscleMap` in the `yCS` character context, and a full tonemap chain.
`Scratch0/1_R11G11B10` (HDR scratch), `bloom bright rt`, `tonemap rt`, `tonemap params`,
`bloom & tonemap`, `glow rt`, `Color LUT`, `color grading params`, `Bake CLUT`, `hsl & contrast`.

A legacy path co-exists: `LegacyLit`, `LegacyLit.LightExponent` (Phong Ns),
`LegacyLit.SpecularMap`, all LIVE. `SpecularColor` / `specularExponent` are **asset-importer**
fields (FBX/Maya), not runtime BRDFs: ruled out.

**Therefore "implement PBR to the game lighting" would be a downgrade dressed as an upgrade.**
The engine is on metallic-roughness with split-sum IBL and SH9 probes. What is *not* present
is any user control over it. Task **T4** is scoped accordingly: exposure/tonemap correctness
plus observability, not a BRDF rewrite.

---

## 2. Why engine-level, and why not ReShade or Luma

**Luma/LibliShade is out: the premise was wrong.** No such DX12->Vulkan framework exists. The
real project is `Filoppi/Luma-Framework`: **DX11** plus a ReShade add-on, no DX12, no Vulkan
layer, no "LumashadeFX", and WWE 2K23 is absent from its supported list. Nothing to port from.

**ReShade 6.7.3 is installed and works, but points at the wrong data.** Verified stock crosire
ReShade 6.7.3.2150 as `dxgi.dll`, successfully hooking this game (the game's own `ReShade.log`
shows `D3D12CreateDevice` at FL 12_0 on an RX 7700 XT, 52 hooks, a `.fx` technique compiled and
run). Three hard limits:

1. ReShade FX exposes exactly **two** game resources: `texture2D : COLOR` and `texture2D : DEPTH`.
   `GBuffer` occurs **0 times in the entire ReShade source tree**. No normals, no linear depth,
   no lights, no IBL.
2. Shader-model ceiling on D3D12 is **SM 5.1** (`runtime.cpp` hardcodes `shader_model = 51`).
   No wave intrinsics, no compute in the effect path.
3. It always runs **after Present**: post-tonemap, on an `R8G8B8A8_UNORM` 8-bit backbuffer.

Limit 1 is decisive and sharper than "lower quality tier": the engine's AO stage consumes a
**depth+normal interleaved** buffer with explicit `DepthDeinterleave` / `Reinterleave` nodes. A
ReShade pass would not see a coarser view of the same data: it would see a **different buffer**.

Settled so nobody chases them: `ReShade::DepthEx` and `GetBackbufferPixelEx` are not ReShade
API (0 occurrences in v4.3.0/v5.9.2/v6.7.3 sources and in the installed DLL). v6 did **not**
remove the `.fx` framework: it *added* `.addonfx`. `dinput8.dll` is Ultimate-ASI-Loader.

### 2.1 ReShade is also an active interposition layer, not just an alternative

The section above settles ReShade as a *rendering approach*: its FX effect path cannot see the
data GTAO needs. That is a different question from what ReShade does to **this project**, and on
2026-10-01 a boot answered it. ReShade 6.7.3 is not merely installed, it is interposing D3D12 in
the live process. The game's own `ReShade.log` shows
`Registering hooks for 'C:\WINDOWS\system32\d3d12.dll'` and
`Redirecting ID3D12Device::CreateCommandQueue(this = 0000000DC2F9AC30, ...)`, and that `this` is
byte-for-byte the device WPatch logged as `gfx: device captured: 0x0000000dc2f9ac30`. WPatch sits
**above** ReShade in the D3D12 call chain, so every object handed to it downstream is a ReShade
proxy rather than a raw D3D12 object.

The concrete consequence, measured rather than assumed: the creation-time census called
`ID3D12Resource::GetDesc` on a proxy whose vtable is allocated on the heap, so slot 10 is
`MEM_PRIVATE`. The slot-safety guard refuses non-`MEM_IMAGE` memory by design and refused all
**614,607** view creations, producing a **74 MB** log and zero described targets. The comment in
`src/d3d12/d3d12.cpp` that asserts "no D3D12 vtable lives in MEM_PRIVATE memory" is **falsified**
for this machine's configuration and must not be read as a general truth.

What this commits to, before any pass is written:

- Every object WPatch receives is a **proxy**. A GTAO/SSS pass must not assume it is reading the
  engine's real G-buffer, and the formats a census reports through a proxy are only the formats
  the proxy chooses to report.
- The slot guard is now known to be policing memory *provenance* rather than index *correctness*,
  and the index it guards is compiler-verified (`GetDesc`=10 / `TOTAL`=15, gate G30, 41/41). A
  guard that blocks correct operation because of provenance has stopped doing its job. Relaxing it
  is a bounded experiment, not a gamble: the call is made inside the hook's SEH barrier, so a
  fault degrades to the current diagnosable no-op rather than a crash.
- Coexistence is a **requirement**, not a preference. The user runs ReShade, and the GTAO/SSS
  feature must not require them to uninstall it.

Still open: whether the pointer is in fact `MEM_PRIVATE`, and in which module. The refusal
diagnostic now reports `RtlPcToFileHeader` plus separate probe and in-range results precisely so
this is answered by a boot rather than by argument. G6d's formats, and therefore G10's toggle,
wait on that answer.

### The one gate everything else waits on

The render-target tables in the exe are **names only**: 613 printable / 219 NUL / **0 other**
bytes. A `DXGI_FORMAT` is an integer and would have landed in that zero bucket. So the formats
of every G-buffer target, and the deinterleave packing, are **not statically recoverable**.
Both are answered at runtime by a D3D12 interception hook. Planning GTAO without them would be
planning against guessed formats.

Also settled, to stop later dead ends:

- **No named projection matrix anywhere in the exe** (`MATRICES` = 0 hits; only Havok's
  `ProjectionAxis` and the UI font's `T_CompositeTexViewProj`). XeGTAO wants one, so consume
  the engine's already-linearised `LinearDepthTexture` instead.
- **No motion vectors.** `PREV_MOTION_INSTANCE_BUF` is per-object skinning; `motion blur rt`
  is unrelated. But `FFX Reproject` and `FFX Resolve Temporal` are LIVE: FSR2 is in the
  pipeline, so temporal machinery exists and an injected AO would be softened by FFX Bilateral
  Upsample.
- **AMD SSSR is live** (`SSSR-DTL`, `SSSR-RL`): screen-space reflections already exist.

---

## 3. What will be built

Ordered by value per unit of risk. Each is INI-gated, defaults off, and refuses cleanly if its
byte site drifts: the existing WPatch discipline.

| # | Task | Ships | Risk | Status, 2026-10-04 |
|---|---|---|---|---|
| **T1** | D3D12 render-target census | Diagnostic that enumerates resources bound at `OMSetRenderTargets`, matches them against the name tables, logs each one's DXGI_FORMAT and size, and records which AO technique the profile selected. Answers the one question static RE could not. | Low: read-only, diagnostics-gated | **Code DONE, never RUN.** Built, deployed, `Diagnostics=1`-gated. The census moved off bind-time onto view-creation (`gfx_census_record_creation`) and **no log from any boot has ever carried a `gfx: rtv res=` line**, so it has produced zero described targets to date. Gate `G6a` is unchecked for exactly this reason. |
| **T2** | AO unlock | A real INI surface over the AO the engine already has, and runtime confirmation of which of HBAO/HBAO+/CACAO is live. | Low | **NOT STARTED, blocked by T1.** Requires the live-frame G-buffer formats (G6d), which require the boot. Nothing authored. |
| **T3** | SSS: arm the shipped toggle | Probe `g_show_sss`; if live, a key that raises it. If dead, that is a recorded negative, not a faked effect. | Low, decisive | **STATIC NEGATIVE RECORDED; NOT CLOSED.** See section 3.1: re-probed 2026-10-04: the name is present 2x in `bakedfile51.cak` and 0x in the exe, while four sibling debug globals *are* present in the exe. That is a recorded negative **on static evidence**: suggestive, not dispositive. The RE report declines to choose between two readings of it and classifies the name `DEBUG-FLAG / ASSET-SIDE`, "not `LIVE-ENGINE`". **Runtime cvar enumeration is OUTSTANDING and requires a boot.** No key was authored and no effect was faked, which satisfies this table's own instruction under either branch: neither the `if live` key nor the `if dead` conclusion is claimed. |
| **T4** | PBR / tonemap observability | Expose the engine's existing split-IBL and tonemap parameters as readable keys, and correct exposure on the HDR scratch **before** `tonemap rt`, which ReShade structurally cannot do, because it only ever sees the post-tonemap 8-bit backbuffer. | Medium | **NOT STARTED.** Verified 2026-10-04: `src/patchkeys.h` carries **no** `tonemap` / `exposure` / `ENVIRONMENT_BRDF` / `Metalness` / `SH9` row; the observability surface this task asks for does not exist in any form. Its second half (pre-tonemap exposure) is structurally unreachable on the ReShade route by the reasoning already in this table; it remains available only on the ASI route. |

### 3.1 T3: a recorded negative on static evidence, runtime enumeration still outstanding

The table above calls the SSS toggle "Low, **decisive**" and specifies the outcome
precisely: *"If dead, that is a recorded negative, not a faked effect."* **Neither
branch has been reached.** What is established is the static half only: the string is
not in the executable. Whether the cvar is live at runtime is **not** established, and
no key ships in the meantime, which is what that instruction asks for in either case.

**Re-probed 2026-10-04** rather than inherited from the W27 RE
(`analysis/re/re-sss/verify_report.py`, exit 0):

```
PASS   g_show_sss @ 0x011d12a2
--- g_show_sss provenance ---
PASS   g_show_sss present 2x in bakedfile51
PASS   g_show_sss absent from exe
```

Two occurrences in `bakedfile51.cak` inside the `yCS_skin` CAS `.mskininfo` field-name
block; **zero in `WWE2K23_x64.exe`**. The control that makes this *worth recording* is in
the same run: the sibling debug globals `g_fRoughness`, `g_bruise%01u`, `g_bloodColR`
and `g_refractBlood` are each **present** in the exe (`verify_report.py:99-100`). So the
exe retains a subset of this namespace and `g_show_sss` is not in it, which rules out a
crude search failure. The `\bsss\b` false negative that hid it the first time
(`analysis/re/re-sss/rescan_sss.py:5-8`) is what the underscore-free re-scan was written to
fix, and that re-scan is the reason this is trustworthy as a *string* result.

**But a string result is not a liveness result, and the previous wording here overreached.**
The claim "this is not a search-method artifact" is true of the *search*, and was being
used to imply it was therefore true of the *cvar*. It is not. The name living in a cooked
**data** table rather than the code image is precisely the case in which absence from the
exe carries little weight: the RE report states that field table is "shipped content, not
code" (`analysis/re/re-sss/REPORT.md:213`), and classifies the token
`DEBUG-FLAG / ASSET-SIDE`, **not `LIVE-ENGINE`** (`REPORT.md:219`). Its own verdict section
says the name "is either stripped from the shipping build or vestigial. We report it as
authored-but-not-proven-live" (`REPORT.md:61-62`), and its confidence table records
"`g_show_sss` proves nothing about the shipping renderer" at **"stated, not claimed"**
(`REPORT.md:421`). The report offers **two readings and explicitly does not pick between
them** (`REPORT.md:210-215`).

**So the honest statement is a recorded negative on static evidence.** A static search of
the executable found no `g_show_sss` string. That is suggestive: the authoring pipeline
does know about SSS, and this toggle is not code-baked under that name, but it is **not
dispositive**, and it does **not** establish that the cvar is dead. Absence from the exe is
consistent both with a stripped or vestigial name *and* with a cvar whose name arrives
outside the code image.

**What is outstanding, and what it would take.** The decisive test is **enumerating the
cvars at runtime**: reading the live cvar registry during a boot and seeing whether
`g_show_sss` is registered and settable. That has **not** been done; it requires a game
boot, and no runtime cvar enumeration exists in this repo. Until it is, T3 is **open**:
"no byte site for the name" and "no live cvar behind the name" are different claims, and
only the first is measured.

The authoring pipeline knows about SSS; the shipping exe's string tables do not name this
toggle. No key ships and nothing is faked, but that is a **deferral pending the boot**,
not a determination that there is nothing to arm.

**What this does NOT say.** It does not say the engine has no SSS, that is a separate
measurement, `analysis/re/re-sss/REPORT.md`, whose answer is *no diffusion SSS exists*, and
that ~200 MiB negative control is a different claim from this one. It does not say
`g_show_sss` is dead. And it does not retire the ReShade `SSS.fx` route: that shader was
written *against* this negative, to supply an effect the engine does not have. T3 asked
whether there was a shipped toggle to arm; **static evidence found no code site for it, and
the runtime half of that question is still open.** That is the whole finding.

### What is deliberately NOT being faked

A post-process "SSS" that blurs an 8-bit LDR backbuffer would be **actively harmful**: the
reference implementation warns "WORKING IN A NON-LINEAR SPACE WILL TOTALLY RUIN SSS", and the
backbuffer is post-tonemap `R8G8B8A8_UNORM`. Depth-based runtime thickness estimation is a
dead end too: four primary sources say it fails, Unity shipped a *baked* thickness texture at
SIGGRAPH 2018, and GPU Gems 3 notes the depth-march trick is convex-only, which a wrestler's
body is not. The game's 12 per-region translucency masks are the correct proxy and they already
exist.

Real SSS and real GTAO both need **newly authored shaders**. That is a DXIL authoring project:
the ASI may only import KERNEL32 and USER32 (a build-gate invariant), the game's `.pso` blobs are
DXIL inside Oodle-compressed `.cak` archives, and there is no compiler on this machine for that
target. That work is recorded as Phase 2 of the plan with its exact prerequisites and its
`[blocked]` inputs, not dressed up as done, and not faked with a post-process approximation that
would look like the feature and ruin the image.

### THIS SECTION AND THE SHIPPED SHADERS DISAGREE. The disagreement is unresolved.

**Read this before trusting either document.** The paragraph above says a post-process SSS
over the 8-bit backbuffer would be *actively harmful* and must not be built. On 2026-10-03
and 2026-10-04 a post-process SSS and GTAO **were** built and shipped anyway:
`reshade/SSS.fx` and `reshade/GTAO.fx`, installed into the game folder, wired into
`ReShadePreset.ini`, both compiling clean in the 05:58 session (`docs/RESHADE-EFFECTS.md`).
This section has not been updated to say so, and the reason is recorded rather than
smoothed over:

**The technical objection was answered, and it was a good objection.** The harm is real:
averaging gamma-encoded values decays perceptually wrong, and `SSS.fx` addresses it
directly: it decodes to linear with `pow(c, 2.2)` before the blur and re-encodes after,
because the swapchain is `DXGI_FORMAT_R8G8B8A8_UNORM` (post-tonemap, post-sRGB). That is
the correct response to *this specific* objection, and it is why the shipped shader is not
the naive version this section was warning about. The tooltips and headers say so at length,
including that the `pow` approximates the piecewise sRGB curve rather than being it.

**What the objection still stands against, and is NOT answered.** Three claims survive, and
they are the honest cost of the shipped route rather than defects in it:

1. **It is not the physics.** Jimenez 2015 proper is a diffusion scatter computed *before*
   tone mapping against HDR radiance. ReShade exposes only `BackBuffer` and `DepthBuffer`
   with no HDR intermediate, so what ships reproduces the *look*, never the physics. It must
   not be called "the SSS" without that qualification, and by the time these pixels exist
   the tone map has already destroyed the highlight energy real SSS depends on, so the
   effect is weakest in exactly the case it is meant to sell.
2. **The thickness proxy is weak where this section said it would be.** Above, depth-march
   thickness estimation is called a dead end, citing GPU Gems 3's convex-only limit and
   Unity's *baked* thickness texture. The shipped shader derives thickness from a
   screen-space depth spread anyway, behind a **chroma gate** standing in for the 12
   unreachable per-region `*_translucency` masks. The gate is a mitigation, not a
   refutation: it keys on colour, so anything sharing skin hue is admitted. That is why
   `bSSSDebugMask` is the first thing to tick, and why no intensity setting rescues a gate
   that selects the crowd.
3. **The engine's own masks are the correct proxy and remain unreachable.** They exist. They
   are engine SRVs/globals, and ReShade FX cannot bind them.

**So the two documents describe the same decision and disagree about its verdict, and that
is not reconciled here.** This plan says don't; `RESHADE-EFFECTS.md` says it ships and is
accepted in-game. Both are accurate about their own subject. The unresolved question is
whether a display-referred approximation is an acceptable *interim* for a capability the
engine lacks, given that the ASI route which would do it properly is `[blocked]` on a DXIL
compiler this machine does not have. **That is a decision for the author, not something to
settle by editing prose in either direction.**

What is NOT in dispute, and is verified: both shaders compile in-game against the bytes on
disk, the preset ships 3 techniques with the debug visualiser removed, and **neither effect
has yet been seen changing the picture.** No boot has confirmed either is visible, so the
"would ruin the image" objection has not been tested on a screen, only its gamma-space half
has been answered in code.

---

## 4. Ordering

T2, T3 and T4 all need the same unknown: formats and runtime bindings of the AO G-buffer
targets, and all need a live frame. Building three render passes against a guessed format is
how a mod crashes a game. T1 costs one boot and removes the guess.

T2/T3/T4 also write into the same render graph at the same stage and would conflict if developed
in parallel against an unobserved format. Hence serialised behind T1.

---

## 5. Address arithmetic: generate, never hand-type

Every offset table that feeds runtime code is generated by `tools/w27_addr_table.py`.

```
RVA     = file_offset + 0x1600        (.rdata VA 0x297D000 - raw 0x297BA00)
runtime = 0x140000000 + RVA
```

Not hypothetical. Two independent hand-typed tables were published during this analysis: one
mis-added two RVAs, the other transposed digits in **every runtime address**; the exact column
an ASI hook consumes. The failure mode is the expensive kind: a wrong address returns plausible
bytes instead of crashing. `analysis/re/re-sss/` avoided this by storing file offsets only and
re-reading all 96 claims against the game files at verify time.

Two routing notes that cost real time:

- `GBufferNormals` and `LinearDepthTexture` live in the **compute-graph name pool**
  (file `0x0316DE20`-`0x0316DFF8`), **not** the resource-name pool at `0x0316D0C0`-`0x0316D400`.
  Walking only the resource pool will not find the normal target.
- `SSAO_SSAO` (`0x0316E800`) is **not** a render target. It is an uppercase shader-constant-block
  name in the table alongside `LINEAR_DEPTH`, `CHARA_PARAM`, `PCSS_SHADOW_PARAMS`, i.e. the
  CACAO constant buffer's name. Writing to "the SSAO_SSAO texture" would be writing to a string.

---

## 6. Ledger

Acceptance gates: `.unlazy/v0.1/GATES-w27.md`. A gate counts only when its command exits zero
and its `EXPECT:` matches. Gates needing a boot of the game by the author are labelled manual and
are **not** claimed green.

Cross-checked: `FINDINGS-LEDGER.md`, `W15-FINDINGS.md`, `W26-BLOOD-BLUEPRINT.md` and
`W26-IMPROVEMENT-SWEEP.md` contain **zero** prior mentions of SSS, AO technique, or PBR state.
These are the repo's first statements on all three.