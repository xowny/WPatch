#!/usr/bin/env python3
"""Read the rest of FUN_140281df0: the FDIR header field layout.

Established already: the loader checks the raw 'FDIR' bytes by masks, compares
header+4 and header+5 against version globals, and branches on the high bit of
header+7. So the header is plain - not encoded - and the remaining question is the
field layout: which offsets become counts, which become offsets.

This prints the region after the magic check with every stack-buffer access
annotated by the header offset it resolves to, so the layout falls out of the code
rather than out of guessing.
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


START, END = 0x140281DF0, 0x140282175
BUF = -0x49            # rbp-0x49 is the start of the 0x58-byte header buffer


def hdr_off(op):
    """If op names a header-buffer slot, return the header offset it touches."""
    for pat, sign in (("[rbp - 0x", -1), ("[rbp + 0x", 1)):
        i = op.find(pat)
        if i < 0:
            continue
        j = op.find("]", i)
        try:
            v = int(op[i + len(pat):j], 16) * sign
        except ValueError:
            return None
        # rbp-0x49 is hdr+0, so hdr offset = BUF - v  for negative displacements
        off = BUF - v
        if 0 <= off < 0x60:
            return off
    return None


o = off_of_va(START)
print("### FUN_140281df0 after the magic check (annotated header offsets)\n")
for insn in md.disasm(whole[o:o + 0x500], START):
    if insn.address < 0x140281E90:
        continue
    if insn.address > END:
        break
    note = ""
    h = hdr_off(insn.op_str)
    if h is not None:
        note = "   HDR+0x%02x" % h
    if insn.mnemonic == "call":
        note += "   call %s" % insn.op_str
    if "rip +" in insn.op_str:
        note += "   global"
    print("  0x%x  %-30s %s %s%s" % (insn.address, insn.bytes.hex(),
                                     insn.mnemonic, insn.op_str, note))
