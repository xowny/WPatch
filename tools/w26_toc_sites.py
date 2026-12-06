#!/usr/bin/env python3
"""Disassemble the three code sites that reference TOC_A.bin and TOC_B.bin.

Each name is `lea`-referenced from exactly three places, and the two names are
referenced 24-37 bytes apart within the same functions. That pattern is what
building two sibling paths looks like, so reading these regions shows what the
loader does with them - which is the thread that leads from the container header to
the TOC.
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

SITES = [0x1419A1FA8, 0x1419A4401, 0x1419A4844]


def off_of_va(va):
    rva = va - base
    for n, va0, praw, sz in secs:
        if va0 <= rva < va0 + sz:
            return praw + (rva - va0)
    return None


def read_cstr(va, n=80):
    o = off_of_va(va)
    if o is None:
        return None
    c = whole[o:o + n]
    return c.split(b"\x00")[0]


for site in SITES:
    start = site - 0x60
    print("=" * 96)
    print("### around 0x%x" % site)
    o = off_of_va(start)
    n = 0
    for insn in md.disasm(whole[o:o + 0x140], start):
        note = ""
        if "rip +" in insn.op_str:
            try:
                disp = insn.op_str.split("rip ")[1].split("]")[0]
                sign = -1 if "-" in disp else 1
                val = int(disp.replace("+", "").replace("-", "").strip(), 16)
                tgt = insn.address + insn.size + sign * val
                s = read_cstr(tgt)
                if s and len(s) >= 3 and all(32 <= c < 127 for c in s):
                    note = "   STRING %r" % s.decode()
                else:
                    note = "   -> VA 0x%x" % tgt
            except Exception:
                pass
        print("   0x%x  %-26s %s %s%s" % (insn.address, insn.bytes.hex(),
                                         insn.mnemonic, insn.op_str, note))
        n += 1
        if n >= 44:
            print("    ...")
            break
    print()
