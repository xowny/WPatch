#!/usr/bin/env python3
"""check_ui_net_trace.py - give the wave-24 analyzer teeth, before it is trusted.

Why this exists
---------------
`tools/analyze_boot.py` gained `ui:` and `net:` parsing for wave 24, and this
suite GATES it. The user's boot is ONE-SHOT and this analyzer is its only
interpreter: if a regex is wrong, the boot's answer is silently wrong and there
is no second boot to catch it.

G13 already covers part of the risk. It reads the format strings out of the BUILT
ASI, renders each into a log line and asserts the analyzer ACCEPTS a synthetic
log made only of writer-derived lines - so the `ui:` and `net:` lines are already
round-tripped writer-to-reader. What G13 cannot see is the VERDICT logic, and
that is precisely what the boot's answer rests on. Four questions decide this
wave, and none of them was exercised by any gate:

    1. does a log whose value CHANGES get told the values differ?
    2. does a log whose value NEVER changes get told it does NOT discriminate,
       rather than a confident "no change between menu and match"?
    3. does a failing request get NAMED, with verb, URL, handle and GetLastError?
    4. does a capped sampler get called capped, instead of reading as a
       non-changing cell?

The two `--require-*` flags make the gate stronger still, in the direction that
matters: they are the negative control. `--require-ui-trace` must REJECT an
archived boot that carries no sampler line at all. A flag that always passes
would be a flag that proves nothing, and that is the failure this tool is shaped
against.

One thing the analyzer must never do
------------------------------------
It must not decide which plateau is the menu and which is the match. The log has
no pause boundaries in it - the two plateaus are only identifiable from the
pause lengths the USER reports. So the analyzer reports the timeline, the
distinct values and each value's duration, and explicitly declines to assign
meaning. A tool that guessed the split would emit a confident verdict on a
measurement it cannot make, and that is the shape of defect this project keeps
paying for. The refusal to guess is asserted here too, so it cannot regress into
a guess without the gate going red.

usage: python tools/check_ui_net_trace.py
Prints UI-NET-TRACE-OK on success, and prints exactly which case failed otherwise.
"""
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ANALYZE = os.path.join("tools", "analyze_boot.py")
FIX = os.path.join("analysis", "fixtures")

# An archived boot with no `ui:` and no `net:` line in it at all. It is the
# control: under --require-ui-trace the analyzer must REJECT it, which is what
# proves the flag discriminates rather than always passing.
NEGATIVE_BOOT = os.path.join("analysis", "boots",
                             "2026-09-12-0750-boot-1c6fa7af.log")

UI = "--require-ui-trace"
NET = "--require-net-trace"

# (fixture, flags, must-appear, must-NOT-appear)
CASES = [
    (
        "w24-screen-state-two-values.log",
        [UI, NET],
        # the positive: a changing cell must be reported as changing
        ["screen-state VERDICT: the values DIFFER",
         "3 distinct value(s)",
         "UI-TRACE-OK",
         "NET-TRACE-OK",
         # the analyzer must NOT have decided which plateau is the menu: it
         # reports the timeline and hands the split back to the caller
         "compare them above before deciding which is the menu"],
        [],
    ),
    (
        "w24-screen-state-one-value.log",
        [UI, NET],
        # the honest negative, worded as a finding about the CELL
        ["ONE distinct value (0)",
         "does NOT discriminate",
         "That is a finding about the cell, not a failure of this tool"],
        # it must never claim a confident "no change between menu and match"
        ["no change between menu and match"],
    ),
    (
        "w24-net-request-failed.log",
        [UI, NET],
        # the failing request must be NAMED, joined back to its verb and URL
        ["network VERDICT: 2 failing net: line(s)",
         "api.th2k.wwe2k23.com/api/v1/user/status",
         "err=12007",
         "NET-TRACE-OK"],
        [],
    ),
    (
        "w24-screen-state-capped.log",
        [UI],
        # a capped sampler must be called capped, in the report AND the banner,
        # and the verdict must forbid reading it as a non-changing cell
        ["screen-state CAPPED: the sampler STOPPED after 256 changes",
         "high-cardinality",
         "THE SAMPLER HIT ITS CAP",
         "must NOT be read as"],
        [],
    ),
]

fails = []


def run(log, flags):
    p = subprocess.run(
        [sys.executable, ANALYZE, "--log", log] + flags,
        cwd=ROOT, capture_output=True, text=True, errors="replace")
    return p.returncode, p.stdout + p.stderr


print("=== each fixture must reach its own verdict ===")
for name, flags, must, must_not in CASES:
    path = os.path.join(FIX, name)
    if not os.path.exists(path):
        fails.append("%s: fixture is missing at %s" % (name, path))
        print("  MISSING  %s" % name)
        continue
    rc, out = run(path, flags)
    missing = [s for s in must if s not in out]
    present = [s for s in must_not if s in out]
    if rc != 0:
        fails.append("%s: expected exit 0, got %d" % (name, rc))
    if missing:
        fails.append("%s: verdict text absent: %r" % (name, missing))
    if present:
        fails.append("%s: forbidden text present: %r" % (name, present))
    ok = rc == 0 and not missing and not present
    print("  %-8s %-34s %s" % ("PASS" if ok else "FAIL", name,
                              "verdict reached" if ok else "see below"))

print()
print("=== the negative control: a log with no ui: line must be REJECTED ===")
if not os.path.exists(NEGATIVE_BOOT):
    fails.append("negative control boot is missing: %s" % NEGATIVE_BOOT)
    print("  MISSING  %s" % NEGATIVE_BOOT)
else:
    rc, out = run(NEGATIVE_BOOT, [UI])
    rejected = rc != 0
    says_why = "sampler started" in out or "no `ui:" in out
    if not rejected:
        fails.append("negative control was ACCEPTED (exit 0); "
                     "--require-ui-trace cannot discriminate")
    if not says_why:
        fails.append("negative control was rejected without saying which line "
                     "was missing; a rejection that cannot be read is not evidence")
    print("  %-8s %s (exit=%d)" % ("PASS" if rejected and says_why else "FAIL",
                                    "rejected, and it says why" if says_why
                                    else "rejected without a reason", rc))

print()
if fails:
    for f in fails:
        print("FAIL: %s" % f)
    print("UI-NET-TRACE-FAILED: %d problem(s)" % len(fails))
    sys.exit(1)

print("4 fixture verdict(s) reached, 1 negative control rejected, "
      "and the analyzer still refuses to guess the plateau split")
print("UI-NET-TRACE-OK")
