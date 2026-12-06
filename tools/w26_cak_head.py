#!/usr/bin/env python3
"""Are the .cak TOCs readable, and does 2K23's parser knowledge carry to 2K26?

WPatch's B1 work established 2K23's container: an 'FDIR' magic and a 0x58-byte
header, then a TOC. 2K26's archives start with the same magic, which is the whole
basis for reusing that parser on the newer game.

But three sampled 2K26 caks had identical first 96 bytes. A header holding real
per-file counts and offsets cannot be identical across archives of 0.4 MB, 12 GB
and 24 GB. So either that block is a fixed key/salt block, or the TOC is
obfuscated - and if it is obfuscated, the cak parser does NOT carry over and the
roster diff needs a different route. This measures that directly.

Reads only the first bytes of each file, so it works on multi-GB archives.
"""
import hashlib
import os
from collections import defaultdict

GAMES = {
    "2K23": r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23",
    "2K26": r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K26",
}


def head(path, n):
    with open(path, "rb") as f:
        return f.read(n)


for label, d in GAMES.items():
    print("=" * 96)
    if not os.path.isdir(d):
        print("%s: directory not found" % label)
        continue
    caks = sorted(f for f in os.listdir(d) if f.endswith(".cak"))
    print("%s  %d cak file(s)" % (label, len(caks)))

    groups = defaultdict(list)
    for name in caks:
        p = os.path.join(d, name)
        h = head(p, 64)
        groups[hashlib.sha256(h).hexdigest()[:16]].append((name, os.path.getsize(p), h))

    print("  distinct first-64-byte blocks: %d" % len(groups))
    for digest, members in groups.items():
        names = ", ".join("%s(%.2f GB)" % (m[0], m[1] / 1073741824) for m in members[:4])
        more = "" if len(members) <= 4 else " +%d more" % (len(members) - 4)
        print("    %s  %d file(s): %s%s" % (digest, len(members), names, more))

    # show one header in full, annotated
    name, size, h = next(iter(groups.values()))[0]
    print("  sample header from %s:" % name)
    print("    ascii : %s" % "".join(chr(c) if 32 <= c < 127 else "." for c in h))
    print("    hex   : %s" % " ".join("%02x" % c for c in h[:48]))

    # does the head look like a structure, or like noise? Count distinct bytes and
    # the longest printable run. A counts/offsets header is mostly small integers
    # and zeros; ciphertext is uniformly distributed.
    z = h.count(0)
    print("    zero bytes in first 64: %d   distinct byte values: %d" % (z, len(set(h))))
    print()
