#!/usr/bin/env python3
"""Find the header read and its transform inside the cak open path.

FUN_140282bc0 builds `%s%02d.cak` and opens each archive. The FDIR header is 0x58
bytes and something transforms it before use. This walks the function and reports
only what points at a transform or at the header buffer:

  * calls, with their targets, so a read can be recognised;
  * constants that look like sizes (0x58, 0x50, 0x100...) or masks;
  * xor / shift / rotate / not operations, which are what an encoder is made of;
  * memory operands on stack slots, so the header buffer can be tracked.

It prints a condensed view, not every instruction, because the point is to locate
candidates to decompile by hand - not to simulate the function.
"""
import os
import re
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

TARGET = 0x140282BC0
LIMIT = 260


def off_of_va(va):
    rva = va - base
    for n, va0, praw, sz in secs:
        if va0 <= rva < va0 + sz:
            return praw + (rva - va0)
    return None


o = off_of_va(TARGET)
print("### FUN_140282bc0 from 0x%x (%d instructions shown)" % (TARGET, LIMIT))

calls = {}
transforms = []
sizes = []
stackops = []
n = 0
for insn in md.disasm(whole[o:o + 2000], TARGET):
    mn, ops = insn.mnemonic, insn.op_str
    if mn.startswith("call"):
        tgt = ops
        calls[tgt] = calls.get(tgt, 0) + 1
    if mn in ("xor", "rol", "ror", "shl", "shr", "sal", "sar", "not", "neg"):
        transforms.append("0x%x %s %s" % (insn.address, mn, ops))
    if mn in ("mov", "cmp", "add", "sub", "or", "and", "test"):
        for m in re.finditer(r"0x([0-9a-f]{2,4})\b", ops):
            v = int(m.group(1), 16)
            if v in (0x58, 0x50, 0x54, 0x60, 0x80, 0x100, 0x1000, 0x88, 0x4, 0x8, 0xc, 0x10, 0x14):
                sizes.append("0x%x %s %s" % (insn.address, mn, ops))
    if "[rsp" in ops or "[rbp" in ops:
        stackops.append("0x%x %s %s" % (insn.address, mn, ops))
    n += 1
    if n >= LIMIT:
        break

print("\ncalls in the first %d instructions:" % n)
for t, c in sorted(calls.items(), key=lambda kv: -kv[1]):
    print("   %-28s x%d" % (t, c))

print("\ntransform-shaped ops (xor/shl/shr/rol/ror/not/neg): %d" % len(transforms))
for t in transforms[:20]:
    print("   " + t)

print("\nsize-like constants: %d" % len(sizes))
for s in sizes[:20]:
    print("   " + s)

print("\nstack slots touched (first 18 of %d) - the header buffer lives in one:" % len(stackops))
for s in stackops[:18]:
    print("   " + s)
