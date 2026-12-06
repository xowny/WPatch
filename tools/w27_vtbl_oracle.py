#!/usr/bin/env python3
"""w27_vtbl_oracle.py - validate the generated COM vtable indices against the
COMPILER, not against another parser.

Why a third check exists
------------------------
`w27_vtable_index.py` derives indices from `DECLSPEC_XFGVIRT`, and
`w27_verify_dispatch_indices.py` re-derives them with its own parse of the same
bytes. That second tool is much better than the first - it cannot be fooled by
the `#if !defined(_WIN32) / #else / #endif` double declaration - but it is still
a hand-written text parser. Two parsers agreeing is not evidence: on 2026-10-01
two text parsers agreed on a wrong answer and the agreement read as
confirmation. A parser cannot rule out a class of parser bug.

So this tool asks something that is not a parser at all. It compiles
`tools/w27_vtbl_oracle.c` with the same clang++ the module is built with, runs
it, and reads back what the compiler laid out:

    sizeof(Vtbl) / sizeof(void*)            -> checks each WP_VT_*_TOTAL
    offsetof(Vtbl, Method) / sizeof(void*)  -> checks each WP_IDX_*

Both forms are required. A size-only oracle would confirm each struct has the
right number of entries while leaving every index inside it regex-derived, and
the defect this project actually suffered was a plausible-looking table with
entries shifted - correct length, wrong position. Position is what has to be
measured.

COVERAGE IS ENFORCED, NOT ASSUMED
---------------------------------
The generated header is the list of things that must be checked. Any
`WP_IDX_*` macro present there with no corresponding line in the oracle TU is a
FAILURE, not a skip - otherwise adding a macro without adding it to the oracle
would quietly reduce coverage while the gate stayed green. The same holds for
`WP_VT_*_TOTAL`.

The TU must be compiled as C. d3d12.h declares the `*Vtbl` structs only on its
C-style-interface path, guarded by `#if defined(_MSC_VER) || !defined(_WIN32)`;
compiled as C++ against Windows the identifiers do not exist at all. See the
comment at the top of the .c.

usage:
  tools/py.sh tools/w27_vtbl_oracle.py            # report
  tools/py.sh tools/w27_vtbl_oracle.py --strict   # fail on any mismatch
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLANG = r"C:/Program Files/LLVM/bin/clang.exe"
SDK_DIR = r"C:/Program Files (x86)/Windows Kits/10/Include/10.0.26100.0"
TU = os.path.join("tools", "w27_vtbl_oracle.c")
GEN = os.path.join("src", "generated", "w27_vtable_index.h")


def parse_header(path):
    """{macro name: int} for every WP_IDX_* and WP_VT_*_TOTAL in the header."""
    out = {}
    with open(path, "r", encoding="utf-8") as fh:
        for line in fh:
            m = re.match(r"#define\s+(WP_(?:IDX|VT)_[A-Za-z0-9_]+)\s+(\d+)\s*$", line)
            if m:
                out[m.group(1)] = int(m.group(2))
    return out


def run_oracle(strict):
    """Compile and run the TU; return {macro: value} plus a status string."""
    sdk = SDK_DIR
    if not os.path.isdir(sdk):
        print("ORACLE-FAILED: SDK include directory not found: %s" % sdk)
        return None, "no sdk"

    tmpdir = tempfile.mkdtemp(prefix="wp_vtbl_oracle_")
    exe = os.path.join(tmpdir, "oracle.exe")
    cmd = [CLANG, "-xc", "-std=c11", "-fms-extensions",
           "-Wno-ignored-attributes",
           "-I%s/um" % sdk, "-I%s/shared" % sdk, "-I%s/ucrt" % sdk,
           "-o", exe, os.path.join(ROOT, TU)]
    cp = subprocess.run(cmd, capture_output=True, text=True)
    if cp.returncode != 0:
        print("ORACLE-FAILED: the oracle TU did not compile. It MUST be built "
              "as C (-xc) or the SDK's *Vtbl structs are not declared at all.")
        print(cp.stdout[-4000:])
        print(cp.stderr[-4000:])
        return None, "compile failed"

    rp = subprocess.run([exe], capture_output=True, text=True)
    if rp.returncode != 0:
        print("ORACLE-FAILED: the oracle TU exited %d" % rp.returncode)
        print(rp.stdout[-2000:])
        return None, "run failed"
    values = {}
    for line in rp.stdout.splitlines():
        m = re.match(r"WP_VTBL_IDX\s+(\S+)\s+(\d+)\s*$", line)
        if m:
            values[m.group(1)] = int(m.group(2))
            continue
        # TOTAL lines name the STRUCT (ID3D12DeviceVtbl); the header names the
        # macro (WP_VT_ID3D12DEVICE_TOTAL). Normalise here so both sides of the
        # comparison use the header's spelling and the totals are not silently
        # skipped for want of a name match.
        m = re.match(r"WP_VTBL_TOTAL\s+(\S+)Vtbl\s+(\d+)\s*$", line)
        if m:
            values["WP_VT_%s_TOTAL" % m.group(1).upper()] = int(m.group(2))
    if not values:
        print("ORACLE-FAILED: the oracle produced no WP_VTBL_ lines")
        print(rp.stdout[-2000:])
        return None, "no output"
    return values, "ok"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--strict", action="store_true",
                    help="exit non-zero on mismatch (gate mode)")
    ap.add_argument("--gen", default=GEN, metavar="PATH",
                    help="header to check instead of %s. Exists so the "
                         "negative test can plant its defects in a temp COPY: "
                         "the generated header is a build input, and a "
                         "negtest that mutates it in place risks leaving wrong "
                         "indices behind if it is interrupted, which the next "
                         "compile would then ship." % GEN)
    a = ap.parse_args()

    header = a.gen if os.path.isabs(a.gen) else os.path.join(ROOT, a.gen)
    if not os.path.isfile(header):
        print("ORACLE-FAILED: %s not found" % a.gen)
        return 2
    want = parse_header(header)
    if not want:
        print("ORACLE-FAILED: %s declares no WP_IDX_/WP_VT_ macros to check"
              % a.gen)
        return 2

    got, status = run_oracle(a.strict)
    if got is None:
        return 2

    bad = []
    missing = []
    # WP_VT_<IFACE>_TOTAL is emitted by the TU as WP_VTBL_TOTAL <Struct>.
    # Map it back so both sides use the header's spelling.
    for macro, expect in sorted(want.items()):
        if macro not in got:
            missing.append(macro)
            continue
        if got[macro] != expect:
            bad.append((macro, expect, got[macro]))

    for macro, expect, actual in bad:
        print("  %-58s header=%-4d compiler=%-4d MISMATCH"
              % (macro, expect, actual))
    for macro in missing:
        print("  %-58s NO ORACLE COVERAGE - add it to %s or the gate is "
              "quietly checking less than it claims" % (macro, TU))

    print("oracle lines: %d (totals=%d indices=%d)"
          % (len(got),
             sum(1 for k in got if k.startswith("WP_VT_")),
             sum(1 for k in got if k.startswith("WP_IDX_"))))
    print("header macros checked: %d, mismatches: %d, uncovered: %d"
          % (len(want), len(bad), len(missing)))

    if bad or missing:
        print("VTBL-ORACLE-FAILED: %d mismatch(es), %d uncovered"
              % (len(bad), len(missing)))
        return 1
    # a.gen, not GEN: with --gen pointing at a copy, naming the default here
    # would credit a file this run never read. The failure messages above
    # already name a.gen; this was the one place still lying.
    print("VTBL-ORACLE-OK: every WP_IDX_* and WP_VT_*_TOTAL in %s matches "
          "what the compiler laid out for the real SDK structs" % a.gen)
    return 0


if __name__ == "__main__":
    sys.exit(main())