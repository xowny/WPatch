#!/usr/bin/env python
"""WPatch - assert no vtable index is hand-typed in the D3D12 module.

WHY THIS CHECK IS WORTH A BUILD STEP

    The D3D12 module interposes by swapping entries in live COM vtables. Every
    index it uses has to come from the generated header, because a wrong index
    does not fail an assertion - it overwrites an unrelated method pointer in a
    vtable the game is already calling, and the game crashes on the next call to
    it. That failure is silent at build time and fatal at runtime.

    The generator (tools/w27_vtable_index.py) is what makes the numbers correct
    in the first place. This check is what keeps them from being bypassed later:
    a vtable read written as `(*vt)[7]` compiles, passes every test, and is
    wrong.

THE NEGTEST THAT SHAPED THIS FILE

    The first version matched only `vtbl[N]`. A negtest planting
    `((void**)vtbl)[7]` into the module sailed through it: NO-HAND-TYPED-INDEX,
    exit 0, the gate reporting coverage it did not have. A gate that cannot fail
    is worse than no gate, so the rule now covers every form that reaches a
    slot, and the negtest is re-run until the planted literal is caught:

      1. VTABLE_NAME_RE - a subscript on a name that says "vtable".
      2. CASTED_RE      - a subscript on a parenthesised cast result. Anchoring
                          on the CLOSING PAREN rather than on `(*x)` is what
                          catches the double-pointer form the first version
                          missed.
      3. STAR_DEREF_RE  - the direct `(*ptr)[N]` idiom, spelled out because it
                          is the most common way to write it.

WHAT IS DELIBERATELY NOT FLAGGED

    `arr[0]`, `struct.field[i]`, `descriptor[3]`. Those are 75 occurrences
    across these four files and every one is a genuine array or struct access.
    A rule that flagged them would produce noise the reader learns to skip,
    which is precisely how a gate stops being read - so the rule is narrow and
    a real finding is a real hazard.

USAGE

    python tools/w27_check_generated.py
"""
from __future__ import annotations

import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

TARGETS = [
    "src/d3d12/d3d12.cpp",
    "src/d3d12/d3d12_selftest.cpp",
    "src/d3d12/d3d12.h",
    "src/patches/gfx.cpp",
]

VTABLE_NAME_RE = re.compile(r"\b(\w*(?:vtbl|vtable|__vt)\w*)\s*\[\s*([^\]]+)\s*\]", re.I)
CASTED_RE = re.compile(r"\)\s*([A-Za-z_]\w*)\s*\[\s*([^\]]+)\s*\]")
STAR_DEREF_RE = re.compile(r"\(\s*\*\s*\w+\s*\)\s*\[\s*([^\]]+)\s*\]")
# CASTED_RE REQUIRES A POINTER CAST. `(void**)obj)[7]` is a vtable read;
# `(u16)p[0]` is a byte read in gfx_rd16 and appears in this module three times
# legitimately. The discriminator is the cast TARGET: a vtable is reached through
# a pointer-to-pointer, an integer or byte cast is not. Flagging the latter
# would be 7 false positives on clean source, and a gate that cries wolf on a
# good build is a gate people stop reading.
CASTED_RE = re.compile(r"\(\s*[A-Za-z_]\w*\s*\*\s*\*[\s\*]*\)\s*([A-Za-z_]\w*)\s*\)?\s*\[\s*([^\]]+)\s*\]")
# A bare integer, optionally negated, with an optional u/U/L suffix. Anything
# else in a subscript - a WP_IDX_ macro, a named constant, a loop variable - is
# fine and is not a finding.
BARE_INT_RE = re.compile(r"^-?\s*\d+\s*[uUlL]*$")


def strip_noncode(text: str) -> str:
    """Remove comments and string literals so prose cannot trip the rule."""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r'"(?:[^"\\]|\\.)*"', '""', text)
    text = re.sub(r"'(?:[^'\\]|\\.)*'", "''", text)
    return text


def check_file(path: str, findings: list) -> None:
    full = os.path.join(ROOT, path)
    if not os.path.isfile(full):
        findings.append(f"{path}: missing")
        return

    code = strip_noncode(open(full, "r", encoding="utf-8", errors="replace").read())

    for lineno, line in enumerate(code.splitlines(), 1):
        # Overlapping matches are fine; a line can carry more than one form and
        # every distinct site is worth naming.
        for rx, label in (
            (VTABLE_NAME_RE, "vtable-named subscript"),
            (CASTED_RE, "cast-pointer subscript"),
            (STAR_DEREF_RE, "deref subscript"),
        ):
            for m in rx.finditer(line):
                expr = m.group(m.lastindex).strip()
                if not BARE_INT_RE.match(expr):
                    continue
                findings.append(
                    f"{path}:{lineno}: {label} is a hand-typed literal ({expr}) "
                    f"- use a WP_IDX_* macro"
                )


def main() -> int:
    findings: list = []
    for t in TARGETS:
        check_file(t, findings)

    # The generated header must exist: if it does not, every WP_IDX_* in the
    # module is undefined and the compile will say so, but naming it here makes
    # the cause obvious instead of leaving it to the first error message.
    gen = os.path.join(ROOT, "src/generated/w27_vtable_index.h")
    if not os.path.isfile(gen):
        findings.append("src/generated/w27_vtable_index.h: missing")
    else:
        gtext = open(gen, "r", encoding="utf-8").read()
        emitted = re.findall(r"^#define\s+(WP_IDX_\w+)\s+(\d+)\s*$", gtext, re.M)
        if not emitted:
            findings.append("w27_vtable_index.h declares no WP_IDX_* at all")
        for name, val in emitted:
            print(f"  {name} = {val}")

    if findings:
        for f in findings:
            print(f"FAIL {f}")
        return 1
    print("NO-HAND-TYPED-INDEX")
    return 0


if __name__ == "__main__":
    sys.exit(main())