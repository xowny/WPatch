#!/usr/bin/env python
"""WPatch - turn one game boot into a decision, without reading 74 MB by hand.

WHY THIS EXISTS
    A boot of the current build answers two questions that nothing outside the
    process can answer, and both used to be buried in a log that was 99.6% one
    repeated line. This script archives the log BEFORE anything can overwrite it
    (wp_log_open is CREATE_ALWAYS, so the next launch truncates it), then reads
    the two answers out and prints a verdict.

WHAT IT READS
    1. The census refusal diagnostic - module name, probe vs in-range, and the
       raw VirtualQuery Type/Protect. This is what settles whether the guard is
       too narrow or the pointer simply is not code.
    2. The dispatch-readiness count - how many of the device slots the GTAO/SSS
       pass needs pass the guard. This settles whether the FEATURE can run,
       which is a different question from whether the census can report.

USAGE
    python tools/w27_boot_triage.py            archive newest log, then triage
    python tools/w27_boot_triage.py --no-copy  triage without archiving
    python tools/w27_boot_triage.py <path>     triage a specific archived log

EXIT
    0  the census described at least one target (G6a can close)
    1  the census described none - the log says why, and the reason is the finding
    2  precondition failed: no log, or it predates the diagnostics being sought
"""
from __future__ import annotations

import os
import re
import shutil
import sys
from datetime import datetime

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/WPatch.log"
BOOTS = os.path.join(ROOT, "analysis", "boots")

# Anchored, not substring. The census-armed banner contains the words "gfx: rtv"
# in prose, so a bare match is a false green - which is exactly how the 2026-10-01
# boot could have been read as success.
CENSUS_LINE = re.compile(r"^gfx: (rtv|dsv) res=")
SUMMARY = re.compile(r"^gfx: census: (.+)$")
REFUSAL = re.compile(
    r"slot (\d+) \(GetDesc\) holds (0x[0-9a-f]+), module (.+?)\. "
    r"probe: (.+?)\. in-range: (\w+)")
READY_OK = re.compile(r"^gfx: dispatch-ready: ID3D12Device::(\S+) slot (\d+) -> (\S+) in (.+)$")
READY_NO = re.compile(r"^gfx: NOT dispatch-ready: ID3D12Device::(\S+) slot (\d+) -> (\S+) in (.+?) -")
READY_SUM = re.compile(
    r"^gfx: dispatch readiness: (\d+) of (\d+) device slot\(s\).*?(PASS CANNOT RUN|"
    r"Every slot the pass needs)")
# The command-list half. Parsed SEPARATELY and never inferred from the device
# half: an interposing layer wraps command lists before it wraps devices, so a
# fully reachable device alongside an unreachable list is the ordinary case, not
# a contradiction, and collapsing the two would report a pass as shippable.
READY_CL_NO = re.compile(
    r"^gfx: NOT dispatch-ready \(command list\): (\S+) slot (\d+) -> (\S+) in (.+?) -")
READY_CL_SUM = re.compile(
    r"^gfx: command-list dispatch readiness: (\d+) of (\d+) slot\(s\)\. "
    r"(THE PASS CANNOT DISPATCH|Every slot the pass needs)")


def archive(src: str) -> str:
    os.makedirs(BOOTS, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    dst = os.path.join(BOOTS, "WPatch-%s.log" % stamp)
    shutil.copy2(src, dst)
    return dst


def triage(path: str) -> int:
    described, refusals, ready, notready = 0, [], [], []
    cl_notready, cl_sum = [], None
    summary = ready_sum = None
    with open(path, encoding="utf-8", errors="replace") as fh:
        for line in fh:
            if CENSUS_LINE.match(line):
                described += 1
                continue
            m = REFUSAL.search(line)
            if m:
                refusals.append(m.groups())
                continue
            m = READY_NO.match(line)
            if m:
                notready.append(m.groups())
                continue
            m = READY_OK.match(line)
            if m:
                ready.append(m.groups())
                continue
            m = READY_CL_NO.match(line)
            if m:
                cl_notready.append(m.groups())
                continue
            m = READY_CL_SUM.search(line)
            if m:
                cl_sum = m.groups()
                continue
            m = READY_SUM.search(line)
            if m:
                ready_sum = m.groups()
                continue
            # The dump writes TWO "gfx: census:" lines: the counts, and an
            # explanation restating them when unresolved is non-zero. The counts
            # are the finding. Selecting by content rather than by position means
            # a change in how many lines are written cannot silently swap them.
            m = SUMMARY.match(line)
            if m and "distinct resource(s) described" in m.group(1):
                summary = m.group(1)

    print("=== log ===")
    print("  %s  (%.1f MB)" % (path, os.path.getsize(path) / 1048576.0))

    print("\n=== 1. census ===")
    print("  targets described: %d" % described)
    if summary:
        print("  summary: %s" % summary)
    if refusals:
        slot, ptr, mod, probe, inrange = refusals[0]
        print("  first refusal:")
        print("    slot        %s" % slot)
        print("    pointer     %s" % ptr)
        print("    module      %s" % mod)
        print("    probe       %s" % probe)
        print("    in-range    %s" % inrange)
        if len(refusals) > 1:
            mods = sorted({r[2] for r in refusals})
            print("  %d refusals total; distinct modules: %s"
                  % (len(refusals), ", ".join(mods)))
        print("\n  READ: a module name means the guard's provenance test is too")
        print("  narrow for a legitimate forwarder. No module at all means the")
        print("  words are not function pointers, and relaxing the guard would")
        print("  be calling whatever they are.")
    else:
        print("  no refusals logged - either the guard passed everything or this")
        print("  log predates the diagnostic. Check the build id below.")

    print("\n=== 2. dispatch readiness (GTAO/SSS) ===")
    if ready_sum:
        n, total, verdict = ready_sum
        print("  %s of %s device slots pass the guard" % (n, total))
        print("  verdict: %s" % ("THE PASS CANNOT RUN" if "CANNOT" in verdict
                                else "every slot the pass needs is reachable"))
        for what, slot, ptr, mod in notready:
            print("    NOT ready: %-26s slot %-3s -> %s in %s" % (what, slot, ptr, mod))
    else:
        print("  NOT REPORTED - this log predates the dispatch-readiness probe,")
        print("  so it says nothing about whether the feature can run.")

    print("\n=== 2b. command-list readiness (the half a device cannot imply) ===")
    if cl_sum:
        n, total, verdict = cl_sum
        print("  %s of %s command-list slots pass the guard" % (n, total))
        print("  verdict: %s" % ("THE PASS CANNOT DISPATCH" if "CANNOT" in verdict
                                else "every slot the pass needs is reachable on the list"))
        for what, slot, ptr, mod in cl_notready:
            print("    NOT ready: %-34s slot %-3s -> %s in %s" % (what, slot, ptr, mod))
    else:
        print("  NOT REPORTED - this log predates the command-list probe.")
    print("\n=== verdict ===")
    if described > 0:
        print("  G6a CAN CLOSE: the census described %d target(s)." % described)
        return 0
    # BOTH halves, never one. A device that is fully reachable while the command
    # list is not is the case a device-only verdict would have called shippable:
    # the pass would get as far as Dispatch and be refused there.
    dev_ok = bool(ready_sum) and ready_sum[0] == ready_sum[1]
    cl_ok = bool(cl_sum) and cl_sum[0] == cl_sum[1]
    if ready_sum and cl_sum and dev_ok and not cl_ok:
        print("  G6a still open, and the DEVICE is fully reachable but the COMMAND")
        print("  LIST is not. GTAO/SSS is STILL blocked - it would be refused at")
        print("  Dispatch. A reachable device is not a reachable list.")
    elif ready_sum and cl_sum and dev_ok and cl_ok:
        print("  G6a still open, but both the device and the command list are fully")
        print("  reachable: the census failure is about RESOURCES only, and the pass")
        print("  itself is not blocked by it.")
    elif ready_sum and dev_ok:
        print("  G6a still open, the device is fully reachable, and this log does not")
        print("  report the command-list half - the pass is not confirmed either way.")
    elif ready_sum:
        print("  G6a still open AND the device is not fully reachable: the FEATURE")
        print("  itself is blocked, not just the report.")
    else:
        print("  G6a open. This log predates the readiness probe - re-boot before")
        print("  drawing any conclusion about the feature.")
    return 1


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    no_copy = "--no-copy" in sys.argv
    if args:
        return triage(args[0])
    if not os.path.isfile(GAME):
        print("no game log at %s" % GAME)
        return 2
    path = GAME
    if not no_copy:
        path = archive(GAME)
        print("archived -> %s" % os.path.relpath(path, ROOT))
        print("NOTE: wp_log_open is CREATE_ALWAYS, so the next launch truncates the")
        print("      game copy. The archive above is the only surviving one.")
    return triage(path)


if __name__ == "__main__":
    sys.exit(main())
