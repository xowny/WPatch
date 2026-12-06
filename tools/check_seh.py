#!/usr/bin/env python3
"""Fail the build when a WP_BARRIER compiled away.

Why this exists
---------------
clang only emits an MSVC SEH handler when the __try body contains a CALL. A body
made of pure loads and stores produces no handler, no .pdata entry and no scope
table, and nothing warns about it. Measured on this toolchain:

    __try { sink = *(volatile int*)1; }   ->  no handler
    __try { sink = *(volatile int*)p; }   ->  no handler
    __try { sink = opaque_call(); }       ->  Handler: __C_specific_handler

A barrier that compiles away is the worst outcome available, because the source
still reads as protected. The runtime probe in selftest.cpp proves the mechanism
works end to end; this check proves that every barrier in the sources actually
became one, which the probe alone cannot say.

The count is exact because of a style rule: one barrier per function, and
barrier-bearing functions are never inlined. Break that rule and this check
fails, which is intended - it is cheaper than the crash it prevents.

Usage:
    check_seh.py --obj <obj> [<obj> ...] --src <cpp> [<cpp> ...]

Prints SEH-OK and exits 0, or explains the mismatch and exits 1.
"""
import argparse
import re
import subprocess
import sys

READOBJ = r"C:/Program Files/LLVM/bin/llvm-readobj.exe"

BARRIER = "WP_BARRIER_BEGIN"
HANDLER = "__C_specific_handler"


def count_barriers(paths):
    """Occurrences of the barrier macro in the given sources."""
    total = 0
    per_file = {}
    for p in paths:
        try:
            text = open(p, "r", encoding="utf-8", errors="replace").read()
        except OSError as exc:
            print(f"SEH-FAILED: cannot read {p}: {exc}")
            sys.exit(1)
        n = len(re.findall(r"\b" + BARRIER + r"\b", text))
        if n:
            per_file[p] = n
        total += n
    return total, per_file


def handlers_in(path):
    """Functions in one object that carry an exception handler, with their names."""
    try:
        out = subprocess.run([READOBJ, "--unwind", path],
                             capture_output=True, text=True, timeout=120)
    except (OSError, subprocess.SubprocessError) as exc:
        print(f"SEH-FAILED: llvm-readobj could not read {path}: {exc}")
        sys.exit(1)
    if out.returncode != 0:
        print(f"SEH-FAILED: llvm-readobj exited {out.returncode} for {path}")
        sys.exit(1)

    found = []
    current = None
    for line in out.stdout.splitlines():
        s = line.strip()
        m = re.match(r"StartAddress:\s+(\S+)", s)
        if m:
            current = m.group(1)
            continue
        if s.startswith("Handler:") and HANDLER in s:
            found.append(current or "<unnamed>")
    return found


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--obj", nargs="+", required=True)
    ap.add_argument("--src", nargs="+", required=True)
    args = ap.parse_args()

    want, per_file = count_barriers(args.src)
    # The plugin and the selftest host are built from the same sources, so the
    # same function turns up in two objects. Count distinct functions, not
    # occurrences, or the tally doubles and the check becomes noise.
    got = {}
    for obj in args.obj:
        for name in handlers_in(obj):
            got.setdefault(name, []).append(obj)

    print(f"seh: {want} barrier(s) in the sources:")
    for path, n in sorted(per_file.items()):
        print(f"seh:   {n:>2}  {path}")
    print(f"seh: {len(got)} function(s) carrying a handler in the objects:")
    for name in sorted(got):
        print(f"seh:       {name}")

    if want == 0:
        print("SEH-FAILED: no WP_BARRIER in the sources - the hooks would be "
              "running unprotected and this check would pass vacuously")
        return 1

    if len(got) != want:
        print(f"SEH-FAILED: {want} barrier(s) in the sources but {len(got)} "
              f"handler(s) in the objects.")
        print("SEH-FAILED: a barrier compiled away. clang drops the handler when "
              "the __try body contains no call; see the note in wpatch.h. If you "
              "added a second barrier to a function that already has one, split "
              "it - this check counts one handler per barrier on purpose.")
        return 1

    print(f"SEH-OK: all {want} barrier(s) became a real exception handler")
    return 0


if __name__ == "__main__":
    sys.exit(main())
