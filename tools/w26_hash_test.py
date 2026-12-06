#!/usr/bin/env python3
"""Is 0x82C68321 a hash of a container name?

FUN_14027e0c0 walks a table with element stride 0xE0 and compares a dword at +0xE8
against 0x82C68321. 2K26 contains the string
'DirectorCondition_CommentaryType_GetMoveTimeAgoFromHash', so this engine hashes
names. If that constant is a hash of a known container string, the lookup scheme is
identified and the archive format becomes tractable without decoding anything.

Falsifiable and cheap: if no common hash of any plausible name matches, the idea is
dead and that is worth knowing too.
"""
import binascii
import zlib

MAGIC = 0x82C68321

NAMES = [
    "FDIR", "FDIR\0", "FDIR0", "fdir", "Fdir",
    "TOC_A.bin", "TOC_B.bin", "TOC_A", "TOC_B", "toc_a.bin", "toc_b.bin",
    "bakedfile", "bakedfile00.cak", ".cak", "cak", "CAK",
    "FBLK", "FSTB", "FINF", "FVER", "FENT", "FNAM", "FDAT", "FHDR",
    "FDIR.bin", "FDIR_A", "FDIR_B",
    "%s%02d.cak", "rs.cak", "BakedFile", "BakedFileDir",
]


def fnv1a(s):
    h = 0x811C9DC5
    for c in s.encode():
        h ^= c
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def fnv1(s):
    h = 0x811C9DC5
    for c in s.encode():
        h = (h * 0x01000193) & 0xFFFFFFFF
        h ^= c
    return h


def djb2(s):
    h = 5381
    for c in s.encode():
        h = ((h * 33) + c) & 0xFFFFFFFF
    return h


def djb2x(s):
    h = 5381
    for c in s.encode():
        h = ((h * 33) ^ c) & 0xFFFFFFFF
    return h


def sdbm(s):
    h = 0
    for c in s.encode():
        h = (c + (h << 6) + (h << 16) - h) & 0xFFFFFFFF
    return h


def crc32(s):
    return zlib.crc32(s.encode()) & 0xFFFFFFFF


def crc32_case(s):
    return zlib.crc32(s.upper().encode()) & 0xFFFFFFFF


def adler(s):
    return zlib.adler32(s.encode()) & 0xFFFFFFFF


HASHES = {
    "fnv1a": fnv1a, "fnv1": fnv1, "djb2": djb2, "djb2x": djb2x,
    "sdbm": sdbm, "crc32": crc32, "crc32-upper": crc32_case, "adler32": adler,
}

print("target 0x%08x" % MAGIC)
print()
found = 0
for name in NAMES:
    for hname, fn in HASHES.items():
        v = fn(name)
        if v == MAGIC:
            print("  MATCH: %-8s(%r) = 0x%08x" % (hname, name, v))
            found += 1
if not found:
    print("  no match across %d names x %d hash functions" % (len(NAMES), len(HASHES)))

print()
print("for reference, the values produced for the most likely names:")
for name in ("FDIR", "TOC_A.bin", "TOC_B.bin", "bakedfile"):
    row = "  %-12r " % name
    for hname, fn in HASHES.items():
        row += "%s=0x%08x " % (hname, fn(name))
    print(row)

# also: does the constant look like CRC32 of anything plausible with a seed? just
# report the word's byte order, which tells us which end is the high byte
print()
print("0x82c68321 as bytes LE: %s   BE: %s"
      % (" ".join("%02x" % b for b in MAGIC.to_bytes(4, "little")),
         " ".join("%02x" % b for b in MAGIC.to_bytes(4, "big"))))
