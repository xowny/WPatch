#!/usr/bin/env python
"""WPatch - every guarded vtable slot must be reachable by a readiness report.

WHY THIS GATE EXISTS
    The dispatch-readiness report answers "would wp_gfx_dispatch be able to run",
    and it answers that by checking a HAND-WRITTEN list of slots. That list can
    fall behind the code it describes: someone adds a guarded call to the dispatch
    path, does not add the slot to the report, and the report keeps printing a
    confident "every slot the pass needs is reachable" while the pass would be
    refused at the new call. A green report that means less than it says is worse
    than no report, because it is read as evidence.

    This is not hypothetical. The report originally covered device slots only; the
    dispatch path also calls seven ID3D12GraphicsCommandList slots including
    Dispatch itself. A boot would have reported a perfect device and the pass
    would still have been refused. The second half was added because this check
    was written, not because a boot failed.

WHAT IT ASSERTS - AND WHAT IT CANNOT
    Every GUARDED WP_IDX_* slot - one appearing near a wp_gfx_slot_ptr_ok() call -
    is either (a) in one of the two readiness probe tables, or (b) listed in ALLOWED
    with a reason saying why it cannot be probed. An unexplained omission fails.

    "GUARDED" is load-bearing and is not filler. This gate CANNOT see an unguarded
    foreign vtable call: it scans for slots near a guard, so a call with no guard is
    outside its question entirely, and "G32 passes" is not evidence that every slot in
    the dispatch path is guarded. Three unguarded calls existed and were found by
    reading, not by this gate - ID3D12Resource::Map, and both ID3D12Resource::GetDesc
    calls on the source and destination resources.

    The unguarded case is covered instead by
    tools/negtest_w27_dispatch_coverage.py's measure_real_max, which REFUSES to
    measure a translation unit containing a fetched slot with no guard below it. That
    is the right division: this gate asks whether guarded slots are accounted for,
    that one asks whether every fetched slot is guarded at all.

    (b) exists because some slots are genuinely unprobeable at report time: the
    census's own resource slots belong to objects that only exist once the census
    is working, and a descriptor heap only exists after the runtime is built.

USAGE
    python tools/w27_check_dispatch_coverage.py
"""
from __future__ import annotations

import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Overridable so tools/negtest_w27_dispatch_coverage.py can point the gate at a
# planted copy without editing this file. Defaults to the real translation unit.
SRC = os.environ.get("W27_DISPATCH_SRC") or os.path.join(
    ROOT, "src", "d3d12", "d3d12.cpp")


GUARD = "wp_gfx_slot_ptr_ok("

# How far above a guard call a slot fetch may sit and still be attributed to it.
#
# NOT arbitrary, and NOT free to shrink. MEASURED, not guessed: pairing every
# `TYPE var = (TYPE)((void**)x)[WP_IDX_Y]` fetch to the NEAREST following guard that
# tests THAT VARIABLE gives a true maximum of 12 - ID3D12Resource::Map, fetched at
# d3d12.cpp:2400 and guarded at :2412. Everything else is 6 or less; the blob slots
# are 1 and 2, and the census's own GetDesc is 9. (Pairing a fetch to any later
# guard instead reports a spurious maximum of 40, which is what a careless version
# of this measurement produces.)
#
# It was 6 first, which is below the real maximum, so the census's most important
# guard site was invisible while the gate reported every guard covered. It was then
# corrected to 12 - exactly the real maximum, and therefore with ZERO headroom: one
# explanatory comment above that guard would have silently dropped Map from the
# scan again, reproducing the original blindness with nothing failing. Hence 16,
# four clear of the measured maximum. And hence
# tools/negtest_w27_dispatch_coverage.py plants its far hazard AT 12, not below it:
# a hazard at 11 still passes at WINDOW=11 and pins nothing about the boundary.
#
# RE-MEASURE if the guard sites in this file move.
WINDOW = 16
# WP_IDX_[A-Z0-9_]+, NOT WP_IDX_ID3D12[...]. This was ID3D12-only, which is a silent
# blindness rather than a visible one: the gate reported "every guarded slot is
# accounted for" while being structurally unable to match the WP_IDX_ID3D10BLOB_*
# prefix, so the two blob slots never entered the scan at all. A coverage gate that
# cannot see a whole class of slots overstates its coverage exactly the way the
# probe it checks did. ID3D10Blob is the only non-D3D12 interface on this path and
# it is reached at d3d12.cpp:2286-2287.
IDX = re.compile(r"WP_IDX_[A-Z0-9_]+")

# Slots that are guarded but cannot appear in a readiness report, each with the
# reason. An entry without a reason is an entry this gate should not allow.
ALLOWED = {
    # A NOTE ON HOW THIS DICT GOT ITS FIRST DRAFT, because the record was wrong
    # once and the correction is the useful part.
    #
    # The first version of this gate shipped an allowlist claiming four slots -
    # the two ID3D10Blob accessors and the two ID3D12Resource ones - "did not exist
    # anywhere in this tree". That was false, and it reached the changelog as a
    # fabrication claim. They do exist: src/generated/w27_vtable_index.h defines
    # them at lines 55, 57, 66 and 67, and src/d3d12/d3d12.cpp uses all four. The
    # check that "proved" it absent grepped only src/d3d12/d3d12.h, which declares
    # none of them - the indices are generated into a separate header. So the
    # evidence for the claim was a search of the wrong file, and the gate never
    # detected those slots at all: IDX was WP_IDX_ID3D12[A-Z_0-9]+ and cannot
    # match the WP_IDX_ID3D10BLOB_ prefix.
    #
    # Two lessons, both now enforced rather than remembered. A claim of absence is
    # only as good as the scope of the search behind it - grep the GENERATED
    # header, not just the hand-written one. And a coverage gate whose scan
    # pattern excludes a class of names reports coverage it did not have, which is
    # why IDX is now prefix-agnostic.
    #
    # Every entry below names a macro that grep confirms in
    # src/generated/w27_vtable_index.h and a guard site that grep confirms in
    # src/d3d12/d3d12.cpp.
    "WP_IDX_ID3D10BLOB_GETBUFFERPOINTER": (
        "guarded at d3d12.cpp:2288 on the ID3D10Blob returned by "
        "D3D12SerializeRootSignature. That blob is produced INSIDE gfx_make_runtime, "
        "which runs after the device-capture readiness report has already fired, so "
        "there is no blob in existence to probe at report time. A refusal logs both "
        "blob slots by name at the call site."),
    "WP_IDX_ID3D10BLOB_GETBUFFERSIZE": (
        "same blob and same guard line as GETBUFFERPOINTER; one guard tests both and "
        "reports both."),
    "WP_IDX_ID3D12RESOURCE_GETDESC": (
        "the CENSUS's own slot: fetched at d3d12.cpp:1057 and guarded at :1066, on the "
        "ID3D12Resource the census is in the middle of describing. It does not exist "
        "until a view creation hands one over, so there is nothing to probe at "
        "device-capture time and nothing earlier that could have had it. Its refusal "
        "is the headline diagnostic of wave 28 - gfx_census_refuse_diagnose names the "
        "resource, the slot, the module and what VirtualQuery saw."),
    "WP_IDX_ID3D12RESOURCE_MAP": (
        "on g_rt.upload, the UPLOAD buffer this module creates for itself inside "
        "gfx_make_runtime - after the device-capture readiness report has fired, so "
        "again unprobeable there. Fetched at d3d12.cpp:2400, guarded at :2412; until "
        "this wave it was the one unguarded foreign vtable call in the whole path, "
        "which is why it is listed here rather than silently counted as covered. It is "
        "also the widest fetch-to-guard gap in the file, at 12 lines, which is what "
        "WINDOW is sized against."),
    "WP_IDX_ID3D12DESCRIPTORHEAP_GETCPUDESCRIPTORHANDLEFORHEAPSTART": (
        "guarded at d3d12.cpp:2586 and :2590, on g_rt.heap_srv and g_rt.heap_uav. "
        "Both heaps are created BY THIS MODULE inside gfx_make_runtime, which runs "
        "after the device-capture readiness report has already fired, so there is "
        "no heap to probe at report time and no way to report on it there. A "
        "refusal logs the heap handle, the slot and the module in full at the call "
        "site, so a boot that hits it still says why."),
    "WP_IDX_ID3D12DESCRIPTORHEAP_GETGPUDESCRIPTORHANDLEFORHEAPSTART": (
        "same two heaps and same reason as the CPU handle accessor, guarded at "
        "d3d12.cpp:2588 and :2592."),
}



def table_slots(text: str) -> set:
    slots = set()
    for name in ("k_dispatch_slots", "k_dispatch_cl_slots"):
        m = re.search(name + r"\[\] = \{(.*?)\n\};", text, re.S)
        if not m:
            print("FAIL: table %s not found - was it renamed or removed?" % name)
            sys.exit(2)
        slots |= set(IDX.findall(m.group(1)))
    return slots

def guarded_slots(text: str) -> set:
    """WP_IDX_ tokens on, or shortly before, a guard call.

    A slot is fetched into a named variable and that variable is tested a few
    lines later, so the token and its guard are rarely adjacent.
    """
    lines = text.split("\n")
    found = set()
    # The window is a NAMED constant because it is this gate's one unverified
    # assumption, and the real code sets its floor. The census's own GetDesc slot
    # is fetched at d3d12.cpp:1057 and guarded at :1066 - NINE lines down, past the
    # 6 this originally scanned. So the census's most important guard site was
    # invisible to a gate claiming to cover every guard, and a negative test
    # (negtest_w27_dispatch_coverage.py) now pins a hazard at this distance so the
    # window cannot quietly shrink again.
    for i, line in enumerate(lines):
        if GUARD not in line:
            continue
        found |= set(IDX.findall("\n".join(lines[max(0, i - WINDOW):i + 1])))
    return found



def main() -> int:
    if not os.path.isfile(SRC):
        print("FAIL: missing %s" % SRC)
        return 2
    text = open(SRC, encoding="utf-8").read()
    probed = table_slots(text)
    guarded = guarded_slots(text)

    if not probed:
        print("FAIL: the probe tables are empty; the report would claim nothing")
        return 2
    if not guarded:
        print("FAIL: no guarded slots found - the scan pattern is broken, and a "
              "gate that finds nothing is a gate that verifies nothing")
        return 2

    unexplained = sorted(guarded - probed - set(ALLOWED))
    bad_allow = sorted(k for k in set(ALLOWED) & (probed | guarded)
                       if not ALLOWED.get(k))

    print("  guarded slots:        %d" % len(guarded))
    print("  readiness-reported:   %d" % len(probed))
    print("  allowlisted w/ reason:%d" % len(set(ALLOWED) & guarded))

    if unexplained:
        print("\nDISPATCH-COVERAGE-FAILED: these slots are guarded by the "
              "dispatch path but appear in no readiness report and have no "
              "allowlist entry, so a boot could report the pass as reachable and "
              "it would be refused at the call:")
        for s in unexplained:
            print("  %s" % s)
        return 1
    if bad_allow:
        print("\nDISPATCH-COVERAGE-FAILED: allowlist entries with no reason: %s"
              % ", ".join(bad_allow))
        return 1

    stale = sorted(set(ALLOWED) - guarded)
    if stale:
        # Not a failure: an allowlist entry outliving its slot is a comment
        # drifting from the code. Worth saying out loud, not worth failing on.
        print("\n  note: allowlist entries no longer matching a guarded slot: %s"
              % ", ".join(stale))

    print("\nDISPATCH-COVERAGE-OK: every guarded slot the GTAO/SSS pass depends on "
          "is either readiness-reported or allowlisted with a reason")
    return 0


if __name__ == "__main__":
    sys.exit(main())
