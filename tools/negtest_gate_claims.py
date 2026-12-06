#!/usr/bin/env python3
"""Prove tools/check_gate_claims.py can FAIL. Wired as a gate, not run by hand.

WHY THIS FILE EXISTS
--------------------
The gate-count check this replaces asserted NOTHING for its entire life and
reported green throughout. It is the clearest example in this repository of the
failure the surrounding gates exist to catch, so its replacement had to arrive
with proof rather than with a comment.

Two independent defects made it inert, and this file covers both:

  * It read `(\\d+) passed, 0 failed` from docs/HANDOFF.md. HANDOFF.md writes
    "1111 passed / 0 failed" with a slash and states its gate count as "N of N
    gates passed", so the regex matched nothing, `claimed` stayed None, and both
    branches were skipped.
  * It counted `^run "` invocations in run_gates.sh (59) and compared that to a
    suite that executes 66 - some gates run inside a `for` loop over the ledgers.
    So even a working matcher was comparing a static line count against an
    execution count.

The replacement reads build/gates-receipt.txt, which run_gates.sh writes from
its own `$pass`. These cases plant each of the ways that can go wrong.

EVERY CASE MUTATES A REAL DOCUMENT AND RESTORES IT BYTE-FOR-BYTE, in a finally,
and asserts the mutation actually changed the bytes - a mutator whose anchor has
drifted rewrites nothing and would score a false PASS, which is precisely how
G36b's first version looked correct for a whole session.

Exit 0 = every case behaved. Exit 1 = otherwise.
"""
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
from contextlib import contextmanager

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CHECK = os.path.join(REPO, "tools", "check_gate_claims.py")
PY_SH = os.path.join(REPO, "tools", "py.sh")
HANDOFF = os.path.join(REPO, "docs", "HANDOFF.md")
RECEIPT = os.path.join(REPO, "build", "gates-receipt.txt")


def _good_claim():
    """The claim docs/HANDOFF.md SHOULD carry right now: N of N, from the receipt.

    DERIVED, NOT HARDCODED. This constant was the literal "66 of 66 gates passed"
    and every gate added to the suite broke it - the preflight fired, correctly,
    because the anchor no longer matched the document, and for a reason that had
    nothing to do with the property under test. A test whose fixture rots on
    every unrelated change gets ignored, and then it protects nothing.

    Returns None when there is no receipt, which the preflight reports as such
    rather than guessing a number to fail against.
    """
    try:
        with io.open(RECEIPT, encoding="utf-8") as fh:
            m = re.search(r"^passed=(\d+)$", fh.read(), re.M)
    except OSError:
        return None
    if not m:
        return None
    n = m.group(1)
    return "%s of %s gates passed" % (n, n)


# The mutation anchor for C2/C3, and what main()'s preflight asserts is present.
# Derived from the receipt the suite just wrote, so adding a gate cannot break it.
GOOD = _good_claim()



def run_check():
    """Runs check_gate_claims.py and returns (rc, combined output).

    Invoked with THIS interpreter rather than through tools/py.sh. That script
    exists to pin the interpreter for tools needing `pefile`; this checker
    imports only io/os/re/sys, so pinning buys nothing - and the nested `bash`
    it would require fails outright under the suite's own Git Bash (CreateInstance
    0xd0000022), which would make every case report a spurious failure rather
    than a real verdict.
    """
    p = subprocess.run([sys.executable, CHECK], capture_output=True, text=True,
                       cwd=REPO)
    return p.returncode, (p.stdout or "") + (p.stderr or "")

@contextmanager
def mutated_doc(path, old, new):
    """Plant `new` over `old` in `path`; restore it byte-for-byte on the way out.

    A context manager, not a mutate/restore pair of helpers, because there is no
    VCS in this repository: a false claim left behind in docs/HANDOFF.md is the
    file the USER reads before booting, and a caller who forgets the restore is
    unrecoverable. As a context manager the restore cannot be forgotten and runs
    on the exception path too.

    It also asserts the mutation actually changed the bytes. A mutator whose
    anchor has drifted rewrites nothing and would score a false PASS - the shape
    that let G36b's first version look correct for a whole session.
    """
    handle, backup = tempfile.mkstemp(suffix=".bak")
    os.close(handle)
    shutil.copyfile(path, backup)
    try:
        original = io.open(path, encoding="utf-8", newline="").read()
        if old not in original:
            raise AssertionError("anchor %r not present in %s" % (old, path))
        mutated = original.replace(old, new, 1)
        if mutated == original:
            raise AssertionError("mutation was a no-op in %s" % path)
        with io.open(path, "w", encoding="utf-8", newline="") as fh:
            fh.write(mutated)
        yield
    finally:
        shutil.copyfile(backup, path)
        os.remove(backup)




CASES = []


def case(name):
    def deco(fn):
        CASES.append((name, fn))
        return fn
    return deco


@case("C1 baseline: receipt and docs agree")
def c1():
    rc, out = run_check()
    if rc != 0:
        return False, "clean state FAILED rc=%d\n%s" % (rc, out)
    if "no superseded" in out:
        return False, "ran the wrong checker"
    return True, "agrees"


@case("C2 stale claim in a real doc is rejected")
def c2():
    with mutated_doc(HANDOFF, GOOD, "1 of 2 gates passed"):
        rc, out = run_check()
    if rc == 0:
        return False, "a stale claim passed; this is the defect being fixed"
    if "HANDOFF.md" not in out:
        return False, "rejected without naming the file"
    return True, "rejected and named the file"


@case("C3 self-inconsistent claim 'N of M' is rejected")
def c3():
    with mutated_doc(HANDOFF, GOOD, "%s of 1 gates passed" % GOOD.split(" ")[0]):
        rc, out = run_check()
    if rc == 0:
        return False, "a self-inconsistent 'N of 1' passed; the second number is unchecked"
    return True, "rejected the mismatched pair"


@case("C4 missing receipt FAILS rather than skipping")
def c4():
    if not os.path.isfile(RECEIPT):
        return False, "no receipt to remove; run the suite first"
    stash = tempfile.mktemp(suffix=".receipt")
    shutil.move(RECEIPT, stash)
    try:
        rc, out = run_check()
        if rc == 0:
            return False, ("a missing receipt passed. A checker that cannot read "
                           "its input and passes anyway is the original defect.")
        if "absent" not in out:
            return False, "refused without naming the missing file"
        return True, "refused and named the receipt"
    finally:
        shutil.move(stash, RECEIPT)


@case("C5 malformed receipt FAILS")
def c5():
    if not os.path.isfile(RECEIPT):
        return False, "no receipt to corrupt; run the suite first"
    stash = tempfile.mktemp(suffix=".receipt")
    shutil.move(RECEIPT, stash)
    try:
        with io.open(RECEIPT, "w", encoding="utf-8") as fh:
            fh.write("passed=66\n")          # no failed= line
        rc, out = run_check()
        if rc == 0:
            return False, "a truncated receipt passed"
        return True, "refused the truncated receipt"
    finally:
        shutil.move(stash, RECEIPT)


@case("C6 a RED suite's count is not adopted")
def c6():
    if not os.path.isfile(RECEIPT):
        return False, "no receipt to perturb; run the suite first"
    stash = tempfile.mktemp(suffix=".receipt")
    shutil.move(RECEIPT, stash)
    try:
        with io.open(RECEIPT, "w", encoding="utf-8") as fh:
            fh.write("passed=66\nfailed=3\n")
        rc, out = run_check()
        if rc == 0:
            return False, "a red suite's count was accepted as the target"
        if "must not be" not in out:
            return False, "refused without saying why"
        return True, "refused to repoint at a red run"
    finally:
        shutil.move(stash, RECEIPT)


def main():
    print("=== gate-claims checker: does it have teeth? ===")
    # PREFLIGHT. C2 and C3 mutate docs/HANDOFF.md and restore it. If a previous
    # run was killed between the write and the restore - SIGKILL, a closed
    # terminal, a power cut - the planted claim is still there, and running the
    # cases again would build on a document that is already wrong. There is no
    # VCS here, so that state is silent. Refuse rather than compound it.
    text = io.open(HANDOFF, encoding="utf-8", newline="").read()
    if GOOD not in text:
        print("  [FAIL] preflight: docs/HANDOFF.md does not contain %r." % GOOD)
        print("         An earlier interrupted run most likely left a planted")
        print("         claim behind. There is no VCS to undo it - restore the")
        print("         line by hand before trusting anything else here.")
        return 1
    print("  [ok  ] preflight: HANDOFF.md carries the expected claim")
    ok_all = True
    for name, fn in CASES:
        try:
            ok, detail = fn()
        except Exception as exc:                      # noqa: BLE001
            ok, detail = False, "%s: %s" % (type(exc).__name__, exc)
        print("  %-8s %-46s %s" % ("OK" if ok else "FAILED", name, detail))
        ok_all = ok_all and ok
    print()
    print("  %d case(s), all behaving: %s" % (len(CASES), ok_all))
    return 0 if ok_all else 1
if __name__ == "__main__":
    sys.exit(main())