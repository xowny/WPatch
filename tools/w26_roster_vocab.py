#!/usr/bin/env python3
"""One pass over both executables, answering two of the three asks.

ROSTER (ask 3): superstar names are the thing that decides "who is in 2K26 but not
2K23". If the names live in the executables' string tables, the diff is a scan and
needs no .cak parser at all - which matters, because both games' cak headers look
encoded and a TOC decoder would be its own project.

IMPROVEMENTS (ask 1): extract identifier vocabularies and diff them, so the
additions in 2K26 show up as concrete named things rather than as a vibe.

Both are one scan of each file: a name list is a cheap byte search, and the
vocabulary is a regex over the same chunks.
"""
import os
import re

FILES = [
    ("2K23", r"D:/DESKTOP/wwe23-mf/WWE2K23_x64.exe"),
    ("2K26", r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K26/WWE2K26_x64.exe"),
]

# Names spanning eras: established workers (expected in both) and recent ones
# (candidates for 2K26-only). This is a probe list, not a roster claim.
NAMES = [
    # long-established
    "Undertaker", "JohnCena", "Cena", "Reigns", "Orton", "Mysterio", "Rollins",
    "Rhodes", "Lesnar", "TripleH", "ShawnMichaels", "BretHart", "StoneCold",
    "Kane", "BigShow", "Edge", "Christian", "JeffHardy", "Lita", "Trish",
    "Chyna", "Batista", "ReyMysterio", "Punk", "McMahon", "Austin",
    # women
    "Becky", "Charlotte", "Sasha", "Bianca", "Rhea", "Asuka", "Bayley", "Alexa",
    "Nia", "Naomi", "Carmella", "Zelina", "Raquel", "Jade",
    # newer-era
    "BronBreakker", "Breakker", "SoloSikoa", "Sikoa", "JacobFatu", "Fatu",
    "TiffanyStratton", "Stratton", "LAKnight", "Knight", "Gunther", "Dominik",
    "LivMorgan", "Liv", "Cargill", "Roxanne", "TrickWilliams", "Carmelo",
    "Bron", "ObaFemi", "StephanieVaquer", "Vaquer", "Penta", "Fenix", "Andrade",
    "Giulia", "Mercedes", "Ospreay", "Okada", "Tonga", "Usos", "JimmyUso", "JeyUso",
    # legacy / legends
    "Hogan", "Flair", "Angle", "Jericho", "MickFoley", "Foley", "Booker", "RVD",
]

# Identifier vocabulary. A generic snake_case token of reasonable length is
# selective enough to be meaningful while still catching the engine's own naming.
RE_VOCAB = re.compile(rb"[A-Za-z][A-Za-z0-9]{2,24}(?:_[A-Za-z0-9]{2,40}){1,4}")

CHUNK = 16 * 1024 * 1024
OVERLAP = 96

out = {}
for label, path in FILES:
    if not os.path.exists(path):
        print("%s NOT FOUND" % label)
        continue
    print("scanning %s ..." % label, flush=True)
    name_hits = {n: 0 for n in NAMES}
    vocab = set()
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        off = 0
        tail = b""
        while off < size:
            b = f.read(CHUNK)
            if not b:
                break
            buf = tail + b
            for n in NAMES:
                name_hits[n] += buf.count(n.encode())
            for m in RE_VOCAB.finditer(buf):
                vocab.add(m.group(0))
            tail = buf[-OVERLAP:]
            off += len(b)
    out[label] = (name_hits, vocab)
    print("  %s: %d name candidate(s), %d vocab token(s)" % (label, len(name_hits), len(vocab)))

if len(out) != 2:
    raise SystemExit("need both files")

nh23, v23 = out["2K23"]
nh26, v26 = out["2K26"]

print("\n" + "=" * 92)
print("ROSTER PROBE  (raw byte hits in each executable)")
print("%-18s %8s %8s   %s" % ("name", "2K23", "2K26", "reading"))
for n in NAMES:
    a, b = nh23[n], nh26[n]
    if a == 0 and b == 0:
        continue
    if a == 0 and b > 0:
        verdict = "2K26 ONLY"
    elif a > 0 and b == 0:
        verdict = "2K23 only (removed in 2K26)"
    else:
        verdict = "both"
    print("  %-16s %8d %8d   %s" % (n, a, b, verdict))

print("\n" + "=" * 92)
print("IMPROVEMENT SWEEP  (identifier vocabulary)")
print("  total tokens: 2K23=%d  2K26=%d   shared=%d" % (len(v23), len(v26), len(v23 & v26)))
only26 = v26 - v23
only23 = v23 - v26

# group the 2K26-only tokens by their first two underscore components
groups = {}
for t in only26:
    try:
        s = t.decode("ascii")
    except UnicodeDecodeError:
        continue
    parts = s.split("_")
    key = "_".join(parts[:2]) if len(parts) >= 2 else parts[0]
    groups.setdefault(key, []).append(s)

ranked = sorted(groups.items(), key=lambda kv: -len(kv[1]))
print("\n  2K26-only vocabulary, by prefix (top 45 groups):")
for k, v in ranked[:45]:
    sample = ", ".join(sorted(v)[:5])
    print("    %-34s %5d   e.g. %s" % (k, len(v), sample[:110]))

print("\n  2K23-only vocabulary, by prefix (top 20 groups) - things 2K26 dropped:")
groups23 = {}
for t in only23:
    try:
        s = t.decode("ascii")
    except UnicodeDecodeError:
        continue
    parts = s.split("_")
    groups23.setdefault("_".join(parts[:2]) if len(parts) >= 2 else parts[0], []).append(s)
for k, v in sorted(groups23.items(), key=lambda kv: -len(kv[1]))[:20]:
    print("    %-34s %5d   e.g. %s" % (k, len(v), ", ".join(sorted(v)[:4])[:100]))
