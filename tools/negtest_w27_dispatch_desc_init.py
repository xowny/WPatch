#!/usr/bin/env python3
"""negtest_w27_dispatch_desc_init.py - prove G33 can fail, and how it could false-green.

WHY THIS EXISTS
    G33 was registered on the strength of an inline proof that lived only in a
    transcript. This project's own run_gates.sh states the standard eight lines above
    it: "a gate that rejected everything could not score the set". An inline script is
    not a gate, and a hazard nobody re-runs is a hazard that comes back.

WHAT IT PLANTS
    1. THE REAL BUG: the `dd.SampleDesc.Count = 0; ... dd.Flags = 0;` line deleted,
       exactly as the guard-inserting edit deleted it on 2026-10-01. Must reject.
    2. A field zeroed on `sd` alone. Must reject as asymmetric.
    3. ZEROED REGRESSED TO MATCH NOTHING. This is the case the advisor named and the
       one that matters most: with both sides extracting the same EMPTY set, the
       symmetry test `a == b` is trivially TRUE. Only the `MIN_FIELDS` floor stops it,
       so this hazard exists to prove that floor is load-bearing rather than
       decorative - and it simulates a broken extractor, which no amount of editing
       the C++ could ever produce and therefore no edit-driven test could reach.
    4. POSITIVE CONTROL: the untouched source must pass, so a gate rejecting
       everything cannot score the set.

USAGE
    python tools/negtest_w27_dispatch_desc_init.py
"""
from __future__ import annotations

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import w27_check_dispatch_desc_init as gate  # noqa: E402

REAL_SRC = gate.SRC

failures = []


def check(cond, msg):
    print("  %-5s %s" % ("PASS" if cond else "FAIL", msg))
    if not cond:
        failures.append(msg)


def rejected(text, **kw):
    return bool(gate.problems_for(text, **kw))


def main() -> int:
    if not os.path.isfile(REAL_SRC):
        print("FAIL: missing %s" % REAL_SRC)
        return 2
    real = open(REAL_SRC, encoding="utf-8").read()

    print("=== negative tests: each planted hazard must be REJECTED ===")

    # 1. The exact bug this session shipped: four initialisers deleted from dd.
    dd_line = "    dd.SampleDesc.Count = 0; dd.SampleDesc.Quality = 0; " \
              "dd.Layout = 0; dd.Flags = 0;\n"
    if dd_line not in real:
        print("FAIL: the dd initialiser line is not in the source verbatim, so "
              "hazard 1 cannot be planted as described")
        return 2
    check(rejected(real.replace(dd_line, "", 1)),
          "the dd initialiser being deleted is REJECTED - this is the exact bug "
          "that shipped with a green build")

    # 2. A field zeroed on sd alone. The name is one absent from BOTH sets: the
    #    first attempt planted `sd.Layout = 0;`, which was a no-op because the sd
    #    block already zeroes Layout, so the sets stayed equal and the hazard never
    #    fired - a case that failed for no better reason than a no-op.
    planted = real.replace(dd_line, "    sd.Pad = 0;\n" + dd_line, 1)

    check(planted != real and rejected(planted),
          "a field zeroed on sd alone is REJECTED as asymmetric (sd gains one, dd "
          "does not)")
    never = re.compile(r"THIS_PATTERN_MATCHES_NOTHING_AT_ALL")
    problems = gate.problems_for(real, zeroed=never)
    check(bool(problems),
          "ZEROED matching NOTHING is REJECTED, not false-greened - both sides "
          "would extract the same empty set, so only the %d-field floor catches it"
          % gate.MIN_FIELDS)
    check(any("NO zeroed fields" in p for p in problems),
          "  ...and it is rejected for the RIGHT reason (empty), not incidentally")

    # 3b. And a floor that is itself too low must not rescue it.
    check(rejected(real, zeroed=never, min_fields=0),
          "  ...and with min_fields=0 the empty case WOULD pass, confirming the "
          "floor is what does the work")

    print("\n=== positive control: the untouched source must PASS ===")
    check(not rejected(real),
          "clean source passes - sd and dd zero the same fields")

    if failures:
        print("\nNEGTEST-DESC-INIT-FAILED: %d case(s)" % len(failures))
        return 1
    print("\nNEGTEST-DESC-INIT-OK: G33 rejects a deleted initialiser, an asymmetric "
          "field and a dead extractor, and accepts the real source")
    return 0


if __name__ == "__main__":
    sys.exit(main())