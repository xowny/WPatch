#!/usr/bin/env python3
"""Sweep the archive for offsets where the vendor decoder succeeds.

The previous run proved the harness works: oo2core_9_win64.dll loads, the export
resolves, and a wrong offset returns 0 rather than crashing. That turns "where is
the data" into a searchable question.

If the payload is a sequence of Oodle blocks, only true block starts should decode,
so the pattern of successes REVEALS the layout - block size, where the data begins,
and whether there is a separate index region. That is information no amount of
static reading produced.

Reads are capped and fuzz-safe, so a wrong guess costs a failed call.
"""
import ctypes
import os
import re
import struct

DLL = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/oo2core_9_win64.dll"
CAK = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile00.cak"

OUT_SIZE = 4 * 1024 * 1024
COMP_CAP = 1 * 1024 * 1024
SAMPLES = 400

lib = ctypes.WinDLL(DLL)
fn = lib.OodleLZ_Decompress
fn.restype = ctypes.c_longlong
fn.argtypes = [ctypes.c_void_p, ctypes.c_longlong, ctypes.c_void_p, ctypes.c_longlong,
               ctypes.c_int, ctypes.c_int, ctypes.c_int,
               ctypes.c_void_p, ctypes.c_longlong, ctypes.c_void_p, ctypes.c_void_p,
               ctypes.c_void_p, ctypes.c_longlong, ctypes.c_int]

size = os.path.getsize(CAK)
out = ctypes.create_string_buffer(OUT_SIZE)
PLAUSIBLE = re.compile(rb"[ -~]{8,}")


def try_decode(fh, off, nbytes):
    if off + 64 > size:
        return None
    fh.seek(off)
    comp = fh.read(min(nbytes, COMP_CAP))
    if len(comp) < 64:
        return None
    cbuf = ctypes.create_string_buffer(comp, len(comp))
    n = fn(ctypes.cast(cbuf, ctypes.c_void_p), len(comp),
           ctypes.cast(out, ctypes.c_void_p), OUT_SIZE,
           1, 0, 0, None, 0, None, None, None, 0, 0)
    return n


print("archive %s (%d bytes)" % (os.path.basename(CAK), size))
print("sweeping %d offsets across the whole file\n" % SAMPLES)
step = size // SAMPLES
hits = []
with open(CAK, "rb") as f:
    for k in range(SAMPLES):
        off = k * step
        n = try_decode(f, off, COMP_CAP)
        if n and n > 0:
            hits.append((off, n))
            runs = PLAUSIBLE.findall(out.raw[:n])
            print("  HIT  off 0x%-11x -> %8d bytes, %d run(s)  e.g. %r"
                  % (off, n, len(runs), runs[0][:50] if runs else b""))

print("\n%d of %d sampled offsets decoded" % (len(hits), SAMPLES))
if hits:
    print("success offsets (first 20): %s" % ", ".join("0x%x" % h[0] for h in hits[:20]))
    gaps = [hits[i + 1][0] - hits[i][0] for i in range(len(hits) - 1)]
    if gaps:
        print("gap between successes: min 0x%x, max 0x%x, mean 0x%x"
              % (min(gaps), max(gaps), sum(gaps) // len(gaps)))
else:
    print("no block start found at a 10 MB granularity - the layout needs finer search")
    # finer search near the head and the tail, where a TOC is most likely
    print("\nfine sweep: first 256 KB every 4 KB")
    with open(CAK, "rb") as f:
        for off in range(0, 0x40000, 0x1000):
            n = try_decode(f, off, 0x40000)
            if n and n > 0:
                print("   HIT 0x%x -> %d bytes" % (off, n))
    print("fine sweep: last 4 MB every 64 KB")
    with open(CAK, "rb") as f:
        for off in range(size - 4 * 1024 * 1024, size - 0x1000, 0x10000):
            n = try_decode(f, off, 0x100000)
            if n and n > 0:
                print("   HIT 0x%x -> %d bytes" % (off, n))
