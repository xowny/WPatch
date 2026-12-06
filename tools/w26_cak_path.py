#!/usr/bin/env python3
"""Follow the cak open path from the functions B1 already mapped.

'FDIR' appears zero times in the executable, so the container magic is not
compared as a string literal and the decoder cannot be found by its magic. The
known entry points from the B1 work are the way in:

    FUN_140238920 -> FUN_140282bc0 -> FUN_140281df0   (per file)

This disassembles them and reports the operations that a decoder would use:
xors, shifts and rotates, plus any file reads and the constants they pass. It also
looks for 'bakedfile' / '.cak' strings, whose xrefs land on the same path.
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


def off_of_va(va):
    rva = va - base
    for n, va0, praw, sz in secs:
        if va0 <= rva < va0 + sz:
            return praw + (rva - va0)
    return None


print("### string leads on the cak path")
for kw in (b"bakedfile", b".cak", b"cak", b"FDIR", b"RIDF", b"TOC", b"toc"):
    hits = []
    i = 0
    while True:
        i = whole.find(kw, i)
        if i < 0:
            break
        hits.append(i)
        i += 1
        if len(hits) > 12:
            break
    if hits:
        print("  %-12r x%d (first 6 offsets: %s)" % (kw, len(hits), ", ".join("0x%x" % h for h in hits[:6])))
        for h in hits[:3]:
            ctx = whole[max(0, h - 40):h + 48]
            print("      %s" % "".join(chr(c) if 32 <= c < 127 else "." for c in ctx))
    else:
        print("  %-12r none" % kw)

print("\n### disassembly of the mapped cak path")
FUNCS = [0x140238920, 0x140282bc0, 0x140281df0, 0x140239470, 0x140238fe0]
for va in FUNCS:
    o = off_of_va(va)
    if o is None:
        print("\n0x%x : not mapped" % va)
        continue
    print("\n0x%x :" % va)
    n = 0
    interesting = []
    for insn in md.disasm(whole[o:o + 400], va):
        print("   0x%x  %-28s %s %s" % (insn.address, insn.bytes.hex(), insn.mnemonic, insn.op_str))
        if insn.mnemonic in ("xor", "rol", "ror", "shl", "shr", "sub", "add", "not", "imul") \
           or insn.mnemonic.startswith("cmov"):
            interesting.append("%s %s" % (insn.mnemonic, insn.op_str))
        n += 1
        if n >= 26:
            break
    print("   arithmetic/xor-ish in first %d: %d  %s" % (n, len(interesting), interesting[:5]))
