#!/usr/bin/env python3
"""Fail the build when a function's stack frame would need __chkstk.

Why this exists
---------------
WPatch is freestanding: no CRT, so no __chkstk. clang emits `call __chkstk`
as soon as ONE function's stack frame crosses 4096 bytes, and nothing warns -
the compiler is right, the image simply has no such symbol. The failure then
surfaces at link time as

    lld-link: error: undefined symbol: __chkstk
    >>> referenced by build/selftest.obj:(int __cdecl wp_selftest_run(int *))

which names an intrinsic and an object, not the function or the line that grew.
On 2026-09-14 that cost a manual objdump of `wp_selftest_run` to find the real
number (`mov eax,0x1018` = 4120 bytes, 24 over the limit) and the real cause
(the static test helpers were inlined into the runner and their frames summed).

This check names the function before the linker has to.

HOW IT READS THE OBJECT - and why the parsers are written for COFF specifically
-------------------------------------------------------------------------------
`llvm-readobj` prints COFF relocations in a COMPACT one-line form inside a
section block:

    Relocations [
      Section (1) .text {
        0x6 IMAGE_REL_AMD64_REL32 __chkstk (16)
      }
    ]

and symbols as `Symbol { Name: / Value: / Section: .text (1) }` blocks whose
Value is DECIMAL. The first version of this tool assumed the ELF-style
`Relocation { Offset: / Symbol: }` block form and therefore matched nothing -
it reported FRAMES-OK on an object that plainly referenced __chkstk. That is
why the negative control exists: a checker for an invisible failure class that
silently checks nothing is worse than no checker, because it retires the
question. `tools/check_frames_control.sh` builds an object that DOES need the
probe and fails the build if this tool calls it clean.

Usage:
    check_frames.py --obj <obj> [<obj> ...]

Prints FRAMES-OK and exits 0, or names the offending function(s) and exits 1.
"""
import argparse
import re
import subprocess
import sys

READOBJ = r"C:/Program Files/LLVM/bin/llvm-readobj.exe"
CHKSTK = "__chkstk"
LIMIT = 4096


def readobj(args, path):
    try:
        out = subprocess.run([READOBJ] + args + [path],
                             capture_output=True, text=True, timeout=180)
    except (OSError, subprocess.SubprocessError) as exc:
        print(f"FRAMES-FAILED: llvm-readobj could not read {path}: {exc}")
        sys.exit(1)
    if out.returncode != 0:
        print(f"FRAMES-FAILED: llvm-readobj exited {out.returncode} for {path}\n{out.stderr}")
        sys.exit(1)
    return out.stdout


RE_SYM_OPEN = re.compile(r"^\s*Symbol \{")
RE_SYM_SEC = re.compile(r"^\s*Section:\s+(\S+)\s+\((\d+)\)")
RE_SEC_OPEN = re.compile(r"^\s*Section \((\d+)\)\s+(\S+)\s*\{")
# "0x6 IMAGE_REL_AMD64_REL32 __chkstk (16)"
RE_RELOC = re.compile(r"^\s*(0x[0-9A-Fa-f]+)\s+(\S+)\s+(\S+?)(?:\s+\(\d+\))?\s*$")


def _int(s):
    s = s.strip()
    return int(s, 16) if s.lower().startswith("0x") else int(s)


def parse_symbols(path):
    """[(section_index, name, value, size)] - functions only, section symbols skipped."""
    out = readobj(["--symbols"], path)
    syms = []
    cur = None
    for line in out.splitlines():
        if RE_SYM_OPEN.match(line):
            cur = {"name": None, "value": 0, "size": 0, "sec": None}
            continue
        if cur is None:
            continue
        m = re.match(r"^\s*Name:\s+(\S+)", line)
        if m:
            cur["name"] = m.group(1)
            continue
        m = re.match(r"^\s*Value:\s+(\S+)", line)
        if m:
            try:
                cur["value"] = _int(m.group(1))
            except ValueError:
                pass
            continue
        m = re.match(r"^\s*Size:\s+(\S+)", line)
        if m:
            try:
                cur["size"] = _int(m.group(1))
            except ValueError:
                pass
            continue
        m = RE_SYM_SEC.match(line)
        if m:
            cur["sec"] = int(m.group(2))
            syms.append(cur)
            cur = None
            continue
    # A function symbol is mangled ('?') or C ('_'/letter); a section symbol is
    # named after its section. Filtering here keeps the "nearest symbol" fallback
    # from selecting `.text` for everything.
    return [s for s in syms
            if s["sec"] is not None and s["name"]
            and not s["name"].startswith(".")
            and s["name"] not in ("@feat.00",)]


def chkstk_refs(path):
    """[(section_index, offset)] for every relocation naming __chkstk."""
    out = readobj(["--relocations"], path)
    refs = []
    sec = None
    for line in out.splitlines():
        m = RE_SEC_OPEN.match(line)
        if m:
            sec = int(m.group(1))
            continue
        if line.strip() == "]":
            sec = None
            continue
        m = RE_RELOC.match(line)
        if m and sec is not None:
            off, _typ, sym = int(m.group(1), 16), m.group(2), m.group(3)
            if sym == CHKSTK:
                refs.append((sec, off))
    return refs


def owner(syms, sec, off):
    """Name of the function in `sec` that contains `off`."""
    sized = [s for s in syms if s["sec"] == sec and s["size"] > 0
             and s["value"] <= off < s["value"] + s["size"]]
    if sized:
        return min(sized, key=lambda s: s["size"])["name"]
    # No size information: the nearest preceding symbol in the same section.
    before = [s for s in syms if s["sec"] == sec and s["value"] <= off]
    if before:
        return max(before, key=lambda s: s["value"])["name"]
    return "<no symbol in that section covers this offset>"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--obj", nargs="+", required=True)
    args = ap.parse_args()

    bad = []
    for obj in args.obj:
        refs = chkstk_refs(obj)
        if not refs:
            continue
        syms = parse_symbols(obj)
        for sec, off in refs:
            bad.append((obj, sec, off, owner(syms, sec, off)))

    print(f"frames: {len(args.obj)} object(s) scanned, frame limit {LIMIT} bytes")

    if not bad:
        print(f"FRAMES-OK: no function needs the stack probe (no object references "
              f"{CHKSTK} - every frame is under {LIMIT} bytes)")
        return 0

    names = sorted({f for _, _, _, f in bad})
    print(f"FRAMES-FAILED: {len(bad)} reference(s) to {CHKSTK} - a stack frame crossed "
          f"{LIMIT} bytes and this image has no {CHKSTK}:")
    for name in names:
        where = [f"section {s} +0x{o:x} in {obj}" for obj, s, o, f in bad if f == name]
        print(f"FRAMES-FAILED:   {name}   ({'; '.join(where)})")
    print("FRAMES-FAILED: split the function, or move large locals to file scope, or "
          "keep an inlined-away helper in its own frame (see WP_NOINLINE in "
          "src/selftest.cpp for the worked example). Do not raise the limit.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
