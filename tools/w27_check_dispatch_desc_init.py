#!/usr/bin/env python3
"""WPatch - the two foreign-filled RESOURCE_DESC structs must be zeroed alike.

WHY THIS EXISTS
    `wp_gfx_dispatch` fills two `D3D12_RESOURCE_DESC` locals - `sd` from the source
    resource and `dd` from the destination - by calling the resource's own GetDesc,
    which is a FOREIGN function pointer. Both are pre-zeroed first, and that
    pre-zeroing is the entire defence: if the foreign implementation declines to
    write a field, this module reads back whatever the stack held, and feeds it
    straight into a view description. `dd.Dimension` in particular reaches
    `gfx_uav_dim` and decides the UAV's view dimension.

    That defence is silently asymmetric by nature, because the two blocks are
    separate statements a few lines apart and nothing in the compiler relates them.
    And it has already failed once, in this file, in the worst possible way: an edit
    that inserted the `dst_getdesc` guard replaced the line
    `dd.SampleDesc.Count = 0; ... dd.Layout = 0; dd.Flags = 0;` instead of
    inserting before it, deleting four initialisers. `sd` kept all ten. Nothing
    failed, the build was green, and the shipped artifact would have handed four
    uninitialised fields to a foreign call.

    So this is checked mechanically rather than remembered.

WHAT IT ASSERTS
    The set of fields zeroed on `sd` equals the set zeroed on `dd`, and neither is
    empty nor below ten fields. It does not attempt to prove the pre-zeroing is
    complete against the real SDK struct - that would need the D3D12 headers and
    would rot on every SDK update. It asserts the weaker and actually-observed
    invariant: the two halves stay in step with each other, and the extractor is
    still extracting something.

    G33b (`negtest_w27_dispatch_desc_init.py`) proves this gate can fail, including
    the way it could most easily false-green: a regression in ZEROED that made both
    sides extract the same wrong - or the same empty - set.

USAGE
    python tools/w27_check_dispatch_desc_init.py
"""
from __future__ import annotations

import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src", "d3d12", "d3d12.cpp")

# The two locals this gate cares about, named as they are declared.
WANTED = ("sd", "dd")

# Dimension, _pad0, Alignment, Width, Height, DepthOrArraySize, MipLevels, Format,
# SampleDesc.Count, SampleDesc.Quality, Layout, Flags -> ten distinct top-level names
# once flattened, which is what the two blocks actually zero.
MIN_FIELDS = 10

ZEROED = re.compile(r"\b([A-Za-z_]\w*)\.([A-Za-z_]\w*)\s*=\s*0\s*;")


def problems_for(text, zeroed=ZEROED, min_fields=MIN_FIELDS):
    """The invariant, as data. Returns a list of human-readable problems.

    Split out of main() so tools/negtest_w27_dispatch_desc_init.py can exercise it
    directly on planted text rather than only through the file on disk - and so a
    regression in ZEROED itself can be simulated by passing a different pattern,
    which is the one way this gate could false-green.
    """
    seen = {}
    for var, field in zeroed.findall(text):
        if var in WANTED:
            seen.setdefault(var, set()).add(field)

    out = []
    for var in WANTED:
        got = seen.get(var, set())
        if not got:
            out.append("%s has NO zeroed fields at all - the pre-zeroing is gone "
                       "entirely, not merely incomplete" % var)
        elif len(got) < min_fields:
            out.append("%s zeroes only %d fields, expected at least %d"
                       % (var, len(got), min_fields))

    a, b = (seen.get(v, set()) for v in WANTED)
    if a != b:
        out.append(
            "the two are ASYMMETRIC: %s zeroes %s that %s does not, and %s zeroes "
            "%s that %s does not. A foreign GetDesc that writes only part of the "
            "struct leaves the other half reading uninitialised."
            % (WANTED[0], sorted(a - b) or "nothing", WANTED[1],
               WANTED[1], sorted(b - a) or "nothing", WANTED[0]))
    return out


def main() -> int:
    if not os.path.isfile(SRC):
        print("FAIL: missing %s" % SRC)
        return 2
    text = open(SRC, encoding="utf-8").read()

    seen = {}
    for var, field in ZEROED.findall(text):
        if var in WANTED:
            seen.setdefault(var, set()).add(field)
    for var in WANTED:
        print("  %-3s zeroed fields: %2d  %s"
              % (var, len(seen.get(var, set())), sorted(seen.get(var, set()))))

    problems = problems_for(text)
    if problems:
        print("\nDESC-INIT-FAILED:")
        for p in problems:
            print("  %s" % p)
        return 1
    print("\nDESC-INIT-OK: sd and dd zero the same %d fields, so a foreign GetDesc "
          "that writes only part of the struct cannot leave one half uninitialised"
          % len(seen.get(WANTED[0], set())))
    return 0


if __name__ == "__main__":
    sys.exit(main())