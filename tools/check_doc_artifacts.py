#!/usr/bin/env python
"""check_doc_artifacts.py - gate: no document may state a stale artifact fact.

The defect this kills
---------------------
Eight surfaces in this project quoted an artifact fact - size, sha256[:16],
build id, selftest count, INI key counts - and went stale when a later build
moved the fact. Most were found by asking what a reader landing on the file would
conclude, and none by running the code. The usual repair writes a new literal,
which expires at the next check addition, so it had been done seven times and
would have to be done again. This gate makes the seventh fix the last one.

Why the receipt, not the ledger
-------------------------------
gate-check honours a met gate from its recorded EVIDENCE, so a "202 passed" line
in a ledger is a claim about a past build, not a measurement of the current one. A
gate that read the ledger would inherit the very defect it exists to catch. So the
truth comes from build/build-receipt.txt, which build.sh writes from the same
variables it used to print the facts, on the code path that reaches BUILD-OK. A
receipt on disk means the build passed, and the receipt is rejected if it is
OLDER than the artifact - otherwise a stale receipt would pass silently against a
rebuilt binary.

Scope: structured claims only
-----------------------------
Within a document's declared current-facts region, this judges two shapes and
nothing else:

  * lines inside a fenced code block, and
  * markdown table rows (`|`-delimited),
  subject to the per-kind applicability rules above: artifact facts anywhere;
  a selftest count only where the subject says selftest; INI key counts only
  where it says INI or contract.

PROSE IS NOT JUDGED. That is a deliberate limit with two consequences, both real:

  - It removes every word-keyed escape hatch. An earlier version suppressed any
    line within three lines of text containing "wave 16", "supersede", "used to"
    and so on - which meant a real stale claim sitting next to a historical note
    was silently skipped. That is a gate with a hole shaped exactly like the
    defect it hunts, and a real one: PREBOOT-CHECKLIST.md line 21 says "Wave 16
    shipped a variant that crashed a boot and was reverted", which suppressed
    checks for lines 19-23. Judging structure instead of vocabulary means there
    is no suppression to abuse.
  - A wrong fact written in prose is NOT caught. That is the cost, and it is
    recorded here rather than discovered later. It is a real limit, not a
    rounding error: prose is not machine-checkable, and pretending otherwise is
    what produced the word-keyed hatch in the first place.

Two narrower rules survive, because they are about STRUCTURE rather than
vocabulary, and both are tested:

  * NEGATED - a value the line explicitly disclaims ("0xc59ee61f ... not
    0x4c4c2aaa") is removed before scanning. Flagging it would punish the
    sentence that corrects the error. It is anchored to a literal "not <hex>"
    shape, so it cannot be used to hide an unrelated number.
  * LAST-WINS - when one line carries several values of the same fact, the last
    is judged. Comparison rows put the previous wave first and the current wave
    last, bolded. Judging every match reports the "before" column of a correct
    before/after row as a defect.

Why not "no old value anywhere"
-------------------------------
Because a changelog listing three waves' hashes is doing its job, and a
rule that forbids old values everywhere would either fail correct documents or
need an exception list - and an exception list is a list that rots. That is
exactly what tools/ini_contract_check.sh's EXEMPT list was, and the reason three
keys sat exempt for a day while a crashing feature shipped. So: judge the current
claim, ignore the archive. A declared region that has moved is itself a failure,
and widening a region to silence a hit is forbidden - an excluded region is an
unchecked claim wearing a green tick.

Usage: check_doc_artifacts.py [ROOT]
       ROOT defaults to the repository this file lives in. The negative test
       passes a temporary copy so the suite never mutates tracked documents.
Exit: 0 all good, 1 at least one stale or unfindable current-facts claim.
"""
import os
import re
import sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RECEIPT = os.path.join(ROOT, "build", "build-receipt.txt")
ARTIFACT = os.path.join(ROOT, "build", "WPatch.asi")

# doc -> (start marker, end marker). The region is from the line containing
# `start` up to the line containing `end`, exclusive. BOTH are required: a
# missing marker means the document changed shape and a human must point REGIONS
# at the new shape, rather than the gate silently passing.
REGIONS = {
    "docs/PREBOOT-CHECKLIST.md": ("## Current state: wave 18", "## Freeze note"),
    "docs/BUILD-RUN.md": ("Expected output at the current checkpoint", "## 4. Gates"),
    "docs/HANDOFF.md": ("## 1. What changed", "## 2."),
    "docs/STATUS-MAP.md": ("## 1. Plugin subsystems", "## 2."),
}

# docs/CHANGELOG.md is deliberately NOT in REGIONS. Every entry in it is a receipt
# for a wave that has ended, and its verification blocks are before/after tables
# whose "current" column is often prose - "every gate green except G6" - so
# last-wins picks the previous wave's number out of the wrong column. That is not
# a pattern to work around; it is the changelog being what a changelog is. The
# wave-18 entry is instead pinned by its own W14-W15 rows, which cite the same
# receipt the ledger does. Adding it back would need a changelog-shaped gate,
# which is a different tool.

# Fact shapes. Bare-hash lines matter: BUILD-RUN.md presents the value a reader
# copies on a line that is nothing but the hash, with the word "sha" on the line
# above it. Requiring the word on the same line left the most-copied fact in the
# document unchecked, which the negative test found.
SIZE = re.compile(r"\b(\d[\d,]*) bytes\b")
SHA = re.compile(r"\b([0-9a-f]{16})\b")
BARE_SHA_LINE = re.compile(r"^\s*`?([0-9a-f]{16})`?\s*$")
BUILDID = re.compile(r"\b0x([0-9a-f]{8})\b")
SELFTEST = re.compile(r"\b(\d+) passed\b")
CHECKS = re.compile(r"\b(\d+) checks\b")
JOINED = re.compile(r"\((\d+)\)")
# "28 keys agree" is the key count. "0 key(s) declared intentionally absent" is
# the EXEMPT count, and a `keys?` pattern reads its zero as a key count - which
# is how the gate demanded 28 from a line that said 0. So: plural, no parens,
# and the exempt phrase gets its own exact pattern.
INI_KEYS = re.compile(r"\b(\d+) keys\b")
# The paren is OPTIONAL: in "INI-CONTRACT-OK (28 keys agree; 0 key(s)
# declared intentionally absent)" the key count opens that paren group and the
# exempt clause is its second half, unparenthesised. A mandatory paren here
# matched nothing at all - found by the negative test, because an untested
# pattern in a gate is a pattern that does not work.
EXEMPT = re.compile(r"\(?(\d+) key\(s\) declared intentionally absent\)|\b(\d+) exempt\b")

# Relink digests and the two halves of the reproducibility check are different
# facts from the shipped artifact's, so they are never judged against it.
SKIP = re.compile(r"build\s+first|build\s+second|^DEPLOY-FAILED", re.I)

NEGATED = re.compile(r"(?:not|no longer|rather than|instead of)\s+`?0x[0-9a-f]{8}`?", re.I)

FENCE = re.compile(r"^\s*```")


def load_receipt():
    if not os.path.exists(RECEIPT):
        print("DOC-FACTS-FAILED: %s does not exist." % os.path.relpath(RECEIPT, ROOT).replace("\\", "/"))
        print("  It is written by build.sh, so this means no build has completed here.")
        print("  Run `bash build.sh` first - a missing receipt is not a pass.")
        return None
    if not os.path.exists(ARTIFACT):
        print("DOC-FACTS-FAILED: no artifact at %s" % os.path.relpath(ARTIFACT, ROOT).replace("\\", "/"))
        return None
    # A receipt older than the artifact is a stale receipt. Without this, a
    # rebuilt binary would be judged against the PREVIOUS build's numbers and
    # would pass - the gate silently comparing the wrong pair.
    if os.path.getmtime(RECEIPT) < os.path.getmtime(ARTIFACT):
        print("DOC-FACTS-FAILED: receipt is OLDER than the artifact.")
        print("  build/build-receipt.txt is older than build/WPatch.asi, so it describes a")
        print("  previous build. Run `bash build.sh` - do not judge documents against it.")
        return None
    facts = {}
    with open(RECEIPT, encoding="utf-8") as fh:
        for line in fh:
            if "=" in line:
                k, v = line.strip().split("=", 1)
                facts[k] = v
    missing = [r for r in ("size", "sha16", "buildid", "selftests_passed") if r not in facts]
    if missing:
        print("DOC-FACTS-FAILED: receipt is missing %s - refusing to guess."
              % ", ".join(missing))
        return None
    return facts


def structured_lines(lines, lo, hi):
    """Yield (line, number) for fenced-block and table-row lines in the region.

    Table rows are structured, not prose: `| selftest | 202 passed |`. A table
    row is only judged when the row is inside the region, which is what keeps the
    gate off the historical sections entirely.
    """
    in_fence = False
    for idx in range(lo, hi):
        line = lines[idx]
        if FENCE.match(line):
            in_fence = not in_fence
            continue
        if in_fence:
            yield line, idx + 1
        elif line.lstrip().startswith("|"):
            yield line, idx + 1


def last(matches):
    return matches[-1:] if matches else []


# Applicability is decided PER FACT KIND, not per row, because a row can assert
# more than one kind. Routing a whole row to a single kind - which an earlier
# version did, by label - silently unchecked HANDOFF's "selftest **202** passed"
# because that row's label happens to be "Build". The negative test caught that
# regression; a gate that loses a check to a tidier design is a gate going
# backwards.
#
# What each kind needs:
#   size / sha256 / build id - judged everywhere. "98,304 bytes" and "0xc59ee61f"
#     mean one thing and no document means anything else by them.
#   selftest count - needs the word "selftest" in the line or the row's label. The
#     one exclusion that earns its keep, earned by a real case: STATUS-MAP's
#     "| logging + status rows | ... | test_format (12 checks after wave 16) |"
#     states ONE GROUP's count, not the suite's, and no amount of structure
#     separates those two - only the subject does.
#   INI key counts - need the line or label to mention the INI or a contract, for
#     the same reason.
SUBJECT_SELFTEST = re.compile(r"selftest", re.I)
SUBJECT_INI = re.compile(r"\bini\b|contract", re.I)


def label_of(line):
    """First cell of a markdown table row, or None."""
    s = line.strip()
    if not s.startswith("|"):
        return None
    cells = [c.strip() for c in s.strip("|").split("|")]
    return cells[0] if cells and cells[0] else None


def applies(line, label, kind):
    """May this line assert this fact kind?"""
    if kind == "artifact":
        return True
    subject = line if label is None else (label + " " + line)
    if kind == "selftest":
        return bool(SUBJECT_SELFTEST.search(subject))
    if kind == "ini":
        return bool(SUBJECT_INI.search(subject))
    return True


def check(path, facts):
    bad = []
    full = os.path.join(ROOT, path)
    if not os.path.exists(full):
        return ["%s does not exist" % path]
    with open(full, encoding="utf-8", errors="replace") as fh:
        lines = fh.read().splitlines()
    start, end = REGIONS[path]
    si = next((i for i, l in enumerate(lines) if start in l), None)
    if si is None:
        return ["%s: start marker %r not found - the current-facts section moved or was "
                "renamed; point REGIONS at it" % (path, start)]
    ei = next((i for i in range(si + 1, len(lines)) if end.strip() in lines[i]), None)
    if ei is None:
        return ["%s: end marker %r not found after line %d - the region has no lower "
                "bound, so it would swallow the file" % (path, end.strip(), si + 1)]

    t_size = int(facts["size"])
    t_sha = facts["sha16"].lower()
    t_id = facts["buildid"].lower().replace("0x", "")
    t_tests = int(facts["selftests_passed"])
    t_keys = facts.get("ini_keys")
    t_exempt = facts.get("ini_exempt")
    saw = False

    for line, n in structured_lines(lines, si, ei):
        if not line.strip() or SKIP.search(line):
            continue
        label = label_of(line)
        line = NEGATED.sub("", line)
        # markdown emphasis carries no fact; HANDOFF writes "selftest **202** passed"
        norm = line.replace("*", "").replace("`", "")

        for m in last(list(SIZE.finditer(norm))) if applies(line, label, "artifact") else []:
            saw = True
            if int(m.group(1).replace(",", "")) != t_size:
                bad.append("%s:%d  size %s bytes, build says %d" % (path, n, m.group(1), t_size))
        bare = BARE_SHA_LINE.match(norm) if applies(line, label, "artifact") else None
        if bare:
            saw = True
            if bare.group(1).lower() != t_sha:
                bad.append("%s:%d  sha256[:16] %s, build says %s" % (path, n, bare.group(1), t_sha))
        elif applies(line, label, "artifact") and "sha" in norm.lower():
            for m in last(list(SHA.finditer(norm))):
                saw = True
                if m.group(1).lower() != t_sha:
                    bad.append("%s:%d  sha256[:16] %s, build says %s" % (path, n, m.group(1), t_sha))
        for m in last(list(BUILDID.finditer(norm))) if applies(line, label, "artifact") else []:
            saw = True
            if m.group(1).lower() != t_id:
                bad.append("%s:%d  build id 0x%s, build says %s" % (path, n, m.group(1), t_id))
        for rx in (SELFTEST, CHECKS) if applies(line, label, "selftest") else ():
            for m in last(list(rx.finditer(norm))):
                saw = True
                if int(m.group(1)) != t_tests:
                    bad.append("%s:%d  %s selftests, build ran %d" % (path, n, m.group(1), t_tests))
        for m in last(list(JOINED.finditer(norm))) if applies(line, label, "selftest") else []:
            saw = True
            got = int(m.group(1))
            if got > 100 and got != t_tests:
                bad.append("%s:%d  accounting closes on %d, build ran %d" % (path, n, got, t_tests))
        if t_keys is not None and applies(line, label, "ini"):
            for m in last(list(INI_KEYS.finditer(norm))):
                saw = True
                if int(m.group(1)) != int(t_keys):
                    bad.append("%s:%d  INI contract %s keys, build says %s"
                               % (path, n, m.group(1), t_keys))
        if t_exempt is not None and applies(line, label, "ini"):
            for m in last(list(EXEMPT.finditer(norm))):
                saw = True
                got = m.group(1) or m.group(2)
                if int(got) != int(t_exempt):
                    bad.append("%s:%d  INI contract %s exempt, build says %s"
                               % (path, n, got, t_exempt))

    if not saw:
        bad.append("%s: current-facts region found but states no structured artifact "
                   "fact - either the region marker is wrong or the facts were deleted"
                   % path)
    return bad


def main():
    facts = load_receipt()
    if facts is None:
        return 1
    print("truth from %s: %s bytes, sha16 %s, build id %s, %s selftests, INI %s keys "
          "(%s exempt)"
          % (os.path.relpath(RECEIPT, ROOT).replace("\\", "/"), facts["size"],
             facts["sha16"], facts["buildid"], facts["selftests_passed"],
             facts.get("ini_keys", "?"), facts.get("ini_exempt", "?")))
    bad = []
    for path in sorted(REGIONS):
        found = check(path, facts)
        print("  %-30s %s" % (path, "OK" if not found else "%d PROBLEM(S)" % len(found)))
        bad.extend(found)
    if bad:
        print()
        for b in bad:
            print("DOC-FACTS-FAILED: " + b)
        print()
        print("DOC-FACTS-FAILED: a document's current-facts region disagrees with the build.")
        print("  Fix the document, or re-run `bash build.sh` if the artifact is what moved.")
        print("  Do not widen REGIONS to make this pass - an excluded region is an")
        print("  unchecked claim. Prose is out of scope by design, so a wrong fact in")
        print("  prose is not caught; a wrong fact in a table row or code block is.")
        return 1
    print("DOC-FACTS-OK: every document's current-facts region matches build/build-receipt.txt")
    print("  (fenced blocks and table rows only; prose and historical sections are not judged)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
