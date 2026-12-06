#!/usr/bin/env python3
"""Test the header-as-offsets hypothesis against a real archive.

The 0x58-byte header's u32s fall into groups of three sharing a top byte, which is
the shape of packed offsets, and all of them are plausible file offsets for the
archive size. If they ARE offsets, the bytes at those positions should be TOC data
- and 2K23's executable names two TOC blocks, 'TOC_A.bin' and 'TOC_B.bin'.

This is falsifiable, which is the point: either the values land on structured
blocks (and possibly on those names), or the hypothesis is dead and the header is
something else. It reads at most a few KB per candidate.
"""
import os
import struct

CAK = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile00.cak"
HDR = 0x58

size = os.path.getsize(CAK)
print("archive: %s" % CAK)
print("size   : %d bytes (%.2f GB)" % (size, size / 1073741824))

with open(CAK, "rb") as f:
    head = f.read(HDR)

words = [struct.unpack_from("<I", head, i)[0] for i in range(0, HDR, 4)]
print("\nheader as %d u32 words:" % len(words))
for i, w in enumerate(words):
    tag = ""
    if 0 < w < size:
        tag = "plausible file offset"
    print("  [%2d] +0x%02x  0x%08x  %s" % (i, i * 4, w, tag))

print("\nbyte inspection at each plausible offset:")
with open(CAK, "rb") as f:
    for i, w in enumerate(words):
        if not (0 < w < size):
            continue
        f.seek(w)
        blob = f.read(160)
        asc = "".join(chr(c) if 32 <= c < 127 else "." for c in blob[:80])
        # look for the names the executable mentions, anywhere in the first 4 KB
        f.seek(w)
        big = f.read(4096)
        marks = [m for m in (b"TOC_A", b"TOC_B", b"FDIR", b"FBLK", b"TOC") if m in big]
        print("  [%2d] off 0x%-9x %-22s marks=%s" % (i, w, "0x%08x" % w, marks if marks else "-"))
        print("        %s" % asc)

print("\nwhole-archive scan for the TOC block names (cheap: first 512 MB)")
with open(CAK, "rb") as f:
    blob = f.read(512 * 1024 * 1024)
for m in (b"TOC_A.bin", b"TOC_B.bin", b"TOC_A", b"TOC_B"):
    c = blob.count(m)
    print("  %-12r x%d%s" % (m, c, ("  first @0x%x" % blob.find(m)) if c else ""))
