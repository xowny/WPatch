#!/usr/bin/env python
"""Reject `((void***)obj)[N]` - a vtable subscript that reads the OBJECT.

WHY THIS EXISTS
---------------
Sixteen sites in src/d3d12/d3d12.cpp read a COM vtable with the spelling

    ((void***)obj)[N]          WRONG - subscripts the object
    (*(void***)obj)[N]         RIGHT - dereferences to the vtable, then subscripts

In C, `((void***)obj)[N]` is `*(void**)(obj + N*sizeof(void*))` - it reads the
(N+1)-th pointer-sized word OF THE OBJECT. A COM object stores its vtable
POINTER at word 0; the vtable's entries live at `*(void***)obj + k`, which is a
different address entirely. So the wrong spelling returns whatever field happens
to sit at that offset in a driver-owned object, and hands it onward as if it
were a function pointer.

WHAT IT COST. On the live census path (src/d3d12/d3d12.cpp:1301) this made the
census silently unable to describe ANY resource through GetDesc: every lookup
missed, the guard refused the non-code pointer, and the refusal was logged with
a diagnostic blaming the DRIVER for holding a bad pointer. That produced the
614,607-refusal log (analysis/boots/WPatch-20261001-123138.log) and a long-
running hypothesis that the pointer handed to the census "is not an
ID3D12Resource at all". It is this subscript. The guard contained it, so nothing
crashed - which is exactly why 407 selftests stayed green: a check asserting
`wp_gfx_slot_ptr_ok(slot) == FALSE` passes on the buggy line too, because the
guard refuses either way.

The other fifteen sites are the same defect in wp_gfx_dispatch, dormant only
while dispatch is unfired - and dispatch is what the GTAO/SSS pass needs.

WHY A LINT AND NOT A RUNTIME TEST. A selftest can prove one site is right; it
cannot stop the seventeenth from being written. This rejects the spelling
anywhere in the module, which is the failure mode that actually recurred - the
correct form was already present at gfx_patch_slot while sixteen others beside
it were wrong.

COMMENTS AND STRING LITERALS ARE STRIPPED FIRST, and that is not a nicety. The
census summary at d3d12.cpp:3313 has to be able to NAME this bug in the text it
prints, because that line is what the next reader consults to tell "the fix
worked" from "a new fault appeared". A literal is data, not code. A lint that
cannot quote its own subject gets deleted rather than obeyed - and the first
version of this file proved exactly that, failing on the summary line that was
written to explain it.

THE CHECK
---------
Scans the module for the wrong spelling and fails loudly, naming every line.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TARGETS = ["src/d3d12/d3d12.cpp", "src/d3d12/d3d12.h"]

# `((void***)expr)[` - a subscript applied to the CAST rather than to the
# dereference. The object expression allows `->`, `.` and a trailing `[0]`,
# because all three occur at real sites (d->src[0], g_rt.heap_srv).
WRONG = re.compile(r"\(\(void\*\*\*\)"
                   r"[A-Za-z_][A-Za-z0-9_]*(?:(?:->|\.)[A-Za-z_][A-Za-z0-9_]*)*"
                   r"(?:\[\d+\])?\)\s*\[")

# The correct form, for the count the summary reports.
RIGHT = re.compile(r"\(\*\(void\*\*\*\)")


def strip_noncode(text):
    """Blank out // comments, /* */ comments, and string/char literals.

    Newlines are preserved in every case so a reported line number still points
    at the line a reader sees in the file.

    Escapes are handled so a backslash-quote does not end the literal early,
    which would leave the tail of the string looking like code.
    """
    out = []
    i = 0
    n = len(text)

    def blank(chunk):
        return "".join(ch if ch == "\n" else " " for ch in chunk)

    while i < n:
        two = text[i:i + 2]
        if two == "//":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(blank(text[i:j]))
            i = j
        elif two == "/*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(blank(text[i:j]))
            i = j
        elif text[i] in "\"'":
            quote = text[i]
            j = i + 1
            while j < n and text[j] != quote:
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)          # include the closing quote if present
            out.append(blank(text[i:j]))
            i = j
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def main() -> int:
    bad = []
    right_total = 0
    for rel in TARGETS:
        path = os.path.join(ROOT, rel)
        if not os.path.isfile(path):
            print("VTBL-SUBSCRIPT-FAILED: missing %s" % rel)
            return 2
        raw = open(path, encoding="utf-8").read()
        code = strip_noncode(raw)
        right_total += len(RIGHT.findall(code))
        for lineno, line in enumerate(code.split("\n"), 1):
            if WRONG.search(line):
                bad.append("%s:%d: %s" % (rel, lineno, line.strip()))

    if bad:
        print("VTBL-SUBSCRIPT-FAILED: %d site(s) subscript the OBJECT instead of "
              "the VTABLE." % len(bad))
        print("")
        print("  ((void***)obj)[N]  reads word N of the object.")
        print("  (*(void***)obj)[N] reads entry N of the vtable.")
        print("  The object holds a POINTER to its vtable at word 0; the entries")
        print("  are somewhere else entirely. A pointer read this way is not a")
        print("  function pointer, and the slot guard will refuse it - which looks")
        print("  like a driver fault and is not one.")
        print("")
        for b in bad:
            print("  " + b)
        print("")
        print("  The correct form is already in use at gfx_patch_slot, which")
        print("  reads `void** vt = *(void***)obj;` and then indexes `vt`.")
        print("  Naming this spelling in a comment or a log string is fine - both")
        print("  are stripped before matching.")
        return 1

    print("VTBL-SUBSCRIPT-OK: no object-subscripted vtable read; %d correct "
          "(*(void***)obj)[N] site(s)." % right_total)
    return 0


if __name__ == "__main__":
    sys.exit(main())
