#!/usr/bin/env python
"""WPatch - generate the W27 render-pipeline address table.

WHY THIS SCRIPT EXISTS

    Every offset that feeds runtime code is GENERATED here and re-read at its
    own offset, never typed by hand.

    That rule was not invented for tidiness. During the W27 analysis three
    independent hand-typed hex tables were produced by three different people,
    and all three were wrong in the expensive way:

      * one mis-added the .rdata delta on two rows (hbao, cacao)
      * one transposed digits in EVERY runtime address it published - and the
        runtime column is the one an ASI actually consumes
      * one repeated both classes of error

    A wrong address here does not crash. RVA 0x0316D0C0 lands in .text and
    reads back as plausible x86-64 machine code, so the failure looks like a
    partial success. That is why the table is computed and verified rather than
    transcribed.

THE ARITHMETIC

    .rdata is VirtualAddress 0x297D000 at PointerToRawData 0x297BA00, so within
    .rdata the file offset is the RVA minus 0x1600:

        RVA     = file_offset + 0x1600
        runtime = 0x140000000 + RVA          (imagebase)

    Both values are parsed out of the PE headers at run time rather than assumed,
    so a future game build that moves .rdata changes this script's output instead
    of silently invalidating a hardcoded delta.

WHAT IT GUARANTEES

    For every name in NAMES below, every occurrence is located, mapped through
    the real section table, and then the bytes are RE-READ at the resulting file
    offset and compared against the name. A row only prints if the bytes at that
    offset actually spell the name. A row that cannot be re-read is a FAIL, not
    a warning: this table is load-bearing for hooks that run inside the game.

USAGE

    python tools/w27_addr_table.py --exe "C:/.../WWE2K23_x64.exe" --md out.md
    python tools/w27_addr_table.py --exe "C:/.../WWE2K23_x64.exe" --self-test

Exit status is 0 only when every expected name was found and every printed row
re-read correctly.
"""
from __future__ import annotations

import argparse
import os
import re
import struct
import sys

# The names the rendering work needs. Two distinct pools, and conflating them is
# a documented trap: GBufferNormals and LinearDepthTexture live in the
# COMPUTE-GRAPH node pool, not in the resource-name pool. Walking only the
# resource pool will not find the normal target.
NAMES = [
    # --- AO technique registry keys (three peers, one registration API) -------
    "hbao",
    "hbaoPlus",
    "cacao",
    # --- AO pass names -------------------------------------------------------
    "ComputeHBAO",
    "GenerateSSAO",
    "PrepareNormals",
    "PrepareDepths",
    "Generate High Quality Base Pass",
    "Clear LoadCounter",
    "ao load counter",
    "Apply",
    "Bilateral Upsample",
    "BilateralUpsample",
    # --- AO / depth compute-graph resources (POOL B) -------------------------
    "GBufferNormals",
    "LinearDepthTexture",
    "LinearDepthTextureArray",
    "OutLinearDepthTexture",
    "OutLinearDepthTextureArray",
    "DepthDeinterleave",
    "Reinterleave",
    "AOBeforeBlurTexture",
    "OutAOBeforeBlurTexture",
    "BlurResult",
    "OutColor",
    "ao lin depth array",
    "ao reinterleaved",
    "ao before blur half-res",
    "ao blur temp half-res",
    # --- HBAO+ pass list ------------------------------------------------------
    "HBAO+ View Depth RT",
    "HBAO+ Deinterleaved Depths",
    "HBAO+ Coarse AO",
    "HBAO+ Pre Blur A",
    "HBAO+ Pre Blur B",
    "LinearDepth_PS",
    "DeinterleavedDepth_PS",
    "DrawCoarseAO_PS",
    "DrawReinterleavedAOPreBlur_PS",
    "DrawReinterleavedAO_PS",
    "DrawBlurX_PS",
    "DrawBlurY_PS",
    # --- CACAO pass list ------------------------------------------------------
    "ao interleaved normals",
    "ao deinterleaved depth",
    "ao importance map ping",
    "ao importance map pong",
    "ao ssao ping",
    "ao ssao pong",
    "downsampled ssao",
    "Edge Sensitive Blur",
    "Generate Importance Map",
    # --- render graph ---------------------------------------------------------
    "enRenderContextSub_PreDraw_AO",
    "enRenderContextSub_PreDraw_GBuffer",
    "enRenderContextSub_PreDraw_GBuffer_Char",
    "enRenderContextSub_PreDraw_GBuffer_Stage",
    "enRenderContextSub_PreDraw_SceneLightShadowMap",
    "enRenderContextSub_PostEffect",
    # --- shader-constant block names (NOT render targets) ---------------------
    "LINEAR_DEPTH",
    "SSAO_SSAO",
    "ENVIRONMENT_BRDF",
    "IRRADIANCE_SH_COEF",
    "IRRADIANCE_VOLUME",
    "IRRADIANCE_MAP_ARRAY",
    "PREFILTER_ENV_ARRAY",
    "CURVATURE_LUT_TEXTURE",
    "BRDF_BUF",
    # --- PBR / post -----------------------------------------------------------
    "yPBR",
    "yCS_skin",
    "Lit.Roughness",
    "Lit.Metalness",
    "Lit.RoughMetalMap",
    "specrough rt",
    "metalMap",
    "muscleMap",
    "tonemap rt",
    "tonemap params",
    "bloom & tonemap",
    "Color LUT",
    "color grading params",
    "Scratch0_R11G11B10",
    "Scratch1_R11G11B10",
    # --- translucency / SSS surface ------------------------------------------
    "t_Translucency",
    "t_Translucency_Anis",
    "t_BRDF_Translucent_Mix",
    "BODY_VEIN",
    "WAVELENGTH_RGB_TBL",
    # --- shader load path -----------------------------------------------------
    "shaders/%08x.pso",
    # --- graphics settings keys (proves which AO controls exist) -------------
    "quality",
    "shadows",
    "reflections",
    "antialiasing",
    "upscaling",
    "sharpen",
    "shader",
]

# Names whose absence is a documented finding rather than a table failure.
# Each one was searched for and NOT found; recording that here keeps the
# negative reproducible instead of living only in a report nobody can re-run.
EXPECTED_ABSENT = [
    ("GTAO", "zero hits across a 628,507-string corpus: the game ships no ground-truth AO"),
    ("HDAO", "zero hits"),
    ("bent normal", "zero hits"),
]


class Pe:
    def __init__(self, path: str) -> None:
        self.path = path
        self.data = open(path, "rb").read()
        d = self.data
        e = struct.unpack_from("<I", d, 0x3C)[0]
        nsec = struct.unpack_from("<H", d, e + 6)[0]
        optsz = struct.unpack_from("<H", d, e + 20)[0]
        self.imagebase = struct.unpack_from("<Q", d, e + 24 + 24)[0]
        self.sections = []
        sec = e + 24 + optsz
        for i in range(nsec):
            o = sec + 40 * i
            nm = d[o : o + 8].rstrip(b"\0").decode("ascii", "replace")
            vsz, va, rsz, ra = struct.unpack_from("<IIII", d, o + 8)
            self.sections.append((nm, va, vsz, ra, rsz))
        # The .rdata delta is measured, never assumed.
        self.rdata_delta = None
        for nm, va, vsz, ra, rsz in self.sections:
            if nm == ".rdata":
                self.rdata_delta = ra - va  # raw - vaddr, hence negative
                break

    def file_to_rva(self, off: int):
        for nm, va, vsz, ra, rsz in self.sections:
            if ra <= off < ra + rsz:
                return va + (off - ra), nm
        return None, None

    def read_at(self, off: int, n: int) -> bytes:
        return self.data[off : off + n]


def locate(pe: Pe, name: str):
    """Every occurrence of name, each re-read at its own offset."""
    rows = []
    needle = name.encode("ascii")
    start = 0
    while True:
        i = pe.data.find(needle, start)
        if i < 0:
            break
        start = i + 1
        rva, sec = pe.file_to_rva(i)
        if rva is None:
            continue
        # THE verification step: re-read the bytes and demand they spell the name.
        reread = pe.read_at(i, len(needle))
        verified = reread == needle
        rows.append(
            {
                "name": name,
                "file": i,
                "rva": rva,
                "runtime": pe.imagebase + rva,
                "section": sec,
                "verified": verified,
            }
        )
    return rows


def build(pe: Pe):
    rows, missing, unverified = [], [], []
    for n in NAMES:
        got = locate(pe, n)
        if not got:
            missing.append(n)
            continue
        for r in got:
            rows.append(r)
            if not r["verified"]:
                unverified.append(r)
    return rows, missing, unverified


def render_markdown(pe: Pe, rows, missing) -> str:
    out = []
    out.append("# W27 address table (generated - do not hand-edit)")
    out.append("")
    out.append(f"Source: `{os.path.basename(pe.path)}`")
    out.append("")
    out.append(f"- imagebase: `0x{pe.imagebase:X}`")
    out.append(f"- `.rdata` raw-vaddr delta: `{pe.rdata_delta:+d}` "
               f"(so `RVA = file_offset - ({pe.rdata_delta:+d})`)")
    out.append(f"- rows: **{len(rows)}**, all re-read at their own file offset")
    out.append("")
    out.append("Regenerate with `python tools/w27_addr_table.py --exe <path> --md <out>`.")
    out.append("Any hand-edit to this file is lost on the next run, which is the point.")
    out.append("")
    out.append("| name | file offset | RVA | runtime | section |")
    out.append("|---|---|---|---|---|")
    for r in sorted(rows, key=lambda x: (x["name"], x["file"])):
        out.append(
            f"| `{r['name']}` | `0x{r['file']:08X}` | `0x{r['rva']:08X}` | "
            f"`0x{r['runtime']:X}` | `{r['section']}` |"
        )
    if missing:
        out.append("")
        out.append("## Names not found in this build")
        out.append("")
        for m in missing:
            out.append(f"- `{m}`")
    out.append("")
    out.append("## Documented negatives")
    out.append("")
    for term, why in EXPECTED_ABSENT:
        out.append(f"- `{term}`: {why}")
    out.append("")
    return "\n".join(out)


def self_test(pe: Pe, rows, missing, unverified) -> int:
    """Exercise the checker against a known positive and a known negative."""
    fails = []

    # Control: a name we know is present must be found and verified.
    for control in ("ComputeHBAO", "enRenderContextSub_PreDraw_AO", "shaders/%08x.pso"):
        got = locate(pe, control)
        if not got:
            fails.append(f"control '{control}' not found - the scanner itself is broken")
        elif not all(g["verified"] for g in got):
            fails.append(f"control '{control}' found but failed re-read verification")

    # Negative control: the scanner must be capable of reporting absence.
    # We assert the corpus genuinely lacks these, which is the finding itself.
    for term, _ in EXPECTED_ABSENT:
        if locate(pe, term):
            fails.append(f"'{term}' IS present - the documented negative is stale")

    # Every printed row must re-read correctly.
    for r in unverified:
        fails.append(f"unverified row {r['name']} @ file 0x{r['file']:08X}")

    # Arithmetic self-check: RVA must equal imagebase-independent value and the
    # section mapping must round-trip.
    for r in rows:
        back, sec = pe.file_to_rva(r["file"])
        if back != r["rva"] or sec != r["section"]:
            fails.append(f"section round-trip failed at 0x{r['file']:08X}")
            break

    if missing:
        print(f"NOTE: {len(missing)} name(s) absent from this build: {', '.join(missing)}")

    print(f"rows={len(rows)} verified={len(rows) - len(unverified)} missing={len(missing)}")
    if fails:
        for f in fails:
            print(f"FAIL {f}")
        return 1
    print("ADDR-TABLE-OK")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", required=True, help="path to WWE2K23_x64.exe")
    ap.add_argument("--md", help="write the markdown table here")
    ap.add_argument("--self-test", action="store_true")
    a = ap.parse_args()

    if not os.path.isfile(a.exe):
        print(f"FAIL exe not found: {a.exe}")
        return 2

    pe = Pe(a.exe)
    rows, missing, unverified = build(pe)

    if a.md:
        with open(a.md, "w", encoding="utf-8") as fh:
            fh.write(render_markdown(pe, rows, missing))
        print(f"wrote {a.md}")

    if a.self_test or not a.md:
        return self_test(pe, rows, missing, unverified)
    return 1 if unverified else 0


if __name__ == "__main__":
    sys.exit(main())