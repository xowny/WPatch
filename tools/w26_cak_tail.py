#!/usr/bin/env python3
"""If the TOC is not in the header, it is probably at the end.

Established from FUN_140281df0: the 0x58-byte header is 8 meaningful bytes plus
0x50 bytes the loader ZEROES on the flags path this build uses. So the header holds
no TOC, and the previous turn's 'header is transformed' reading was explained by
padding that is never read. The TOC therefore lives somewhere else - the usual
other place being a footer.

This inspects the tail of a real archive: structure, magic-looking words, counts,
and printable density, plus the last 0x58 bytes read as both endiannesses.
"""
import os
import string
import struct

CAKS = [
    ("2K23", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile00.cak"),
    ("2K23", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile08.cak"),
]
TAIL = 4096
PRINT = set(bytes(string.printable, "ascii"))

for label, path in CAKS:
    if not os.path.exists(path):
        print("%s NOT FOUND %s" % (label, path))
        continue
    size = os.path.getsize(path)
    print("=" * 96)
    print("%s  %s  (%.2f GB)" % (label, os.path.basename(path), size / 1073741824))

    with open(path, "rb") as f:
        f.seek(size - TAIL)
        tail = f.read(TAIL)

    pr = sum(1 for c in tail if c in PRINT) / len(tail)
    print("  last %d bytes: %.1f%% printable" % (TAIL, pr * 100))

    asc = "".join(chr(c) if 32 <= c < 127 else "." for c in tail)
    print("  tail as ascii (last 200): %s" % asc[-200:])

    print("  last 0x58 bytes as u32 (LE):")
    last = tail[-0x58:]
    for i in range(0, 0x58, 16):
        chunk = last[i:i + 16]
        if len(chunk) < 16:
            break
        words = " ".join("%08x" % struct.unpack_from("<I", chunk, k)[0] for k in range(0, 16, 4))
        a = "".join(chr(c) if 32 <= c < 127 else "." for c in chunk)
        print("    -0x%02x  %-40s  %s" % (0x58 - i, words, a))

    print("  words in the tail that look like a size (within 1%% of the file size):")
    found = 0
    for i in range(0, TAIL - 4, 4):
        v = struct.unpack_from("<I", tail, i)[0]
        if abs(v - size) < size // 100:
            print("    @-0x%x  %d" % (TAIL - i, v))
            found += 1
            if found > 5:
                break
    if not found:
        print("    none")

    print("  printable runs of 8+ in the tail (names would show here):")
    runs, cur = [], b""
    for c in tail:
        if c in PRINT:
            cur += bytes([c])
        else:
            if len(cur) >= 8:
                runs.append(cur)
            cur = b""
    if len(cur) >= 8:
        runs.append(cur)
    for r in runs[:10]:
        print("    %r" % r[:70])
    if not runs:
        print("    none")
    print()
