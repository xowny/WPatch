#!/usr/bin/env python3
"""Characterise the two helpers the FDIR loader calls, to test section 10's claim.

Section 10 states that the loader zeroes bytes 8..0x58 of the header, inferred from
`call 0x140299280` receiving (buf+8, 0x50, 0, id, 0, 0, 0). That inference is worth
checking rather than trusting: a call with a destination and a size can equally be a
copy, a registration, or a region-fill with a different fill value.

Also disassembles 0x1402996e0, the post-read call, to see what it does with the
header buffer.
"""
import os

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


for va, label in ((0x140299280, "called with (buf+8, 0x50, 0, id, 0, 0, 0)"),
                  (0x1402996E0, "called right after the 0x58-byte read")):
    print("=" * 92)
    print("0x%x   %s" % (va, label))
    o = off_of_va(va)
    if o is None:
        print("  not mapped")
        continue
    n = 0
    for insn in md.disasm(whole[o:o + 400], va):
        print("   0x%x  %-28s %s %s" % (insn.address, insn.bytes.hex(), insn.mnemonic, insn.op_str))
        n += 1
        if n >= 46 or insn.mnemonic == "ret":
            break
    if n >= 46:
        print("    ...")
