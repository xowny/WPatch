#!/usr/bin/env python
"""WPatch - negative test for tools/w27_check_generated.py.

A gate that cannot fail is worse than no gate: it prints the same token whether
the hazard is present or not, and a reader who trusts it learns to stop reading.
This proves the check has teeth, the way G18b, G23b and G21 already do for the
gates they guard.

THE INCIDENT THIS EXISTS BECAUSE OF

    The first version of w27_check_generated.py matched only `vtbl[N]`. This
    test planted `((void**)vtbl)[7]` into src/d3d12/d3d12.cpp and the gate
    printed NO-HAND-TYPED-INDEX with exit 0. The gate was reporting coverage it
    did not have, and docs/STATUS-MAP.md was citing it.

So the rule covers three forms now - a vtable-named subscript, a subscript on a
parenthesised cast result, and the `(*ptr)[N]` deref idiom - and this test
plants each of them in turn and requires the gate to catch every one.

It also runs a POSITIVE control: the unmodified source must pass. Without that,
a rule so broad it flags everything would score a perfect 3/3 here while being
useless in the build.

The planted code is restored byte-for-byte in a finally block, so a failed run
cannot leave the module corrupted.

USAGE

    python tools/negtest_w27_index_check.py
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TARGET = os.path.join(ROOT, "src/d3d12", "d3d12.cpp")
CHECK = os.path.join(ROOT, "tools", "w27_check_generated.py")
ANCHOR = '#include "../generated/w27_vtable_index.h"'

# Each case: a label, the code planted, and a fragment the failure must quote so
# a green-by-accident run is distinguishable from a real catch.
CASES = [
    ("cast-pointer subscript",
     "static void *g_pl;\nvoid wp_plant(void *o) { g_pl = ((void**)o)[7]; }\n",
     "hand-typed literal"),
    ("deref subscript",
     "static void *g_pl2;\nvoid wp_plant2(void *vt) { g_pl2 = (*vt)[46]; }\n",
     "hand-typed literal"),
    ("vtable-named subscript",
     "static void *g_pl3;\nvoid wp_plant3(void *vtable) { g_pl3 = vtable[27]; }\n",
     "hand-typed literal"),
]


def run_check() -> tuple[int, str]:
    p = subprocess.run([sys.executable, CHECK], capture_output=True, text=True,
                       cwd=ROOT)
    return p.returncode, (p.stdout or "") + (p.stderr or "")


def main() -> int:
    if not os.path.isfile(TARGET):
        print(f"FAIL target missing: {TARGET}")
        return 2

    fails = []
    caught = 0

    # POSITIVE CONTROL FIRST. A rule that flags everything would otherwise pass
    # every case below and prove nothing.
    rc, out = run_check()
    if rc != 0 or "NO-HAND-TYPED-INDEX" not in out:
        fails.append(
            "positive control: the UNMODIFIED module does not pass the gate, so "
            "this negtest would prove nothing"
        )
    else:
        print(f"  PASS control    unmodified source is accepted")

    backup = os.path.join(tempfile.gettempdir(), "w27_index_check_negtest.bak")
    shutil.copyfile(TARGET, backup)
    try:
        original = open(backup, "r", encoding="utf-8", errors="replace").read()
        for label, planted, must_mention in CASES:
            if ANCHOR not in original:
                fails.append(f"anchor not found in {TARGET}: {ANCHOR}")
                break
            open(TARGET, "w", encoding="utf-8").write(
                original.replace(ANCHOR, ANCHOR + "\n" + planted, 1)
            )
            rc, out = run_check()
            if rc == 1 and must_mention in out and "NO-HAND-TYPED-INDEX" not in out:
                print(f"  CAUGHT          {label}")
                caught += 1
            else:
                fails.append(
                    f"'{label}' was NOT caught (rc={rc}) - the gate is reporting "
                    f"coverage it does not have"
                )
            open(TARGET, "w", encoding="utf-8").write(original)
    finally:
        open(TARGET, "w", encoding="utf-8").write(original)
        if os.path.isfile(backup):
            os.remove(backup)

    # The file must be byte-identical to how it started.
    if open(TARGET, "r", encoding="utf-8", errors="replace").read() != original:
        fails.append("d3d12.cpp was not restored byte-for-byte")

    print(f"\n{caught}/{len(CASES)} planted hazard(s) caught")
    if fails:
        for f in fails:
            print(f"FAIL {f}")
        return 1
    print("NEGTEST-INDEX-CHECK-OK: every planted hand-typed index was caught, the "
          "clean source still passes, and the module was restored")
    return 0


if __name__ == "__main__":
    sys.exit(main())