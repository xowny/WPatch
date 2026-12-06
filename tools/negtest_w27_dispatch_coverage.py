#!/usr/bin/env python3
"""negtest_w27_dispatch_coverage.py - prove G32 can fail, and prove WHY.

WHY THIS EXISTS
    G32 was registered on the strength of two organic catches, which is not proof
    of anything. This project's own run_gates.sh says so about a predecessor:

      "G31 proves G30 can fail. It was written because 'G30 is proven RED on
       exactly that shape' lived only in a transcript - the same defect class one
       level up: an unverifiable claim written into a comment and trusted."

    Two real omissions found by hand are evidence the gate works today. They say
    nothing about it working tomorrow, and this gate's one load-bearing assumption
    - WINDOW, how far above a guard call a slot fetch may sit - was already wrong
    once: at 6 it could not see the census's own GetDesc, nine lines below its
    fetch. That mistake was invisible because nothing tested the window.

WHAT IT PLANTS

    1. A slot fetch real_max lines above a guard call - the largest fetch-to-guard
       distance the source actually contains - naming a slot in no table and no
       allowlist. The gate must reject the source. Planted AT the maximum, not below
       it: a hazard at 11 still passes at WINDOW=11, so pinning it there would
       prove nothing about the boundary.
    2. The same hazard near the guard. Also must reject, so case 1 cannot be
       explained by the gate rejecting everything.
    3. THE WINDOW'S CAUSAL ROLE, isolated: the SAME hazard from case 1, run at the
       real window (must reject) and at a narrowed one (must be accepted). Same
       source text, same slot, only WINDOW differs - so the difference can only be
       the window. This replaces an earlier version that asserted on the census
       slot, which could not fail for its own sake: that slot is allowlisted, so it
       can never become "unexplained" however narrowly the window scans.
    4. POSITIVE CONTROL: the untouched source must pass. A gate that rejects
       everything would otherwise score the set while being useless.

    Cases 1-3 run against a temporary copy, so the real translation unit is never
    modified. Only WINDOW, a constant inside the gate module, is varied, and it is
    varied on the reloaded module object rather than on disk.

USAGE
    python tools/negtest_w27_dispatch_coverage.py
"""
from __future__ import annotations

import importlib
import os
import re
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

GATE = "w27_check_dispatch_coverage"  # noqa: E402
REAL_SRC = os.path.join(ROOT, "src", "d3d12", "d3d12.cpp")

failures = []


def check(cond, msg):
    print("  %-5s %s" % ("PASS" if cond else "FAIL", msg))
    if not cond:
        failures.append(msg)


def run_gate_on(text, window=None):
    """Run the gate's own logic over `text`; return (unexplained_slots, returncode)."""
def run_gate_on(text, window=None):
    """Run the gate's own logic over `text`. Returns (guarded, unexplained).

    Detection and accounting are returned separately on purpose. `unexplained` is
    the gate's verdict, but it can never reveal that a slot went MISSING - an
    undetected slot is simply absent from both sets. Case 3 below has to assert on
    `guarded` for exactly that reason, and asserting on `unexplained` there would
    have "passed" for the wrong reason: the census slot is allowlisted, so it is
    never unexplained however narrowly the window scans.
    """
    fd, path = tempfile.mkstemp(suffix="_d3d12_planted.cpp")
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as fh:
            fh.write(text)
        # The env var must be set BEFORE the reload, because SRC is read at module
        # exec time. WINDOW must be set AFTER it, because reloading re-executes the
        # module and resets the constant to its declared value - which is exactly
        # what happened the first time this ran: the override was applied first,
        # wiped by the reload, and case 3 failed because the window it meant to
        # narrow was still 12.
        os.environ["W27_DISPATCH_SRC"] = path
        mod = importlib.reload(importlib.import_module(GATE))
        if window is not None:
            mod.WINDOW = window
        probes = mod.table_slots(text)
        guarded = mod.guarded_slots(text)
        return guarded, guarded - probes - set(mod.ALLOWED)
    finally:
        os.environ.pop("W27_DISPATCH_SRC", None)
        if os.path.exists(path):
            os.unlink(path)



def measure_real_max(text):
    """The largest fetch-to-guard distance actually present in `text`.

    Measured rather than hardcoded, so this cannot go stale the way a literal
    would: if a guard site ever moves further from its fetch, the hazard is planted
    at the NEW distance and case 1 then FAILS against a too-narrow WINDOW. That is
    the point - a literal would quietly keep testing the old boundary.

    Each `TYPE var = ...[WP_IDX_X]` is paired with the NEAREST following guard that
    tests THAT VARIABLE. Pairing a fetch to any later guard instead reports a
    spurious maximum of 40 on this source, because unrelated guard clusters follow
    unrelated fetches; the first draft of this measurement did exactly that.
    """
    lines = text.split("\n")
    # The SLOT index may sit on its own line - `WP_GETDESC_FN fn =` then
    # `    (WP_GETDESC_FN)((void***)o)[WP_IDX_X];` - so the slot line and the line
    # naming the variable are found SEPARATELY. The first version of this function
    # matched both with one single-line pattern and so matched only 10 of the 16 slot
    # fetches here: every WRAPPED one was invisible to the measurement. That is the
    # same blindness-by-pattern that made the gate's own IDX regex miss
    # WP_IDX_ID3D10BLOB_*, and it is worse here, because a measurement that ignores a
    # syntactic shape reports a maximum that is too small - and a constant sized from
    # it then has no headroom for precisely the sites it never looked at.
    slot_re = re.compile(r"\[\s*(WP_IDX_[A-Z0-9_]+)\s*\]")
    # The assignment head: a declared name bound with `=` at the start of a line.
    head_re = re.compile(
        r"^\s*(?:const\s+)?[A-Za-z_][\w\s]*?\**\s*([A-Za-z_]\w*)\s*=")
    # The cast is optional: the census guards its slot as `slot_ptr_ok(slot)`,
    # without the (void*) the other sites use.
    guard = re.compile(
        r"wp_gfx_slot_ptr_ok\(\s*(?:\(void\*\)\s*)?([A-Za-z_]\w*)\s*\)")

    guards = {}
    for n, l in enumerate(lines):
        for m in guard.finditer(l):
            guards.setdefault(m.group(1), []).append(n)

    fetches = []  # (slot, variable, head_line_index, slot_line_index)
    for n, l in enumerate(lines):
        m = slot_re.search(l)
        if not m:
            continue
        var = None
        # Walk back a few lines for the assignment naming this variable. Three is
        # ample for the wraps in this file; a longer one is a shape worth REPORTING
        # rather than silently skipping, so it raises below.
        for j in range(n, max(-1, n - 4), -1):
            h = head_re.match(lines[j])
            if h:
                var, head = h.group(1), j
                break
        if var is None:
            raise AssertionError(
                "a [WP_IDX_...] on line %d has no assignment head within 3 lines "
                "above it, so this measurement cannot name its variable - and it "
                "will not silently skip it" % (n + 1))
        fetches.append((m.group(1), var, head, n))

    best = 0
    # An UNGUARDED fetch is a FAILURE, not something to skip past. It used to be
    # skipped - the loop only measured fetches that had a matching guard - and that
    # is backwards: the unguarded ones ARE the defect. Such a slot is invisible to
    # G32 as well (see the gate's scope note), so nothing else in the suite would
    # report it. ID3D12Resource::Map was one until this wave.
    unguarded = []
    for slot, var, head, slot_line in fetches:
        for g in guards.get(var, []):
            if g > head:
                best = max(best, g - head)
                break
        else:
            unguarded.append((slot, slot_line + 1, var))
    if unguarded:
        raise AssertionError(
            "fetched and called with no wp_gfx_slot_ptr_ok below them, so no "
            "measurement here can account for them: "
            + "; ".join("%s at line %d (var %s)" % u for u in unguarded))
    return best


def main() -> int:
    if not os.path.isfile(REAL_SRC):
        print("FAIL: missing %s" % REAL_SRC)
        return 2
    real = open(REAL_SRC, encoding="utf-8").read()
    real_max = measure_real_max(real)
    gate_mod = importlib.import_module(GATE)
    real_window = gate_mod.WINDOW

    # The anchor: a real guard line, planted slots are inserted above it.
    anchor = None
    for line in real.split("\n"):
        if "wp_gfx_slot_ptr_ok(" in line:
            anchor = line
            break
    if anchor is None:
        print("FAIL: no wp_gfx_slot_ptr_ok call in the source; nothing to plant above")
        return 2

    print("=== negative tests: each planted hazard must be REJECTED ===")

    # Hazard 1: far fetch, real_max lines above the guard - the largest gap the
    # source actually contains, measured by pairing each fetch to the guard that
    # tests ITS variable. Planted AT the maximum: a hazard at 11 still passes at
    # WINDOW=11, so pinning one below the boundary proves nothing about it.
    filler = "\n".join("    /* planted filler %d */" % i for i in range(real_max - 1))
    far = ("    void* planted_far = ((void***)o)[WP_IDX_ID3D12PLANTED_FAR];\n"
           + filler + "\n" + anchor + "\n")
    planted = real.replace(anchor, far, 1)
    _, got = run_gate_on(planted)
    check("WP_IDX_ID3D12PLANTED_FAR" in got,
          "fetch %d lines above a guard is caught at the real window (got %s)"
          % (real_max, sorted(got) or "nothing"))

    # Hazard 2: near fetch, 2 lines above the guard. Also must be caught, so case 1
    # cannot be explained by the gate rejecting everything.
    near = ("    void* planted_near = ((void***)o)[WP_IDX_ID3D12PLANTED_NEAR];\n"
            "    /* planted filler */\n" + anchor + "\n")
    _, got = run_gate_on(real.replace(anchor, near, 1))
    check("WP_IDX_ID3D12PLANTED_NEAR" in got,
          "fetch 2 lines above a guard is caught (got %s)" % (sorted(got) or "nothing"))

    # Hazard 3: THE WINDOW'S CAUSAL ROLE. Same planted source as case 1, same slot,
    # only WINDOW differs - so any difference in the verdict is attributable to the
    # window and to nothing else.
    #
    # The earlier version of this case asserted on the census's GetDesc slot, which
    # could not fail for its own sake: that slot is allowlisted, so it is never
    # "unexplained" however narrowly the window scans. An assertion that cannot fail
    # is not a test, and sitting beside a real one would have lent it a credibility
    # it never earned.
    _, got_wide = run_gate_on(planted, window=real_window)
    _, got_narrow = run_gate_on(planted, window=3)
    check("WP_IDX_ID3D12PLANTED_FAR" in got_wide,
          "at WINDOW=%d the %d-line hazard is REJECTED (got %s)"
          % (real_window, real_max, sorted(got_wide) or "nothing"))
    check("WP_IDX_ID3D12PLANTED_FAR" not in got_narrow,
          "the SAME source at WINDOW=3 is ACCEPTED - so the verdict tracks the "
          "window and nothing else (got %s)" % (sorted(got_narrow) or "nothing"))
    # Hazard 4: an UNGUARDED fetch. measure_real_max must refuse to measure a file
    # containing one, rather than skipping it - skipping is what let two unguarded
    # GetDesc calls sit here undetected. Planted by appending a fetch with no guard
    # anywhere below it, which is exactly the shape the real ones had.
    bare = ("\n    WP_GETDESC_FN planted_bare =\n"
            "        (WP_GETDESC_FN)((void***)p)[WP_IDX_ID3D12PLANTED_BARE];\n"
            "    (void)planted_bare;\n")
    try:
        measure_real_max(real + bare)
        fired = False
    except AssertionError as e:
        fired = "WP_IDX_ID3D12PLANTED_BARE" in str(e)
    check(fired,
          "an unguarded fetch makes measure_real_max REFUSE to measure - the check "
          "has teeth, and is not a no-op that always passes")

    print("\n=== positive control: the untouched source must PASS ===")
    _, got = run_gate_on(real)
    check(not got,
          "clean source passes at the real window (unexplained: %s)"
          % (sorted(got) or "none"))

    if failures:
        print("\nNEGTEST-DISPATCH-COVERAGE-FAILED: %d case(s)" % len(failures))
        return 1
    print("\nNEGTEST-DISPATCH-COVERAGE-OK: G32 rejects a far hazard, a near hazard "
          "and a narrowed window, and accepts the real source")
    return 0


if __name__ == "__main__":
    sys.exit(main())