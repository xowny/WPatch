#!/usr/bin/env python3
"""Is ANY part of the archive uncompressed? Sampling the whole file, not the head.

The head is clearly transformed: no structure in the 0x58-byte header, no plain
asset paths in the first 64 MB, and the header's values are not offsets into the
archive (falsified by reading at them). But 5 GB is a lot of file, and a
per-block compression scheme usually leaves the block index - and often the
smallest blocks - uncompressed somewhere else entirely.

This samples fixed windows across the entire archive and reports where printable
ASCII density is high, which is what a name/index region looks like. It also
looks specifically for character-asset path shapes, since that is what a roster
diff would need.
"""
import os
import string

CAKS = [
    ("2K23", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile00.cak"),
    ("2K23", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile60.cak"),
    ("2K26", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K26/bakedfile00.cak"),
]

WIN = 64 * 1024
SAMPLES = 400
PRINTABLE = set(bytes(string.printable, "ascii"))

for label, path in CAKS:
    if not os.path.exists(path):
        print("%s NOT FOUND %s" % (label, path))
        continue
    size = os.path.getsize(path)
    step = max(1, size // SAMPLES)
    print("=" * 96)
    print("%s  %s  (%.2f GB)  sampling %d windows of %d KB, every ~%d MB"
          % (label, os.path.basename(path), size / 1073741824, SAMPLES, WIN // 1024, step // 1048576))

    best = []
    with open(path, "rb") as f:
        for k in range(SAMPLES):
            off = k * step
            if off + WIN > size:
                break
            f.seek(off)
            b = f.read(WIN)
            pr = sum(1 for c in b if c in PRINTABLE) / len(b)
            if pr > 0.55:
                best.append((pr, off, b))

    if not best:
        print("  no window above 55%% printable - the archive reads as compressed/encrypted end to end")
        continue

    best.sort(reverse=True)
    print("  %d/%d windows above 55%% printable. Best:" % (len(best), SAMPLES))
    for pr, off, b in best[:6]:
        asc = "".join(chr(c) if 32 <= c < 127 else "." for c in b[:110])
        print("    %6.1f%% @0x%-12x %s" % (pr * 100, off, asc))

    # path-shaped strings in the most printable window
    pr, off, b = best[0]
    hits = []
    for kw in (b"ch/", b"/ch", b".pac", b".bkp", b".dds", b".yobj", b"character", b"Character"):
        if kw in b:
            i = b.find(kw)
            hits.append("%s @%d" % (kw.decode(errors="replace"), i))
    print("    path markers in that window: %s" % (", ".join(hits) if hits else "none"))
