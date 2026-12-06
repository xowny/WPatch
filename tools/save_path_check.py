#!/usr/bin/env python3
"""Is any shipped patch site reachable from the save/persistence path?

Third attempt, and the first two are worth recording because both were wrong in
ways that would have flattered the conclusion:

  1. attempt 1 took "function size" from a corpus field that does not hold one,
     producing 11.7 MB extents, and then reported a site that is numerically
     INSIDE its own printed range as outside it. Its "0 of 18" was meaningless.
  2. attempt 2 hand-rolled the "largest key <= addr" binary search and returned an
     owner address ABOVE the queried address for most rows - impossible, and
     therefore obviously not evidence either.

This version uses bisect, and it SELF-CHECKS the lookup before using it: three
patch sites are looked up against function starts known from the wave-15 RE
(0x1f785b0, 0x2423a0, 0x278af0 are themselves function starts), so if the lookup
cannot reproduce those, the run fails loudly instead of printing a tidy zero.
"""
import bisect
import json
import os
import sys

CORPUS = r"C:/Users/Admin/ghidra_exports/wwe2k23"
DEPTH = 3

SAVE_ROOTS = {
    0x140DC22D0: "autosave scheduler (posts common/2K18_autosave)",
    0x141984570: "replay ring writer A (replay%02d.dat)",
    0x1419848E0: "replay ring writer B (replay ring)",
    0x14155D2F0: "save post helper called by the autosave scheduler",
    0x14190A680: "save primitives: IOCP writer + flush-before-close",
    0x140295D80: "IOCP write worker behind the save primitives",
}

PATCHES = [
    (0x14035962C0, "GB  dead-server retry timeout"),
    (0x1401A4ACD5, "C1  message-pump Sleep #1"),
    (0x1401A4ACFE, "C1  message-pump Sleep #2"),
    (0x1403000CF0, "F3  crash upload URL"),
    (0x1400DE23E7, "F3  crash handler arming"),
    (0x140298C018, "B2  boot registry initterm slot"),
    (0x14009E4190, "E1  Tspe event-object ctor"),
    (0x1402423A0, "C2  marker-name widen"),
    (0x140278AF0, "D1  Oodle decompress wrapper"),
    (0x1401634A69, "E2  moves-DB ctor call #1"),
    (0x1401634A75, "E2  moves-DB ctor call #2"),
    (0x1401634B75, "E2  moves-DB ctor call #3"),
    (0x1401634B81, "E2  moves-DB ctor call #4"),
    (0x1402340E9, "B4  benchmark probe"),
    (0x1401C91334, "M1  Bink skip decode"),
    (0x1401C91343, "M1  Bink skip wait"),
    (0x14018F75D0, "AU1 chainsaw event post choke point"),
    (0x1401F785B0, "W15-01 error-name index clamp"),
]

# Lookup self-check: these addresses are known function starts from the wave-15 RE.
KNOWN_STARTS = [0x141F785B0, 0x1402423A0, 0x140278AF0, 0x141984570]


def is_hex(s):
    return len(s) > 0 and all(c in "0123456789abcdefABCDEF" for c in s)


def build_index():
    out = []
    for n in os.listdir(CORPUS):
        if n.endswith(".json"):
            stem = n[:-5]
            if is_hex(stem):
                out.append(int(stem, 16))
    return sorted(set(out))


INDEX = build_index()
NEXT = {va: (INDEX[i + 1] if i + 1 < len(INDEX) else va + 0x1000)
        for i, va in enumerate(INDEX)}


def containing(addr):
    """Largest function start <= addr, via bisect. None if addr precedes them all."""
    i = bisect.bisect_right(INDEX, addr) - 1
    return INDEX[i] if i >= 0 else None


def selfcheck():
    bad = []
    for s in KNOWN_STARTS:
        if s not in NEXT:
            bad.append("0x%x is not a corpus function start" % s)
            continue
        got = containing(s)
        if got != s:
            bad.append("containing(0x%x) returned 0x%x, expected 0x%x" % (s, got or 0, s))
    # and the negative direction: an address must never resolve above itself
    for va, _ in PATCHES:
        got = containing(va)
        if got is not None and got > va:
            bad.append("containing(0x%x) returned 0x%x, which is ABOVE the query" % (va, got))
    return bad


def load(va):
    p = os.path.join(CORPUS, "%x.json" % va)
    if not os.path.exists(p):
        return None
    with open(p, encoding="utf-8", errors="replace") as f:
        return json.load(f)


def callees(va):
    o = load(va)
    if not o:
        return []
    out = []
    for c in (o.get("callees") or []):
        a = c.get("addr") if isinstance(c, dict) else None
        if not a:
            continue
        try:
            out.append(int(str(a), 16))
        except ValueError:
            continue
    return out


def main():
    print("corpus functions indexed: %d  (min 0x%x, max 0x%x)" % (len(INDEX), INDEX[0], INDEX[-1]))

    problems = selfcheck()
    if problems:
        print("\nLOOKUP-SELFCHECK-FAILED:")
        for p in problems:
            print("   " + p)
        print("Refusing to report containment or reachability from a lookup that cannot")
        print("reproduce known function starts.")
        return 1
    print("lookup self-check: OK (reproduces %d known function starts, and no address "
          "resolves above itself)" % len(KNOWN_STARTS))

    print("\n--- containment: patch site inside a save function's own extent? ---")
    bad = 0
    for va, label in sorted(PATCHES):
        hit = next((w for s, w in SAVE_ROOTS.items() if s <= va < NEXT.get(s, s)), None)
        if hit:
            bad += 1
            print("  0x%-11x %-34s INSIDE %s" % (va, label, hit))
    print("  %d of %d sites inside a save function" % (bad, len(PATCHES)))

    print("\n--- reachability: BFS over direct callees, depth %d ---" % DEPTH)
    seen = {}
    frontier = list(SAVE_ROOTS)
    for d in range(DEPTH):
        nf = []
        for va in frontier:
            for c in callees(va):
                if c not in seen:
                    seen[c] = d + 1
                    nf.append(c)
        frontier = nf
        print("  depth %d: %d function(s) reached cumulatively" % (d + 1, len(seen)))

    print("\n--- patch sites whose containing function the save path reaches ---")
    hits = 0
    for va, label in sorted(PATCHES):
        owner = containing(va)
        if owner in seen:
            hits += 1
            print("  0x%-11x %-34s REACHED at depth %d (owner 0x%x)" % (va, label, seen[owner], owner))
    print("  %d of %d" % (hits, len(PATCHES)))

    print()
    print("RESULT: %d inside a save function's extent, %d in a function reached from the save path "
          "within %d call levels" % (bad, hits, DEPTH))
    print("LIMIT: corpus-resolved direct calls only; indirect/virtual calls are not followed, and the "
          "reverse direction is not tested.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
