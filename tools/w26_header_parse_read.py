#!/usr/bin/env python3
"""Read FUN_140281df0's header parsing region.

This function contains `cmp rdi, 0x58` - the header size - and reads bytes out of a
stack buffer at [rbp-0x71]..[rbp-0x42]. That is the header being consumed. Reading
the loads and the arithmetic between them tells us the field layout directly: which
bytes become a count, which become an offset, and what arithmetic is applied. That
is the thing black-box analysis could not give, and it needs no simulation - just a
careful read of one region of one function.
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


START, END = 0x140281DF0, 0x140281F30
o = off_of_va(START)
print("### FUN_140281df0, 0x%x .. 0x%x  (the header-consuming region)" % (START, END))
print("    (quoted comments are mine, the instructions are the binary's)\n")

for insn in md.disasm(whole[o:o + 0x400], START):
    if insn.address > END:
        break
    note = ""
    op, mn = insn.op_str, insn.mnemonic
    if "[rbp - 0x" in op or "[rbp + 0x" in op or "[rbp - 0x4" in op:
        note = "  <- stack local (header buffer region)"
    if "0x58" in op:
        note = "  <- the 0x58 header size"
    if "0x7f" in op and mn == "and":
        note = "  <- mask 0x7f (7-bit field?)"
    if mn == "call":
        note = "  <- call, target 0x%s" % op
    if "rip +" in op:
        note = "  <- global / table"
    print("  0x%x  %-30s %s %s%s" % (insn.address, insn.bytes.hex(), mn, op, note))
