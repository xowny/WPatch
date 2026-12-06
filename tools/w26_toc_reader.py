#!/usr/bin/env python3
"""w26_toc_reader.py: WWE 2K23 / WWE 2K26 .cak TOC reader (stdlib-only).

Standalone port of the cak TOC chain documented in docs/W26-CAK-CHAIN.md:
  * name-key derivation FUN_1402996e0 (zigzag FUN_140299460 + ChaCha RNG
    FUN_1402a1e60/1402a1a90 + 4-lane CRC mixer FUN_140298c00)
  * mode-0 stream decode FUN_140299280 (incl. per-byte tail K-update)
  * TOC blob metadata (0x50 bytes at file[8:0x58]) and the five sections
    (tbl1, tbl2, file-table, section5 name records, string pool)

Empirical semantics baked in (unicorn-verified against WWE2K23_x64.exe):
  * 64-bit `crc32 r64, r/m64`: state = low 32 bits of dest, consumes the
    8 LE bytes of src through the CRC-32C table, result zero-extended.
  * 32-bit `crc32 r32, r/m32`: 4 LE bytes, standard CRC-32C step.
  * mode-0 tail: per byte, out = c ^ (K & 0xFF); K = c (pre-decrypt byte).

Usage:
  python w26_toc_reader.py --selftest
  python w26_toc_reader.py --probe <cak-path> [--key 0x........] [--dump out.json]
"""

import argparse
import json
import os
import struct
import sys

M32 = 0xFFFFFFFF
M64 = 0xFFFFFFFFFFFFFFFF

# Seed-pool literals (BSS std::string content at 0x1436d8c00/0xc20/0xc40).
SIGMA = b"expand 32-byte k"
KEY31 = b"r-v4WVyWOprRr7Qw9kN0myq5KCXGaaf"
NONCE = b"xTKmfw_"

# Mixer constants (FUN_140298c00; the 299b30/299ad0 obfuscation cancels).
MIX_A = 0x63516654
MIX_B = 0x68576d5a
MIX_C = 0x482b4d62
MIX_D = 0x51655468


# --------------------------------------------------------------------------
# CRC-32C (Castagnoli, poly 0x82F63B78), slicing-by-8
# --------------------------------------------------------------------------
def _build_tables():
    poly = 0x82F63B78
    t0 = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = (c >> 1) ^ (poly if c & 1 else 0)
        t0.append(c)
    tabs = [t0]
    for _ in range(7):
        prev = tabs[-1]
        tabs.append([(prev[i] >> 8) ^ t0[prev[i] & 0xFF] for i in range(256)])
    return tabs


_T = _build_tables()
_T0 = _T[0]
_T1, _T2, _T3, _T4, _T5, _T6, _T7 = _T[1], _T[2], _T[3], _T[4], _T[5], _T[6], _T[7]
_U32 = struct.Struct("<I").unpack_from
_U64 = struct.Struct("<Q").unpack_from


def crc32c(data):
    """Standard CRC-32C of bytes (init 0xFFFFFFFF, final xor-out)."""
    crc = 0xFFFFFFFF
    n = len(data)
    i = 0
    while i + 8 <= n:
        crc ^= _U32(data, i)[0]
        crc = (_T7[crc & 0xFF] ^ _T6[(crc >> 8) & 0xFF] ^ _T5[(crc >> 16) & 0xFF]
               ^ _T4[crc >> 24] ^ _T3[data[i + 4]] ^ _T2[data[i + 5]]
               ^ _T1[data[i + 6]] ^ _T0[data[i + 7]])
        i += 8
    while i < n:
        crc = (crc >> 8) ^ _T0[(crc ^ data[i]) & 0xFF]
        i += 1
    return crc ^ 0xFFFFFFFF


def crc32_step_byte(crc_u32, b):
    """32-bit `crc32 r32, r/m8` single-byte step."""
    return (crc_u32 >> 8) ^ _T0[(crc_u32 ^ b) & 0xFF]


def crc32_qword(state64, q):
    """64-bit `crc32 r64, r/m64`: low32(state), 8 LE bytes of q, zext result."""
    s = state64 & M32
    for b in struct.pack("<Q", q):
        s = (s >> 8) ^ _T0[(s ^ b) & 0xFF]
    return s & M32  # zero-extended to 64 bits


def ror64(x, n):
    return ((x >> n) | (x << (64 - n))) & M64


# --------------------------------------------------------------------------
# Name-key derivation (FUN_1402996e0)
# --------------------------------------------------------------------------
def zigzag(s, n):
    """FUN_140299460: 128 output bytes from the zigzag-bounced input string."""
    out = bytearray(128)
    idx = 0
    direction = 1
    for j in range(128):
        out[j] = s[idx] ^ 0x32
        nxt = idx + direction
        if nxt == 0 or nxt == n - 1:
            direction = -direction
        idx = nxt
    return out


def _chacha_block(w):
    """FUN_1402a1a90: standard ChaCha20 block, 10 double rounds, add-back."""
    x = list(w)
    def qr(a, b, c, d):
        x[a] = (x[a] + x[b]) & M32; x[d] ^= x[a]; x[d] = ((x[d] << 16) | (x[d] >> 16)) & M32
        x[c] = (x[c] + x[d]) & M32; x[b] ^= x[c]; x[b] = ((x[b] << 12) | (x[b] >> 20)) & M32
        x[a] = (x[a] + x[b]) & M32; x[d] ^= x[a]; x[d] = ((x[d] << 8) | (x[d] >> 24)) & M32
        x[c] = (x[c] + x[d]) & M32; x[b] ^= x[c]; x[b] = ((x[b] << 7) | (x[b] >> 25)) & M32
    for _ in range(10):
        qr(0, 4, 8, 12); qr(1, 5, 9, 13); qr(2, 6, 10, 14); qr(3, 7, 11, 15)
        qr(0, 5, 10, 15); qr(1, 6, 11, 12); qr(2, 7, 8, 13); qr(3, 4, 9, 14)
    return struct.pack("<16I", *[(x[i] + w[i]) & M32 for i in range(16)])


def chacha_keystream(nbytes):
    """FUN_1402a1e60 state: sigma/key literals, 64-bit counter from 0."""
    w = list(struct.unpack("<4I", SIGMA))
    w += list(struct.unpack("<8I", KEY31 + b"\x00"))
    w += [0, 0]  # 64-bit counter
    w += list(struct.unpack("<2I", NONCE + b"\x00"))
    out = bytearray()
    ctr = 0
    while len(out) < nbytes:
        w[12] = ctr & M32
        w[13] = (ctr >> 32) & M32
        out += _chacha_block(w)
        ctr += 1
    return bytes(out[:nbytes])


def mixer(data128, seed):
    """FUN_140298c00: 4-lane CRC mixer, size 0x80, returns 16 bytes."""
    seed &= M32
    lanes = [
        ((seed - MIX_A) & M64 * 0 + ((seed - MIX_A) & M64) * MIX_D + 0x80) & M64,
        (((seed + MIX_B) & M64) * MIX_C + 0x80) & M64,
        (((seed + MIX_A) & M64) * MIX_C + 0x80) & M64,
        (((seed - MIX_B) & M64) * MIX_D + 0x80) & M64,
    ]
    for it in range(4):
        for lane in range(4):
            q = _U64(data128, it * 32 + lane * 8)[0]
            l = lanes[lane]
            lanes[lane] = crc32_qword(l, q) ^ l
    l0, l1, l2, l3 = lanes
    # post-loop mixing (order-sensitive; l2 step is assignment, l1 is xor)
    t = (MIX_A * ((l0 + l3) & M64) + l1) & M64
    l2 = (l2 ^ ((MIX_B * ror64(t, 0x22)) & M64)) & M64
    t = (MIX_B * ((l2 + l1) & M64) + l0) & M64
    l3 = (l3 ^ ((MIX_A * ror64(t, 0x25)) & M64)) & M64
    t = (MIX_A * ((l2 + l0) & M64) + l3) & M64
    l0 = (l0 ^ ((MIX_B * ror64(t, 0x22)) & M64)) & M64
    l2 = (MIX_B * ((l1 + l3) & M64) + l2) & M64
    l1 = (l1 ^ ((MIX_A * ror64(l2, 0x25)) & M64)) & M64
    # final combine
    t = (MIX_A * l0 + l1) & M64
    oa = (ror64(t, 0x0B) + l0) & M64
    t = (MIX_B * l1 + oa) & M64
    ob = (ror64(t, 0x1A) + l1) & M64
    t = (MIX_A * oa + ob) & M64
    oa = (oa + ror64(t, 0x0B)) & M64
    t = (MIX_B * ob + oa) & M64
    ob = (ror64(t, 0x1A) + ob) & M64
    return struct.pack("<QQ", oa, ob)


def derive_key(basename, h4, h5):
    """FUN_1402996e0 port. Validated: ('bakedfile00.cak', 8, 7) -> 0x21d40e0a."""
    s = basename.lower() + ("%02d%02d" % (h4, h5))
    state = zigzag(s.encode("ascii"), len(s))
    ks = chacha_keystream(128)
    for i in range(128):
        state[i] ^= ks[i]
    o0, o1, o2, o3 = struct.unpack("<4I", mixer(state, _U32(state, 0)[0]))
    dwords = struct.unpack("<32I", state)
    dw = list(dwords)
    # crc chain starts from rdi = 0xFFFFFFFFFFFFFFFF (low 32 bits) and reads
    # the ORIGINAL qwords: every source qword is register-loaded before any
    # cascade/fold store touches it (verified at 0x140299891..0x140299a2b).
    orig = struct.pack("<32I", *dw)
    crc = 0xFFFFFFFF
    for k in range(16):
        crc = crc32_qword(crc, _U64(orig, k * 8)[0])
    # fold lands on dword 0 (0x1402998ca), then forward cascade
    dw[0] = (dw[0] ^ ((~o1 ^ ~o3 ^ o0 ^ o2) & M32)) & M32
    for i in range(1, 32):
        dw[i] = (dw[i] ^ dw[i - 1]) & M32
    # RNG round 2: re-init resets the counter -> same first block, 0x40 bytes
    state = bytearray(struct.pack("<32I", *dw))
    for i in range(64):
        state[i] ^= ks[i]
    p0, p1, p2, p3 = struct.unpack("<4I", mixer(state, (~crc) & M32))
    return (~p0 ^ ~p2 ^ p1 ^ p3) & M32


# --------------------------------------------------------------------------
# Mode-0 stream cipher (FUN_140299280)
# --------------------------------------------------------------------------
def mode0_decrypt(buf, key):
    """Decrypt buf in place with mode-0; return (plaintext, crc32c_final)."""
    out = bytearray(buf)
    k = key & M32
    i = 0
    n = len(out)
    while i + 8 <= n:
        c0 = _U32(out, i)[0]
        c1 = _U32(out, i + 4)[0]
        struct.pack_into("<I", out, i, c0 ^ k)
        struct.pack_into("<I", out, i + 4, c1 ^ c0)
        k = c1
        i += 8
    while i < n:
        c = out[i]
        out[i] = c ^ (k & 0xFF)
        k = c
        i += 1
    return out, crc32c(out)


def mode0_encrypt(buf, key):
    """Inverse of mode0_decrypt (algebraic inverse of the block/tail rules)."""
    out = bytearray(buf)
    k = key & M32
    i = 0
    n = len(out)
    while i + 8 <= n:
        p0 = _U32(out, i)[0]
        p1 = _U32(out, i + 4)[0]
        c0 = p0 ^ k
        c1 = (p1 ^ c0) & M32
        struct.pack_into("<I", out, i, c0)
        struct.pack_into("<I", out, i + 4, c1)
        k = c1
        i += 8
    while i < n:
        c = out[i] ^ (k & 0xFF)
        out[i] = c
        k = c
        i += 1
    return out


def pool_recode_mode1(buf, key_u32):
    """FUN_140299130 mode 1: b[i] = (i + key[i&3]) ^ b[i] (mod 256).

    Involution; key = the string's own leading u32 in the pool layout
    (pool offset for name strings).
    """
    kb = struct.pack("<I", key_u32 & M32)
    out = bytearray(buf)
    for i in range(len(out)):
        out[i] = ((i + kb[i & 3]) ^ out[i]) & 0xFF
    return out


# --------------------------------------------------------------------------
# TOC blob parsing
# --------------------------------------------------------------------------
META_FIELDS = (
    "file_count", "hash_count", "tbl1_size", "tbl1_crc", "tbl1_off",
    "tbl2_size", "tbl2_crc", "tbl2_off", "ft_size", "ft_crc", "ft_off",
    "s5_size", "s5_crc", "s5_off", "pool_size", "pool_crc", "pool_off",
    "reserved0", "reserved1", "blob_size",
)


class TocError(Exception):
    pass


def parse_meta(meta):
    if len(meta) != 0x50:
        raise TocError("meta block must be 0x50 bytes, got %d" % len(meta))
    vals = struct.unpack("<20I", meta)
    m = dict(zip(META_FIELDS, vals))
    # blob-relative offsets land at meta+0x10 (tbl1), so shift key names:
    m["tbl1_off"] = vals[4]  # 0x58 = total header size; tbl1 follows header
    m["tbl2_off"] = vals[7]
    m["ft_off"] = vals[10]
    m["s5_off"] = vals[13]
    m["pool_off"] = vals[16]
    m["blob_size"] = vals[19]
    return m


def meta_gates(m):
    """Consistency equations the game itself checks (FUN_140281df0)."""
    gates = []
    gates.append(("tbl1_size == hash_count*12",
                  m["tbl1_size"] == m["hash_count"] * 12))
    gates.append(("tbl2_size == file_count*12",
                  m["tbl2_size"] == m["file_count"] * 12))
    gates.append(("ft_size == file_count*0x1d",
                  m["ft_size"] == m["file_count"] * 0x1D))
    gates.append(("blob_size == pool_off+pool_size",
                  m["blob_size"] == m["pool_off"] + m["pool_size"]))
    return gates


def read_blob(path):
    """Read the TOC blob only (header first, then up to blob_size)."""
    with open(path, "rb") as f:
        head = f.read(0x58)
        if len(head) < 0x58:
            raise TocError("file too small for cak header")
        magic = head[0:4]
        h4, h5, b6, b7 = head[4], head[5], head[6], head[7]
        blob = bytearray(head)
        # blob_size unknown until meta decrypt; read a generous first chunk
        f.seek(0)
        chunk = f.read(0x1000000)
    return magic, h4, h5, b7, bytearray(chunk)


def decrypt_sections(blob, key, m):
    """Decrypt all five sections in place; verify CRCs. Returns list of
    (name, ok, stored, computed) tuples."""
    regions = (
        ("tbl1", m["tbl1_off"], m["tbl1_size"], m["tbl1_crc"]),
        ("tbl2", m["tbl2_off"], m["tbl2_size"], m["tbl2_crc"]),
        ("file-table", m["ft_off"], m["ft_size"], m["ft_crc"]),
        ("section5", m["s5_off"], m["s5_size"], m["s5_crc"]),
        ("pool", m["pool_off"], m["pool_size"], m["pool_crc"]),
    )
    results = []
    sections = {}
    for name, off, size, stored in regions:
        if off + size > len(blob):
            raise TocError("section %s exceeds blob (%d+%d > %d)"
                           % (name, off, size, len(blob)))
        sec, crc = mode0_decrypt(blob[off:off + size], key)
        sections[name] = sec
        results.append((name, crc == stored, stored, crc))
    return sections, results


def parse_tables(sections, m):
    """Parse decrypted tables into entry lists."""
    n_files = m["file_count"]
    n_hashes = m["hash_count"]

    tbl1 = []
    for i in range(n_hashes):
        h, idx = struct.unpack_from("<QI", sections["tbl1"], i * 12)
        tbl1.append((h, idx))

    tbl2 = []
    for i in range(n_files):
        h, idx = struct.unpack_from("<QI", sections["tbl2"], i * 12)
        tbl2.append((h, idx))

    entries = []
    for i in range(n_files):
        r = sections["file-table"][i * 0x1D:(i + 1) * 0x1D]
        f0, f4, f8 = struct.unpack_from("<3I", r, 0)
        off64 = struct.unpack_from("<Q", r, 0x0C)[0]
        f14, f18 = struct.unpack_from("<2I", r, 0x14)
        f1c = r[0x1C]
        entries.append({
            "idx": i, "u32@0": f0, "u32@4": f4, "u32@8": f8,
            "payload_off": off64, "u32@0x14": f14, "u32@0x18": f18,
            "u8@0x1c": f1c,
        })
    return tbl1, tbl2, entries


def parse_pool_strings(pool):
    """Pool: sequences of [len][bytes]; returns list of (offset, bytes)."""
    strings = []
    i = 0
    n = len(pool)
    while i < n:
        ln = pool[i]
        if ln == 0 or i + 1 + ln > n:
            break
        strings.append((i + 1, pool[i + 1:i + 1 + ln]))
        i += 1 + ln
    return strings


def resolve_names(sections, entries, tbl1, tbl2, m):
    """Map file entries to pool names via the section5 name records.

    Layout (empirical, FUN_14027ed90 lines 964/1083): name records are
    0x20-stride inside section5 with a 0x18-byte header; record+0xC holds
    the pool offset of the string. tbl1 links hash -> record slot.
    """
    s5 = sections["section5"]
    pool = sections["pool"]
    # index: record slot -> pool offset
    rec = {}
    off = 0x18
    while off + 0x20 <= len(s5):
        po = struct.unpack_from("<I", s5, off + 0x0C)[0]
        flag = struct.unpack_from("<I", s5, off + 0x18)[0]
        if po:
            rec[(off - 0x18) // 0x20] = po
        off += 0x20
    # tbl1: hash -> slot; record slot = hash & 0x7fffffff (game's direct index)
    hash_to_pool = {}
    for h, idx in tbl1:
        slot = h & 0x7FFFFFFF
        if slot in rec:
            hash_to_pool[h] = rec[slot]
    # tbl2: hash -> file idx
    name_by_idx = {}
    for h, idx in tbl2:
        po = hash_to_pool.get(h)
        if po is not None and po - 1 < len(pool):
            ln = pool[po - 1] if po >= 1 else 0
            if 0 < ln <= 255 and po + ln <= len(pool):
                name_by_idx[idx] = pool[po:po + ln]
    for e in entries:
        nm = name_by_idx.get(e["idx"])
        e["name"] = nm.decode("utf-8", "replace") if nm else None
        e["hash"] = None
    # also attach the hash tbl2 maps to this entry
    for h, idx in tbl2:
        if 0 <= idx < len(entries):
            entries[idx]["hash"] = h
    return rec, hash_to_pool


def size_from_offsets(entries, file_size):
    """Derive payload sizes from consecutive offsets (sorted)."""
    order = sorted(range(len(entries)), key=lambda i: entries[i]["payload_off"])
    for a, b in zip(order, order[1:]):
        entries[a]["size"] = entries[b]["payload_off"] - entries[a]["payload_off"]
    if order:
        last = order[-1]
        entries[last]["size"] = max(0, file_size - entries[last]["payload_off"])


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------
def selftest():
    ok = True

    def check(label, cond):
        nonlocal ok
        print("%s %s" % ("PASS" if cond else "FAIL", label))
        if not cond:
            ok = False

    # CRC-32C known vectors
    check("crc32c('123456789') == 0xE306928C", crc32c(b"123456789") == 0xE306928C)
    check("crc32c('') == 0", crc32c(b"") == 0)
    # unicorn-verified 64-bit crc32 instruction pairs
    check("crc32_qword(0x61790134676b1b69, 0x9974d75b333824fe) == 0x9f19c32b",
          crc32_qword(0x61790134676B1B69, 0x9974D75B333824FE) == 0x9F19C32B)
    check("crc32_qword(0x162a01dec28753f8, 0xbaa1c6f1404b6eaf) == 0x517220a4",
          crc32_qword(0x162A01DEC28753F8, 0xBAA1C6F1404B6EAF) == 0x517220A4)
    # mode-0 round trip (encrypt -> decrypt), incl. tails
    import random
    random.seed(2026)
    rt = True
    for size in (0, 1, 7, 8, 9, 15, 16, 17, 64, 67, 0x50):
        p = bytes(random.getrandbits(8) for _ in range(size))
        k = random.getrandbits(32)
        c = mode0_encrypt(p, k)
        d, crc = mode0_decrypt(c, k)
        if d != p or crc != crc32c(p):
            rt = False
            print("  round-trip failed at size %d" % size)
    check("mode-0 encrypt/decrypt round-trip (incl. tail bytes)", rt)
    # zigzag structure: n=20 trace period
    z = zigzag(b"abcdefghijklmnopqrst", 20)
    seq_ok = (z[0] == ord("a") ^ 0x32 and z[19] == ord("t") ^ 0x32
              and z[20] == ord("s") ^ 0x32 and z[37] == ord("a") ^ 0x32
              and z[38] == ord("b") ^ 0x32)
    check("zigzag n=20 bounce trace (0..19,18..1,0,1..)", seq_ok)
    # name-key derivation: validated target
    got = derive_key("bakedfile00.cak", 8, 7)
    check("derive_key('bakedfile00.cak',8,7) == 0x21d40e0a", got == 0x21D40E0A)
    if got != 0x21D40E0A:
        print("  got 0x%08x" % got)

    # keyemu cross-check (guarded: needs unicorn/pefile/capstone + game exe)
    try:
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                       "..", "analysis", "scratch", "w26", "cakchain"))
        from keyemu import KeyEmu  # noqa
        pairs = [(b"bakedfile01.cak", b"\x08\x07"),
                 (b"bakedfile50.cak", b"\x08\x07"),
                 (b"bakedfile00.cak", b"\x09\x09")]
        for nm, hdr in pairs:
            emu = KeyEmu(nm, hdr)
            ref = emu.run()
            mine = derive_key(nm.decode(), hdr[0], hdr[1])
            check("keyemu cross-check %s -> 0x%08x" % (nm.decode(), ref),
                  mine == ref)
    except Exception as exc:  # optional dependency path
        print("SKIP keyemu cross-check (%s)" % exc)

    print("SELFTEST-OK" if ok else "SELFTEST-FAILED")
    return 0 if ok else 1


def probe(path, key_override=None, dump_json=None):
    path = os.path.abspath(path)
    magic, h4, h5, b7, blob = read_blob(path)
    file_size = os.path.getsize(path)
    base = os.path.basename(path)
    print("== probe: %s ==" % path)
    print("file-size: %d  magic: %r  ver: %02d.%02d  flag: 0x%02x  container-type: %d"
          % (file_size, magic, h4, h5, b7, b7 & 0x7F))
    if magic != b"FDIR":
        print("FAIL magic is not FDIR")
        return 1

    candidates = []
    if key_override is not None:
        candidates.append(("override", key_override))
    else:
        candidates.append(("derived(%s,%d,%d)" % (base.lower(), h4, h5),
                           derive_key(base, h4, h5)))
        # 2K26 fallback: 2K23 fixed key (same engine chain)
        k23 = derive_key("bakedfile00.cak", 8, 7)
        if k23 != candidates[0][1]:
            candidates.append(("fixed-2k23", k23))

    meta = None
    used = None
    for label, key in candidates:
        try:
            cand_meta_raw, _ = mode0_decrypt(blob[8:0x58], key)
        except Exception:
            continue
        cand_meta = parse_meta(cand_meta_raw)
        gates = meta_gates(cand_meta)
        if all(g[1] for g in gates) and cand_meta["blob_size"] <= file_size + 8:
            meta = cand_meta
            used = (label, key)
            break
    if meta is None:
        print("FAIL no key candidate satisfied the metadata gates")
        for label, key in candidates:
            print("  tried %s key=0x%08x" % (label, key))
        # plaintext-size heuristic for layout divergence (2K26 branch)
        head = blob[:0x100]
        hits = []
        for off in range(0, 0x58 - 4):
            v = _U32(head, off)[0]
            if 0 < v <= file_size and abs(v - file_size) < 0x10000:
                hits.append((off, v))
        print("  raw-head size-like u32 hits: %r" % (hits[:8],))
        print("  raw head[:0x60]: %s" % head[:0x60].hex(" ", 8))
        return 1

    label, key = used
    print("name-key: 0x%08x (%s)" % (key, label))
    print("metadata: files=%d hashes=%d blob-size=0x%x (%d)"
          % (meta["file_count"], meta["hash_count"], meta["blob_size"],
             meta["blob_size"]))
    for name, passed in meta_gates(meta):
        print("  gate %-32s %s" % (name, "OK" if passed else "FAIL"))

    # ensure the full blob is loaded (bounded read: blob_size only)
    if len(blob) < meta["blob_size"]:
        need = meta["blob_size"]
        with open(path, "rb") as f:
            blob = bytearray(f.read(need))
        if len(blob) < need:
            print("FAIL blob_size %d exceeds file size %d" % (need, file_size))
            return 1
    else:
        del blob[meta["blob_size"]:]

    sections, crcs = decrypt_sections(blob, key, meta)
    all_ok = True
    print("sections:")
    for name, off, size, stored in (
            ("tbl1", meta["tbl1_off"], meta["tbl1_size"], meta["tbl1_crc"]),
            ("tbl2", meta["tbl2_off"], meta["tbl2_size"], meta["tbl2_crc"]),
            ("file-table", meta["ft_off"], meta["ft_size"], meta["ft_crc"]),
            ("section5", meta["s5_off"], meta["s5_size"], meta["s5_crc"]),
            ("pool", meta["pool_off"], meta["pool_size"], meta["pool_crc"])):
        res = next(r for r in crcs if r[0] == name)
        okc = res[1]
        all_ok = all_ok and okc
        print("  %-10s off=0x%-8x size=%-9d crc stored=0x%08x computed=0x%08x %s"
              % (name, off, size, stored, res[3], "OK" if okc else "FAIL"))

    tbl1, tbl2, entries = parse_tables(sections, meta)
    size_from_offsets(entries, file_size)
    resolve_names(sections, entries, tbl1, tbl2, meta)

    print("entries: %d (tbl1 hashes: %d)" % (len(entries), len(tbl1)))
    for e in entries[:10]:
        nm = e["name"] if e["name"] is not None else "<unresolved>"
        h = e["hash"] if e["hash"] is not None else 0
        print("  [%6d] name=%-40s hash=0x%016x payload-off=0x%x size=%s"
              % (e["idx"], nm, h, e["payload_off"],
                 e.get("size", "?")))

    strings = parse_pool_strings(sections["pool"])
    lens = [len(s[1]) for s in strings]
    print("pool: %d strings, longest %d bytes"
          % (len(strings), max(lens) if lens else 0))
    named = sum(1 for e in entries if e["name"])
    print("named entries: %d / %d" % (named, len(entries)))
    # 0x2c cross-check: TOC_A/TOC_B presence
    toc_hits = [s for s in strings if b"TOC_A" in s[1] or b"TOC_B" in s[1]]
    print("toc-0x2c: TOC_A/TOC_B entries in pool: %d"
          % len(toc_hits))

    if dump_json:
        with open(dump_json, "w") as f:
            json.dump({
                "path": path, "key": key, "key_label": label,
                "meta": meta, "crc_ok": all(r[1] for r in crcs),
                "tbl1_first": [{"hash": h, "idx": i} for h, i in tbl1[:16]],
                "tbl2_first": [{"hash": h, "idx": i} for h, i in tbl2[:16]],
                "entries": entries,
                "pool_first_strings": [
                    {"off": o, "s": b.decode("utf-8", "replace")}
                    for o, b in strings[:32]],
                "s5_head_hex": sections["section5"][:0x40].hex(" ", 8),
                "tbl1_head_hex": sections["tbl1"][:0x40].hex(" ", 8),
                "tbl2_head_hex": sections["tbl2"][:0x40].hex(" ", 8),
                "ft_head_hex": sections["file-table"][:0x40].hex(" ", 8),
            }, f, indent=1)
        print("dump: %s" % dump_json)

    if all_ok:
        print("TOC-READER-OK")
        return 0
    print("TOC-READER-FAILED (CRC mismatch)")
    return 1


def main():
    ap = argparse.ArgumentParser(description="WWE 2K23/2K26 .cak TOC reader")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--probe", metavar="CAK")
    ap.add_argument("--key", help="override name key (hex, e.g. 0x21d40e0a)")
    ap.add_argument("--dump", metavar="JSON", help="write full entry dump")
    args = ap.parse_args()
    if args.selftest:
        return selftest()
    if args.probe:
        key = int(args.key, 0) if args.key else None
        return probe(args.probe, key, args.dump)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
