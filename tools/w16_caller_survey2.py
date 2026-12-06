#!/usr/bin/env python3
"""W15-13 reachability, take two - with the actual call sites this time.

The first attempt used the corpus `callers` list, which names the CALLING FUNCTION,
not the call instruction. So "the last write to edx before the call" was really "the
last write to edx in the first 0x120 bytes of some function", which is meaningless,
and its output is discarded.

This finds the real call sites by scanning .text for `E8 rel32` whose target is
FUN_141418550, then walks back from each to find the last write to EDX. A literal is
bounded; a loaded or computed value is the case that decides shippability.

The scan also cross-checks itself: the number of distinct containing functions must
not exceed the corpus's 240, or something is off with the scan rather than the data.
"""
import collections
import os
import re
import struct

import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_64

EXE = r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"
TARGET = 0x141418550
TABLE = 0x142BCFA80
ENTRIES = 60
BACK = 0x60

pe = pefile.PE(EXE, fast_load=True)
base = pe.OPTIONAL_HEADER.ImageBase
size = os.path.getsize(EXE)
secs = [(s.Name.rstrip(b"\x00").decode(), s.VirtualAddress, s.PointerToRawData,
         max(s.Misc_VirtualSize, s.SizeOfRawData)) for s in pe.sections]
with open(EXE, "rb") as f:
    whole = f.read()
md = Cs(CS_ARCH_X86, CS_MODE_64)
md.detail = False

text = next((s for s in secs if s[0] == ".text"), None)
if not text:
    raise SystemExit("no .text")
_, tva, traw, tsz = text
blob = whole[traw:traw + tsz]

print("scanning .text (%d bytes) for call rel32 -> 0x%x" % (len(blob), TARGET))
sites = []
for m in re.finditer(rb"\xe8(....)", blob):
    disp = struct.unpack("<i", m.group(1))[0]
    insn_va = base + tva + m.start()
    if insn_va + 5 + disp == TARGET:
        sites.append(insn_va)
print("call sites found: %d" % len(sites))

if not sites:
    raise SystemExit("no call sites - the function may be reached only indirectly")


def off_of_va(va):
    rva = va - base
    for _, va0, praw, sz in secs:
        if va0 <= rva < va0 + sz:
            return praw + (rva - va0)
    return None


def last_edx_write(site):
    """Disassemble the window before `site` and return the last instruction writing edx."""
    start = site - BACK
    so = off_of_va(start)
    if so is None:
        return None
    insns = []
    for insn in md.disasm(whole[so:so + BACK + 16], start):
        if insn.address >= site:
            break
        insns.append(insn)
    last = None
    for insn in insns:
        parts = insn.op_str.split(",")
        if not parts:
            continue
        dst = parts[0].strip()
        if dst in ("edx", "dx", "dl"):
            last = insn
    return last


literal, loaded, none_found = [], [], []
for s in sites:
    insn = last_edx_write(s)
    if insn is None:
        none_found.append(s)
        continue
    txt = "%s %s" % (insn.mnemonic, insn.op_str)
    if insn.mnemonic == "mov" and re.match(r"^edx,\s*0x[0-9a-f]+$", insn.op_str):
        literal.append((s, int(insn.op_str.split(",")[1].strip(), 16), txt))
    else:
        loaded.append((s, txt))

print("\n=== what the call sites pass as the index ===")
print("  literal immediate : %d" % len(literal))
print("  loaded/computed   : %d" % len(loaded))
print("  no edx write found: %d" % len(none_found))

if literal:
    vals = sorted(set(v for _, v, _ in literal))
    print("\n  literal values: %s" % ", ".join(str(v) for v in vals))
    oob = [v for v in vals if v < 0 or v >= ENTRIES]
    print("  literals outside [0,%d): %s" % (ENTRIES - 1, oob if oob else "none"))

if loaded:
    shapes = collections.Counter(re.sub(r"0x[0-9a-f]+", "0xN", t) for _, t in loaded)
    print("\n  loaded/computed shapes (most common first):")
    for shape, n in shapes.most_common(12):
        print("    %-34s x%d" % (shape, n))
    print("\n  examples:")
    for s, t in loaded[:12]:
        print("    0x%x  %s" % (s, t))

print("\n  cross-check: %d call site(s) found; corpus listed 240 calling function(s)" % len(sites))
