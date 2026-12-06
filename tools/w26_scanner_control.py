#!/usr/bin/env python3
"""Control test for the reference scanner: does it find references at all?

The previous run reported 0 data pointers and 0 code leas for every director
condition string. A scanner that finds nothing anywhere is indistinguishable from
a binary that references nothing, so before reading anything into that zero, the
same scanner is pointed at strings that MUST be referenced: a DLL name handed to
LoadLibrary, and content paths the engine opens.

If the controls light up and the director conditions do not, the zero is a fact
about the director registry. If the controls are also zero, the scanner is broken
and the director result says nothing.
"""
import os
import re
import struct

import pefile

TARGETS = [
    # controls: these must be referenced somehow
    ("CTRL bink2w64.dll", b"bink2w64.dll"),
    ("CTRL kernel32.dll", b"kernel32.dll"),
    ("CTRL user32.dll", b"user32.dll"),
    ("CTRL first_blood animbank", b"Animation/animbanks/ingame/first_blood"),
    ("CTRL stretcher sfx", b"Play_sfx_stretcher_fall_impact"),
    # the question
    ("Q  IsNoBlood condition", b"DirectorCondition_PlayerType_IsNoBlood"),
    ("Q  HistoryEventBlood", b"HistoryEventBlood"),
    ("Q  bloodEnabled", b"bloodEnabled"),
]

FILES = [("2K23", r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe")]
DATA_SECS = (".rdata", ".data", ".data1", ".data2", ".srdata", ".bss")
CODE_SECS = (".text", ".xcode", ".text1", ".00cfg", ".impdata")

for label, path in FILES:
    pe = pefile.PE(path, fast_load=True)
    base = pe.OPTIONAL_HEADER.ImageBase
    size = os.path.getsize(path)
    secs = [(s.Name.rstrip(b"\x00").decode("ascii", "replace"), s.VirtualAddress,
             s.PointerToRawData, max(s.Misc_VirtualSize, s.SizeOfRawData)) for s in pe.sections]
    print("%s  imagebase 0x%x  %d bytes" % (label, base, size))

    def va_of(off):
        for n, va, praw, sz in secs:
            if praw <= off < praw + sz:
                return base + (va + (off - praw)), n
        return None, None

    data_bytes = {}
    for n, va, praw, sz in secs:
        if n in DATA_SECS and praw + sz <= size:
            with open(path, "rb") as f:
                f.seek(praw)
                data_bytes[n] = (va, f.read(sz))
    code_blocks = []
    for n, va, praw, sz in secs:
        if n in CODE_SECS and praw + sz <= size and sz:
            with open(path, "rb") as f:
                f.seek(praw)
                code_blocks.append((n, va, f.read(sz)))

    with open(path, "rb") as f:
        whole = f.read()

    for tag, needle in TARGETS:
        i = whole.find(needle)
        if i < 0:
            print("  %-32s string absent" % tag)
            continue
        sva, ssec = va_of(i)
        ptr = struct.pack("<Q", sva)
        dptrs = sum(blob.count(ptr) for _va, blob in data_bytes.values())
        dptrs += whole.count(ptr)          # catch references from any section at all
        leas = 0
        for n, va, blob in code_blocks:
            for m in re.finditer(rb"\x48\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d](....)", blob):
                disp = struct.unpack("<i", m.group(1))[0]
                if base + va + m.start() + 7 + disp == sva:
                    leas += 1
        print("  %-32s VA 0x%-11x %-8s ptr=%-4d lea=%-4d" % (tag, sva, ssec, dptrs, leas))
    pe.close()
