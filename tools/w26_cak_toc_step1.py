#!/usr/bin/env python3
"""First step on the .cak TOC: is the index readable, and where does it start?

Both games' cak headers look encoded after the 'FDIR' magic, so before writing a
parser it is worth establishing the cheapest possible facts:

  * the full 0x58 header, as words, looking for count-like fields;
  * whether plain-text asset paths appear anywhere in the first stretch of the
    archive. An uncompressed name/index region means the TOC can be read with
    offsets and string tables; a fully compressed one means the decoder has to come
    from the game's own loading code instead.

Only the first 64 MB of each file is read, so this is cheap even on a 24 GB cak.
"""
import os
import struct

CAKS = [
    ("2K23", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile00.cak"),
    ("2K23", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile60.cak"),
    ("2K26", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K26/bakedfile00.cak"),
    ("2K26", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K26/bakedfile100.cak"),
]

EXTS = [b".pac", b".bkp", b".dds", b".tex", b".yobj", b".anm", b".anim", b".wem", b".bnk",
        b".xml", b".json", b".txt", b".mat", b".mtl"]

STRETCH = 64 * 1024 * 1024

for label, path in CAKS:
    print("=" * 100)
    if not os.path.exists(path):
        print("%s NOT FOUND: %s" % (label, path))
        continue
    size = os.path.getsize(path)
    print("%s  %s  (%.2f GB)" % (label, os.path.basename(path), size / 1073741824))

    with open(path, "rb") as f:
        head = f.read(0x58)
    print("  header (0x58 bytes):")
    for i in range(0, 0x58, 16):
        chunk = head[i:i + 16]
        words = " ".join("%08x" % struct.unpack_from("<I", chunk, k)[0] for k in range(0, len(chunk), 4))
        asc = "".join(chr(c) if 32 <= c < 127 else "." for c in chunk)
        print("    +0x%02x  %-40s  %s" % (i, words, asc))
    print("  plausible small fields (u16 <= 4096) with offsets:")
    for i in range(0, 0x58 - 1, 2):
        v = struct.unpack_from("<H", head, i)[0]
        if 0 < v <= 4096:
            print("    +0x%02x  u16 = %d" % (i, v))

    with open(path, "rb") as f:
        blob = f.read(min(STRETCH, size))
    print("  plain-text asset extensions in the first %d MB:" % (len(blob) // 1048576))
    any_hit = False
    for e in EXTS:
        c = blob.count(e)
        if c:
            any_hit = True
            i = blob.find(e)
            s = max(0, i - 60)
            ctx = "".join(chr(ch) if 32 <= ch < 127 else "." for ch in blob[s:i + 20])
            print("    %-7s x%-6d first @0x%-9x  %s" % (e.decode(), c, i, ctx))
    if not any_hit:
        print("    none - the index or name region is compressed or obfuscated in this stretch")
    print()
