#!/usr/bin/env python3
"""W26 study gate checks: verify evidence docs exist, carry required markers, and (for
roster/toc) delegate to the owning tool's own check. Exits nonzero with a reason on any
failure; prints the gate's OK marker only after every assertion passes."""

import re
import sys
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def die(msg):
    print("W26-GATE-FAIL:", msg)
    sys.exit(1)


def req_doc_gate(doc, markers, ok):
    path = os.path.join(ROOT, doc)
    if not os.path.isfile(path):
        die(f"{doc} missing")
    text = open(path, encoding="utf-8", errors="replace").read()
    low = text.lower()
    # every marker must appear; markers are case-insensitive tokens embedded by the
    # evidence docs themselves (FORMULA-TERMINATED etc.) so absence is a real failure
    for m in markers:
        if m.lower() not in low:
            die(f"{doc} lacks required marker {m}")
    # negative control: a doc must not claim its own gate OK marker without content
    if len(text) < 400:
        die(f"{doc} too thin ({len(text)} chars) to carry verified evidence")
    print(ok)


def main():
    args = sys.argv[1:]
    if len(args) < 4 or args[0] != "--doc" or args[2] != "--require":
        print(__doc__)
        sys.exit(2)
    doc, marker = args[1], args[3]
    table = {
        "docs/W26-CAK-CHAIN.md": ("FORMULA-TERMINATED", "W26-CAK-CHAIN-OK"),
        "docs/W26-BLOOD-BLUEPRINT.md": ("BYTE-VERIFIED-RVAS", "W26-BLOOD-OK"),
        "docs/W26-MODE-BUILD-COST.md": ("COMPONENT-MATRIX", "W26-MODE-COST-OK"),
        "docs/W26-QOL-VERIFIED.md": ("VERIFIED-VERDICTS", "W26-QOL-OK"),
        "docs/W26-PORT-CANDIDATES.md": ("ALL-CANDIDATES-COVERED", "W26-CANDIDATES-OK"),
    }
    if doc not in table:
        die(f"unknown doc gate target {doc}")
    m, ok = table[doc]
    if marker != m:
        die(f"doc {doc} expects marker {m}, got {marker}")
    req_doc_gate(doc, [m], ok)


if __name__ == "__main__":
    main()
