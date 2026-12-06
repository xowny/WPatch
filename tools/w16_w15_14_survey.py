#!/usr/bin/env python3
"""W15-14 reachability, with the RIGHT register.

Two errors in the previous pass, both corrected here:

  1. the corpus pattern for W15-14 is `(&PTR_DAT_142d83a70)[param_5]`, so the index is
     the FIFTH argument (`r9d`), not `edx`. Reading edx measured nothing relevant.
  2. the "last write" filter accepted any instruction whose first operand was the
     register, including non-writing ones like `cmp dl, 0x29` and `test`. A compare
     is not a write.

This reads the last genuine write to r9d before each of the 6 call sites, and also
reports whether anything bounds it (a compare against a constant just before the
call would be the signature of an inlined guard).
"""
import os
import re
import struct

import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_64

EXE = r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"
FUNC = 0x1403051D0
TABLE = 0x142D83A70
BACK = 0x80
REG = "r9"          # param_5 -> r9d
NONWRITING = {"cmp", "test", "push", "call", "jmp", "je", "jne", "jb", "jae", "ja", "jbe",
              "jl", "jle", "jg", "jge", "ret", "nop", "int3"}

pe = pefile.PE(EXE, fast_load=True)
base = pe.OPTIONAL_HEADER.ImageBase
size = os.path.getsize(EXE)
secs = [(s.Name.rstrip(b"\x00").decode(), s.VirtualAddress, s.PointerToRawData,
         max(s.Misc_VirtualSize, s.SizeOfRawData)) for s in pe.sections]
with open(EXE, "rb") as f:
    whole = f.read()
md = Cs(CS_ARCH_X86, CS_MODE_64)
md.detail = False
text = next(s for s in secs if s[0] == ".text")
tva, traw, tsz = text[1], text[2], text[3]
blob = whole[traw:traw + tsz]


def off_of_va(va):
    rva = va - base
    for _, va0, praw, sz in secs:
        if va0 <= rva < va0 + sz:
            return praw + (rva - va0)
    return None


n = 0
while n < 4096:
    o = off_of_va(TABLE + n * 8)
    if o is None:
        break
    if not (base <= struct.unpack_from("<Q", whole, o)[0] < base + size):
        break
    n += 1
print("W15-14  FUN_%x  table 0x%x measured %d entries; index is %s (param_5)"
      % (FUNC, TABLE, n, REG))

sites = []
for m in re.finditer(rb"\xe8(....)", blob):
    disp = struct.unpack("<i", m.group(1))[0]
    insn_va = base + tva + m.start()
    if insn_va + 5 + disp == FUNC:
        sites.append(insn_va)
print("call sites: %d\n" % len(sites))

for s in sites:
    start = s - BACK
    so = off_of_va(start)
    insns = []
    for insn in md.disasm(whole[so:so + BACK + 16], start):
        if insn.address >= s:
            break
        insns.append(insn)
    last_write = None
    guards = []
    for insn in insns:
        parts = insn.op_str.split(",")
        dst = parts[0].strip() if parts else ""
        if dst in (REG, REG + "d", REG + "w", REG + "b") and insn.mnemonic not in NONWRITING:
            last_write = insn
        if insn.mnemonic in ("cmp", "test") and (REG in insn.op_str):
            guards.append("%s %s" % (insn.mnemonic, insn.op_str))
    print("  call 0x%x" % s)
    if last_write is not None:
        print("     last write to %s : %s %s   (0x%x)"
              % (REG, last_write.mnemonic, last_write.op_str, last_write.address))
    else:
        print("     last write to %s : none in the %d-byte window (set further back)" % (REG, BACK))
    print("     compares involving %s : %s" % (REG, guards if guards else "none"))
    print()
