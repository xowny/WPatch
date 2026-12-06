#!/usr/bin/env python3
"""Director-condition registry diff, and where 2K26's bleeding condition lives.

`IsBleeding` and `DirectorCondition_PlayerType_IsBleeding` are the delta that
matters for the blood port: 2K23 has the blood *assets* (BloodChance, BloodTarget,
BloodDecalArray.tex, liquid decal cb/map, first_blood animbank) but no bleeding
*state*. Director conditions are the scripting layer that reads player state, so
the registry they belong to is the right place to see what 2K26 added - and it is
a named table, which means it can be read without disassembling anything.

Also reports the file offset -> VA of the bleeding strings, so the next step
(locating the code that evaluates them) starts from a known address instead of a
search.
"""
import os
import re

FILES = [
    ("2K23", r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"),
    ("2K26", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K26/WWE2K26_x64.exe"),
]

RX_COND = re.compile(rb"DirectorCondition_[A-Za-z0-9_]{2,50}")
RX_BLOOD = re.compile(rb"[A-Za-z0-9_/]{0,24}(?:[Bb]leed|Blood|blood)[A-Za-z0-9_/]{0,30}")

CHUNK = 16 * 1024 * 1024
OVERLAP = 128

for label, path in FILES:
    print("=" * 98)
    if not os.path.exists(path):
        print("%s NOT FOUND" % label)
        continue
    print("%s   %s" % (label, path))
    conds = {}
    blood = {}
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
            for m in RX_COND.finditer(buf):
                conds.setdefault(m.group(0).decode("ascii", "replace"), base + m.start())
            for m in RX_BLOOD.finditer(buf):
                s = m.group(0).decode("ascii", "replace")
                if len(s) >= 6:
                    blood.setdefault(s, base + m.start())
            tail = buf[-OVERLAP:]
            off += len(b)

    print("  DirectorCondition_* tokens: %d" % len(conds))
    for c in sorted(conds):
        print("      %-56s @file 0x%x" % (c, conds[c]))

    print("  blood/bleed-related tokens: %d" % len(blood))
    for c in sorted(blood):
        print("      %-56s @file 0x%x" % (c, blood[c]))
    print()
