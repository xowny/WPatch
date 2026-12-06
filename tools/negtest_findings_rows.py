#!/usr/bin/env python3
"""negtest_findings_rows.py - prove G36 can fail.

G36 checks that docs/FINDINGS-LEDGER.md's table rows are structurally whole. A
checker that matches nothing at all would pass it forever, and on this tool that
is not a hypothetical: the first version tested a separator row with `strip("|")`,
which removes pipes from the two ends only. No header was ever detected, all five
selftest fixtures reported rows=0, and the tool scored a clean 5/5.

That is the failure this file exists to make impossible to ship again. Note WHAT the
vacuous version did: it printed FINDINGS-ROWS-OK on a ledger that still carried
W29-08. It did not catch the truncation "by luck" - with no header adopted,
`expected` stays None and every row hits the `continue` before the checks, so it
examined nothing and said nothing. An earlier draft of this docstring claimed
otherwise; case 2's output disproves it.

It never edits the checker in place: every hazard is planted in a COPY under a
temp dir and the original is left byte-for-byte alone, so a crash here cannot
damage the tool whose integrity is the thing being tested.

CASES
  1 POSITIVE       the pristine checker accepts a well-formed table AND scans rows.
  2 VACUOUS        the exact `strip("|")` separator bug is planted back; the
                   checker must then match nothing, which is what makes it useless.
  3 TRUNCATED      the real W29-08 fragment, verbatim shape; must be reported.
  4 FALSE_POSITIVE a row carrying escaped C++ pipes must NOT be reported.

Case 2 asserts the checker FAILS LOUDLY when blind. Case 1 asserts it does not
reject everything. Together they are the two ways a linter is worthless.
"""
import importlib.util
import os
import shutil
import sys
import tempfile

TOOL = os.path.join("tools", "check_findings_rows.py")

# The separator test as it was WRITTEN FIRST, and the exact text this file exists
# to keep from shipping again. If the fix is ever refactored away, the anchor below
# stops matching and this negtest fails loudly instead of silently testing nothing.
BROKEN_SEPARATOR = '''def is_separator(line):
    """Is this the |---|---| underline that marks a header?"""
    if not is_row(line):
        return False
    body = line.strip().strip("|")
    return bool(body) and all(ch in SEPARATOR_CHARS for ch in body)
'''

FIXED_SEPARATOR_MARKER = "Tested per FIELD"

GOOD = """# ledger

| id | what | evidence | state |
|---|---|---|---|
| W1-01 | the thing works | bytes at 0x100 | fixed |
"""

# The real shape, from docs/FINDINGS-LEDGER.md line 168: cut mid-word, no terminator.
TRUNCATED = """# ledger

| id | what | evidence | state |
|---|---|---|---|
| W29-08 | **`GetDesc` takes a hidden buffer** | `sizeof(D3D12_RESOURCE_DESC)` = 56, and a s
"""

ESCAPED = """# ledger

| id | what | evidence | state |
|---|---|---|---|
| W3-01 | a conditional | under `#if defined(_MSC_VER) \\|\\| !defined(_WIN32)` it returns | fixed |
"""


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _replace_function(src, name, new_text):
    """Swap out one whole top-level function by name, or None if it is not there.

    Replacing a marker PHRASE rather than the whole function is what broke the
    first run of this file: the marker sat inside the docstring, so the new body
    landed on top of a live docstring and the result would not parse - the negtest
    died on a SyntaxError instead of testing anything.
    """
    start = src.find("def %s(" % name)
    if start == -1:
        return None
    nxt = src.find("\n\n\ndef ", start)
    if nxt == -1:
        return None
    return src[:start] + new_text.strip("\n") + src[nxt:]


def main():
    if not os.path.isfile(TOOL):
        print("MISSING: %s" % TOOL)
        return 2
    pristine = open(TOOL, "r", encoding="utf-8").read()

    # Precondition. A negtest that cannot find its anchor is worse than no negtest,
    # because it reports a clean run having tested nothing.
    if FIXED_SEPARATOR_MARKER not in pristine:
        print("ANCHOR-MISSING: %s no longer contains %r, so case 2 would plant "
              "nothing and pass vacuously. Update this file with the new text."
              % (TOOL, FIXED_SEPARATOR_MARKER))
        return 2

    tmp = tempfile.mkdtemp(prefix="wp_g36_negtest_")
    ok = True
    try:
        # ---- case 1: POSITIVE ------------------------------------------------
        mod = load(TOOL, "g36_pristine")
        errors, stats = mod.scan(GOOD)
        if errors or stats["rows"] < 1:
            ok = False
            print("  [BAD] POSITIVE    pristine checker rejected a good table "
                  "(errors=%r rows=%d) - it would false-fail the real ledger"
                  % (errors, stats["rows"]))
        else:
            print("  [ok ] POSITIVE    good table accepted, %d row(s) scanned"
                  % stats["rows"])

        # ---- case 2: VACUOUS -------------------------------------------------
        broken_src = _replace_function(pristine, "is_separator", BROKEN_SEPARATOR)
        if broken_src is None:
            ok = False
            print("  [BAD] VACUOUS     could not locate is_separator to plant into")
            broken_src = pristine
        broken_path = os.path.join(tmp, "broken.py")
        with open(broken_path, "w", encoding="utf-8") as fh:
            fh.write(broken_src)
        bmod = load(broken_path, "g36_broken")
        b_errors, b_stats = bmod.scan(GOOD)
        b_trunc, b_tstats = bmod.scan(TRUNCATED)
        blind = b_stats["rows"] == 0
        if not blind:
            ok = False
            print("  [BAD] VACUOUS     the planted strip(\"|\") bug still scanned "
                  "%d rows, so the hazard no longer reproduces. This negtest is "
                  "stale, not the tool." % b_stats["rows"])
        elif b_errors or b_trunc:
            # Blind on rows yet still reporting means something OTHER than table
            # membership is doing the work, so this case is not testing the hazard
            # it claims to test.
            ok = False
            print("  [BAD] VACUOUS     planted bug scans 0 rows yet still reports "
                  "%r - it is not blind, so this case proves nothing about the "
                  "failure mode." % (b_errors + b_trunc))
        else:
            print("  [ok ] VACUOUS     planted bug scans 0 rows AND misses the "
                  "truncation outright - it printed FINDINGS-ROWS-OK on a ledger "
                  "that still carried W29-08, because it saw nothing")
        del b_tstats

        # ---- case 3: TRUNCATED -----------------------------------------------
        errors3, stats3 = mod.scan(TRUNCATED)
        if not errors3 or not any("W29-08" in e for e in errors3):
            ok = False
            print("  [BAD] TRUNCATED   the real W29-08 shape was not reported "
                  "(errors=%r rows=%d)" % (errors3, stats3["rows"]))
        else:
            print("  [ok ] TRUNCATED   reported: %s" % errors3[0].split(" - ")[0])

        # ---- case 4: FALSE POSITIVE ------------------------------------------
        errors4, _ = mod.scan(ESCAPED)
        if errors4:
            ok = False
            print("  [BAD] FALSE_POSITIVE escaped pipes were misread as cell "
                  "boundaries: %r" % errors4)
        else:
            print("  [ok ] FALSE_POSITIVE escaped `\\|\\|` inside an evidence cell "
                  "left the row alone")

        # ---- case 5: DELETED ---------------------------------------------------
        # The live instance. Every rule in cases 1-4 is about a row that is
        # PRESENT and malformed. This one is about a row that is ABSENT, which
        # leaves a shorter, perfectly well-formed table that all of them accept.
        # It happened for real on 2026-10-02: an edit replaced the `| W29-06 |`
        # anchor instead of inserting before it.
        ROSTER = "W29-01 W29-06 W36-05"
        full = ("# ledger\n\n| id | what | evidence | state |\n|---|---|---|---|\n"
                + "".join("| %s | what | ev | ok |\n" % i for i in ROSTER.split()))
        gone = "".join(l + "\n" for l in full.split("\n")
                       if not l.startswith("| W29-06 |"))

        # A positive control first: the complete table must NOT be reported, or
        # every failure below would be explained by a permanently red rule.
        ctl_err, ctl_stats = mod.scan(full, required=ROSTER.split())
        del_errors, del_stats = mod.scan(gone, required=ROSTER.split())
        if ctl_err:
            ok = False
            print("  [BAD] DELETED     the COMPLETE table was reported missing %r - "
                  "this case would pass for the wrong reason" % (ctl_err,))
        elif not any("W29-06" in e for e in del_errors):
            ok = False
            print("  [BAD] DELETED     removing W29-06 was NOT reported "
                  "(errors=%r rows=%d) - a deleted row passes this gate"
                  % (del_errors, del_stats["rows"]))
        else:
            # The point of the case: the table is structurally FINE. Only the
            # roster catches it, which is what makes this a different defect
            # from the truncation case rather than a second copy of it.
            print("  [ok ] DELETED     a well-formed %d-row table missing W29-06 is "
                  "reported by id; every structural rule above passed it"
                  % del_stats["rows"])
        del ctl_stats

        # ---- case 6: FLOOR --------------------------------------------------
        # The roster's blind spot, and the reason MIN_ROWS exists at all.
        # REQUIRED_IDS is only as complete as the last time somebody remembered
        # to extend it, so a row added today is NOT in it until a later, separate
        # edit puts it there. Deleting THAT row passes the roster check outright.
        # Case 5 cannot see this: its victim was in the roster.
        #
        # So the fixture carries one row the roster does not mention, the roster is
        # satisfied, and only the floor can object. If the floor were deleted this
        # case goes quiet - which is exactly the regression it is here to catch.
        R2 = "W29-01 W29-06 W36-05"
        extra = "W40-99"          # deliberately NOT in the roster
        head = ("# ledger\n\n"
                + "| id | what | evidence | state |\n"
                + "|---|---|---|---|\n")
        with_extra = head + "".join(
            "| %s | what | ev | ok |\n" % i for i in R2.split() + [extra])
        minus_extra = "".join(l + "\n" for l in with_extra.split("\n")
                               if not l.startswith("| " + extra + " |"))
        f_err, _f_stats = mod.scan(with_extra, required=R2.split(), floor=4)
        g_err, g_stats = mod.scan(minus_extra, required=R2.split(), floor=4)
        roster_silent = not any("W40-99" in e for e in g_err)
        if f_err:
            ok = False
            print("  [BAD] FLOOR      the COMPLETE fixture was reported %r - this "
                  "case would pass for the wrong reason" % (f_err,))
        elif not roster_silent:
            ok = False
            print("  [BAD] FLOOR      the roster named %s, so this case does not "
                  "isolate the floor" % extra)
        elif not any("ROW COUNT BELOW FLOOR" in e for e in g_err):
            ok = False
            print("  [BAD] FLOOR      deleting a row that is NOT in the roster was "
                  "not caught (errors=%r) - the floor has no teeth" % (g_err,))
        else:
            print("  [ok ] FLOOR      a row absent from REQUIRED_IDS is deleted; the "
                  "roster says nothing and the floor catches it (%d < 4)"
                  % g_stats["rows"])

        # ---- the original must be untouched ----------------------------------
        if open(TOOL, "r", encoding="utf-8").read() != pristine:
            ok = False
            print("  [BAD] %s was MODIFIED by this run" % TOOL)
        else:
            print("  [ok ] ORIGINAL     %s byte-for-byte unchanged" % TOOL)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())