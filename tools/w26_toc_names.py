#!/usr/bin/env python3
"""Who consumes TOC_A.bin / TOC_B.bin? And what sits next to them?

Both names live adjacent in .rdata (VA 0x1431684a0 / 0x1431684b0), which is the
layout of a name table rather than two loose strings. Two cheap questions:

  1. what other names share that neighbourhood? A table usually names its whole
     vocabulary at once, so the siblings may describe the container.
  2. who references them - a pointer from a data table, or a `lea` from code? The
     scanner used here was validated earlier against controls (kernel32.dll -> 5
     lea, the stretcher SFX -> 2 data pointers), so a zero or a hit both mean
     something.
"""
import os
import re
import struct

import pefile

PATH = r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"
pe = pefile.PE(PATH, fast_load=True)
base = pe.OPTIONAL_HEADER.ImageBase
size = os.path.getsize(PATH)
secs = [(s.Name.rstrip(b"\x00").decode("ascii", "replace"), s.VirtualAddress,
         s.PointerToRawData, max(s.Misc_VirtualSize, s.SizeOfRawData)) for s in pe.sections]
with open(PATH, "rb") as f:
    whole = f.read()


def off_of_va(va):
    rva = va - base
    for n, va0, praw, sz in secs:
        if va0 <= rva < va0 + sz:
            return praw + (rva - va0)
    return None


# ---- 1. the neighbourhood
print("### .rdata around the TOC names (0x143168300 .. 0x143168700)")
o = off_of_va(0x143168300)
blob = whole[o:o + 0x400]
runs = []
cur = b""
for i, c in enumerate(blob):
    if 32 <= c < 127:
        cur += bytes([c])
    else:
        if len(cur) >= 4:
            runs.append((0x143168300 + i - len(cur), cur))
        cur = b""
if len(cur) >= 4:
    runs.append((0x143168300 + len(blob) - len(cur), cur))
for va, s in runs:
    print("   0x%x  %r" % (va, s.decode()))

# ---- 2. references
code_blocks = []
for n, va, praw, sz in secs:
    if n == ".text" and praw + sz <= size:
        with open(PATH, "rb") as f:
            f.seek(praw)
            code_blocks.append((va, f.read(sz)))

TARGETS = [(0x1431684A0, "TOC_A.bin"), (0x1431684B0, "TOC_B.bin")]
for va, label in TARGETS:
    ptr = struct.pack("<Q", va)
    dcount = whole.count(ptr)
    leas = []
    for cva, blob2 in code_blocks:
        for m in re.finditer(rb"\x48\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d](....)", blob2):
            disp = struct.unpack("<i", m.group(1))[0]
            if base + cva + m.start() + 7 + disp == va:
                leas.append(base + cva + m.start())
    print("\n%s  VA 0x%x" % (label, va))
    print("   absolute 8-byte pointers : %d" % dcount)
    print("   code lea references      : %d %s" % (len(leas), ["0x%x" % x for x in leas[:6]]))
    if dcount:
        i = whole.find(ptr)
        while i >= 0 and i < size:
            va2, sec = None, None
            for n, va0, praw, sz in secs:
                if praw <= i < praw + sz:
                    va2, sec = base + va0 + (i - praw), n
            print("      pointer at file 0x%x (%s)" % (i, sec))
            i = whole.find(ptr, i + 1)
            if i > 0 and len([1]) > 8:
                break
