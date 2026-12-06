#!/usr/bin/env python3
"""Extract the match-speciality and SFX event vocabularies from both builds.

This is the concrete version of "what can be ported": not a guess about engines but
the two lists of match types each build actually names, side by side. A speciality
present in 2K26 and absent from 2K23's own vocabulary is a candidate that needs
implementation in the target; one present in both is already supported and only
needs enabling.
"""
import os
import re

FILES = [
    ("2K23", r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"),
    ("2K26", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K26/WWE2K26_x64.exe"),
]

PATTERNS = {
    "MatchSpeciality": re.compile(rb"MatchSpeciality_[A-Za-z0-9_]{2,40}"),
    "Match_": re.compile(rb"Match_[A-Za-z0-9_]{3,40}"),
    "Gamemode": re.compile(rb"[Gg]amemode[_A-Za-z0-9]{0,40}"),
    "Play_sfx_casket_amb": re.compile(rb"Play_sfx_[a-z0-9_]*?(?:casket|ambulance|coffin|stretcher|blood)[a-z0-9_]*"),
    "BleedingCond": re.compile(rb"[A-Za-z]*[Bb]leeding[A-Za-z0-9_]*"),
    "Speciality_pfx": re.compile(rb"[A-Za-z_]{0,20}Speciality_[A-Za-z0-9_]{2,40}"),
}

results = {}
for label, path in FILES:
    if not os.path.exists(path):
        continue
    found = {k: set() for k in PATTERNS}
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        off = 0
        tail = b""
        while off < size:
            b = f.read(16 * 1024 * 1024)
            if not b:
                break
            buf = tail + b
            for k, rx in PATTERNS.items():
                for m in rx.finditer(buf):
                    found[k].add(m.group(0).decode("ascii", "replace"))
            tail = buf[-64:]
            off += len(b)
    results[label] = found
    print("%s scanned" % label)

for k in PATTERNS:
    a = results.get("2K23", {}).get(k, set())
    b = results.get("2K26", {}).get(k, set())
    print("\n" + "=" * 90)
    print("%s   (2K23: %d  2K26: %d)" % (k, len(a), len(b)))
    only26 = sorted(b - a)
    both = sorted(a & b)
    only23 = sorted(a - b)
    if k == "MatchSpeciality":
        print("  IN BOTH (%d): %s" % (len(both), ", ".join(x.replace("MatchSpeciality_", "") for x in both)))
        print("  ONLY IN 2K26 (%d): %s" % (len(only26), ", ".join(x.replace("MatchSpeciality_", "") for x in only26)))
        print("  ONLY IN 2K23 (%d): %s" % (len(only23), ", ".join(x.replace("MatchSpeciality_", "") for x in only23)))
    else:
        print("  in both    (%d): %s" % (len(both), ", ".join(sorted(both)[:40])))
        print("  only in 2K26 (%d): %s" % (len(only26), ", ".join(only26[:40])))
        print("  only in 2K23 (%d): %s" % (len(only23), ", ".join(sorted(only23)[:40])))
