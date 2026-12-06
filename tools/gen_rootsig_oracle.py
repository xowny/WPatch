#!/usr/bin/env python3
"""GENERATE src/generated/wp_rootsig_oracle.h from the runtime's own blobs.

Run: python tools/gen_rootsig_oracle.py

WHY THIS EXISTS
---------------
`dxil_selftest.cpp` carries a hardcoded copy of a root signature that
`build/rootsig_oracle.exe` produced on THIS machine, so the reader's field
offsets are checked against real `d3d12.dll` output rather than against the
repository's own idea of the format. That is the whole point of the fixture.

**It had quietly stopped being true.** The embedded array was 216 bytes with five
parameters; `analysis/fixtures/rootsig_oracle.bin` is 272 bytes with SEVEN. The
oracle was re-run against a richer descriptor and the embedded copy was never
regenerated, so a check named
`rootsig_layout_reads_a_real_serialized_root_signature` was reading a blob the
runtime no longer produces. Nothing failed, because a stale fixture is still a
well-formed fixture.

**And version 1.1 had no real coverage at all.** The same run emits
`rootsig_oracle11.bin`, 296 bytes. 1.1 is where `D3D12_DESCRIPTOR_RANGE1` inserts
a per-range Flags word, moving the range stride from 20 to 24 bytes. That path was
covered only by `t_build_rootsig` - this repository's OWN writer. A writer and a
reader written from the same document agree with each other by construction and
can both be wrong, which is the circularity this project has been bitten by
repeatedly, and it sat on the one path the engine's AO signature may take.

**THE STRIDE IS THE WHOLE POINT, AND NO FIELD NAMES IT.** `WpRootSigLayout::version`
is `D3D_ROOT_SIGNATURE_VERSION` verbatim, and 1.0 and 1.1 SHARE that enum value -
it is 1 for both. So the parsed record cannot announce which version it read, and a
check that only compared `version` would pass on a blob whose ranges were read at
the wrong stride. What separates them is the CONTENT of `ranges[]`: read at 20
bytes when the blob wants 24, the second and third ranges decode to the wrong
base register and the wrong register space. Hence the expected arrays below are
emitted per range and per parameter and compared element by element, rather than
a count.
"""
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIX = os.path.join(REPO, "analysis", "fixtures")
OUT = os.path.join(REPO, "src", "generated", "wp_rootsig_oracle.h")

BLOBS = (("rootsig_oracle", "10"), ("rootsig_oracle11", "11"))


def load(stem):
    with open(os.path.join(FIX, stem + ".bin"), "rb") as fh:
        blob = fh.read()
    with open(os.path.join(FIX, stem + ".txt"), encoding="utf-8") as fh:
        txt = fh.read()
    return blob, txt


def kv(line):
    """'kind=table ptype=0 ...' -> {'kind':'table','ptype':'0', ...}"""
    return dict(re.findall(r"(\w+)=(\S+)", line))


def parse_layout(txt):
    out = {"params": [], "ranges": []}
    for line in txt.splitlines():
        line = line.strip()
        if line.startswith("version="):
            out["rs_version"] = float(line.split("=", 1)[1])
        elif line.startswith("part_fourcc="):
            out["fourcc"] = line.split("=", 1)[1].strip()
        elif line.startswith("num_parameters="):
            out["param_count"] = int(line.split("=", 1)[1])
        elif line.startswith("param["):
            d = kv(line)
            kind = d["kind"]
            count = 1
            base_reg = int(d["range_register"])
            reg_space = int(d["range_space"])
            if kind == "table":
                count = int(d.get("num_desc", 0))
                # A DESCRIPTOR TABLE HAS NO REGISTER OF ITS OWN. Its payload is
                # { NumRanges, RangesOffset }; the registers live in the ranges.
                # The oracle's .txt prints `range_register`/`range_space` on a
                # table row anyway, which is the FIRST RANGE's values echoed up
                # - and reading them as the parameter's own is a mistake this
                # generator made once and the selftest caught, because the
                # parser correctly reports 0/0 there.
                #
                # So a table row emits 0/0 and the registers are compared
                # element-wise in RANGES[] instead, where they actually live.
                base_reg = 0
                reg_space = 0
            elif kind == "constants":
                count = int(d.get("num_32bit", 0))
            out["params"].append((
                int(d["ptype"]), int(d["visibility"]), 0,
                base_reg, reg_space, count,
            ))
        elif line.startswith("range["):
            d = kv(line)
            out["ranges"].append((
                int(d["range_type"]), int(d["num_desc"]),
                int(d["base_register"]), int(d["register_space"]),
            ))
    return out


def bytes_array(blob):
    rows = []
    for i in range(0, len(blob), 12):
        rows.append("    " + ", ".join("0x%02X" % b for b in blob[i:i + 12]) + ",")
    return "\n".join(rows)


def tuples_array(name, rows):
    out = ["static const WpRsExpect%s %s[%d] = {" % (name, name, len(rows))]
    for r in rows:
        out.append("    { %s }," % ", ".join(str(v) for v in r))
    out.append("};")
    return "\n".join(out)


HEAD = """// GENERATED by tools/gen_rootsig_oracle.py - DO NOT EDIT.
//
// Serialized D3D12 root signatures produced by THIS machine's d3d12.dll via
// build/rootsig_oracle.exe, at both root-signature versions it emits.
//
// WHY BOTH VERSIONS, AND WHY THE EXPECTED ARRAYS ARE ELEMENT-WISE.
//
// `WpRootSigLayout::version` is D3D_ROOT_SIGNATURE_VERSION verbatim, and 1.0 and
// 1.1 SHARE that enum value - it reads 1 for both. The parsed record therefore
// cannot announce which version it read, and a check comparing only `version`
// would pass on a blob whose descriptor ranges were decoded at the wrong stride.
// 1.1 is exactly the case where that stride changes, because
// D3D12_DESCRIPTOR_RANGE1 inserts a per-range Flags word: 20 bytes per range at
// 1.0, 24 at 1.1.
//
// So the expected params[] and ranges[] below are compared element by element.
// Read the 1.1 blob at 1.0's stride and ranges 1 and 2 decode to the wrong base
// register and the wrong register space - which is the whole failure this file
// exists to make impossible to ship.
//
// The values come from the oracle's own .txt, written by the same process that
// wrote the blobs. Nothing here is hand-transcribed, so re-running the oracle
// and re-running the generator is the only way these change.
//
// WHY GENERATED RATHER THAN HAND-COPIED: the hand copy went stale. The embedded
// array was 216 bytes / five parameters while the oracle on disk emitted 272 /
// seven, and every check stayed green, because a stale fixture is still a
// well-formed fixture.

#ifndef WPATCH_GENERATED_WP_ROOTSIG_ORACLE_H
#define WPATCH_GENERATED_WP_ROOTSIG_ORACLE_H

// Expected PARAMETER fields, in WpRootSigLayoutParam order:
//   type, visibility, flags, base_register, register_space, count
// Expected RANGE fields, in WpRootSigLayoutRange order:
//   range_type, num_descriptors, base_register, register_space
//
// Six slots, because a parameter needs six fields and a range needs four. A
// range row therefore carries two trailing zeros, and the compare helper reads
// only f[0..3] of it. That is stated here rather than left implicit because a
// slot that is written but never compared is exactly the kind of thing a reader
// assumes is checked - and if a future range field ever moved into f[4] or
// f[5], this comment is where the omission would be noticed.
typedef struct WpRsExpect {
    u32 f[6];
} WpRsExpect;
"""


def main():
    parts = [HEAD]
    for stem, ver in BLOBS:
        blob, txt = load(stem)
        lay = parse_layout(txt)
        sym = "WP_RS_ORACLE%s" % ver
        parts.append(
            "// %s - root signature version %.1f, %d bytes, %d parameter(s), "
            "%d range(s), fourcc %s"
            % (stem, lay["rs_version"], len(blob), lay["param_count"],
               len(lay["ranges"]), lay["fourcc"]))
        parts.append("#define %s_BYTES %du" % (sym, len(blob)))
        parts.append("#define %s_PARAM_COUNT %du" % (sym, lay["param_count"]))
        parts.append("#define %s_RANGE_COUNT %du" % (sym, len(lay["ranges"])))
        parts.append("static const u8 %s[%s_BYTES] = {" % (sym, sym))
        parts.append(bytes_array(blob))
        parts.append("};")
        parts.append("")
        parts.append("static const WpRsExpect %s_PARAMS[%s_PARAM_COUNT] = {"
                     % (sym, sym))
        for r in lay["params"]:
            parts.append("    { { %s } }," % ", ".join(str(v) for v in r))
        parts.append("};")
        parts.append("")
        parts.append("static const WpRsExpect %s_RANGES[%s_RANGE_COUNT] = {"
                     % (sym, sym))
        for r in lay["ranges"]:
            parts.append("    { { %s } }," % ", ".join(str(v) for v in r))
        parts.append("};")
        parts.append("")

    parts.append("#endif // WPATCH_GENERATED_WP_ROOTSIG_ORACLE_H")
    parts.append("")

    text = "\n".join(parts)
    with open(OUT, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(text)

    for stem, _ver in BLOBS:
        blob, txt = load(stem)
        lay = parse_layout(txt)
        print("%-18s %4d B  rs_version=%.1f params=%d ranges=%d"
              % (stem, len(blob), lay["rs_version"], lay["param_count"],
                 len(lay["ranges"])))
        print("   %s" % " | ".join(
            "p%d:t%d/v%d/f%d/r%d/s%d/n%d" % ((i,) + tuple(r))
            for i, r in enumerate(lay["params"])))
        print("   %s" % " | ".join(
            "r%d:type%d/n%d/br%d/sp%d" % ((i,) + tuple(r))
            for i, r in enumerate(lay["ranges"])))
    print("wrote %s (%d bytes)" % (OUT, len(text)))
    return 0


if __name__ == "__main__":
    sys.exit(main())