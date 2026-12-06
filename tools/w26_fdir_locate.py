#!/usr/bin/env python3
"""Locate 2K23's FDIR reader, so the cak header decode can be recovered.

The archive bytes cannot be pattern-matched (established last turn: no plain
structure in the 0x58-byte header, no plain-text name table in the first 64 MB of
four archives). So the decoder has to come from the code that reads it.

This finds the entry points to that code:
  * every occurrence of the 'FDIR' magic in the image, with its VA;
  * `lea reg,[rip+disp32]` references to each, which is how a string literal is
    handed to a parse function;
  * 8-byte data pointers to each, for a table-driven path;
  * the string neighbourhood around each magic, which usually names the sibling
    magics of the same container format.
"""
import os
import re
import struct

import pefile

PATH = r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"
MAGIC = b"FDIR"

pe = pefile.PE(PATH, fast_load=True)
base = pe.OPTIONAL_HEADER.ImageBase
size = os.path.getsize(PATH)
secs = [(s.Name.rstrip(b"\x00").decode("ascii", "replace"), s.VirtualAddress,
         s.PointerToRawData, max(s.Misc_VirtualSize, s.SizeOfRawData)) for s in pe.sections]
print("imagebase 0x%x   %d bytes" % (base, size))
for n, va, praw, sz in secs:
    print("  %-10s rva 0x%-9x raw 0x%-9x size 0x%x" % (n, va, praw, sz))


def va_of(off):
    for n, va, praw, sz in secs:
        if praw <= off < praw + sz:
            return base + va + (off - praw), n
    return None, None


with open(PATH, "rb") as f:
    whole = f.read()

print("\n### every occurrence of the FDIR magic")
hits = []
i = 0
while True:
    i = whole.find(MAGIC, i)
    if i < 0:
        break
    va, sec = va_of(i)
    hits.append((i, va, sec))
    i += 1
for off, va, sec in hits:
    ctx = whole[max(0, off - 48):off + 64]
    asc = "".join(chr(c) if 32 <= c < 127 else "." for c in ctx)
    print("  file 0x%-9x VA 0x%-11x %-8s  %s" % (off, va, sec, asc))

# data / code references
code_blocks = []
for n, va, praw, sz in secs:
    if n in (".text",) and praw + sz <= size:
        with open(PATH, "rb") as f:
            f.seek(praw)
            code_blocks.append((n, va, praw, f.read(sz)))

print("\n### references to each magic occurrence")
for off, va, sec in hits:
    ptr = struct.pack("<Q", va)
    dcount = whole.count(ptr)
    leas = []
    for n, cva, praw, blob in code_blocks:
        for m in re.finditer(rb"\x48\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d](....)", blob):
            disp = struct.unpack("<i", m.group(1))[0]
            insn_rva = cva + m.start()
            if base + insn_rva + 7 + disp == va:
                leas.append(insn_rva)
    print("  VA 0x%x : %d absolute pointer(s), %d lea site(s)%s"
          % (va, dcount, len(leas),
             ("  lea rvas: " + ", ".join("0x%x" % r for r in leas[:8])) if leas else ""))

print("\n### sibling magics in the same string neighbourhood")
# the container usually names its blocks near the header magic
for kw in (b"FDIR", b"FBLK", b"FSTB", b"FILE", b"DIR ", b"blk", b"INFO", b"VER "):
    c = whole.count(kw)
    if c:
        i = whole.find(kw)
        v, s = va_of(i)
        print("  %-6s x%-5d first VA 0x%x (%s)" % (kw.decode(errors="replace"), c, v or 0, s))
