#!/usr/bin/env python3
"""Locate SERIALIZED DXD12 ROOT SIGNATURES in shipped game data and measure them.

WHY THIS EXISTS
---------------
`wp_rootsig_layout_parse` can read the layout out of a serialized root signature
and the capture hook can hand it one at run time - but the capture needs the game
to boot, and booting the game is the user's job. `CreateRootSignature` takes a
blob, so the blob exists BEFORE the call: either the engine builds a
`D3D12_ROOT_SIGNATURE_DESC` at run time and serializes it then, or it loaded a
serialized blob out of its asset package. This finds out which, by measurement,
and a positive answer unblocks the whole of Phase 6 without a boot.

WHAT IT MATCHES, AND WHY NOT ON THE MAGIC ALONE
-----------------------------------------------
A serialized root signature is a DXBC container holding a part whose fourcc is
`RTS0` (what d3d12.dll emits for 1.0 AND 1.1) or `SHDR` (what the DXC compiler
emits). The 81 GB of .pak/.cak asset data is full of DXBC containers that are
SHADER bytecode, so a filter that stopped at the `DXBC` magic would return tens
of thousands of hits and none of them a root signature.

THE CONTAINER HEADER, AND A BUG THIS FILE SHIPPED WITH
------------------------------------------------------
    0x00  magic          'DXBC'
    0x04  checksum       16 bytes
    0x14  version        u32, always 1
    0x18  size           u32, whole container
    0x1C  partCount      u32
    0x20  partOffset[]   u32 per part - POINTERS, not {fourcc,size} entries
    ...   at each offset: fourcc(4) size(4) payload

The first version of this scanner assumed the part table was inline
`{fourcc,size}` entries at 0x20. That is the legacy layout, and against the real
header it found ZERO containers in a 60 MB executable and ZERO in the oracle's
own fixture - a real serialized root signature. The negative result was an
artifact of the bug, not a statement about the engine, and it would have been
reported as "the engine ships no root signatures" had it not been checked
against a known-good input first. The positive control is the whole reason the
fixture exists.

MEASUREMENT LIVES IN ONE PLACE
------------------------------
This file LOCATES candidate containers; it does not parse root signatures.
`wp_rootsig_layout_parse` - the reader validated byte-for-byte against Microsoft's
own D3D12SerializeRootSignature by gate G44 - does that, via rootsig_driver.exe.
Two parsers agreeing would prove nothing, since they can share a blind spot; a
Python guess and a C++ reader that has been checked against the vendor is not
agreement, it is one parser and one locator.

Usage:  scan_rootsig_blobs.py FILE [FILE...] [--out DIR] [--driver PATH]
"""
import io
import os
import struct
import subprocess
import sys

MAGIC = b'DXBC'
OFF_VERSION = 0x14
OFF_SIZE = 0x18
OFF_PARTS = 0x1C
OFF_TABLE = 0x20
ENTRY = 4                     # the table holds u32 OFFSETS
PART_HEAD = 8                 # fourcc(4) + size(4) at each part offset
MAX_PARTS = 64
CHUNK = 8 << 20
# A container found near the end of a chunk is read again on the next pass, so the
# bytes its header needs must survive in the carry. 64 KiB covers the largest
# header this accepts (0x20 + 64*4) with room to spare.
OVERLAP = 1 << 16

ROOT_SIG_PARTS = (b'RTS0', b'SHDR')


def looks_like_container(buf, off):
    """Cheap header sanity. Returns True/False; NEVER interprets a part.

    This is a FILTER, not a parser. Everything that could be wrong in a wrong way
    - a part's fourcc, a part's extent, whether the payload is a root signature
    at all - is left to the C++ reader, which is the thing that has been measured
    against the vendor's serializer.
    """
    if off + OFF_TABLE > len(buf):
        return False
    if buf[off:off + 4] != MAGIC:
        return False
    (version,) = struct.unpack_from('<I', buf, off + OFF_VERSION)
    (size,) = struct.unpack_from('<I', buf, off + OFF_SIZE)
    (parts,) = struct.unpack_from('<I', buf, off + OFF_PARTS)
    if version != 1:
        return False            # not container bytes at all
    if parts == 0 or parts > MAX_PARTS:
        return False
    if size < OFF_TABLE + parts * ENTRY:
        return False
    if off + OFF_TABLE + parts * ENTRY > len(buf):
        return False
    return True


def part_fourccs(buf, off, parts, size):
    """The fourccs of every part whose header fits inside the container."""
    tags = []
    for i in range(parts):
        (po,) = struct.unpack_from('<I', buf, off + OFF_TABLE + i * ENTRY)
        # An offset outside the container is not a hit. Named rather than ignored:
        # a truncated read that silently yielded fewer parts would look like a
        # container with fewer bindings.
        if po < OFF_TABLE or po + PART_HEAD > size:
            return None
        if off + po + 4 > len(buf):
            return None
        tags.append(bytes(buf[off + po:off + po + 4]))
    return tags


def scan(path, out_dir, driver, limit):
    total = 0
    measured = 0
    with open(path, 'rb') as fh:
        base = 0
        carry = b''
        while True:
            chunk = fh.read(CHUNK)
            if not chunk:
                break
            buf = carry + chunk
            buf_base = base - len(carry)
            pos = 0
            while True:
                i = buf.find(MAGIC, pos)
                if i < 0:
                    break
                pos = i + 4
                if not looks_like_container(buf, i):
                    continue
                (size,) = struct.unpack_from('<I', buf, i + OFF_SIZE)
                (parts,) = struct.unpack_from('<I', buf, i + OFF_PARTS)
                if buf_base + i + size > len(buf):
                    continue        # body straddles the edge; next pass
                tags = part_fourccs(buf, i, parts, size)
                if tags is None:
                    continue
                if not any(t in ROOT_SIG_PARTS for t in tags):
                    continue        # a shader container, not a root signature
                total += 1
                blob = bytes(buf[i:i + size])
                name = '%s@%d.bin' % (os.path.basename(path), buf_base + i)
                dst = os.path.join(out_dir, name) if out_dir else None
                if dst:
                    with open(dst, 'wb') as out:
                        out.write(blob)
                verdict = measure(driver, dst, blob, size)
                if verdict is not None:
                    measured += 1
                    print('  %s  %d bytes  parts=%s' %
                          (name, size, b','.join(t for t in tags).decode()))
                    for ln in verdict:
                        print('      ' + ln)
                if limit and total >= limit:
                    return total, measured
            base += len(chunk)
            carry = buf[-OVERLAP:] if len(buf) > OVERLAP else buf
    return total, measured


def measure(driver, path, blob, size):
    """Hand the blob to the VALIDATED reader. -> its lines, or None."""
    if not driver or not os.path.exists(driver):
        return None
    if not path:
        tmp = os.path.join(OUT_DIR, '_probe.bin')
        with open(tmp, 'wb') as fh:
            fh.write(blob)
        path = tmp
    try:
        r = subprocess.run([driver, path], capture_output=True, text=True,
                           timeout=60)
    except Exception:
        return None
    out = [l for l in (r.stdout or '').splitlines() if l.strip()]
    return out[:24]


OUT_DIR = ''


def main(argv):
    global OUT_DIR
    files = []
    out_dir = None
    driver = None
    limit = None
    i = 1
    while i < len(argv):
        a = argv[i]
        if a == '--out':
            out_dir = argv[i + 1]; i += 2; continue
        if a == '--driver':
            driver = argv[i + 1]; i += 2; continue
        if a == '--limit':
            limit = int(argv[i + 1]); i += 2; continue
        files.append(a); i += 1
    if not files:
        sys.stderr.write(__doc__)
        return 2
    OUT_DIR = out_dir or 'analysis/probe/rootsig-scan'
    if not os.path.isdir(OUT_DIR):
        os.makedirs(OUT_DIR)
    if driver is None:
        cand = os.path.join('build', 'rootsig_driver.exe')
        driver = cand if os.path.exists(cand) else None

    grand_t = grand_m = 0
    for path in files:
        if not os.path.exists(path):
            print('MISSING %s' % path)
            continue
        print('%s (%d bytes)' % (os.path.basename(path), os.path.getsize(path)))
        t, m = scan(path, out_dir, driver, limit)
        grand_t += t
        grand_m += m
        print('  %d root-signature container(s), %d measured by the reader'
              % (t, m))
    print('TOTAL %d found, %d measured' % (grand_t, grand_m))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
