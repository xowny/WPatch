#!/usr/bin/env python3
"""Do the named features exist in each build, and where?

This is the cheapest and most decision-relevant probe for the port question, and it
tests a specific hypothesis rather than a vibe: WWE's yearly releases are cut from a
shared engine, so a feature visible in the newer game is often ALREADY PRESENT but
dormant in the older one - strings, tables, or code that a config flag or a one-byte
patch could wake up. If those strings exist in 2K23, the port is a patch. If they do
not, it is asset/content work, which is a different project with a different cost.

Scanning is chunked with an overlap so a keyword straddling a boundary is not missed.
"""
import os
import sys

FILES = [
    ("2K23", r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"),
    ("2K26", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K26/WWE2K26_x64.exe"),
]

KEYWORDS = [
    b"Casket", b"casket",
    b"Ambulance", b"ambulance",
    b"Buried", b"buried",
    b"Coffin", b"coffin",
    b"Blood", b"blood",
    b"Bleed", b"bleed",
    b"bloodstain", b"BloodStain",
    b"Gore", b"gore",
    b"Hemoglobin", b"hemoglobin",
    b"Stretcher", b"stretcher",
    b"hell_in_a_cell", b"HellInACell",
    b"CasketMatch", b"AmbulanceMatch",
    b"blood_drip", b"BloodDrip",
    b"BloodDecal", b"blood_decal",
]

CHUNK = 8 * 1024 * 1024
OVERLAP = 128


def scan(path):
    hits = {k: [] for k in KEYWORDS}
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        off = 0
        tail = b""
        while off < size:
            b = f.read(CHUNK)
            if not b:
                break
            buf = tail + b
            base = off - len(tail)
            for k in KEYWORDS:
                start = 0
                while True:
                    i = buf.find(k, start)
                    if i < 0:
                        break
                    hits[k].append((base + i, buf[max(0, i - 44):i + len(k) + 44]))
                    start = i + 1
                    if len(hits[k]) > 400:
                        break
            tail = buf[-OVERLAP:]
            off += len(b)
    return hits


def printable(x):
    return "".join(chr(c) if 32 <= c < 127 else "." for c in x)


for label, path in FILES:
    print("=" * 96)
    if not os.path.exists(path):
        print("%s NOT FOUND" % label)
        continue
    print("%s  %s  (%d bytes)" % (label, path, os.path.getsize(path)))
    h = scan(path)
    print("%-16s %8s   %s" % ("keyword", "hits", "first context"))
    for k in KEYWORDS:
        rows = h[k]
        if not rows:
            continue
        va, ctx = rows[0]
        print("  %-14s %8d   off=0x%-9x %s" % (k.decode(), len(rows), va, printable(ctx)))
    missing = [k.decode() for k in KEYWORDS if not h[k]]
    print("  ZERO HITS for: %s" % (", ".join(missing) if missing else "(none - every keyword hit)"))
    print()
