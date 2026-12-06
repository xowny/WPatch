#!/usr/bin/env python3
"""Run the corrected call-site survey for both W15-13 and W15-14.

Same method as the W15-13 pass: find real call sites by scanning for `E8 rel32`
targeting the function, then read the last write to EDX before each. W15-14 has only
6 callers, so a complete answer is cheap.
"""
import collections
import os
import re
import struct

import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_64

EXE = r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"
BACK = 0x60

TARGETS = [
    (0x141418550, 0x142BCFA80, 60, "W15-13"),
    (0x1403051D0, 0x142D83A70, None, "W15-14"),
]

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


def table_len(tbl, cap=4096):
    n = 0
    while n < cap:
        o = off_of_va(tbl + n * 8)
        if o is None:
            break
        v = struct.unpack_from("<Q", whole, o)[0]
        if not (base <= v < base + size):
            break
        n += 1
    return n


for target, tbl, declared, label in TARGETS:
    print("=" * 92)
    print("%s  FUN_%x   table 0x%x" % (label, target, tbl))
    measured = table_len(tbl)
    print("  table measured: %s entries%s"
          % (measured, "" if declared is None else "  (declared %d)" % declared))

    sites = []
    for m in re.finditer(rb"\xe8(....)", blob):
        disp = struct.unpack("<i", m.group(1))[0]
        insn_va = base + tva + m.start()
        if insn_va + 5 + disp == target:
            sites.append(insn_va)
    print("  call sites: %d" % len(sites))
    if not sites:
        print("  (no direct call sites - reached indirectly only)\n")
        continue

    literal, loaded, none_found = [], [], []
    for s in sites:
        start = s - BACK
        so = off_of_va(start)
        if so is None:
            none_found.append(s)
            continue
        insns = []
        for insn in md.disasm(whole[so:so + BACK + 16], start):
            if insn.address >= s:
                break
            insns.append(insn)
        last = None
        for insn in insns:
            parts = insn.op_str.split(",")
            if parts and parts[0].strip() in ("edx", "dx", "dl"):
                last = insn
        if last is None:
            none_found.append(s)
            continue
        if last.mnemonic == "mov" and re.match(r"^edx,\s*0x[0-9a-f]+$", last.op_str):
            literal.append((s, int(last.op_str.split(",")[1].strip(), 16)))
        else:
            loaded.append((s, "%s %s" % (last.mnemonic, last.op_str)))

    print("  literal: %d   loaded/computed: %d   none found: %d"
          % (len(literal), len(loaded), len(none_found)))
    if literal:
        vals = sorted(set(v for _, v in literal))
        print("  literal values: %s" % ", ".join(str(v) for v in vals))
        oob = [v for v in vals if v < 0 or (measured and v >= measured)]
        print("  outside the measured table: %s" % (oob if oob else "none"))
    if loaded:
        shapes = collections.Counter(re.sub(r"0x[0-9a-f]+", "0xN", t) for _, t in loaded)
        print("  loaded shapes: %s" % "; ".join("%s x%d" % (k, v) for k, v in shapes.most_common(8)))
        for s, t in loaded[:8]:
            print("     0x%x  %s" % (s, t))
    print()

print("note: 'none found' means no write to edx in the 0x60 bytes before the call;")
print("      the index may then come from a register set further back, which this")
print("      window would miss. Those sites are not claimed either way.")
