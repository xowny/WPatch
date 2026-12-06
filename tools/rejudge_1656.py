#!/usr/bin/env python
"""rejudge_1656.py - does the CORRECTED harness now read the boot that broke it?

The cheapest question in wave 19, and it needs no new launch. Before the fix, the
validator reported on analysis/boots/2026-09-27-1656-w18-boot.log:

    [FAIL] ii matched-open-real-handle  none matched - no movie open line carried matched=1
    [FAIL] iii forcing-bounded          no close with forced>0 - the fast-forward never engaged

Both FALSE. That log contains three `matched=1` open lines and two `forced=64` close
lines, and its own session tally agrees (192 forced = 64 * 3 over three movies). The
regexes matched 0 of 27 opens and 0 of 26 closes, so both criteria reported the absence
of evidence that was present, and criterion (iii)'s message sent the reader to check
SkipIntroMovies and IntroWindowSeconds in the deployed INI - both correct on that boot.

The expectation is NOT that the boot passes. It is a DEFECTIVE boot and must stay red on
criterion (iii): WWE_Signature_open.bk2 (832 frames) was never matched, and the 3373-frame
menu background was forced 64 advances then held at frame 66. What must change is HOW it
fails - ii PASSES because the reads now work, iii FAILS naming the real defect. A boot that
passed everything would be the dangerous outcome: it would mean the criteria had been
weakened until they could not fail, which is the failure mode this wave exists to correct.

TWO BUGS IN THE FIRST VERSION OF THIS TOOL, both recorded because both produced output
that looked like a verdict:

  1. It called `judge(text, ...)` where judge takes a LIST OF LINES. Iterating a string
     yields characters, so every regex missed and all five criteria failed with "no line
     could be READ at all" - while the tool's own parse count, one line above, said
     27/27. A harness that reports the absence of evidence while evidence is present is
     the exact defect this wave exists to fix, and the first version of the tool that
     was supposed to detect it had the bug itself.
  2. The conjunction test was inverted, so a correctly-red boot was reported as the
     failure "expected NOT CLEAN".

Both are why the specific per-criterion verdicts are asserted here rather than only the
conjunction: `judge()` returns its verdict list, and this checks (ii) and (iii) by tag.

Proven able to fail: pointed at a deliberately field-strict copy of the validator, this
reports the pre-fix state - both criteria red with a read-failure message - and exits 1.
"""
import importlib
import importlib.util
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOOT = os.path.join(ROOT, "analysis", "boots", "2026-09-27-1656-w18-boot.log")

# The phrasing criterion (iii) uses when a close line is present and unparsed.
# Criterion (ii) has the same wording, so this guards both. It is checked
# against the validator source on every run - see main() - because a guard token
# the writer can never emit is worse than no guard: it looks like coverage.
READ_FAILURE_TOKEN = "NONE parsed"
VALIDATOR = os.path.join(ROOT, "tools", "validate_w18_boot.py")


def load(path, name):
    """Fresh module, no cached bytecode. The validator was edited minutes ago and a
    same-length edit to a regex can leave a .pyc CPython still considers fresh - which
    is the same staleness that made the first version of this tool report nonsense."""
    cache = os.path.join(ROOT, "tools", "__pycache__")
    try:
        for f in os.listdir(cache):
            if f.startswith(os.path.basename(path)[: -len(".py")]) and f.endswith(".pyc"):
                os.remove(os.path.join(cache, f))
    except OSError:
        pass
    importlib.invalidate_caches()
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def report(v, lines, label):
    verdicts, ok = v.judge(lines, label)
    by_tag = {t: s for t, s, _ in verdicts}
    return verdicts, ok, by_tag


def main():
    v = load(VALIDATOR, "_rej_v")
    lines = open(BOOT, encoding="utf-8", errors="replace").read().splitlines()

    n_open = sum(1 for l in lines if "movie: open" in l)
    n_close = sum(1 for l in lines if "movie: close" in l)
    p_open = sum(1 for l in lines if "movie: open" in l and v.RE_OPEN.search(l))
    p_close = sum(1 for l in lines if "movie: close" in l and v.RE_CLOSE.search(l))
    print("parsed: %d/%d open lines, %d/%d close lines" % (p_open, n_open, p_close, n_close))

    problems = []

    # The verdicts are computed UNCONDITIONALLY, before the parse-count branch,
    # because the message-level assertion below has to be reachable in exactly
    # the case that branch catches. It used to sit inside the `else`, which only
    # runs when every line parses - and every line parsing is the one situation
    # in which a criterion cannot report a read failure. The assertion was
    # therefore unreachable in the only case it exists for, which is a stub
    # wearing a different hat.
    verdicts, ok, by_tag = report(v, lines, os.path.basename(BOOT))

    if p_open != n_open or p_close != n_close:
        problems.append("the harness still does not read every line of a real boot "
                        "(%d/%d opens, %d/%d closes); the criteria would be deciding on "
                        "absence of evidence" % (p_open, n_open, p_close, n_close))
    else:
        print("  every open and close line parses - the reads are real\n")
        print("=== re-judging the defective boot with the corrected criteria ===")
        print("  criterion (ii) matched-open-real-handle : %s" % by_tag.get("ii matched-open-real-handle"))
        print("  criterion (iii) forcing-bounded         : %s" % by_tag.get("iii forcing-bounded"))
        print("  conjunction CLEAN                       : %s\n" % ok)

        if ok:
            problems.append("the defective boot judged CLEAN - the criteria can no longer fail")
        if by_tag.get("ii matched-open-real-handle") != "PASS":
            problems.append("criterion (ii) must PASS: three matched=1 opens with real handles")
        if by_tag.get("iii forcing-bounded") == "PASS":
            problems.append("criterion (iii) must FAIL: a movie was forced 64 frames into a "
                            "3373-frame film and stopped; a PASS here means the criterion "
                            "cannot see that")

    # The tool's own thesis, in code: a corrected harness must not report the
    # ABSENCE of evidence that is present. This was a stub - `"could be READ"
    # in ""` is always False and the body was `pass` - so the one assertion this
    # file exists to make was never made, and the tool reported REJUDGE-OK
    # without having checked the thing its own docstring is built on.
    #
    # It runs here, outside the parse-count branch, because this is the half a
    # reader of a boot log actually sees: the parse count says the harness
    # cannot read the lines, this says the CRITERIA told the reader so, which is
    # the message that sent them to the INI on 2026-09-27.
    #
    # The tokens are the read-failure phrasings the criteria emit TODAY. They
    # were reworked on 2026-09-28 - criteria (ii) and (iii) now say "are present
    # and NONE parsed" where they used to say "could be READ at all" - and a
    # hand-copied token that no longer matches anything would make this pass for
    # a reason that has nothing to do with the boot, which is the failure mode
    # this wave exists to correct. tools/negtest_validator_fields.py pins that
    # these phrasings exist, so a rename cannot quietly disarm this.
    #
    # The guard is a SINGLE string, and it is checked against the validator's
    # own source below. It used to be a disjunction whose second arm tested for
    # "could be READ" - a string the validator no longer contains anywhere, so
    # that arm was dead by construction. A guard carrying a token the code can
    # never emit is the stale-token problem in the one place whose comment warns
    # about it, and it would have left this check quietly one rename away from
    # being decoration.
    by_evidence = {t_: e for t_, _, e in verdicts}
    for tag in ("ii matched-open-real-handle", "iii forcing-bounded"):
        if by_tag.get(tag) == "FAIL":
            ev = by_evidence.get(tag, "")
            if READ_FAILURE_TOKEN in ev:
                problems.append(
                    "criterion (%s) failed with a read-failure message, which is "
                    "the blindness this tool exists to rule out: the boot carries "
                    "the evidence and the criteria did not read it" % tag.split()[0])

    # ...and the guard string must still be one the validator can actually
    # emit. If a rename retires it, this fails loudly instead of the loop above
    # quietly never matching anything again.
    _src = open(VALIDATOR, encoding="utf-8", errors="replace").read()
    if READ_FAILURE_TOKEN not in _src:
        problems.append(
            "the read-failure guard %r no longer appears in the validator source, "
            "so the assertion above can never fire again - update this token "
            "alongside whatever renamed it" % READ_FAILURE_TOKEN)

    if problems:
        for p in problems:
            print("FAIL: %s" % p)
        print("REJUDGE-FAILED")
        return 1

    print("  - the reads are real: 27/27 opens and 26/26 closes parse")
    print("  - criterion (ii) PASSES, so the matched opens and their handles are read")
    print("  - criterion (iii) still FAILS, naming the real defect rather than a missing field")
    print("\nREJUDGE-OK: the corrected harness reads the defective boot and reports it as")
    print("defective for the reason in the log, not for a field it could not parse.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
