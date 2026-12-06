#!/usr/bin/env python3
"""Hunt the header transform where it has to be: inside the two callees.

FUN_140282bc0 is a dispatcher - its first 260 instructions hold no decoder loop and
its only transform-shaped ops are /GS cookie prologues. It calls FUN_140281df0
(x4) and FUN_14027ed10 (x2), plus a handful of siblings. The transform must be in
one of those.

A decoder over a packed header has a recognisable shape and this looks for it
rather than for a magic:
  * back-edges (a conditional jump to an earlier address) = a loop;
  * xor/shl/shr/rol/ror/not between REGISTERS (not `xor rax, rsp`, which is the
    cookie) = the arithmetic of an encoder;
  * a size-like constant in the 0x50-0x60 range next to a loop = the 0x58 header;
  * string/byte operations (lodsb/stosb/movsx/movzx pairs) = a byte-wise pass.

Output is a condensed profile per function, with the loop bodies printed in full,
because a decode loop is short and worth reading in full rather than summarised.
"""
import os
import re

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

FUNCS = [
    0x140281DF0,  # per-file TOC / index builder (called x4 by the dispatcher)
    0x14027ED10,  # the TOC appender named in B1's crash note (called x2)
    0x14027E0C0, 0x14027D870, 0x1402802E0, 0x14027E7E0,
    0x14026D150, 0x140271E50, 0x1402827A0,
]
MAXINS = 700


def off_of_va(va):
    rva = va - base
    for n, va0, praw, sz in secs:
        if va0 <= rva < va0 + sz:
            return praw + (rva - va0)
    return None


def profile(va):
    o = off_of_va(va)
    if o is None:
        return None
    insns = []
    for insn in md.disasm(whole[o:o + MAXINS * 8], va):
        insns.append(insn)
        if len(insns) >= MAXINS:
            break
        if insn.mnemonic == "ret":
            break
    if not insns:
        return None
    loops, xors, sizes, byts = [], [], [], []
    for insn in insns:
        m = re.match(r"^\s*j\w+\s+0x([0-9a-f]+)$", "%s %s" % (insn.mnemonic, insn.op_str))
        if m and int(m.group(1), 16) < insn.address:
            loops.append((insn.address, int(m.group(1), 16)))
        if insn.mnemonic in ("xor", "shl", "shr", "rol", "ror", "not", "neg", "sar", "sal"):
            if "rsp" not in insn.op_str:
                xors.append("0x%x %s %s" % (insn.address, insn.mnemonic, insn.op_str))
        if insn.mnemonic in ("mov", "cmp", "add", "sub", "or", "and", "test"):
            for m2 in re.finditer(r"0x([0-9a-f]{2,4})\b", insn.op_str):
                if int(m2.group(1), 16) in (0x58, 0x50, 0x54, 0x5c, 0x60, 0x48, 0x40):
                    sizes.append("0x%x %s %s" % (insn.address, insn.mnemonic, insn.op_str))
        if insn.mnemonic in ("movzx", "movsx", "lodsb", "stosb", "movsb", "xlatb"):
            byts.append("0x%x %s %s" % (insn.address, insn.mnemonic, insn.op_str))
    return insns, loops, xors, sizes, byts


for va in FUNCS:
    r = profile(va)
    print("=" * 100)
    if not r:
        print("0x%x : not mapped or empty" % va)
        continue
    insns, loops, xors, sizes, byts = r
    print("0x%x  %d instructions before ret/limit" % (va, len(insns)))
    print("   back-edges (loops)     : %d  %s" % (len(loops), ["0x%x->0x%x" % l for l in loops[:5]]))
    print("   register xor/shift/rot : %d  %s" % (len(xors), xors[:5]))
    print("   size-like constants    : %d  %s" % (len(sizes), sizes[:5]))
    print("   byte-wise ops          : %d  %s" % (len(byts), byts[:5]))
    if loops:
        lo = min(l[1] for l in loops)
        hi = max(l[0] for l in loops)
        print("   --- first loop body 0x%x .. 0x%x ---" % (lo, hi))
        shown = 0
        for insn in insns:
            if lo <= insn.address <= hi:
                print("      0x%x  %-24s %s %s" % (insn.address, insn.bytes.hex(), insn.mnemonic, insn.op_str))
                shown += 1
                if shown > 34:
                    print("      ...")
                    break
