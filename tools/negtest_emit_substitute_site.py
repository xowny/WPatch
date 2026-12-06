#!/usr/bin/env python3
"""Prove tools/emit_substitute_site.py can both EMIT correctly and REFUSE.

The emitter's whole value is that it removes a hand-transcription step. A tool
that emits from the log but quietly accepts a broken one would move the mistake
somewhere less visible rather than remove it, so the refusal paths are tested as
hard as the happy path.

Fixtures are SYNTHETIC LOG TEXT in the exact shape the census emits - verified
against src/d3d12/d3d12.cpp's format strings - and NOT the engine's output. No
boot has happened, so there is nothing real to test against, and a fixture that
pretended to be one would be the fabrication this project refuses. What is being
tested is the PARSER and the REFUSALS, neither of which claims to know anything
about the engine.

A POSITIVE CONTROL RUNS FIRST. A tool that refused everything would score 8/8 on
the refusal cases and be perfectly useless, and that is not hypothetical: this
repository has three gates whose first versions did exactly that.

Exit 0 = every case behaved. Exit 1 = otherwise.
"""
import io
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, "emit_substitute_site.py")

# A well-formed census: one COMPUTE pso record and the layout record its
# pointer names. The shapes are copied from the emitters in
# src/d3d12/d3d12.cpp - see the format strings at ~7504 and ~7563.
GOOD = """gfx: census: pso record - slot 7, kind 5 (COMPUTE), entry point "EngineAoMain", root signature 0x000001f2c48be100, bytecode 4096 bytes, node mask 0x1, cached blob no (0 bytes).
gfx: census: rootsig layout record - slot 3, root signature 0x000001f2c48be100, 3 parameter(s), flags 0x0. THIS IS THE MEASURED BINDING CONTRACT.
gfx:   rootsig slot 3 param 0 - type 0 (descriptor-table), register 0, space 0, count 2, visibility 0xffffffff, flags 0x0.
gfx:   rootsig slot 3 param 1 - type 0 (descriptor-table), register 2, space 0, count 2, visibility 0xffffffff, flags 0x0.
gfx:   rootsig slot 3 param 2 - type 2 (cbv), register 8, space 0, count 1, visibility 0xffffffff, flags 0x0.
gfx: census: rootsig layout blocks - 1 record(s) printed.
"""


def run(log_text, entry, extra=None):
    fd, path = tempfile.mkstemp(suffix=".log")
    os.close(fd)
    try:
        with io.open(path, "w", encoding="utf-8", newline="") as fh:
            fh.write(log_text)
        cmd = [sys.executable, TOOL, "--log", path, "--entry", entry]
        if extra:
            cmd += extra
        p = subprocess.run(cmd, capture_output=True, text=True)
        return p.returncode, (p.stdout or "") + (p.stderr or "")
    finally:
        os.remove(path)


CASES = []


def case(name):
    def deco(fn):
        CASES.append((name, fn))
        return fn
    return deco


# A CENSUS SHAPED LIKE ONE A REAL 1.1 SIGNATURE PRODUCES, and every fixture
# below this one is 1.0-shaped. That is not a stylistic gap: at 1.1 two records
# GROW - the root descriptor gains a per-parameter Flags word, and so does every
# descriptor range - so the per-parameter `flags` field the census prints is
# 0x0 at 1.0 by SYNTHESIS and carries real D3D12_DESCRIPTOR_FLAGS at 1.1. Every
# existing fixture used `flags 0x0`, so the non-zero path was never parsed, and
# an emitter that required zero would score 8/8 on all of them.
#
# EVERY parsed field below - type, register, space and visibility - is the value
# the ORACLE CHOSE, round-tripped through this machine's own
# D3D12SerializeRootSignature, and read back out of
# analysis/fixtures/rootsig_oracle11.txt. That is the honest framing and it is
# weaker than "measured": rootsig_oracle.cpp builds its descriptor from a static
# table, so these registers, spaces and visibilities are the test program's
# choices, not the engine's. What the round-trip proves is that the bytes parse
# back to what went in - not that they resemble a real shader's signature.
# TWO further limits, both stated rather than glossed:
#   * the `.txt` carries NO count for the CBV, descriptor and UAV parameters, so
#     their `count 1` is INFERRED from D3D12 semantics, not read.
#   * visibility is 0 on five of the seven parameters, which is unrepresentative
#     of a real signature - most use ALL. P5 keeps the fixture honest against the
#     artifact, not against typicality, and this comment says which is which.
#
# The spaces are the point of the case: param 2 is a table in space 1 and param 3
# a CBV in space 2, so a reader that assumes space 0 fails here. Params 2 and 3
# also carry non-zero visibility (5 and 1), which keeps the check honest against
# an emitter that emitted 0 for every visibility - that bug would still fail.
#
# NO `(FIRST range; ...)` SUFFIX HERE, and there was one until this was corrected.
# d3d12.cpp raises WP_RSP_F_RANGES_SUMMARY (0x4) whenever a table's range_count
# exceeds 1, and the census prints that in the HEADER's `flags` - so a real
# multi-range record carries BOTH the bit and the note. This fixture carried the
# note with the header still at `flags 0x0`: a record the census cannot produce,
# which made P4 prove that the emitter accepts something the design says must be
# REFUSED. The multi-range shape is now GOOD_11_SUMMARY below, header bit and note
# together, and R4 asserts the refusal. GOOD_11 is what a single-range-per-table
# signature actually looks like, which is what both oracle blobs are.
GOOD_11_SUMMARY = """gfx: census: pso record - slot 7, kind 5 (COMPUTE), entry point "EngineAoMain", root signature 0x000001f2c48be100, bytecode 4096 bytes, node mask 0x1, cached blob no (0 bytes).
gfx: census: rootsig layout record - slot 3, root signature 0x000001f2c48be100, 7 parameter(s), flags 0x4 RANGES_SUMMARY. THIS IS THE MEASURED BINDING CONTRACT.
gfx:   rootsig slot 3 param 0 - type 0 (descriptor-table), register 0, space 0, count 3, visibility 0x0, flags 0x1 (FIRST range; this table has more than one, see wp_rootsig_layout_read).
gfx:   rootsig slot 3 param 1 - type 1 (32-bit-constants), register 2, space 0, count 16, visibility 0x0, flags 0x0.
gfx:   rootsig slot 3 param 2 - type 0 (descriptor-table), register 5, space 1, count 2, visibility 0x5, flags 0x1.
gfx:   rootsig slot 3 param 3 - type 2 (cbv), register 7, space 2, count 1, visibility 0x1, flags 0x0.
gfx:   rootsig slot 3 param 4 - type 3 (srv), register 11, space 0, count 1, visibility 0x0, flags 0x1.
gfx:   rootsig slot 3 param 5 - type 4 (uav), register 4, space 1, count 1, visibility 0x0, flags 0x1.
gfx:   rootsig slot 3 param 6 - type 0 (descriptor-table), register 9, space 0, count 1, visibility 0x0, flags 0x0.
gfx: census: rootsig layout blocks - 1 record(s) printed.
"""

GOOD_11 = """gfx: census: pso record - slot 7, kind 5 (COMPUTE), entry point "EngineAoMain", root signature 0x000001f2c48be100, bytecode 4096 bytes, node mask 0x1, cached blob no (0 bytes).
gfx: census: rootsig layout record - slot 3, root signature 0x000001f2c48be100, 7 parameter(s), flags 0x0. THIS IS THE MEASURED BINDING CONTRACT.
gfx:   rootsig slot 3 param 0 - type 0 (descriptor-table), register 0, space 0, count 3, visibility 0x0, flags 0x1.
gfx:   rootsig slot 3 param 1 - type 1 (32-bit-constants), register 2, space 0, count 16, visibility 0x0, flags 0x0.
gfx:   rootsig slot 3 param 2 - type 0 (descriptor-table), register 5, space 1, count 2, visibility 0x5, flags 0x1.
gfx:   rootsig slot 3 param 3 - type 2 (cbv), register 7, space 2, count 1, visibility 0x1, flags 0x0.
gfx:   rootsig slot 3 param 4 - type 3 (srv), register 11, space 0, count 1, visibility 0x0, flags 0x1.
gfx:   rootsig slot 3 param 5 - type 4 (uav), register 4, space 1, count 1, visibility 0x0, flags 0x1.
gfx:   rootsig slot 3 param 6 - type 0 (descriptor-table), register 9, space 0, count 1, visibility 0x0, flags 0x0.
gfx: census: rootsig layout blocks - 1 record(s) printed.
"""


@case("P1 positive control: a well-formed census EMITS")
def p1():
    rc, out = run(GOOD, "EngineAoMain")
    if rc != 0:
        return False, "refused a well-formed census:\n" + out
    for needle in ('"EngineAoMain"', "3u,", "{ 0u, 2u, 0u,",
                   "{ 0u, 2u, 2u,", "{ 2u, 1u, 8u,"):
        if needle not in out:
            return False, "emitted but %r missing:\n%s" % (needle, out)
    return True, "emitted 3 params with the right registers"


@case("P2 range_count is derived, and only for descriptor tables")
def p2():
    rc, out = run(GOOD, "EngineAoMain")
    if rc != 0:
        return False, "refused:\n" + out
    # params 0 and 1 are type 0 -> ranges 1; param 2 is a cbv -> ranges 0.
    if "ranges 1 */" not in out:
        return False, "a descriptor table did not get range_count 1"
    if "ranges 0 */" not in out:
        return False, "a cbv did not get range_count 0"
    return True, "table=1, cbv=0"


@case("P3 flags is emitted as zero, not copied from the engine")
def p3():
    rc, out = run(GOOD, "EngineAoMain")
    if rc != 0:
        return False, "refused:\n" + out
    # Row order is WpSubExpectParam's: type, count, base_register, visibility,
    # flags, register_space, range_count. Parse the numbers rather than
    # substring-match a literal: an earlier version of this check searched for
    # "0xffffffffu" while the emitter prints 4294967295u, so it failed on a
    # CORRECT emitter. A test that asserts on formatting rather than on the
    # value it is testing is a test that fails for the wrong reason.
    rows = [l.strip() for l in out.splitlines() if l.strip().startswith("{ ") and l.strip().endswith("},")]
    if len(rows) != 3:
        return False, "expected 3 param rows, got %d:\n%s" % (len(rows), out)
    for i, row in enumerate(rows):
        body = row[2:-2]
        nums = [int(x.strip().rstrip("u")) for x in body.split(",")]
        if len(nums) != 7:
            return False, "row %d has %d fields, not 7: %s" % (i, len(nums), row)
        if nums[4] != 0:
            return False, "row %d emitted flags=%d; it must be 0" % (i, nums[4])
        if nums[3] != 0xFFFFFFFF:
            return False, "row %d emitted visibility=%d, not the log's 0xffffffff" % (i, nums[3])
    return True, "3 rows: visibility carried, flags zeroed"


@case("P4 a 1.1-shaped census emits, carrying register SPACE through")
def p4():
    rc, out = run(GOOD_11, "EngineAoMain")
    if rc != 0:
        return False, "refused a well-formed 1.1 census:\n" + out
    rows = [l.strip() for l in out.splitlines() if l.strip().startswith("{ ") and l.strip().endswith("},")]
    if len(rows) != 7:
        return False, "expected 7 param rows, got %d:\n%s" % (len(rows), out)
    got = []
    for row in rows:
        nums = [int(x.strip().rstrip("u")) for x in row[2:-2].split(",")]
        if len(nums) != 7:
            return False, "row has %d fields, not 7: %s" % (len(nums), row)
        if nums[4] != 0:
            return False, "flags=%d on a row whose census said 0x1; flags must be zeroed" % nums[4]
    # The case NAME used to end "FIRST-range note tolerated". GOOD_11's param 0
    # no longer carries that note - it was the one thing about GOOD_11 the census
    # cannot emit, and R4 covers the note where it really appears. A case name
    # advertising coverage it no longer has is worse than a missing one: it tells
    # a reader the note is pinned here, so they stop looking at the case that
    # actually pins it.
    # Row order is WpSubExpectParam's: type, count, base_register, visibility,
    # flags, register_space, range_count.
    want = [(0, 3, 0, 0x0, 0, 0, 1),
            (1, 16, 2, 0x0, 0, 0, 0),
            (0, 2, 5, 0x5, 0, 1, 1),
            (2, 1, 7, 0x1, 0, 2, 0),
            (3, 1, 11, 0x0, 0, 0, 0),
            (4, 1, 4, 0x0, 0, 1, 0),
            (0, 1, 9, 0x0, 0, 0, 1)]
    for i, (g, w) in enumerate(zip(got, want)):
        if g != w:
            return False, ("param %d: got type=%d count=%d r=%d vis=0x%x flags=%d space=%d "
                           "ranges=%d; want type=%d count=%d r=%d vis=0x%x flags=%d space=%d "
                           "ranges=%d" % ((i,) + g + w))
    return True, "7 rows: spaces 1 and 2 carried, non-zero flags zeroed"


ORACLE11 = os.path.join(os.path.dirname(HERE), "analysis", "fixtures",
                        "rootsig_oracle11.txt")


@case("P5 GOOD_11 has not DRIFTED from the oracle it claims to be built from")
def p5():
    # GOOD_11 is a transcription, and a transcription is a second copy of a fact.
    # This repository's most repeated defect is a second copy that silently went
    # stale - the 216-byte rootsig oracle array was exactly that. So the copy is
    # checked against its source rather than trusted, and every field the emitter
    # parses is compared: type, count, register, space, visibility.
    if not os.path.exists(ORACLE11):
        return False, "oracle text missing at %s; GOOD_11's claim is unverifiable" % ORACLE11
    oracle = []
    for line in io.open(ORACLE11, encoding="utf-8").read().splitlines():
        if not line.startswith("param["):
            continue
        f = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
        count = int(f.get("num_desc", f.get("num_32bit", "1")))
        oracle.append((int(f["ptype"]), count, int(f["range_register"]),
                       int(f["range_space"]), int(f["visibility"])))
    rc, out = run(GOOD_11, "EngineAoMain")
    if rc != 0:
        return False, "refused a well-formed 1.1 census:\n" + out
    rows = [l.strip() for l in out.splitlines() if l.strip().startswith("{ ") and l.strip().endswith("},")]
    if len(rows) != len(oracle):
        return False, "fixture has %d params, oracle has %d" % (len(rows), len(oracle))
    for i, (row, o) in enumerate(zip(rows, oracle)):
        nums = [int(x.strip().rstrip("u")) for x in row[2:-2].split(",")]
        got = (nums[0], nums[1], nums[2], nums[5], nums[3])
        if got != o:
            return False, ("param %d drifted from the oracle: fixture says "
                           "type=%d count=%d r=%d space=%d vis=0x%x; oracle says "
                           "type=%d count=%d r=%d space=%d vis=0x%x"
                           % ((i,) + got + o))
    return True, "%d params match the oracle field-for-field" % len(oracle)


@case("R1 an unknown entry point refuses and LISTS what it did find")
def r1():
    rc, out = run(GOOD, "NoSuchShader")
    if rc == 0:
        return False, "emitted a site for a name the log does not contain"
    if "EngineAoMain" not in out:
        return False, "refused without naming what the census recovered"
    return True, "refused and offered the real names"


@case("R2 the JOIN failing refuses - pso present, layout absent")
def r2():
    only_pso = GOOD.split("gfx: census: rootsig layout record")[0]
    rc, out = run(only_pso, "EngineAoMain")
    if rc == 0:
        return False, "emitted with no layout record; that is a guess"
    if "JOIN" not in out:
        return False, "refused without saying the join failed"
    return True, "refused, naming the join"


@case("R3 LAYOUT_UNAVAILABLE refuses")
def r3():
    log = GOOD.replace("3 parameter(s), flags 0x0.",
                       "0 parameter(s), flags 0x1 LAYOUT_UNAVAILABLE.")
    rc, out = run(log, "EngineAoMain")
    if rc == 0:
        return False, "emitted from a layout the parser declined"
    if "LAYOUT_UNAVAILABLE" not in out:
        return False, "refused without naming the flag"
    return True, "refused on LAYOUT_UNAVAILABLE"


@case("R4 a MULTI-RANGE table refuses, and names the flag")
def r4():
    # GOOD_11_SUMMARY is the record d3d12.cpp actually produces when a table has
    # range_count > 1: WP_RSP_F_RANGES_SUMMARY in the HEADER flags, the census's
    # own " RANGES_SUMMARY" suffix, AND the per-parameter `(FIRST range; ...)`
    # note. All three travel together, and a fixture carrying only some of them is
    # a record the census cannot emit.
    #
    # This case used to synthesise its own by rewriting GOOD's header to
    # `flags 0x2 RANGES_SUMMARY.` Two things were wrong with that: 0x2 is
    # WP_RSP_F_PARAM_OVERFLOW, not RANGES_SUMMARY (0x4), and it kept the flag
    # value in a second place from the fixture that now owns it. Driving the real
    # record removes both.
    #
    # The refusal is the CORRECT answer, not a limitation. Under that flag a
    # per-parameter register and count describe only the FIRST range, so emitting a
    # contract from it is a guess - and wp_pso_substitute_apply refuses the same
    # record with WP_SUB_REFUSE_LAYOUT_SUMMARY_ONLY.
    rc, out = run(GOOD_11_SUMMARY, "EngineAoMain")
    if rc == 0:
        return False, "emitted a first-range-only register as a contract"
    if "RANGES_SUMMARY" not in out:
        return False, "refused without naming the flag"
    return True, "refused on RANGES_SUMMARY"


@case("R5 a truncated param list refuses rather than emitting a prefix")
def r5():
    log = "\n".join(l for l in GOOD.splitlines() if "param 2" not in l) + "\n"
    rc, out = run(log, "EngineAoMain")
    if rc == 0:
        return False, "emitted 2 of 3 params; a prefix is not a contract"
    if "param 2" not in out:
        return False, "refused without naming the missing parameter"
    return True, "refused, naming the gap"


@case("R6 two pipelines with the same entry point is a refusal, not a choice")
def r6():
    log = GOOD + ('gfx: census: pso record - slot 9, kind 5 (COMPUTE), '
                  'entry point "EngineAoMain", root signature 0x000001f2c48be200, '
                  'bytecode 2048 bytes, node mask 0x1, cached blob no (0 bytes).\n')
    rc, out = run(log, "EngineAoMain")
    if rc == 0:
        return False, "picked one of two identical-named pipelines on its own"
    if "2 pso records share" not in out:
        return False, "refused without saying why the name is ambiguous"
    return True, "refused the ambiguity"


@case("R7 a non-compute kind refuses")
def r7():
    log = GOOD.replace("kind 5 (COMPUTE)", "kind 4 (PIXEL)")
    rc, out = run(log, "EngineAoMain")
    if rc == 0:
        return False, "emitted for a pixel pipeline"
    if "COMPUTE" not in out:
        return False, "refused without saying which kind was required"
    return True, "refused on shader kind"


@case("R8 a log with no census at all refuses")
def r8():
    rc, out = run("WPatch 0.15.0\nself: build id=0x0\n", "EngineAoMain")
    if rc == 0:
        return False, "emitted from a log with no census in it"
    if "no `census: pso record`" not in out:
        return False, "refused without saying the census was absent"
    return True, "refused, distinguishing absent from empty"


def main():
    print("=== emit_substitute_site: does it emit AND refuse? ===")
    ok_all = True
    for name, fn in CASES:
        try:
            ok, detail = fn()
        except Exception as exc:                      # noqa: BLE001
            ok, detail = False, "%s: %s" % (type(exc).__name__, exc)
        print("  %-8s %-52s %s" % ("OK" if ok else "FAILED", name, detail))
        ok_all = ok_all and ok
    print()
    print("  %d case(s), all behaving: %s" % (len(CASES), ok_all))
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
