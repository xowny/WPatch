#!/usr/bin/env python
"""Assert the SHIPPED artifact carries the wave-18 fix, not just the source.

WHY THIS EXISTS
---------------
B2 proves the source has no B6 branch: it greps src/hooks.cpp for the string
"movie: skipped". That is a claim about the source. The claim that matters is
about the BINARY the game loads - a stale artifact, or a build that predates
the revert, would ship B6 while the source read clean, and every source-level
gate would stay green. Nothing asserted the artifact's contents directly.

It also checks the three copies against each other: build/, the game folder, and
the archive copy whose name is DERIVED from build/'s own PE timestamp (see
PATHS archived). Deploy has already been verifying the first two by hash; this
states it once, in the same run, and adds the archive. The archive name is
computed rather than written down: a literal there is a per-build-bump edit that
gets forgotten, and this tool already had that defect once.

Note on the expected strings: the log writer emits FORMAT specifiers
(window=%d, budget=%u), not the rendered literals, so the expected forms are
the specifiers. Getting that wrong looks exactly like a missing feature - the
first version of this check expected the literal "window=1" and reported it
missing from a perfectly good artifact.

usage: bash tools/py.sh tools/verify_artifact_contents.py
"""
import hashlib
import os
import struct
import sys

def _pe_stamp(path):
    """The PE TimeDateStamp of `path` as 8 lowercase hex digits, or "" if it cannot
    be read. Same field the plugin logs as its build id."""
    try:
        with open(path, "rb") as fh:
            head = fh.read(0x40)
            if len(head) < 0x40:
                return ""
            off = struct.unpack_from("<I", head, 0x3C)[0]
            fh.seek(off + 8)
            stamp = fh.read(4)
            if len(stamp) < 4:
                return ""
        return "%08x" % struct.unpack("<I", stamp)[0]
    except OSError:
        return ""


ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

COPIES = {
    "build": os.path.join(ROOT, "build", "WPatch.asi"),
    "deployed": r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/WPatch.asi",
    # Derived, not written down. The archive is named for the build it holds, and
    # the build id is the PE timestamp of the file being archived, so the name can
    # be computed. Hardcoding it meant every rebuild broke this gate and left a
    # manual archive step that was easy to forget - which is exactly what
    # happened, and why W4 stopped printing its EXPECT.
    "archived": os.path.join(ROOT, "analysis", "artifacts",
                             "WPatch.asi.0x%s" % _pe_stamp(
                                 os.path.join(ROOT, "build", "WPatch.asi"))),
}

# B6 logged this when it deliberately failed a matched open. Its absence from the
# BINARY is the proof the revert reached the artifact.
MUST_BE_ABSENT = [b"movie: skipped"]

# What the fast-forward path writes, as format specifiers.
MUST_BE_PRESENT = [
    b"at-last-frame",
    b"budget-exhausted",
    b"wall-capped",
    b"still-under-budget",
    b"probe: close",
    b"matched=",
    b"window=%",
    b"budget=%",
]


def main():
    # Optional argv replaces the copy list, so this can be pointed at a real
    # pre-fix binary and SEEN failing. The control exists: the game folder keeps
    # WPatch.asi.bak-bugfix, the build that was live at the 2026-09-15 crash,
    # and it does contain the B6 string. A negative assertion that has never
    # been seen to fail is not known to be able to.
    copies = dict(COPIES)
    if len(sys.argv) > 1:
        copies = {"arg%d" % i: p for i, p in enumerate(sys.argv[1:], 1)}
        print("  checking caller-supplied artifacts: %s" % list(copies.values()))
    digests = {}
    failures = []
    for label, path in copies.items():
        if not os.path.exists(path):
            failures.append("%s: missing at %s" % (label, path))
            continue
        blob = open(path, "rb").read()
        digests[label] = hashlib.sha256(blob).hexdigest()
        print("  %-9s %7dB sha256[:16]=%s" % (label, len(blob), digests[label][:16]))
        # Both statements below are conditional. The first version printed
        # "B6 string absent" unconditionally, so the negative control produced
        # a report contradicting itself - the line said absent while the failure
        # list said present. A reader scanning the top line would have taken
        # away the opposite of the truth, which is the one thing a failure
        # report must never do.
        absent_ok = True
        for s in MUST_BE_ABSENT:
            if s in blob:
                absent_ok = False
                failures.append("%s: contains %r - B6 is still in the artifact"
                                % (label, s.decode()))
            else:
                print("            B6 string %r absent" % s.decode())
        missing = [s.decode() for s in MUST_BE_PRESENT if s not in blob]
        if missing:
            failures.append("%s: missing %s" % (label, ", ".join(missing)))
        else:
            print("            all %d fast-forward strings present"
                  % len(MUST_BE_PRESENT))

    if len(set(digests.values())) > 1:
        failures.append("the three copies are not identical: %s" % digests)
    elif len(digests) == 3:
        print("  all three copies are byte-identical")

    if failures:
        print("ARTIFACT-CONTENTS-FAILED")
        for f in failures:
            print("  - %s" % f)
        return 1
    print("ARTIFACT-CONTENTS-OK: the shipped binary carries the fix, not just the source")
    return 0


if __name__ == "__main__":
    sys.exit(main())
