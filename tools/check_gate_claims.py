#!/usr/bin/env python3
"""Fail if any current-state doc states a gate count the suite does not report.

WHY THIS EXISTS
---------------
Three defects, all in one check that had been reporting green:

  1. IT MATCHED NOTHING. The assertion read `(\\d+) passed, 0 failed` from
     docs/HANDOFF.md. HANDOFF.md writes "1111 passed / 0 failed" with a slash,
     and states its gate count as "55 of 55 gates passed". So the regex found
     nothing, `claimed` was None, and both branches were skipped: the check
     asserted nothing and could not fail.

  2. IT COUNTED THE WRONG THING. It read `^run "` invocations out of
     run_gates.sh: 59. The suite executes 66, because some gates run inside a
     `for` loop over the ledgers. A matcher that worked would still have been
     comparing a static line count against an execution count and failed
     forever, or - worse - been "fixed" by repointing the docs to 59.

  3. IT READ ONE FILE. The same claim is made in at least two current-state
     documents, so a check covering one of them covers the claim only where it
     happens to live.

THE FIX IS NOT A BETTER REGEX
-----------------------------
The suite already knows its own count - it prints it, from `$pass`. So the
suite writes it down, and this compares documents against that.

    tools/run_gates.sh  ->  build/gates-receipt.txt  {passed=66, failed=0}

The receipt is written AFTER the last gate runs, and this check is invoked
AFTER the receipt is written but is deliberately NOT itself counted in `pass`.
That asymmetry is what makes it stable: a check whose own execution changed the
number it verifies could never agree with itself.

A missing or malformed receipt is a FAILURE, not a skip. This file's entire
existence is a caution about checks that silently assert nothing, and a checker
that passes when it cannot read its input is that defect again.

docs/CHANGELOG.md is excluded deliberately: it is append-only and records
superseded counts as history.

Exit 0 = every claim agrees with the receipt. Exit 1 = otherwise, listed.
"""
import io
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RECEIPT = os.path.join(REPO, "build", "gates-receipt.txt")

# Current-state docs only. A doc that asserts the gate count, and the form it
# uses. Two wordings are live in the tree: HANDOFF and the checklist both write
# "N of N gates passed"; the selftest rows write "N passed, 0 failed" but that
# is the SELFTEST count, not the gate count, and matching it here would compare
# 1111 against 66.
CLAIM_DOCS = (
    "docs/HANDOFF.md",
    "docs/PREBOOT-CHECKLIST.md",
    "docs/BUILD-RUN.md",
    "docs/STATUS-MAP.md",
)

# "N of N gates passed" - both numbers must agree with the receipt AND with each
# other, so a doc cannot state "66 of 55" and pass on the first number.
PATTERN_OF_N = re.compile(r"(\d+) of (\d+) gates passed")

# "N gates passed" as a bare form, for a doc that does not repeat itself.
PATTERN_BARE = re.compile(r"\*\*(\d+) gates passed\*\*")


def read_receipt():
    """Returns (passed, failed) or raises ValueError with a legible reason."""
    if not os.path.isfile(RECEIPT):
        raise ValueError(
            "build/gates-receipt.txt is absent. tools/run_gates.sh writes it after "
            "the last gate; running this script directly proves nothing."
        )
    with io.open(RECEIPT, encoding="utf-8") as fh:
        text = fh.read()
    vals = {}
    for key in ("passed", "failed"):
        m = re.search(r"^%s=(\d+)$" % key, text, re.M)
        if not m:
            raise ValueError(
                "build/gates-receipt.txt has no '%s=' line; got:\n%s" % (key, text)
            )
        vals[key] = int(m.group(1))
    return vals["passed"], vals["failed"]


def claims(text):
    """Yield (lineno, [numbers]) for every gate-count claim in one document."""
    for lineno, line in enumerate(text.replace("\r\n", "\n").split("\n"), 1):
        for pat in (PATTERN_OF_N, PATTERN_BARE):
            m = pat.search(line)
            if m:
                yield lineno, [int(g) for g in m.groups()]


def main():
    try:
        passed, failed = read_receipt()
    except ValueError as exc:
        print("[FAIL] %s" % exc)
        return 1

    print("=== gate-count claims ===")
    print("  receipt : passed=%d failed=%d" % (passed, failed))

    if failed != 0:
        print("[FAIL] the suite reported %d failed gates; the docs must not be "
              "repointed at a count from a red run." % failed)
        return 1

    problems = []
    total = 0
    for rel in CLAIM_DOCS:
        path = os.path.join(REPO, rel)
        if not os.path.isfile(path):
            continue
        with io.open(path, encoding="utf-8", newline="") as fh:
            text = fh.read()
        for lineno, nums in claims(text):
            total += 1
            bad = [n for n in nums if n != passed]
            if bad:
                problems.append(
                    "%s:%d claims %s gates passed; the suite reports %d"
                    % (rel, lineno, "/".join(str(n) for n in nums), passed)
                )
            else:
                print("  [ok  ] %s:%d agrees (%d)" % (rel, lineno, passed))

    if total == 0:
        print("[FAIL] no gate-count claim found in any current-state doc, so this "
              "check has nothing to compare and would pass forever.")
        return 1

    for p in problems:
        print("  [FAIL] %s" % p)
    print("  %d claim(s) checked, %d disagree" % (total, len(problems)))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())