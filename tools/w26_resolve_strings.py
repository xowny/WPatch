#!/usr/bin/env python3
"""Resolve every string the FDIR loader references, including the path format.

0x1402996e0 walks a string splitting on 0x2f ('/') and 0x5c ('\'), then reads
header+4 and header+5 - the version bytes - and passes them into a call with a
format string loaded from `lea rdx, [rip + 0x2ae6941]`. If that is a path
template, it says how the loader names the thing it looks for next, which is
plausibly where the TOC lives.

This resolves those RIP-relative data references to addresses and prints the
strings sitting at them.
"""
import os
import struct

import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_64

PATH = r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"
pe = pefile.PE(PATH, fast_load=True)
base = pe.OPTIONAL_HEADER.ImageBase
size = os.path.getsize(PATH)
secs = [(s.Name.rstrip(b"\x00").decode("ascii", "replace"), s.VirtualAddress,
         s.PointerToRawData, max(s.Misc_VirtualSize, s.SizeOfRawData)) for s in pe.sections]
with open(PATH, "rb") as f:
    whole = f.read()
md = Cs(CS_ARCH_X86, CS_MODE_64)
md.detail = False


def off_of_va(va):
    rva = va - base
    for n, va0, praw, sz in secs:
        if va0 <= rva < va0 + sz:
            return praw + (rva - va0)
    return None


def read_cstr(va, n=96):
    o = off_of_va(va)
    if o is None:
        return None
    chunk = whole[o:o + n]
    if b"\x00" in chunk:
        chunk = chunk.split(b"\x00")[0]
    return chunk


REGIONS = [
    (0x1402996E0, 0x1402997B0, "path builder (reads header+4/+5)"),
    (0x140281DF0, 0x140281F30, "FDIR loader prologue"),
]

print("### RIP-relative data references, resolved\n")
for start, end, label in REGIONS:
    o = off_of_va(start)
    print("--- %s  (0x%x .. 0x%x) ---" % (label, start, end))
    for insn in md.disasm(whole[o:o + 0x500], start):
        if insn.address > end:
            break
        if "rip +" not in insn.op_str and "rip -" not in insn.op_str:
            continue
        tgt = None
        try:
            tgt = insn.address + insn.size + int(insn.op_str.split("rip ")[1].split("]")[0]
                                                .replace("+", "").replace("-", "").strip(), 16)
            if "-" in insn.op_str.split("rip ")[1].split("]")[0]:
                tgt = insn.address + insn.size - int(
                    insn.op_str.split("rip ")[1].split("]")[0].split("-")[1].strip(), 16)
        except Exception:
            continue
        if tgt is None:
            continue
        s = read_cstr(tgt)
        shown = ""
        if s and len(s) >= 3 and all(32 <= c < 127 for c in s):
            shown = "   STRING %r" % s.decode()
        print("   0x%x  %-24s %s %s\n              -> VA 0x%x%s"
              % (insn.address, insn.bytes.hex(), insn.mnemonic, insn.op_str, tgt, shown))
    print()

print("### the known TOC name strings, for reference")
for name in (b"TOC_A.bin", b"TOC_B.bin"):
    i = whole.find(name)
    while i >= 0:
        va, sec = None, None
        for n2, va0, praw, sz in secs:
            if praw <= i < praw + sz:
                va, sec = base + va0 + (i - praw), n2
        print("   %-10s file 0x%-9x VA 0x%-11x %s" % (name.decode(), i, va or 0, sec))
        i = whole.find(name, i + 1)
