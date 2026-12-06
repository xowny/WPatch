#!/usr/bin/env python3
"""Re-test the 'no plaintext anywhere' conclusion with coverage that could find it.

The earlier test sampled 400 windows of 64 KB across a 5 GB file. For a small
region - a TOC of a few hundred KB - that is about 0.5% coverage, so it could not
have found one and its negative result was weaker than it was reported. This scans
the first 16 MB in 512-byte windows, which gives ~100% coverage where a header-area
index would live, and reports the densest printable windows rather than a verdict.

512-byte windows: a TOC entry is 44 bytes, so a window would hold ~11 entries and
show clearly if they were text.
"""
import os
import string

CAK = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile00.cak"
SCAN = 16 * 1024 * 1024
WIN = 512
PRINT = set(bytes(string.printable, "ascii"))

size = os.path.getsize(CAK)
with open(CAK, "rb") as f:
    blob = f.read(SCAN)
print("scanned %d bytes of %s (%.2f GB file), window %d B, coverage ~%.0f%% of the head"
      % (len(blob), os.path.basename(CAK), size / 1073741824, WIN, 100.0))

rows = []
for off in range(0, len(blob) - WIN, WIN):
    w = blob[off:off + WIN]
    pr = sum(1 for c in w if c in PRINT) / WIN
    rows.append((pr, off, w))

rows.sort(reverse=True)
print("\ntop 15 windows by printable density:")
for pr, off, w in rows[:15]:
    asc = "".join(chr(c) if 32 <= c < 127 else "." for c in w[:96])
    print("  %5.1f%%  off 0x%-9x  %s" % (pr * 100, off, asc))

over50 = [r for r in rows if r[0] > 0.50]
over70 = [r for r in rows if r[0] > 0.70]
print("\nwindows >50%% printable: %d of %d" % (len(over50), len(rows)))
print("windows >70%% printable: %d of %d" % (len(over70), len(rows)))
if over70:
    print("\ncontiguous high-density regions:")
    offs = sorted(r[1] for r in over70)
    start = prev = offs[0]
    for o in offs[1:]:
        if o - prev > WIN:
            print("   0x%x .. 0x%x  (%d bytes)" % (start, prev + WIN, prev + WIN - start))
            start = o
        prev = o
    print("   0x%x .. 0x%x  (%d bytes)" % (start, prev + WIN, prev + WIN - start))
else:
    print("\nno high-density region in the first 16 MB - the head holds no plain index")
