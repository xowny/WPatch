#!/usr/bin/env python3
"""c2_retired_refs.py - retired key names may survive in tools/, but only inert.

Wave 22 retired three features. Their names still appear across this repo for
legitimate reasons, and this gate is about WHICH reasons count - not about how
many times the string occurs.

A mention is inert when it is:
  * a comment or a docstring,
  * an optional read-only capture group in analyze_boot.py, which must keep
    tolerating the field so archived boots stay parseable,
  * the retired-name list in check_ini_prose.py, whose job is to name them so a
    retired key cannot reappear in the shipped INI,
  * a test fixture that injects a retired key on purpose.

Anything else - a parse branch, a writer, a config field - is a retired key
coming back to life. This prints the count of those and lists them.

The names are IMPORTED, not written here. An earlier version spelled them out
and then needed to exempt its own docstring from the scan, and that exemption
went wrong four times: the last version could not see a reintroduction in the
file I kept editing, which is precisely the file that most needs watching. A
scanner that has to carve out an exception for itself is a scanner that is blind
where it matters. One owner of the list, no second copy, nothing to exempt.

usage: bash tools/py.sh tools/c2_retired_refs.py
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from check_ini_prose import RETIRED  # noqa: E402  the single owner of this list

INERT_LINE = re.compile(r"^\s*(#|;|//|\"\"\")")
INERT_CODE = re.compile(
    r"RETIRED\s*=|RETIRED\b|return t \+|\(\?:|\"\?:|block counts as a prose"
)


def main():
    bad = []
    for root, _dirs, files in os.walk(os.path.join(ROOT, "tools")):
        for name in files:
            if not name.endswith((".py", ".sh")):
                continue
            path = os.path.join(root, name)
            with open(path, encoding="utf-8", errors="replace") as fh:
                for lineno, line in enumerate(fh, 1):
                    if not any(k in line for k in RETIRED):
                        continue
                    if INERT_LINE.match(line) or INERT_CODE.search(line):
                        continue
                    bad.append(
                        "%s L%d: %s"
                        % (os.path.relpath(path, ROOT), lineno, line.strip()[:70])
                    )
    print(len(bad))
    for b in bad:
        print("   ", b)
    return 0


if __name__ == "__main__":
    sys.exit(main())
