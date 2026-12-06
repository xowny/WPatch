# Engine-level GTAO and SSS for WWE 2K23: architecture decision

Written 2026-10-05, after the user rejected the 2D ReShade route:

> "those are simple 2D fake ReShade shaders?? thats NOT what i wanted, i want those
> features implemented in engine (just like some mods do trough lumaframework, we
> for example made something similar with our ShenLong mod for sleeping dogs etc)"

This file records what was measured, what was ruled out, and what the engine-level
route actually requires. It is a decision record, not a progress claim.

---

## 1. The two debug outputs prove the 2D route is structurally dead

The user reported, from one boot, with both shaders ticked:

| Shader | Debug output | Code that produces it |
|---|---|---|
| `GTAO.fx` | **uniformly white** | `GTAO.fx:455-459`: the `depthUnavailable` branch |
| `SSS.fx` | **uniformly black** | `SSS.fx:696-700`: the `depthUnavailable` branch |

Both shaders compute the same guard:

```hlsl
const bool depthUnavailable = (zCenter <= 1e-4) ||
                              ((zMax - zMin) <= max(1e-3, zMax * 1e-4));
```

(`GTAO.fx:450-451`, `SSS.fx:691-692`.)

So both took the depth-loss branch, with opposite colours. **ReShade never obtained a
usable depth buffer in this game.** No tuning of radius, tolerance, intensity or power
can change that outcome, because the guard runs before any of those are read.

Independent confirmation that no working depth configuration was discarded: every
`RESHADE_DEPTH_INPUT_*` define in the deployed `ReShade.ini` is at its default, and the
`ReShade.ini.pre-depth` / `ReShade.ini.pre-pixoffset` backups show the **same** defaults.
There was never a working depth config to revert to.

Note on ordering, because it matters for reading any future report: the deployed
`ReShadePreset.ini` has `TechniqueSorting=...,GTAO@GTAO.fx,SSS@SSS.fx,...`. SSS runs
**second** and its debug branch *replaces* the frame and returns. With both ticks on,
only SSS's output was ever observed. A future single-shader test must tick one at a
time, and the GTAO reading above is the white branch, which is consistent, but has
never been observed on its own.

---

## 2. LumaFramework is not applicable, and the repo had already established this

VERIFIED against the upstream project (`Filoppi/Luma-Framework`,
<https://github.com/Filoppi/Luma-Framework>):

- It is **DX11**. Its own README: *"Luma is modding framework that facilitates
  improving graphics in DirectX 11 games. It leverages the ReShade Addon system to add
  or modify rendering passes (and replace shaders ...) through DirectX hooks."*
- `LumaLib` / `LumaFX` / `Luma3` **do not exist**; GitHub code search for `LumaFX` in
  that repo returns no matches.
- It replaces passes and shaders **by compiled-blob hash**, via ReShade addons. It does
  not patch engine source or `.usf` files (zero matches for `usf` /
  `ShaderCompileWorker`).

WWE 2K23 is **D3D12**. Luma has no D3D12 code. Even ported, it is a larger ReShade
preset: the category the user just rejected.

`docs/W27-RENDER-PLAN.md:131-133` reached the same conclusion earlier and independently.
Nothing to correct there.

**"ShenLong" for Sleeping Dogs has no public trace.** Searched Nexus (global + all 20
Sleeping Dogs titles), ModDB, and the GitHub API (`total_count: 0`). It may have been
private. No technique can be copied from it, so no claim is made about how it worked.

---

## 3. What the engine actually is: measured, not assumed

From `analysis/re/re-ao/REPORT.md` and the boot census, all three of the original
questions are answered:

| Question | Answer | Evidence |
|---|---|---|
| Does it use SSS? | **No** user-facing SSS | no SSS node in the 45-pass graph |
| Which AO? | **Three, all live**: classic HBAO, HBAO+ (Salesforce 2016), **NVIDIA CACAO** | `re-ao/REPORT.md:101-103`, registered at one API (`0x1aa9cf0`), runtime-selectable |
| Is it deferred? | **Yes**: AO is pass 20/45, `enRenderContextSub_PreDraw_AO`, after the G-buffer | `W27-RENDER-PLAN.md:51-79` |

The decisive structural fact: **AO runs in a PreDraw pass, after the G-buffer and
before scene light shadow maps; it is not a post effect.** That is exactly why a
2D post-process cannot add AO here: the term must be consumed by the lighting pass.

The engine's AO chain (`re-ao/REPORT.md:122-135`) names its inputs by name:

```
DepthDeinterleave -> ComputeHBAO -> BlurResult -> BilateralUpsample -> Reinterleave
inputs: GBufferNormals, LinearDepthTexture, LinearDepthTextureArray,
        AOBeforeBlurTexture, InColor, OutColor
```

Because the renderer is **deferred**, the AO term flows into the lighting shader as a
G-buffer channel, so a correctly-placed AO pass multiplies real lighting rather than
darkening a finished image.

---

## 4. The engine-level work already in this repo: measured state

Substantial infrastructure exists and is live. It is not a greenfield build.

| Layer | State | Evidence |
|---|---|---|
| D3D12 interposition (1 IAT + 5 vtable hooks) | **LIVE in-game** | `src/d3d12/d3d12.cpp`, 6 active hooks |
| Render-target census | **WORKING**: 135 resources, 5,506 resolved, 0 guard refusals | boot `2026-10-04-1803` |
| G-buffer formats | **MEASURED** | same boot |
| `gtao_cs.hlsl` / `sss_cs.hlsl` | **WRITTEN, SM6.6, DXIL compiled and embedded** | `shaders/`, `src/generated/wp_*_dxil.h` |
| `wp_gfx_dispatch` | **complete, guarded, never fired** | `d3d12.cpp:3114-3471` |
| Slot->role mapping | **UNKNOWN** | every census line carries `slot=255` |

Measured G-buffer formats from `analysis/boots/2026-10-04-1803-w18-boot.log`:

| Format | Flags | Count | Likely role |
|---|---|---|---|
| `R32G8X24_TYPELESS` / viewfmt 20 | DS | 4 | **depth: `D32_FLOAT_S8X24_UINT`** (resource 19 typeless, view 20; bare `D32_FLOAT` is 40: `d3d12.cpp:240,250`) |
| `R11G11B10_FLOAT` | RT | 41 | HDR colour / normals |
| `R8G8B8A8_UNORM` | RT | 38 | LDR |
| `R32_FLOAT` | RT | 16 | linear depth / AO scalar |
| `R16_FLOAT` | RT, UAV | 10 | half-res AO intermediates |
| `R8_UNORM` | RT, UAV | 13 | half-res AO |
| `R16G16B16A16_FLOAT` | RT | 10 | HDR scratch pre-tonemap |

Resolution 3840x2160, with a 960x540 mip chain.

**Correction to a stale document.** `docs/W27-RENDER-PLAN.md:220` still says no boot has
ever carried a `gfx: rtv res=` line. That was true when written and is now falsified;
the 1803 boot carries 198. Gate `G6a` evaluates **True** against its own
`EXPECT: False`.

---

## 5. The one thing still missing, stated precisely

**The formats are known. The slot-to-role assignment is not.**

Every census line carries `slot=255` (`WP_GFX_CENSUS_SLOT_NONE`), because the census
runs at view **creation** time. The bind-time hook that knew *which* target is bound as
*which* slot is SUSPENDED, because hooking it removed the user's device
(`d3d12.h:424-433`): the 4-argument `OMSetRenderTargets` overload was bound to slot 46,
which is the 5-argument descriptor-handle overload, and it forwarded a stack-garbage
depth descriptor.

So the repo can say "the engine owns two `R32_FLOAT` and two `R16_FLOAT` targets at 4K"
and **cannot** say which is the normal target the AO pass should read. Dispatching
GTAO against the wrong one produces garbage, which is why the pass is correctly not
fired.

There is a documented alternative that avoids the descriptor-heap-base problem: the
engine-side **AO anchor node** named above. A node's inputs arrive already resolved by
the engine, so it "has no heap-base step to fail and no interleave guess to make"
(`d3d12.cpp:2064-2071`). The route choice was explicitly left unsettled in the code.

---

## 6. Decision

**Route: reinstating bind-time census on the CORRECT overload, using descriptor-heap
base recovery, then dispatch the existing compute passes into the engine's AO slot.**

Rejected alternatives, with reasons:

| Route | Verdict | Why |
|---|---|---|
| Keep 2D ReShade | **Rejected** | Depth guard fires; cannot reach a PreDraw AO pass; user rejected the category |
| Port Luma | **Rejected** | DX11 + ReShade addon; no D3D12 code; does not modify a lighting model |
| Sleep via ShenLong | **Not available** | No public implementation to port |
| Special K shader mods | **Rejected** | Does not replace shader bytecode; its `mod_tools` is DX11-only, and `D3D12_STATE_TRACK` is commented out in `imgui_d3d12.cpp` |
| DXIL shader replacement (ShaderInjector / FF7 Rebirth) | **Deferred, not rejected** | Proven on a retail D3D12 title and is the correct route for *lighting-model* work, but its own author notes new render passes are not supported yet. Keep for PBR phase. |
| Reinstating correct bind-time census | **CHOSEN** | Unblocks the existing, complete dispatch path with measured formats |

The ShaderInjector technique is verified and available as the model for the **PBR**
phase, which does require replacing the lit-pixel shader:

- Hook `ID3D12Device::CreateGraphicsPipelineState` and read `pDesc->pPixelShader->pShaderBytecode`
- Never `GetCachedBlob`: it is driver-native, neither DXIL nor DXBC
- Extract DXIL with `llvm-objcopy --dump-section=DXIL=shader.bc` then `llvm-dis`
- The container `Digest` is a proprietary 128-bit hash, so a shader cannot be hexedited;
  it must be recompiled with DXC and the container rebuilt
- DXIL->HLSL does not exist; DXC is forward-only

For GTAO and SSS specifically this is not needed: both are separate compute passes over
G-buffer inputs, which the existing `wp_gfx_dispatch` already does. They need *placement
in the frame*, not shader replacement.

---

## 7. Acceptance

The deliverable is engine-level GTAO and SSS that a boot log can distinguish from a
no-op, verified in-game. Concretely:

1. Bind-time census restored on the correct overload, with descriptor-heap base
   recovery, and it logs a **real slot number** per bound target.
2. A G-buffer **role map** naming which resolved target is normals, depth, and AO input
: derived from evidence, not guessed.
3. `wp_gfx_dispatch` called in production, from the engine's frame, with
   `WP_GFX_FLAG_INPUTS_VERIFIED` set only after (2) is satisfied.
4. GTAO and SSS visibly affecting the image, with a debug view that differs from both
   the white and black depth-loss sentinels.
5. `GTAO.fx` and `SSS.fx` removed from the preset and deployment: they are not the
   deliverable and must not remain as a decoy.

**Visual confirmation is the user's job and cannot be automated here.** Every gate in
this repo is compile-level. That limitation was the origin of the current failure and
must not be papered over.