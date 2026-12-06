#!/usr/bin/env python
"""negtest_doc_artifacts.py - prove the doc-facts gate can still fail.

A gate that has only ever been seen green is decoration. This injects a KNOWN
WRONG value into a COPY of the documents, never the documents themselves, and
requires tools/check_doc_artifacts.py to (a) exit non-zero, (b) name the file,
(c) name the line, and (d) state the true value.

Why it runs on a copy
---------------------
The first version applied each injection to the real tracked document and restored
it afterwards. That is a gate that can damage the tree it inspects: an exception
between inject and restore - which happened, with a ValueError from a test case
quoting text that was not in the file - left a document carrying a wrong artifact
fact, in a document whose entire purpose is not carrying wrong artifact facts. A
gate that can corrupt its inputs is worse than no gate, because the damage is
silent until someone relies on the prose.

So the whole run happens in a temporary directory: docs/ and the receipt are
copied in, injected into, and thrown away. The real tree is never opened for
writing, so there is nothing to restore and no failure mode to guard.

The claim is still CHECKED, not asserted: every tracked document is hashed before
and after, and a non-zero count is required. An earlier version of that check
hashed zero documents - because the runner was started from the wrong directory -
and printed a green integrity line having measured nothing. A proof that measures
nothing must fail, so an empty or mis-rooted docs/ is now a failure rather than a
vacuous pass.

What else it pins
-----------------
* Every fact kind the gate judges, one injection each.
* A case for the masking hole that a word-keyed suppression would have hidden.
* A case asserting the documented limit - a wrong fact in PROSE is out of scope,
  so it must NOT be caught - so the limit cannot quietly become a regression in
  either direction.
"""
import hashlib
import importlib.util
import io
import os
import re
import shutil
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GATE = "tools/check_doc_artifacts.py"

INSIDE_PREBOOT = "## Current state - wave 18"
INSIDE_BUILDRUN = "Expected output at the current checkpoint"
INSIDE_HANDOFF = "## 1. What changed"
INSIDE_STATUSMAP = "## 1. Plugin subsystems"

# The sentence an earlier word-keyed suppression keyed on. PREBOOT line 21 says
# "Wave 16 shipped a variant that crashed a boot and was reverted", and the old
# three-line window suppressed every check on lines 19-23. So the masking case
# must place a STRUCTURED stale claim immediately after THIS sentence - not
# merely somewhere in the same region. An earlier version of this case replaced
# the selftest row thirteen lines above it, which re-tested that row and proved
# nothing about the hole, while its comment claimed otherwise. That is the same
# defect class this whole session has been closing: a claim the evidence does not
# carry.
OLD_WAVE_SENTENCE = "boot and was reverted; wave 18 re-shipped the budget-force path with refined"


def load_gate():
    spec = importlib.util.spec_from_file_location("docfacts", os.path.join(ROOT, GATE))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def run_gate(mod, root):
    """Run the gate against `root`. Returns (exit_code, output)."""
    mod.ROOT = root
    mod.RECEIPT = os.path.join(root, "build", "build-receipt.txt")
    mod.ARTIFACT = os.path.join(root, "build", "WPatch.asi")
    buf = io.StringIO()
    real, sys.stdout = sys.stdout, buf
    try:
        rc = mod.main()
    except SystemExit as e:
        rc = e.code or 0
    finally:
        sys.stdout = real
    return rc, buf.getvalue()


def sandbox():
    """A throwaway copy of the inputs the gate reads."""
    d = tempfile.mkdtemp(prefix="docfacts-negtest-")
    shutil.copytree(os.path.join(ROOT, "docs"), os.path.join(d, "docs"))
    os.makedirs(os.path.join(d, "build"), exist_ok=True)
    for f in ("build-receipt.txt", "WPatch.asi"):
        src = os.path.join(ROOT, "build", f)
        if os.path.exists(src):
            shutil.copy2(src, os.path.join(d, "build", f))
    return d


def inject_replace(path, root, old, new, after=None):
    """Replace `old` with `new`. Returns the line the change landed on.

    `after` restricts the search to text at or past that marker, so a case
    targets a specific occurrence instead of the first one in the file. An
    earlier version omitted it and so injected into the banner table ABOVE the
    judged region - a place the gate correctly does not judge. The gate was
    right; the test was wrong.
    """
    full = os.path.join(root, path)
    with open(full, "rb") as fh:
        text = fh.read().decode("latin-1")
    lo = text.index(after) if after else 0
    i = text.index(old, lo)
    with open(full, "wb") as fh:
        fh.write((text[:i] + new + text[i + len(old):]).encode("latin-1"))
    return text[:i].count("\n") + 1


def inject_line_after(path, root, marker, added):
    """INSERT a line immediately after `marker`. Returns the new line's number.

    Needed for the masking case: replacing an existing line cannot place a claim
    at a chosen offset, and the whole point is to sit a structured stale claim
    inside the window the old suppression would have covered.
    """
    full = os.path.join(root, path)
    with open(full, "rb") as fh:
        text = fh.read().decode("latin-1")
    i = text.index(marker) + len(marker)
    j = text.index("\n", i) + 1
    with open(full, "wb") as fh:
        fh.write((text[:j] + added + "\n" + text[j:]).encode("latin-1"))
    return text[:j].count("\n") + 1


# (label, doc, correct, wrong, expected, after)
HERE = os.path.dirname(os.path.abspath(__file__))
RECEIPT = os.path.join(HERE, "..", "build", "build-receipt.txt")

# The value each document states RIGHT NOW, read from the build receipt rather
# than hardcoded here. Hardcoding an anchor that changes on every build is what
# made this test report MISSES that had nothing to do with the gate: after a
# rebuild the first match at or after the region marker was a historical mention
# in an unjudged section, so the injection hit a line nobody claimed was current.
WRONG_SHA = "5b4c3cff9d7b49fd"
WRONG_ID = "0x2ffb2407"


def current_facts():
    with open(RECEIPT, encoding="utf-8", errors="replace") as fh:
        text = fh.read()
    if not os.path.exists(RECEIPT):
        raise SystemExit("negtest_doc_artifacts: %s is missing - run build.sh"
                         % RECEIPT)
    out = {}
    # The receipt is key=value, one per line - NOT the prose the gate prints when
    # it reports the same facts. Matching the rendering instead of the file is
    # why the first attempt of this reader found nothing.
    # No ^ anchors: re.search here runs without re.MULTILINE, so ^ would mean
    # the start of the whole file, and these are lines 2, 3 and 4.
    for key, pat in (("sha16", r"\bsha16=([0-9a-f]+)"),
                     ("build_id", r"\bbuildid=(0x[0-9a-f]+)"),
                     ("selftests", r"\bselftests_passed=(\d+)"),
                     ("ini_keys", r"\bini_keys=(\d+)"),
                     ("ini_exempt", r"\bini_exempt=(\d+)")):
        m = re.search(pat, text)
        if not m:
            raise SystemExit("negtest_doc_artifacts: build/build-receipt.txt has no %s; "
                             "cannot anchor the injections" % key)
        out[key] = m.group(1)
    return out


FACTS = current_facts()

# The floor below is set to the number of cases this test actually has, so a
# future edit that loses one is caught rather than quietly reducing coverage.
MIN_CASES = 8

def _derive(doc, pattern, group=0):
    """Read the CORRECT value out of the document, then perturb it for the wrong one.

    These two cases used to hardcode their anchor, so any build that moved the
    fact left the test unable to find it - and the doc-facts gate exists precisely
    to stop facts from being hardcoded and going stale. Deriving the anchor means
    the test tracks the document instead of remembering it, and the right and
    wrong values cannot drift apart.
    """
    path = os.path.join(ROOT, doc)
    with open(path, encoding="utf-8", errors="replace") as fh:
        m = re.search(pattern, fh.read())
    if not m:
        raise SystemExit("negtest_doc_artifacts: no %r in %s, so the anchor cannot be "
                         "derived; the document's shape changed" % (pattern, doc))
    return m.group(group)


def _perturb_number(text):
    """Replace every run of digits with a value that is definitely not the real one."""
    def sub(mo):
        digits = mo.group(0)
        wrong = "1" if digits.strip("0") != "1" else "2"
        return (wrong + "0" * (len(digits) - 1))[:len(digits)] or "9"
    return re.sub(r"\d+", sub, text)


_SIZE_GOOD = _derive("docs/PREBOOT-CHECKLIST.md", r"\*\*[\d,]+ bytes\*\*")
_CHECKS_GOOD = _derive("docs/STATUS-MAP.md", r"\d+ checks, accounting enforced")

CASES = [
    ("size in a table row", "docs/PREBOOT-CHECKLIST.md",
     _SIZE_GOOD, _perturb_number(_SIZE_GOOD), "caught", INSIDE_PREBOOT),

    ("bare hash line", "docs/BUILD-RUN.md",
     FACTS["sha16"], WRONG_SHA, "caught", INSIDE_BUILDRUN),

    ("build id in a code block", "docs/BUILD-RUN.md",
     FACTS["build_id"], WRONG_ID, "caught", INSIDE_BUILDRUN),

    ("selftest count inside bold markers", "docs/HANDOFF.md",
     "selftest **%s** passed" % FACTS["selftests"],
     "selftest **%d** passed" % (int(FACTS["selftests"]) + 3),
     "caught", INSIDE_HANDOFF),

    ("selftest count in a check-group row", "docs/STATUS-MAP.md",
     _CHECKS_GOOD, _perturb_number(_CHECKS_GOOD), "caught", INSIDE_STATUSMAP),

    ("INI key count", "docs/BUILD-RUN.md",
     "INI-CONTRACT-OK (%s keys agree" % FACTS["ini_keys"],
     "INI-CONTRACT-OK (%d keys agree" % (int(FACTS["ini_keys"]) + 3),
     "caught", INSIDE_BUILDRUN),

    ("INI exempt count", "docs/BUILD-RUN.md",
     "%s key(s) declared intentionally absent" % FACTS["ini_exempt"],
     "%d key(s) declared intentionally absent" % (int(FACTS["ini_exempt"]) + 3),
     "caught", INSIDE_BUILDRUN),

    # Documented limit, pinned as expected-NOT-caught. If this ever starts failing
    # the scope changed; if it ever starts passing, someone widened the gate.
    # The anchor below was rewritten in wave 36 ("byte-identical to the build." ->
    # "byte-identical: `WPatch.asi` sha256[:16] ..."), which is why this case
    # reported "the anchor is not in the document - THIS TEST is stale, not the
    # gate". The failure mode is the point: an anchor that has drifted is
    # indistinguishable from a gate that has gone soft, and only one of them is
    # real. Re-pin it whenever the HANDOFF sentence it quotes is edited.
    # Anchored on a phrase that has survived every build repin so far. The first
    # version anchored on the deployed-hash sentence, which is REWRITTEN on every
    # repin - so editing the number broke the case and it reported "the anchor is
    # not in the document". The case only needs SOME prose anchor in HANDOFF.md to
    # plant the wrong hash into; it should not be coupled to the one line that
    # legitimately changes every build.
    # THIS CASE WAS SELF-CONTRADICTORY AND COULD NEVER PASS, which is worth more
    # than the anchor churn that hid it.
    #
    # `inject_replace` resolves `after` as `lo = text.index(after)`, i.e. it
    # searches for the anchor AT OR PAST that marker. Every version of this case
    # passed `after=INSIDE_HANDOFF` - so it forced the injection to land INSIDE
    # the judged region - while asserting `"unscoped"`, which means outside it.
    # The gate was right every time it complained ("prose was judged; the gate
    # documents prose as out of scope"); the test was wrong.
    #
    # The fix is `after=None` (search from the top of the file) plus an anchor in
    # the preamble above section 1. The planted text carries no digit or hash that
    # G18 could read as a fact, which is the other half of "prose": a wrong fact
    # written in prose is only out of scope if it is not fact-shaped.
    # The planted text is FACT-SHAPED on purpose. An earlier version of this case
    # substituted plain prose with no fact in it, and it passed - but it would
    # also have passed against a gate that judged the ENTIRE document, because
    # there was nothing fact-shaped to judge. That is a vacuous case wearing the
    # costume of a passing one. Planting `sha256[:16] <hex>` into a line above
    # `## 1. What changed` means MISSING it is a real result: the gate's scope is
    # fenced blocks and table rows, this is neither, and only the region boundary
    # can explain the miss.
    ("a wrong fact in PROSE (out of scope)", "docs/HANDOFF.md",
     "For whoever picks this up next",
     "For whoever picks this up next. sha256[:16] `0000000000000000`",
     "unscoped", None),
]


def run_masking_case(mod, root):
    """Insert a structured stale claim right after the old-wave sentence.

    This is the case that distinguishes a structural gate from a word-keyed one.
    The old implementation skipped any line within three lines of text containing
    "wave 16"; this sentence contains it, so a stale claim placed here would have
    been skipped silently. If this case ever passes rather than fails, the gate
    has grown a suppression window again.
    """
    added = "| selftest | **192 passed, 0 failed** |"
    line = inject_line_after("docs/PREBOOT-CHECKLIST.md", root,
                             OLD_WAVE_SENTENCE, added)
    rc, out = run_gate(mod, root)
    caught = rc != 0
    named = any("docs/PREBOOT-CHECKLIST.md:%d" % n in out for n in (line, line + 1))
    said_truth = ("build says" in out) or ("build ran" in out)
    ok = caught and named and said_truth
    print("  %-16s %-28s %s%s" % (
        "CAUGHT" if caught else "MISSED", "docs/PREBOOT-CHECKLIST.md",
        "stale row beside an old-wave note",
        "" if ok else "  <- hole is back" if not caught else "  <- weak report"))
    return ok, "masking hole beside an old-wave mention"


def docs_hashes():
    """sha256 of every tracked document, so 'never wrote to them' is measured."""
    d = os.path.join(ROOT, "docs")
    out = {}
    for f in sorted(os.listdir(d)):
        if f.endswith(".md"):
            with open(os.path.join(d, f), "rb") as fh:
                out[f] = hashlib.sha256(fh.read()).hexdigest()
    return out


def inject_or_report(doc, root, good, bad, after, problems, label):
    """Apply one injection. Returns the line it landed on, or None if the anchor
    is gone - having already said so.

    A stale anchor is reported as a failure of THIS TEST, not as a MISS against the
    gate. The two are different findings: the first means the injection never
    happened, the second means the gate did not catch something it should have.
    Letting the first report as the second is how a broken test reads as a healthy
    gate.
    """
    try:
        return inject_replace(doc, root, good, bad, after=after)
    except ValueError:
        problems.append(
            "%s (%s): the anchor %r is not in the document - THIS TEST is stale, "
            "not the gate" % (doc, label, good[:40]))
        print("  STALE           %-40s anchor not found: %s" % (doc, label[:28]))
        return None


def main():
    tracked_before = docs_hashes()
    if not tracked_before:
        print("NEGTEST-INTEGRITY-FAILED: hashed ZERO tracked documents.")
        print("  ROOT resolved to %r - either the tool was started from the wrong" % ROOT)
        print("  directory or docs/ is empty. A proof that measures nothing must fail,")
        print("  so this is a failure and not a vacuous pass.")
        return 1
    print("hashed %d tracked documents before the run" % len(tracked_before))

    mod = load_gate()
    box = sandbox()
    problems = []
    try:
        rc, out = run_gate(mod, box)
        if rc != 0:
            print("PRECONDITION FAILED: gate is not green on an untouched copy.")
            print(out)
            return 1
        print("precondition: gate green on the untouched copy  OK")
        print("             (running in a temp dir; the tracked docs are never written)")
        print()

        ok, label = run_masking_case(mod, box)
        if not ok:
            problems.append("masking case: %s" % label)
        print()

        # The case list is floored, and its size is printed, because this run once
        # printed NEGTEST-OK having executed none of its cases: an edit split the try
        # body, so every case fell off the end in silence and the final conjunction
        # was evaluated over an empty problem list. A count nobody can see is a
        # coverage claim nobody can check.
        if len(CASES) < MIN_CASES:
            problems.append("case list shrank to %d, expected at least %d - a negative "
                            "test that runs fewer cases than it claims is worse than "
                            "no negative test" % (len(CASES), MIN_CASES))
        print("%d case(s) to run:" % len(CASES))

        for label, doc, good, bad, expect, after in CASES:
            fresh = sandbox()
            try:
                line = inject_or_report(doc, fresh, good, bad, after, problems, label)
                if line is None:
                    continue
                rc, out = run_gate(mod, fresh)
                caught = rc != 0
                named = any("%s:%d" % (doc, n) in out
                            for n in (line, line + 1))
                said_truth = ("build says" in out) or ("build ran" in out)
                if expect == "caught":
                    ok = caught and named and said_truth
                    verdict = "CAUGHT" if caught else "MISSED"
                    detail = []
                    if not named:
                        detail.append("no line number")
                    if not said_truth:
                        detail.append("did not state the truth")
                else:
                    ok = not caught
                    verdict = "UNSCOPED" if not caught else "UNEXPECTEDLY CAUGHT"
                    detail = [] if ok else ["prose was judged; the gate documents prose as out of scope"]
                print("  %-16s %-28s %s%s" % (verdict, doc, label[:28],
                                              ("  <- " + ", ".join(detail)) if detail else ""))
                if not ok:
                    problems.append("%s (%s): %s" % (doc, label, ", ".join(detail) or "wrong verdict"))
            finally:
                shutil.rmtree(fresh, ignore_errors=True)
    finally:
        shutil.rmtree(box, ignore_errors=True)

    after = docs_hashes()
    changed = sorted(f for f in tracked_before if after.get(f) != tracked_before[f])
    if changed:
        print()
        print("NEGTEST-INTEGRITY-FAILED: this test modified tracked documentation: %s"
              % ", ".join(changed))
        problems.append("integrity: modified " + ", ".join(changed))

    print()
    if problems:
        for p in problems:
            print("NEGTEST-PROBLEM: " + p)
        return 1
    print("NEGTEST-OK: every in-scope injected drift was caught, named with a line number and "
          "reported against the truth; the out-of-scope prose case stayed out of scope")
    print("  all %d tracked documents verified byte-identical after the run" % len(tracked_before))
    return 0


if __name__ == "__main__":
    sys.exit(main())
