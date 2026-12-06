#!/usr/bin/env python3
"""Test the dense head regions: are they TOC entries, and do they decode?

The dense-head scan found windows ~70% printable that the earlier coarse sweeps
never sampled. Some look like tables with sequential increments. Two tests:

  1. periodicity: a table of 44-byte entries should show structure at stride 0x2c,
     which is the entry size measured from the loader's own allocation arithmetic.
  2. decode: hand the bytes at those offsets to the shipped OodleLZ_Decompress. If
     they decode, they are blocks at offsets no coarse sweep would have found.
"""
import ctypes
import os
import struct

DLL = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/oo2core_9_win64.dll"
CAK = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile00.cak"
OUT_SIZE = 4 * 1024 * 1024

lib = ctypes.WinDLL(DLL)
fn = lib.OodleLZ_Decompress
fn.restype = ctypes.c_longlong
fn.argtypes = [ctypes.c_void_p, ctypes.c_longlong, ctypes.c_void_p, ctypes.c_longlong,
               ctypes.c_int, ctypes.c_int, ctypes.c_int,
               ctypes.c_void_p, ctypes.c_longlong, ctypes.c_void_p, ctypes.c_void_p,
               ctypes.c_void_p, ctypes.c_longlong, ctypes.c_int]

OFFS = [0x2B5A00, 0x2BA600, 0x2BAA00, 0x2BAE00, 0x2BB200, 0x357E00, 0x372800,
        0x372A00, 0x3C1C00, 0x433400, 0xC76E00]

out = ctypes.create_string_buffer(OUT_SIZE)
size = os.path.getsize(CAK)

print("=== 1. decode test at each dense offset (the shipped decoder, in-process) ===")
with open(CAK, "rb") as f:
    for off in OFFS:
        f.seek(off)
        comp = f.read(2 * 1024 * 1024)
        cbuf = ctypes.create_string_buffer(comp, len(comp))
        n = fn(ctypes.cast(cbuf, ctypes.c_void_p), len(comp),
               ctypes.cast(out, ctypes.c_void_p), OUT_SIZE,
               1, 0, 0, None, 0, None, None, None, 0, 0)
        print("  0x%-9x comp=%d -> decode=%d" % (off, len(comp), n))

print("\n=== 2. periodicity at stride 0x2c (44) ===")
with open(CAK, "rb") as f:
    for off in OFFS:
        f.seek(off)
        b = f.read(0x2c * 16)
        if len(b) < 0x2c * 4:
            continue
        # how many 44-byte blocks are byte-identical to the previous block?
        same = 0
        best_stride = None
        for stride in (0x2C, 0x2B, 0x2D, 0x28, 0x30, 0x20, 0x40):
            n_blocks = len(b) // stride - 1
            if n_blocks < 2:
                continue
            eq = sum(1 for i in range(n_blocks) if b[i * stride:(i + 1) * stride] == b[(i + 1) * stride:(i + 2) * stride])
            if best_stride is None or eq > same:
                same, best_stride = eq, stride
        print("  0x%-9x identical consecutive blocks: %d at best stride 0x%x"
              % (off, same, best_stride or 0))
        if off in (0x2B5A00, 0x2BA600):
            print("     hexdump (first 0x58 bytes):")
            for i in range(0, 0x58, 16):
                chunk = b[i:i + 16]
                words = " ".join("%02x" % c for c in chunk)
                asc = "".join(chr(c) if 32 <= c < 127 else "." for c in chunk)
                print("       +0x%02x  %-47s  %s" % (i, words, asc))
