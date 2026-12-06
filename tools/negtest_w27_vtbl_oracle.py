#!/usr/bin/env python
"""WPatch - negative test for tools/w27_vtbl_oracle.py (gate G30).

A gate that cannot fail is worse than no gate: it prints the same token whether
the hazard is present or not, and a reader who trusts it learns to stop reading.

THE INCIDENT THIS EXISTS BECAUSE OF

    On 2026-10-01 two hand-written regex parsers over the SDK headers agreed with
    each other on a WRONG vtable slot count and their agreement read as
    confirmation. The SDK spells some COM methods twice inside
    `#if !defined(_WIN32) / #else / #endif`, so counting entry pointers invented a
    phantom slot. G30 was added to ask the compiler instead - but its RED proof
    ran once in a terminal and was never re-run by anything, so "G30 is proven
    RED on exactly that shape", written into tools/run_gates.sh, was itself an
    unverifiable claim. The same defect class, one level up. This file is that
    proof, made re-runnable.

THE SHAPES PLANTED, and why each one

    1. A wrong WP_VT_*_TOTAL. Any check of the counts catches this; it is the easy
       case and goes first as a sanity check on the harness itself.

    2. A wrong WP_IDX_* with the TOTAL left CORRECT. This is the shape the real
       defect had - a plausible-looking table of the right length with entries
       shifted - and the case a sizeof-only oracle would sail straight past. If
       it is ever removed from here, G30 has silently degraded into the weaker
       check it was built to replace and the suite will not say so.

    3. An index shifted inside a dispatch-path interface, which is where a wrong
       slot actually reaches the GPU.

    4. A macro with no oracle coverage. G30 fails when the header carries a
       WP_IDX_*/WP_VT_*_TOTAL the oracle TU never emits, so adding a macro
       without adding it to tools/w27_vtbl_oracle.c cannot quietly reduce what
       the gate checks. Planted because an enforcement rule nobody ever trips is
       an enforcement rule nobody should trust.

It also runs a POSITIVE CONTROL: the unmodified header must pass. Without that, a
rule so broken it rejects everything would score a perfect record here while
being useless in the build.

TARGET IS NEVER WRITTEN. It is a build input - included by src/d3d12/d3d12.h,
and its macros become the slot subscripts the module compiles. A negtest that
edited it in place and restored it in a finally block would be correct on every
run that finishes, and would silently ship wrong indices on the run that is
interrupted, crashes, or is killed - which is exactly when the next build
happens. Restoring carefully is weaker than not mutating at all, so the oracle
takes `--gen` and every defect below is planted in a temp copy. TARGET is read
(positive control, and the text the defects are cut from) and never written.

EXIT CODES ARE DISTINGUISHED, and the distinction is load-bearing

    rc=0  the oracle ran and found no mismatch
    rc=1  the oracle ran and FOUND a mismatch - the correct result for a planted
          defect, i.e. G30 caught it
    rc=2  the oracle could not run at all - SDK missing, TU failed to compile,
          header not found. Nothing was measured.

Collapsing rc=2 into "not caught" reports a precondition failure as "the gate has
no teeth", which is a different and much more alarming claim than the truth. A
transient rc=2 has been observed here (a locked exe, a half-written tempdir), so
it is reported as its own diagnosis rather than as evidence about G30.

USAGE

    python tools/negtest_w27_vtbl_oracle.py
"""
from __future__ import annotations

import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TARGET = os.path.join(ROOT, "src", "generated", "w27_vtable_index.h")
CHECK = os.path.join(ROOT, "tools", "w27_vtbl_oracle.py")
TU = os.path.join(ROOT, "tools", "w27_vtbl_oracle.c")


def run_check(gen_path: str) -> tuple[int, str]:
    p = subprocess.run([sys.executable, CHECK, "--strict", "--gen", gen_path],
                       capture_output=True, text=True, cwd=ROOT)
    return p.returncode, (p.stdout or "") + (p.stderr or "")


# Each case: a label, the (pattern, replacement) planted into the header copy,
# and a fragment the failure must quote - so a green-by-accident run is
# distinguishable from a real catch. (pattern, replacement) rather than appended
# text because every case edits exactly one existing #define.
CASES = [
    ("wrong TOTAL",
     (r"(#define WP_VT_ID3D12RESOURCE_TOTAL )\d+", r"\g<1>16"),
     "WP_VT_ID3D12RESOURCE_TOTAL"),
    ("shifted INDEX with the TOTAL left correct",
     (r"(#define WP_IDX_ID3D12RESOURCE_GETDESC )\d+", r"\g<1>11"),
     "WP_IDX_ID3D12RESOURCE_GETDESC"),
    ("shifted INDEX inside a dispatch-path interface",
     (r"(#define WP_IDX_ID3D12DEVICE_CREATECOMMITTEDRESOURCE )\d+", r"\g<1>29"),
     "WP_IDX_ID3D12DEVICE_CREATECOMMITTEDRESOURCE"),
    ("macro with no oracle coverage",
     (r"(\n#define WP_VT_ID3D12DEVICE_TOTAL \d+\n)",
      r"\g<1>#define WP_IDX_ID3D12DEVICE_NOTINORACLE 4\n"),
     "WP_IDX_ID3D12DEVICE_NOTINORACLE"),
]


def main() -> int:
    for path, what in ((TARGET, "generated header"), (CHECK, "oracle tool"),
                       (TU, "oracle TU")):
        if not os.path.isfile(path):
            print(f"FAIL {what} missing: {path}")
            return 2

    fails: list[str] = []
    caught = 0
    original = open(TARGET, "r", encoding="utf-8", newline="").read()

    tmpdir = tempfile.mkdtemp(prefix="w27_vtbl_oracle_negtest_")
    copy = os.path.join(tmpdir, "w27_vtable_index.h")

    # A faithful copy first: this is the positive control's input too, so if the
    # copy did not reproduce TARGET the control would be testing the copy.
    with open(copy, "w", encoding="utf-8", newline="") as fh:
        fh.write(original)

    # POSITIVE CONTROL FIRST. A gate that rejects everything would otherwise
    # pass every case below and prove nothing.
    rc, out = run_check(copy)
    if rc != 0 or "VTBL-ORACLE-OK" not in out:
        fails.append(
            "positive control: a verbatim copy of the header does not pass G30, "
            "so this negtest would prove nothing. Exit was %d. Output was:\n"
            % rc + out[-1500:]
        )
    else:
        print("  PASS control    unmodified header passes G30")

    for label, (pattern, repl), must_mention in CASES:
        new, n = re.subn(pattern, repl, original)
        if n != 1:
            fails.append(
                f"'{label}': the plant pattern matched {n} lines, expected "
                f"exactly 1 - the header's shape moved and this negtest is no "
                f"longer planting what it claims to"
            )
            continue
        with open(copy, "w", encoding="utf-8", newline="") as fh:
            fh.write(new)
        rc, out = run_check(copy)
        if rc == 1 and must_mention in out and "VTBL-ORACLE-OK" not in out:
            print(f"  CAUGHT          {label}")
            caught += 1
        elif rc == 2:
            fails.append(
                f"'{label}': the oracle exited 2 - a PRECONDITION failed, so "
                f"nothing was measured. That is NOT evidence that G30 lacks "
                f"teeth; re-run before believing it. Output was:\n" + out[-1200:]
            )
        else:
            fails.append(
                f"'{label}' was NOT caught (rc={rc}) - G30 is reporting coverage "
                f"it does not have"
            )

    # The build input must be exactly as it started. Nothing above wrote it, so
    # this asserts the property rather than repairing it.
    if open(TARGET, "r", encoding="utf-8", newline="").read() != original:
        fails.append("w27_vtable_index.h changed during the negtest - it must "
                     "never be written; plant defects in a copy instead")

    print(f"\n{caught}/{len(CASES)} planted hazard(s) caught")
    if fails:
        for f in fails:
            print(f"FAIL {f}")
        return 1
    print("NEGTEST-VTBL-ORACLE-OK: G30 is proven RED on a wrong TOTAL, on an "
          "index shifted while the TOTAL stayed correct (the shape a size-only "
          "oracle would miss), on a dispatch-path index, and on an uncovered "
          "macro; the clean header passes and the build input was never written")
    return 0


if __name__ == "__main__":
    sys.exit(main())