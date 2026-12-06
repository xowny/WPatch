#!/usr/bin/env python3
"""Is 2K23's director-condition registry DATA or CODE?

Why this decides the plan: 2K26 names 3,964 director conditions against 2K23's
2,655. If 2K23's registry is a data table of {name pointer, ...} rows, adding a
condition is a data edit. If each condition is registered by an explicit call in
code, adding one means finding and extending a code path - a different project.

How it is answered, without disassembling anything by hand:
  1. locate the string for a known condition, and turn its file offset into a VA;
  2. look for the 8-byte pointer to that VA anywhere in the data sections. A hit
     inside a run of other string pointers is the signature of a TABLE;
  3. look for `lea reg,[rip+disp32]` in the code sections targeting the same VA,
     which is the signature of code that loads the string itself;
  4. dump the neighbourhood of any table hit, so the row shape is visible.

Reporting both, with counts, is the point: one occurrence of either proves little,
a dense run of one and none of the other does not.
"""
import os
import struct

import pefile

TARGETS = [
    "DirectorCondition_PlayerType_IsNoBlood",
    "DirectorCondition_MatchType_HasReferee",
    "DirectorCondition_HistoryNextType_ArgueBait",
    "DirectorCondition_PlayerType_EndPose",
]

EXES = [
    ("2K23", r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"),
    ("2K26", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K26/WWE2K26_x64.exe"),
]

DATA_SECS = (".rdata", ".data", ".data1", ".data2", ".srdata", ".impdata", ".bss")
CODE_SECS = (".text", ".xcode", ".text1", ".xcode", ".00cfg")


def sections(pe):
    out = []
    for s in pe.sections:
        out.append((s.Name.rstrip(b"\x00").decode("ascii", "replace"),
                    s.VirtualAddress, s.PointerToRawData,
                    max(s.Misc_VirtualSize, s.SizeOfRawData)))
    return out


for label, path in EXES:
    print("=" * 100)
    if not os.path.exists(path):
        print("%s NOT FOUND" % label)
        continue
    pe = pefile.PE(path, fast_load=True)
    base = pe.OPTIONAL_HEADER.ImageBase
    secs = sections(pe)
    size = os.path.getsize(path)
    print("%s   imagebase 0x%x   %d bytes" % (label, base, size))

    def va_of(off):
        for n, va, praw, sz in secs:
            if praw <= off < praw + sz:
                return base + (va + (off - praw)), n
        return None, None

    def off_of(va):
        rva = va - base
        for n, va0, praw, sz in secs:
            if va0 <= rva < va0 + sz:
                return praw + (rva - va0), n
        return None, None

    data_bytes = {}
    for n, va, praw, sz in secs:
        if n in DATA_SECS and praw + sz <= size:
            with open(path, "rb") as f:
                f.seek(praw)
                data_bytes[n] = (va, praw, f.read(sz))
    code_blocks = []
    for n, va, praw, sz in secs:
        if any(n.startswith(c) for c in CODE_SECS) and praw + sz <= size and sz > 0:
            with open(path, "rb") as f:
                f.seek(praw)
                code_blocks.append((n, va, praw, f.read(sz)))

    for t in TARGETS:
        needle = t.encode() + b"\x00"
        found = None
        with open(path, "rb") as f:
            off = 0
            while off < size:
                b = f.read(16 * 1024 * 1024)
                if not b:
                    break
                i = b.find(needle)
                if i >= 0:
                    found = off + i
                    break
                if len(b) > len(needle):
                    off += len(b) - len(needle)
                else:
                    break
        if found is None:
            print("\n  %-52s : string not found" % t)
            continue
        sva, ssec = va_of(found)
        print("\n  %s" % t)
        print("      string at file 0x%x  ->  VA 0x%x  (section %s)" % (found, sva, ssec))

        ptr = struct.pack("<Q", sva)
        total_ptr = 0
        for n, (va, praw, blob) in data_bytes.items():
            c = blob.count(ptr)
            if c:
                total_ptr += c
                # show the neighbourhood of the first hit: is it a run of pointers?
                i = blob.find(ptr)
                row_start = max(0, i - 8 * 4)
                nb = blob[row_start:i + 8 * 6]
                vals = [struct.unpack_from("<Q", nb, k)[0] for k in range(0, len(nb) - 7, 8)]
                inimage = sum(1 for v in vals if base <= v < base + size)
                print("      data pointer x%d in %-9s @rva 0x%x" % (c, n, va + i))
                print("        neighbourhood: %d/%d 8-byte slots are in-image pointers" % (inimage, len(vals)))
                for k, v in enumerate(vals[:10]):
                    tag = ""
                    if base <= v < base + size:
                        o2, _ = off_of(v)
                        if o2:
                            with open(path, "rb") as f:
                                f.seek(o2)
                                s2 = f.read(44).split(b"\x00")[0]
                            if all(32 <= ch < 127 for ch in s2) and len(s2) > 3:
                                tag = " -> %r" % s2.decode()
                    print("          [%2d] 0x%x%s" % (row_start // 8 + k, v, tag))

        code_hits = 0
        for n, va, praw, blob in code_blocks:
            for m in __import__("re").finditer(rb"\x48\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d](....)", blob):
                disp = struct.unpack("<i", m.group(1))[0]
                insn_va = base + va + m.start()
                if insn_va + 7 + disp == sva:
                    code_hits += 1
                    if code_hits <= 3:
                        print("      CODE lea at rva 0x%x (section %s)" % (va + m.start(), n))
        print("      totals: %d data pointer(s), %d code lea(s)" % (total_ptr, code_hits))
    pe.close()
    print()
