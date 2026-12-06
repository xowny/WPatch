#!/usr/bin/env python3
"""Call the game's OWN Oodle decoder instead of reversing anything.

Every previous attempt tried to understand the container by reading bytes or code.
But oo2core_9_win64.dll ships in the game folder and exports OodleLZ_Decompress -
so the payload can simply be handed to the vendor's own routine, in this process,
with no game running and no codec to reimplement.

The unknown remains WHERE a compressed block begins. Rather than guess once, this
sweeps candidate offsets and reports, for each, whether the decoder returns a
positive size and whether the output contains anything structured (a claim that the
container's own names would show up if the right blob was hit).

Safety: fuzzSafe=1, checkCRC=0, and a hard-capped compressed input, so a wrong
offset fails rather than running away. A wrong guess costs a failed call, not a
crash of anything that matters.
"""
import ctypes
import os
import re
import struct

DLL = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/oo2core_9_win64.dll"
CAK = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile00.cak"

OUT_SIZE = 4 * 1024 * 1024     # 4 MB out buffer per attempt
COMP_CAP = 512 * 1024          # never feed more than 512 KB

print("loading %s" % DLL)
lib = ctypes.WinDLL(DLL)
fn = lib.OodleLZ_Decompress
fn.restype = ctypes.c_longlong
fn.argtypes = [
    ctypes.c_void_p, ctypes.c_longlong,     # compBuff, compSize
    ctypes.c_void_p, ctypes.c_longlong,     # rawBuff, rawSize
    ctypes.c_int, ctypes.c_int, ctypes.c_int,   # fuzzSafe, checkCRC, verbosity
    ctypes.c_void_p, ctypes.c_longlong,     # decBufBase, decBufSize
    ctypes.c_void_p, ctypes.c_void_p,       # fpCallback, callbackUserData
    ctypes.c_void_p, ctypes.c_longlong,     # decoderMemory, decoderMemorySize
    ctypes.c_int,                           # threadPhase
]
print("  OodleLZ_Decompress resolved")

size = os.path.getsize(CAK)
with open(CAK, "rb") as f:
    head = f.read(1024 * 1024)          # first 1 MB is plenty for a header-area blob
print("cak size %d, read %d bytes of head" % (size, len(head)))

out = ctypes.create_string_buffer(OUT_SIZE)
PLAUSIBLE = re.compile(rb"[ -~]{6,}")

OFFSETS = [0x58, 0x60, 0x100, 0x200, 0x400, 0x800, 0x1000, 0x2000, 0x4000, 0x8000,
           0x10000, 0x20000, 0x40000, 0x80000]

results = []
for off in OFFSETS:
    if off >= len(head):
        continue
    comp = head[off:off + COMP_CAP]
    cbuf = ctypes.create_string_buffer(comp, len(comp))
    n = fn(ctypes.cast(cbuf, ctypes.c_void_p), len(comp),
           ctypes.cast(out, ctypes.c_void_p), OUT_SIZE,
           1, 0, 0,
           None, 0, None, None, None, 0, 0)
    tag = ""
    if n and n > 0:
        blob = out.raw[:n]
        runs = PLAUSIBLE.findall(blob)
        tag = "DECOMPRESSED %d bytes, %d printable run(s)" % (n, len(runs))
        if runs:
            tag += "  e.g. %r" % (runs[0][:60],)
    else:
        tag = "returned %d (not a block at this offset)" % n
    results.append((off, n, tag))
    print("  off 0x%-8x -> %s" % (off, tag))

hits = [r for r in results if r[1] and r[1] > 0]
print("\n%d of %d candidate offsets produced output" % (len(hits), len(results)))
if hits:
    print("first hit at 0x%x with %d bytes" % (hits[0][0], hits[0][1]))
    n = hits[0][1]
    blob = out.raw[:n]
    runs = PLAUSIBLE.findall(blob)
    print("sample printable runs (%d):" % len(runs))
    for r in runs[:12]:
        print("   %r" % r[:90])
