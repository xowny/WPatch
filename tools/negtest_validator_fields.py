#!/usr/bin/env python3
"""negtest_validator_fields.py - prove the V1 criteria can SEE writer-field drift.

The wave-19 defect was a harness that reported "no movie was matched" and "the
fast-forward never engaged" on a log that contained both, and then sent the
reader to the deployed INI. The regexes in tools/validate_w18_boot.py had stopped
matching the writer's own `movie: open` / `movie: close` lines - the writer had
grown an `end=` field and a `polls=` field, and neither regex knew about them.

Nothing caught that, and the reason is worth stating because this tool is the
answer to it: every artifact the criteria had ever been developed against was
hand-written in the OLD format. The synthetic fixture had `end=0` and `polls=0`,
which is not the current shape at all, and the 2026-09-12 reference boot the
criteria were tuned on predates both fields. A harness that cannot read a line
still returns a verdict, and when every fixture it is shown shares the blindness,
the verdict looks like a finding.

So this asserts the negative direction, which is the direction a gate never
exercises on its own:

  1. CONTROL. The unmutated fixture must PASS. Without this, "zero failures" is
     equally consistent with a tool that fails everything, and a negative test
     that only ever prints OK proves nothing.
  2. A field the regexes do NOT know must turn the criteria red. This is the
     drift that actually happened, twice: `polls=` was added to the close line on
     2026-09-27 00:39 and `end=` to the open line at 16:56, and the criteria went
     blind on four consecutive boots. The cases are `end2=`/`polls2=` - a field
     that is present and unparseable - because a field that is simply ABSENT is
     a different thing and is case 4.
  3. An unrecognised stop reason must turn the criteria red, and must turn it
     red BY NAME. "Not ok" is not the claim: a harness that has gone blind
     reports red too, and the 2026-09-27 blind spot reported red with a message
     about the INI. So case 3 pins the SHAPE of the failure - the close line is
     shown to have parsed, the offending token is quoted back, and the word
     UNRECOGNISED is present - against a token that is neither one of the
     writer's four reasons nor the total-skipped tripwire. That is the general
     form of the defect that has recurred twice, and it is what protects the
     writer the day wp_movie_stop_reason grows a fifth reason.
  4. A field that is ABSENT must still PASS. The archived 2026-09-12 boots have
     no `end=` and no `polls=`, and the validator must keep judging them; that
     is why the regexes tolerate the fields at all. This case pins that
     tolerance, so case 2 cannot be satisfied by deleting the fields outright
     and breaking every archived boot in the same move.
  5. A film left far short of its own end must FAIL when the reason is one the
     PLUGIN chose - `budget-exhausted` and `total-skipped` - and must still PASS
     when the reason means nobody ended the film early (`wall-capped`) or that
     the film ended on its own terms (`at-last-frame`). This is the direction
     criterion iii got wrong: it named a `total-skipped` film left at 1.96% in
     its own evidence and then returned PASS.
  6. `total-skipped` NEAR the end still PASSES. Cut-short is measured in frames,
     not in the reason alone: a film that ends within END_MARGIN of its own
     end has played out, and the healthy 07:50 boot ends at 831 of 832.
  7. The six REPORT STATES must each say their own name. Criteria (ii) and
     (iii) used to have one branch where two DIFFERENT boots landed: whenever
     zero lines parsed, the report said no 'movie: open' line could be READ at
     all, called it a harness problem and sent the reader to re-run
     tools/analyze_boot.py. (That wording is GONE from the validator; it is
     quoted here as history, and it is not a string to grep for.) But a boot launched mid-game - or one WWE skipped
     because it was played recently - has no movie lines either, and for that
     boot the instruction is the opposite one: this boot cannot validate the
     feature, so launch it COLD. The reader is holding the log of the very
     boot they were just told to relaunch. These cases are assembled from
     scratch rather than mutated out of the fixture, because what is under test
     is WHICH BRANCH judge() takes and no field-level mutation of a healthy
     boot can produce a boot that never played a film:
       no film at all          a boot fact. COLD launch. NOT a harness problem.
       open lines there, none
         parsed                a harness fact. Re-run the analyzer. Said BY NAME,
                               because this is the branch that must KEEP saying
                               it, and pinning it is the only thing that stops
                               an edit folding these two back into one.
       open line readable, no
         close line            neither of the above, and NOT a read failure:
                               there is no close line in the log for RE_CLOSE
                               to be blind to, so the causes are a wedged
                               close or a session that ended early.
   8. Criterion (iv) decides itself from the boot's OWN cfg line, and it has
      FIVE states rather than two. The B5 probe is gated on Diagnostics in the
      writer, so zero probe lines is the
      EXPECTED result of a healthy Diagnostics=0 boot and the criterion passes
      with NOT APPLICABLE; with Diagnostics=1, a film closed, and no probe lines
      it is a FAIL that says the probe WAS live. Both are here, because either
      alone is half the claim: 0 alone could be green because the probe stopped
      mattering. Diagnostics alone is not enough either, because the probe is
      written inside the CLOSE handler, so a session that closed no film never
      gave it a chance to run. All five are here, each naming itself:
       Enabled=0 (the cfg line carries
         no Diagnostics= field)  a DIFFERENT question from the Diagnostics one.
                               src/main.cpp RETURNS before installing any hook,
                               so no B5 walk can exist at all. Definitive.
       Diagnostics=0             a boot fact, and the expected result of a
                               healthy boot. NOT a harness problem.
       Diagnostics=1, no close
         line                    a boot fact, and a mechanical one: the probe is
                               written INSIDE the close handler, so a session
                               that closed nothing could not have walked
                               anything. NOT a finding about the walk. This is
                               the criterion-(iv) half of the same log shape
                               case 8c judges under criterion (iii), and the
                               two must not be fixed apart.
       Diagnostics=1, no probe
         lines                  a boot finding, named: the probe WAS live and
                               wrote nothing.
       no parsable `cfg:` line  NOT a boot fact, and not a neutral one either.
                               This arm used to SKIP the criterion, and
                               verdict() prints PASS for a skipped criterion,
                               so the harness printed a [PASS] it had not
                               earned - indistinguishable from a criterion that
                               had genuinely been satisfied, which is the
                               claims-coverage-it-cannot-verify bug this whole
                               file exists to catch. An unreadable cfg line is
                               a READ FAILURE of the same class as an
                               unparseable open line, and it is now counted,
                               named as one, and pointed at RE_CFG_DIAG so the
                               reader is sent to the harness rather than to
                               their INI or their game.
     RE_CFG_DIAG is asserted separately, for its group count and for
     BOTH cfg shapes including the reference fixture's older one: it is
     deliberately NOT anchored to the writer's field order, because a pattern
     anchored to today's order would stop matching the fixture and silently
     UN-JUDGE it rather than fail, and a criterion that has quietly stopped
     deciding is the failure mode this whole file exists to prevent.

Cases 5 and 6 mention `total-skipped` deliberately, and that reason is a
TRIPWIRE, not a live one: the writer stopped emitting it in wave 20, when the
latch that produced it was removed as a B6 leftover. These cases exercise a guard
whose subject no longer exists, which is the right thing to exercise for a
tripwire - the arm must still be right if the reason ever returns, and the two
directions it has to get right (far short fails, near the end passes) cannot be
checked any other way. `budget-exhausted` beside them is a real reason and is
the regression guard for the same arm.

There are FIVE broken-module self-tests, because no boot will ever
exercise the total-skipped arm again and one defect cannot witness both. This
tool is pointed at a COPY of tools/validate_w18_boot.py with the old field-strict
`RE_OPEN` restored, and the control is required to go red against it; then at a
second copy with the criterion-(iii) `total-skipped` arm disabled, which must
send the total-skipped-far case green again; then at a third copy whose
criterion (iv) is reverted to judging the probe unconditionally, which must send
the Diagnostics=0 case red while leaving the control green; then at a fourth copy
with the criterion-(iv) `Enabled=0` arm removed, which must send the Enabled=0
case red and move nothing else; then at a fifth copy with the criterion-(iv)
`elif not closes:` arm disabled, which must send the no-close-line case red,
naming the walk, while the control and the Diagnostics=1 case stand. A negative
test that has never been seen to fail
is not evidence of anything, and a tripwire nobody can test is decoration.

Every mutation happens in a TEMP DIRECTORY on a COPY. The real fixture is hashed
before and after and the hashes must be identical - a negative test that edits
its own input is a negative test that destroys the control for the next run.

The mutations are FIELD-level deletions, not line deletions. A validator that
ignored the line entirely would also "fail" here, which is why case 1 matters:
together they distinguish a criteria set that reads the fields from one that
merely trips over a missing line. The report-state cases are the one exception,
and they are whole synthetic logs rather than mutations, for the reason given
in case 7: what they pin is which branch is taken, and no mutation of a healthy
boot can reach the branch a boot that never played a film takes.

usage: python tools/negtest_validator_fields.py
Prints NEGTEST-VALIDATOR-OK on success; prints the named failures and exits 1
otherwise.
"""

import hashlib
import importlib.util
import os
import re
import shutil
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIXTURE = os.path.join(ROOT, "analysis", "fixtures", "w18-healthy-boot-synthetic.log")
VALIDATOR = os.path.join(ROOT, "tools", "validate_w18_boot.py")

failures = []


def check(name, ok, detail=""):
    if ok:
        print("  [ok]   %s%s" % (name, (" - " + detail) if detail else ""))
    else:
        print("  [FAIL] %s%s" % (name, (" - " + detail) if detail else ""))
        failures.append(name)
    return ok


def load_validator(path=None):
    """Import tools/validate_w18_boot.py, optionally from a copy at `path`.

    A copy is how this tool is proven able to fail: point it at a deliberately
    broken module and the control case must go red, which is the difference
    between "the assertions are meaningful" and "the assertions are decoration".
    """
    target = path or VALIDATOR
    spec = importlib.util.spec_from_file_location("v18_%d" % abs(hash(target)), target)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def criteria_ok(mod, log_path):
    """Run judge() over `log_path` and return (all_ok, per-criterion verdicts).

    judge() prints unless BRIEF is set; BRIEF suppresses the DETAIL and leaves
    the verdict and the criterion results untouched, which is what we want.
    """
    mod.BRIEF = True
    mod.TASKLIST_UNKNOWN = False
    lines = mod.read_log(log_path)
    # The build-id criterion compares the log's `self: build id=` against a real
    # PE artifact. That is not what this tool is about, and it would make the
    # result depend on which build is on disk, so it is neutralised rather than
    # satisfied: the six criteria are judged on their own.
    mod.pe_stamp = lambda _p: int(
        re.search(r"build id=(0x[0-9a-f]+)",
                  next(l for l in lines if l.startswith("self: build id="))).group(1), 16)
    out, ok = mod.judge(lines, "negtest")
    return ok, out


def drop_end(text):
    """Remove the `end=` field from every `movie: open` line."""
    return re.sub(r"(?m)^(movie: open .*?) end=\d+( budget=)", r"\1\2", text)


def drop_polls(text):
    """Remove the `polls=` field from every `movie: close` line."""
    return re.sub(r"(?m)^(movie: close .*?forced=\d+) polls=\d+( dur=)", r"\1\2", text)


def unknown_end(text):
    """Rename `end=` to `end2=` on the open line: a field present and UNREADABLE.

    This is the shape the real drift took. A field the writer added and the
    regex was never told about does not make the line shorter, it makes it
    unmatchable, and an unmatchable line is invisible to every criterion that
    reads it. `end2=` is a placeholder for any future field: the point is not
    the name, it is that a present-but-unknown field must not pass silently.
    """
    return re.sub(r"(?m)^(movie: open .*?window=\d) end=(\d+ budget=)", r"\1 end2=\2", text)


def unknown_polls(text):
    """Rename `polls=` to `polls2=` on the close line. See unknown_end."""
    return re.sub(r"(?m)^(movie: close .*?forced=\d+) polls=(\d+ dur=)", r"\1 polls2=\2", text)


def bad_reason(text):
    """Replace the stop reason with one this harness has never heard of.

    The second half of the same defect: the reason alternation in RE_CLOSE was
    the writer's stop reasons as of whenever it was written, so `total-skipped`
    stopped the whole close line parsing when it was added. The tail is now
    permissive and STOP_REASONS is the only judge, so a new reason must arrive
    as a NAMED failure rather than as silence.

    `quantum-entangled` is chosen to be outside BOTH sets: it is not one of the
    four reasons the writer emits today, and it is not the `total-skipped`
    tripwire either, so a test that passed only because `total-skipped` is
    listed in STOP_REASONS would fail here. The writer's current set lives in
    src/hooks.cpp wp_movie_stop_reason; STOP_REASONS is this harness's list, not
    a mirror of it.
    """
    return text.replace("stall=0 at-last-frame", "stall=0 quantum-entangled")


def retime_forced(text, reason, frame, end=None):
    """Rewrite every FORCED close line to end at `frame` with stop reason `reason`.

    `end=None` keeps whatever the line already carried, so the fixture's healthy
    832 stays 832 and the film really is left far short of it.
    """
    def sub(m):
        line = m.group(0)
        line = re.sub(r"frame=\d+", "frame=%d" % frame, line)
        if end is not None:
            line = re.sub(r"end=\d+", "end=%d" % end, line)
        return re.sub(r" ?[a-z-]+$", " " + reason, line)

    out, n = re.subn(r"(?m)^movie: close .*forced=[1-9]\d*.*$", sub, text)
    assert n, "no forced close line to retime"
    return out


# The old, field-strict RE_OPEN, verbatim from before 2026-09-27. Used to prove
# this tool can fail: restoring it must send the control case red.
STRICT_RE_OPEN = (
    "RE_OPEN = re.compile(\n"
    "    r'^movie: open #(\\d+) name=\"(.*?)\" flags=(0x[0-9a-f]+) memory=(\\d) binary=(\\d) '\n"
    "    r\"handle=(0x[0-9a-f]+) matched=(\\d) window=(\\d) budget=(\\d+) t=(\\d+)ms\"\n"
    ")\n"
)
TOLERANT_RE_OPEN_MARK = "(?: end=\\d+)? "

# The building blocks of the report-state cases, which are written out rather
# than mutated out of the fixture. Every line here is a line the writer really
# writes; the only difference between two cases is the state being named, and
# each one is a state a user can actually produce. GOOD_OPEN and BAD_OPEN differ
# by ONE field and it is the field RE_OPEN requires, so BAD_OPEN is a
# close-enough line that genuinely fails to parse - which is the whole reason
# case 8b is not case 8a. A line that merely looked odd would test nothing.
#
# CFG_ON and CFG_OFF are the reference fixture's OLDER cfg shape, the one with
# no SkipMovieNames= field. That is deliberate: the case that decides criterion
# iv has to be the shape the archived boots and the fixture really carry, and
# the assertions on RE_CFG_DIAG above are what keep today's writer shape
# readable too.
GOOD_OPEN = ('movie: open #0 name="x.bik" flags=0x1 memory=0 binary=1 '
             'handle=0x7ff6aaaa matched=1 window=1 end=2 budget=3600 t=1ms')
BAD_OPEN = ('movie: open #0 name="x.bik" flags=0x1 memory=0 binary=1 '
            'handle=0x7ff6aaaa matched=1 window=1 t=1ms')
GOOD_CLOSE = ('movie: close name="x.bik" advances=1 waits=1 skips=1 forced=1 '
              'dur=1ms frame=1 end=2 stall=0 at-last-frame')
# The other two close lines the blind branches need. BAD_CLOSE drops `end=`,
# which RE_CLOSE requires, so it is present and unparseable - the 2026-09-27
# shape again. NOT_FORCED_CLOSE is well formed and simply was never forced,
# which is the third blind branch: the close line parsed, it just is not this
# one. Both are asserted to parse (or not) before they are used as evidence.
BAD_CLOSE = ('movie: close name="x.bik" advances=1 waits=1 skips=1 forced=1 '
             'dur=1ms frame=1 stall=0 at-last-frame')
NOT_FORCED_CLOSE = ('movie: close name="x.bik" advances=0 waits=1 skips=0 '
                    'forced=0 dur=1ms frame=0 end=2 stall=0')
SD = "shutdown: hook faults seen this session: 0"
CFG_ON = ("cfg: Enabled=1 SkipIntroMovies=1 IntroWindowSeconds=90 "
          "Diagnostics=1 ConfigVersion=1")
CFG_OFF = ("cfg: Enabled=1 SkipIntroMovies=1 IntroWindowSeconds=90 "
           "Diagnostics=0 ConfigVersion=1")
# The writer's Enabled=0 short-circuit line, verbatim from src/main.cpp. It
# carries NO Diagnostics= field, and that is the whole point: it is the one cfg
# shape RE_CFG_DIAG cannot read and RE_CFG_ENABLED can, so the criterion-(iv)
# Enabled arm has to be named for this log rather than left to fall through to
# the read failure. Verified below, against the real patterns, so the case
# cannot quietly stop testing the thing it was written for.
CFG_DISABLED = ("cfg: Enabled=0 - no patches installed. Nothing further will "
                "be logged.")
SESSION0 = ("session: 0 movie(s) opened, 0 fast-forwarded, 0 advances, "
            "0 forced advances, 0 not matched")
SESSION1 = ("session: 1 movie(s) opened, 1 fast-forwarded, 1 advances, "
            "1 forced advances, 0 not matched")


def main():
    if not os.path.isfile(FIXTURE):
        print("NEGTEST-VALIDATOR-FAIL: fixture missing: %s" % FIXTURE)
        return 1

    before = hashlib.sha256(open(FIXTURE, "rb").read()).hexdigest()
    original = open(FIXTURE, encoding="utf-8", newline="").read()
    mod = load_validator()

    # Group numbering is the dangerous failure mode of a regex "fix" here, and it
    # is silent: judge() reads m.group(1)..(10) positionally, so a capturing
    # group added for `end=` shifts every later index and the criteria read the
    # wrong field with no exception. Assert the count, not just that it compiles.
    check("re_open group count is 10", mod.RE_OPEN.groups == 10,
          "got %d" % mod.RE_OPEN.groups)
    check("re_close group count is 10", mod.RE_CLOSE.groups == 10,
          "got %d" % mod.RE_CLOSE.groups)

    # And assert the values those groups actually carry on the current shape, so
    # a shift that somehow kept the count at 10 is still caught.
    m = mod.RE_OPEN.match(
        'movie: open #1 name="F" flags=0x1 memory=0 binary=0 handle=0xff '
        'matched=1 window=1 end=832 budget=3600 t=10594ms')
    check("re_open reads budget and t past end=",
          bool(m) and m.group(9) == "3600" and m.group(10) == "10594",
          "groups=" + repr(m.groups() if m else None))
    m = mod.RE_CLOSE.match(
        'movie: close name="F" advances=817 waits=1277 skips=817 forced=817 '
        'polls=64 dur=22140ms frame=831 end=832 stall=0 at-last-frame')
    check("re_close reads dur..stall past polls= and a bare reason",
          bool(m) and m.group(6) == "22140" and m.group(9) == "0"
          and m.group(10) == "at-last-frame",
          "groups=" + repr(m.groups() if m else None))

    # Both shapes must parse. The archived boots have no end=/polls= and the
    # validator must keep judging them; a fix that only accepted the new shape
    # would turn the 2026-09-12 references red over nothing.
    m = mod.RE_OPEN.match(
        'movie: open #1 name="F" flags=0x1 memory=0 binary=0 handle=0xff '
        'matched=1 window=1 budget=3600 t=10594ms')
    check("re_open still reads the pre-end= shape", bool(m))
    m = mod.RE_CLOSE.match(
        'movie: close name="F" advances=817 waits=1277 skips=817 forced=817 '
        'dur=22140ms frame=831 end=832 stall=0 at-last-frame')
    check("re_close still reads the pre-polls= shape", bool(m))

    # RE_CFG_DIAG decides criterion iv, and the fixture's cfg line PREDATES
    # SkipMovieNames=. Anchoring this reader to the writer's field order would
    # not fail anything loudly: it would stop matching the fixture, criterion iv
    # would stop deciding, and the control would go green because the check
    # quietly stopped happening. That is the worst shape a harness bug can take,
    # and the same reason the group count is asserted rather than assumed.
    check("re_cfg_diag group count is 1", mod.RE_CFG_DIAG.groups == 1,
          "got %d" % mod.RE_CFG_DIAG.groups)
    m = mod.RE_CFG_DIAG.match(CFG_OFF)
    check("re_cfg_diag reads Diagnostics=0 out of the fixture's older cfg shape "
          "(no SkipMovieNames=)", bool(m) and m.group(1) == "0",
          "no match on: " + CFG_OFF)
    m = mod.RE_CFG_DIAG.match(CFG_ON)
    check("...and Diagnostics=1 out of the same shape", bool(m) and m.group(1) == "1",
          "no match on: " + CFG_ON)
    m = mod.RE_CFG_DIAG.match("cfg: Enabled=1 SkipIntroMovies=1 "
                              "IntroWindowSeconds=90 SkipMovieNames=None "
                              "Diagnostics=1 ConfigVersion=1")
    check("...and out of the writer's CURRENT shape, where SkipMovieNames= sits "
          "in front of it", bool(m) and m.group(1) == "1",
          "a reader anchored to one field order cannot read the other shape")

    tmp = tempfile.mkdtemp(prefix="w19-negtest-")
    try:
        def variant(name, text):
            p = os.path.join(tmp, name)
            with open(p, "w", encoding="utf-8", newline="") as f:
                f.write(text)
            return p

        # 1 - control. This is the assertion that makes the other two mean
        # something, and it is the first one to run so that a broken module
        # fails here visibly rather than showing up as "both mutations passed".
        ok, out = criteria_ok(mod, FIXTURE)
        check("control: unmutated fixture passes the criteria", ok,
              "; ".join("%s=%s" % (t, s) for t, s, _ in out if s != "PASS") or "all pass")

        def red(name, text, applied):
            """Require `text` (a drift shape) to be applied AND to turn the criteria red."""
            check("mutation applied: " + applied[0], applied[1])
            ok, out = criteria_ok(mod, variant(name, text))
            failed = [t for t, s, _ in out if s == "FAIL"]
            check(applied[2], not ok,
                  "criteria still reported CLEAN - the drift is invisible"
                  if ok else "red on: " + ", ".join(failed))

        # 2 - a field the regex does not know. Criterion ii reads `matched` off
        # the open line, so an open line it cannot read means no matched open and
        # ii reports "none matched" - the exact false failure of 2026-09-27.
        mut = unknown_end(original)
        red("unknown-end.log", mut,
            ("end= renamed end2= on the open line",
             mut != original and " end2=" in mut,
             "an unknown field on the open line turns the criteria red"))

        # 3 - same, on the close line. Criterion iii reads forced>0 off close
        # lines, so an unreadable close line produces the other false failure:
        # "the fast-forward never engaged".
        mut = unknown_polls(original)
        red("unknown-polls.log", mut,
            ("polls= renamed polls2= on the close line",
             mut != original and " polls2=" in mut,
             "an unknown field on the close line turns the criteria red"))

        # The stop reason is judged by name, so a reason nobody has heard of is
        # a failure that says so rather than a line that stops parsing.
        mut = bad_reason(original)
        red("bad-reason.log", mut,
            ("the stop reason replaced with an unknown one",
             mut != original and "quantum-entangled" in mut,
             "an unrecognised stop reason turns the criteria red"))

        # The case above proves the verdict went red. That is not the claim the
        # writer needs: a red verdict is also what a harness that has gone blind
        # produces, and on 2026-09-27 that blind harness went red with a message
        # telling the reader to check SkipIntroMovies. So the claim pinned here
        # is the SHAPE of the failure, not its colour, and it is the one that
        # protects the writer the day wp_movie_stop_reason grows a FIFTH reason -
        # nobody has to remember to edit this file for it to be caught.
        #
        #   not a read failure  criterion iii must not fall into one of its
        #     BLIND branches. Each of those names a different problem with a
        #     different fix, and none of them is "the writer grew a reason".
        #   names itself  "UNRECOGNISED stop reason" must be there, and the
        #     offending token must be quoted, so the reader is told which of the
        #     two possibilities this is: a new writer reason, or a missing entry
        #     in STOP_REASONS. Silence, or the cut-short message, is a failure
        #     this case exists to forbid.
        mut = bad_reason(original)
        ok, out = criteria_ok(mod, variant("named-bad-reason.log", mut))
        iii = next((e for t, s, e in out if t.startswith("iii ")), "")
        check("a reason the writer emits today cannot be sneaked past: an "
              "entirely unknown token fails", not ok,
              "criteria still reported CLEAN - a new reason would be silent"
              if ok else "")
        named = "UNRECOGNISED stop reason" in iii and "quantum-entangled" in iii
        check("...and it fails NAMED: criterion iii says UNRECOGNISED and "
              "quotes the token", named,
              "" if named else
              "criterion iii did not name the reason: " + (iii or "<none>"))
        # The BLIND branches, and there are TWO of them, which is why one
        # substring is not enough. A stop reason nobody has heard of has to
        # arrive as a NAMING gap, and these are the two ways criterion iii
        # says something else instead - that it could not read the close line:
        #   "are present and NONE parsed"  a close line IS there and RE_CLOSE
        #     does not match it. This is the 2026-09-27 defect exactly.
        #   "carried forced>0 - the fast-forward engaged on no movie"  a close
        #     line survived, but not this one. The 2026-09-27 defect produced
        #     THIS one while telling the reader to check SkipIntroMovies in the
        #     INI, which were correct.
        #
        # A third was here and was WRONG: "no 'movie: close' line at all". That
        # branch is guarded by close_lines == 0, so the log holds no close line
        # at all and RE_CLOSE has nothing to miss. Blindness needs lines to be
        # blind TO. Listing it would have had this file ratify a claim the
        # validator no longer makes, and it carried a second hazard: a forbidden
        # list holding the boot-side branch would let a future edit fold that
        # branch into the read-failure one with nothing going red.
        #
        # The old first element, "could be READ at all", was removed from the
        # validator when the close-line branch was split into the separate named
        # states. A token the source no longer contains can never match again:
        # it would hold this check green forever while covering nothing, and one
        # such element is how a check goes vacuous without anyone noticing. The
        # list is therefore not trusted to itself - every element is driven by a
        # real log in the report-state block further down, so a token that stops
        # being emittable goes RED there instead of quietly decaying here.
        blind = ("are present and NONE parsed",
                 "carried forced>0 - the fast-forward engaged on no movie")
        not_blind = not any(b in iii for b in blind)
        check("...and it is NOT a read failure: the close line was still read "
              "as a forced close, so this is a naming gap and not a blind regex",
              not_blind,
              "" if not_blind else
              "criterion iii fell into a read-failure branch: "
              + (iii or "<none>"))

        # 4 - tolerance. A MISSING field is not drift, it is the archived shape,
        # and the criteria must still pass. If these go red then case 2 was
        # satisfied by making end= and polls= mandatory, which would have turned
        # every 2026-09-12 boot red and bought a green negative test with a broken
        # validator.
        mut = drop_end(original)
        ok, _ = criteria_ok(mod, variant("no-end.log", mut))
        check("a MISSING end= still passes (archived-boot tolerance)", ok)
        mut = drop_polls(original)
        ok, _ = criteria_ok(mod, variant("no-polls.log", mut))
        check("a MISSING polls= still passes (archived-boot tolerance)", ok)

        # 6 - criterion iii's cut-short test. `frame` is 66 of 832, the exact
        # shape of the 2026-09-27 16:56 boot (66 of 3373) that the user saw as a
        # frozen menu background. The reasons split on one question: did the
        # PLUGIN declare the film over, or did a bound stop it?
        #
        # `total-skipped` in this block and the next is a TRIPWIRE, not a live
        # reason: the writer stopped emitting it in wave 20 with the latch that
        # produced it, and nothing in src/hooks.cpp can produce it now. The cases
        # are kept because they test a guard, which is exactly what should be
        # tested for a tripwire - the arm has to be right in BOTH directions if
        # the reason ever comes back, and it can only be right in both directions
        # if both are pinned. `budget-exhausted` below is a real reason and rides
        # the same arm.
        red("total-skipped-far.log", retime_forced(original, "total-skipped", 66),
            ("a total-skipped close left far short of its own end",
             "stall=0 total-skipped" in retime_forced(original, "total-skipped", 66),
             "a film left mid-film and DECLARED finished by the plugin fails"))
        red("budget-exhausted-far.log",
            retime_forced(original, "budget-exhausted", 66),
            ("a budget-exhausted close left far short of its own end",
             "stall=0 budget-exhausted" in retime_forced(original, "budget-exhausted", 66),
             "a film left mid-film by the budget still fails (no regression)"))

        # The allow-list. These are the cases a too-eager fix breaks, and a fix
        # that breaks them is worse than the gap: it turns a healthy boot red
        # and costs a real session chasing a defect that is not there.
        #   wall-capped  the wall cap stopped FORCING; the film was not ended.
        #   at-last-frame  the film reached its last frame on its own. The game
        #     can end a film itself, so a close the plugin did not ask for is
        #     tolerated - that is what separated it from total-skipped while the
        #     plugin could ask, and the distinction is still drawn now that it
        #     cannot. Failing this allow-list case would be worse than the gap
        #     it guards: it turns a healthy boot red.
        for reason, why in (("wall-capped", "the wall cap stopped forcing without "
                                       "ending the film"),
                            ("at-last-frame", "the film ended on its own terms")):
            mut = retime_forced(original, reason, 66)
            ok, out = criteria_ok(mod, variant("%s-far.log" % reason, mut))
            check("%s far short of its own end still PASSES (%s)" % (reason, why),
                  ok,
                  "red on: " + ", ".join(t2 for t2, s, _ in out if s == "FAIL")
                  if not ok else "")

        # Cut-short is measured in FRAMES, not in the reason. A total-skipped
        # close within END_MARGIN of the end has played out and must still pass -
        # this is the 07:50 boot's shape (831 of 832) and failing it would be a
        # false failure. This is the direction a tripwire is most likely to get
        # wrong: a guard added for a rare failure is usually written to fail too
        # readily, and the cost lands on healthy boots.
        mut = retime_forced(original, "total-skipped", 831)
        ok, out = criteria_ok(mod, variant("total-skipped-near.log", mut))
        check("total-skipped within END_MARGIN of the end still PASSES", ok,
              "red on: " + ", ".join(t2 for t2, s, _ in out if s == "FAIL")
              if not ok else "")

        # 7 and 8 - the six REPORT STATES, and the sentence each one has
        # earned. Not
        # mutations of the fixture: what is under test is WHICH BRANCH judge()
        # takes, and no field-level mutation of a healthy boot can produce a
        # boot that never played a film. The build-id line is lifted verbatim
        # out of the fixture so the only thing that differs between two states
        # is the state itself.
        SELF = next(line for line in original.splitlines()
                    if line.startswith("self: build id="))

        def state(*lines):
            return "\n".join([SELF] + list(lines)) + "\n"

        def verdict(out, tag):
            """judge()'s (status, evidence) for one criterion tag."""
            return next(((s, e) for t2, s, e in out if t2 == tag), ("", ""))

        def says(hay, *needles):
            """True when every needle is in `hay`; names the missing ones."""
            missing = [n for n in needles if n not in hay]
            if missing:
                print("      missing %r from: %s" % (missing, hay or "<none>"))
            return not missing

        # 8a - a boot that never played a film at all: launched mid-game, or the
        # game skipped the intro because it was played recently. No movie lines,
        # exactly like a blind harness sees, and the opposite instruction - this
        # boot cannot validate the feature, so launch it COLD, rather than go
        # and debug a regex. This is the state the fix exists for, and the
        # reader is holding the log of the very boot they were told to relaunch.
        _, out = criteria_ok(mod, variant("no-film.log", state(SD, SESSION0)))
        ii_s, ii = verdict(out, "ii matched-open-real-handle")
        iii_s, iii = verdict(out, "iii forcing-bounded")
        check("criterion ii on a boot that played no film names the boot and asks "
              "for a COLD launch",
              says(ii, "the game opened NO film this session", "Launch it ", "COLD"))
        no_harness = "harness problem" not in ii
        check("...and does NOT call it a harness problem - the two states share "
              "no branch", no_harness,
              "" if no_harness else
              "criterion ii called a boot that never opened a film a harness "
              "problem: " + (ii or "<none>"))
        check("criterion iii names the same state on the close side",
              says(iii, "opened and closed NO film"))
        check("...and both are FAIL, because neither boot can validate anything",
              ii_s == "FAIL" and iii_s == "FAIL")

        # 8b - a boot whose open line is there and UNREADABLE. The same absence
        # of parsed lines as 8a and the opposite remedy, which is exactly why
        # the two must never share a branch again. This is the branch that must
        # KEEP saying "harness problem", and pinning it is the only thing that
        # stops a future edit collapsing 8a and 8b back into one.
        check("the 8b open line really is unreadable: no budget=, which RE_OPEN "
              "requires, while 8a's twin does parse",
              not mod.RE_OPEN.match(BAD_OPEN) and bool(mod.RE_OPEN.match(GOOD_OPEN)))
        _, out = criteria_ok(mod, variant("unparsed-open.log",
                                          state(SD, BAD_OPEN, SESSION1)))
        ii_s, ii = verdict(out, "ii matched-open-real-handle")
        check("criterion ii on an unreadable open line says the lines ARE present "
              "and none parsed", says(ii, "are present and NONE parsed"))
        check("...and still calls it a harness problem, pointing at the analyzer",
              says(ii, "harness problem", "tools/analyze_boot.py"))
        check("...and it is FAIL: a line this harness cannot read is a finding",
              ii_s == "FAIL")

        # 8c - a film opened and no close line came back. The open line is
        # readable, so this is neither 8a nor 8b, and saying "the game opened no
        # film" here would be a claim the log itself refutes three lines up. The
        #
        # It is NOT a read failure, and the first draft of this case asserted
        # the opposite - that the message points at RE_CLOSE. The branch is
        # guarded by close_lines == 0, so there is no close line in this log for
        # RE_CLOSE to be blind to; blindness needs lines to be blind TO, and that
        # case is 8b, where the lines are present and none parsed. Sending the
        # reader to a regex that had nothing to miss is the exact misdirection
        # this whole branch split was made to remove, so the assertion is now
        # the inverse - and the inverse is the more useful one: it is what stops
        # this branch being folded back into 8b.
        _, out = criteria_ok(mod, variant("no-close.log",
                                          state(SD, GOOD_OPEN, SESSION1)))
        ii_s, _ = verdict(out, "ii matched-open-real-handle")
        _, iii = verdict(out, "iii forcing-bounded")
        check("criterion ii PASSES on 8c - the open line WAS readable, which is "
              "what separates it from 8a and 8b", ii_s == "PASS")
        check("criterion iii names the missing close line",
              "no 'movie: close' line at all" in (iii or ""),
              "" if "no 'movie: close' line at all" in (iii or "") else
              "criterion iii did not name the missing close line: "
              + (iii or "<none>"))
        sends_to_reclose = "Check RE_CLOSE first" in (iii or "")
        check("...and does NOT send the reader to RE_CLOSE: with no close line "
              "in this log there is nothing for it to be blind to",
              not sends_to_reclose,
              "" if not sends_to_reclose else
              "criterion iii directed the reader at a regex that had nothing "
              "to miss: " + (iii or "<none>"))
        says_not_blind = "not a read failure" in (iii or "").lower()
        check("...and says outright that this is not a read failure, naming "
              "the wedged close and the early-exit session instead",
              says_not_blind,
              "" if says_not_blind else
              "criterion iii did not rule out the read-failure reading: "
              + (iii or "<none>"))
        no_no_film = "opened NO film" not in iii
        check("...and does not claim the game never opened a film", no_no_film,
              "" if no_no_film else
              "criterion iii claimed no film was opened on a log that opens one: "
              + (iii or "<none>"))

        # 8d - the healthy boot the writer switched diagnostics OFF on. The B5
        # probe is gated on Diagnostics in src/hooks.cpp, so zero probe lines is
        # the EXPECTED result, and this criterion's own text used to say the
        # probe was not a per-boot requirement while bool(probes) folded it into
        # the verdict anyway. This is the case that goes red on the pre-fix
        # validator, and the one that costs a real session when it does.
        diag_off = variant("diag-off.log",
                           state(CFG_OFF, GOOD_OPEN, GOOD_CLOSE, SESSION1, SD))
        ok, out = criteria_ok(mod, diag_off)
        iv_s, iv = verdict(out, "iv probe-fired")
        check("criterion iv PASSES on a Diagnostics=0 boot and says the probe was "
              "never switched on", iv_s == "PASS" and says(iv, "NOT APPLICABLE"))
        check("...and the WHOLE boot is CLEAN: the gate must not turn a healthy "
              "boot red on a probe that was off", ok,
              "red on: " + ", ".join(t2 for t2, s, _ in out if s == "FAIL")
              if not ok else "")

        # 8e - the same boot with Diagnostics=1 and still no probe lines. Without
        # this, 8d could be green because the probe stopped mattering rather than
        # because the gate knows it was switched off, and those are not the same
        # claim. Red is correct here: the writer says the B5 walk was live and
        # it wrote nothing.
        diag_on = variant("diag-on.log",
                          state(CFG_ON, GOOD_OPEN, GOOD_CLOSE, SESSION1, SD))
        ok, out = criteria_ok(mod, diag_on)
        iv_s, iv = verdict(out, "iv probe-fired")
        check("criterion iv FAILS on a Diagnostics=1 boot with no probe lines and "
              "says the probe WAS live",
              iv_s == "FAIL" and says(iv, "Diagnostics=1 WAS live"))
        check("...and the boot is NOT clean, so 8d is green on the cfg value and "
              "not on the probe having stopped mattering", not ok,
              "" if not ok else
              "criterion iv failed but the boot was still reported CLEAN")

        # 8f - no parsable cfg: line at all. The deployed Diagnostics value is
        # then UNKNOWN, and this case is the INVERSION. It used to assert the
        # opposite: the criterion was skipped, verdict() prints PASS for a
        # skipped criterion, and so a log this harness cannot read came out
        # indistinguishable from one whose criterion was genuinely satisfied.
        # A [PASS] the harness did not earn is the claims-coverage-it-cannot-
        # verify bug this file exists to catch, so an unreadable cfg line is
        # now a READ FAILURE of the same class as an unparseable open line,
        # counted as one and named as one.
        #
        # Counting it was safe only after measuring what it costs: all 23 WPatch
        # logs under analysis/boots/ carry a readable Diagnostics=, and the only
        # two logs with no cfg: line at all are the -reshade pair, which are
        # ReShade output holding no plugin lines. No WPatch boot loses its
        # verdict to this.
        ok, out = criteria_ok(mod, variant("no-cfg.log",
                                           state(GOOD_OPEN, GOOD_CLOSE, SESSION1, SD)))
        iv_s, iv = verdict(out, "iv probe-fired")
        check("criterion iv FAILS when no cfg: line can be read at all - a "
              "skipped criterion printed PASS, and a pass the harness has not "
              "earned is the bug this case now pins",
              iv_s == "FAIL",
              "" if iv_s == "FAIL" else
              "criterion iv returned %r on a log with no parsable cfg: line: %s"
              % (iv_s or "<none>", iv or "<none>"))
        check("...and names it a HARNESS READ FAILURE rather than leaving the "
              "value UNDECIDED",
              says(iv, "HARNESS READ FAILURE") and "UNDECIDED" not in iv,
              "" if "UNDECIDED" not in iv else
              "criterion iv still called the unreadable value UNDECIDED: "
              + (iv or "<none>"))
        check("...and points the reader at the harness - RE_CFG_DIAG - rather "
              "than at their INI or their game", says(iv, "RE_CFG_DIAG"))
        check("...and the boot is NOT clean, so the read failure is counted "
              "rather than swallowed", not ok,
              "" if not ok else
              "criterion iv failed but the boot was still reported CLEAN")

        # 8g - the Enabled=0 boot, and the one case here that would catch a
        # regression in the OPPOSITE direction. src/main.cpp emits the cfg line
        # below and RETURNS before installing any hook, so no B5 walk can exist
        # on this boot; the line carries no Diagnostics= field either, so this
        # is the single state that reaches criterion (iv) with nothing for
        # RE_CFG_DIAG to read.
        #
        # The tempting "simplification" of 8f above is to count every boot whose
        # Diagnostics is not literally 1 - one line, and exactly what the read
        # failure arm already does for everything else. That change would send
        # THIS boot red, demanding B5 probe lines from a session in which the
        # writer installed nothing at all. 8g is what makes that loud; the
        # fourth broken copy at the end is what makes it so on purpose, because
        # a case that passes for the same reason as its mutant proves nothing.
        #
        # The rest of the log is a healthy boot's, deliberately: the subject is
        # which arm of (iv) fires, and a body of "no film at all" would put
        # (ii) and (iii) red and bury the answer in a boot that is red for
        # unrelated reasons.
        check("the 8g cfg line really is the unreadable one: RE_CFG_DIAG does "
              "not match it and RE_CFG_ENABLED does",
              not mod.RE_CFG_DIAG.match(CFG_DISABLED)
              and bool(mod.RE_CFG_ENABLED.match(CFG_DISABLED)),
              "CFG_DISABLED is no longer unreadable, so this case is no longer "
              "testing the arm it was written for")
        enabled0 = variant("enabled0.log",
                           state(CFG_DISABLED, GOOD_OPEN, GOOD_CLOSE, SESSION1, SD))
        ok, out = criteria_ok(mod, enabled0)
        iv_s, iv = verdict(out, "iv probe-fired")
        check("criterion iv PASSES on an Enabled=0 boot and says the writer "
              "returns before installing any hook",
              iv_s == "PASS" and says(iv, "NOT APPLICABLE: the boot ran with "
                                       "Enabled=0", "returns before installing"),
              "" if iv_s == "PASS" else
              "criterion iv returned %r on an Enabled=0 boot: %s"
              % (iv_s or "<none>", iv or "<none>"))
        check("...and the WHOLE boot is CLEAN: nothing was installed, so there "
              "is no probe to have missed", ok,
              "red on: " + ", ".join(t2 for t2, s, _ in out if s == "FAIL")
              if not ok else "")

        # 8h - Diagnostics=1, one readable `movie: open` line, and no
        # `movie: close` line at all. This is the closes gate, and it is the
        # other half of 8c: 8c is this exact log shape judged by criterion
        # (iii), which has to name the missing close line, because a film that
        # opened and never closed IS a boot finding. Criterion (iv) is asked a
        # different question about the same log. src/hooks.cpp writes the B5
        # probe inside the close handler - "B5: the black-hold state probe ...
        # logs the state of the object being closed" - so on a session that
        # closed no film the handler never ran and the walk never could have.
        # Before the gate this log was told the walk is not firing, which is a
        # claim about code that was never given the chance to run; all nine
        # archived logs that are Diagnostics=1 with zero probe lines have
        # opens == 0 and closes == 0, and none of them played a film.
        #
        # 8c and 8h must stay paired. An edit that fixed one and broke the other
        # would either demand probe lines from a boot that closed nothing, or
        # let the close-less boot pass (iii) on the strength of a probe that was
        # never applicable to it.
        #
        # The boot is NOT clean, and by design: no log with zero close lines
        # can be, whatever (iv) says, because (iii) is entitled to call a film
        # that never finished a finding. What 8h pins is that (iv) is not what
        # turns this boot red - the two criteria judge one log and disagree
        # about it on purpose, and the FAIL list says so by name.
        no_close = variant("no-close-iv.log",
                           state(CFG_ON, GOOD_OPEN, SESSION1, SD))
        ok, out = criteria_ok(mod, no_close)
        iv_s, iv = verdict(out, "iv probe-fired")
        check("criterion iv PASSES on a Diagnostics=1 boot that closed no film, "
              "and says the close handler is what writes the probe - so there "
              "was nothing there to have walked",
              iv_s == "PASS"
              and says(iv, "NOT APPLICABLE: no film was closed this session",
                       "close handler", "not a finding about the walk"),
              "" if iv_s == "PASS" else
              "criterion iv returned %r on a log with no close line at all: %s"
              % (iv_s or "<none>", iv or "<none>"))
        red_on = [t for t, s, _ in out if s == "FAIL"]
        check("...and it is criterion (iii) alone that holds this boot red - the "
              "missing close line, which is 8c - and not the probe criterion",
              red_on == ["iii forcing-bounded"],
              "" if red_on == ["iii forcing-bounded"] else
              "criterion iv is not innocent in this verdict; red on: "
              + ", ".join(red_on))

        # The control, re-checked where the arm is under test. The fixture's cfg
        # line predates SkipMovieNames= and carries no Diagnostics= anchor that
        # RE_CFG_DIAG could be pinned to, so this is what proves the control's
        # criterion (iv) was DECIDED - on a real Diagnostics=1 read, with the
        # probe count the fixture really carries named in the evidence - rather
        # than passed by a skip. Before the inversion a skip and a pass printed
        # the same thing, so "the control passes" was never by itself evidence
        # that the control was read.
        iv_s, iv = verdict(criteria_ok(mod, FIXTURE)[1], "iv probe-fired")
        check("the control's criterion iv is DECIDED, not skipped: its evidence "
              "names the probe count the fixture carries",
              iv_s == "PASS" and says(iv, "'probe: close' line(s)")
              and "NOT APPLICABLE" not in iv and "READ FAILURE" not in iv,
              "" if iv_s == "PASS" else
              "the control's criterion iv returned %r: %s" % (iv_s, iv))

        # The `not_blind` tuple from the bad-reason case above, measured. A
        # forbidden-phrasing list is evidence only while every one of its strings
        # can still be EMITTED, and the only way to know that is to drive the
        # branch and read the evidence back - "carried forced>0" does not even
        # appear in the source as one string, so a source-text search would
        # have called it dead while it is the one token that is still live.
        #
        # The same logs are the teeth: not_blind must be False on every one of
        # them. A forbidden list that has never been seen to catch anything is a
        # list nobody has checked, and the whole claim it makes - that a new stop
        # reason arrives NAMED rather than as blindness - is only worth something
        # if the blindness half is still detectable.
        for token in ("are present and NONE parsed",
                      "carried forced>0 - the fast-forward engaged on no movie"):
            blind_log = {
                "are present and NONE parsed":
                    state(SD, GOOD_OPEN, BAD_CLOSE, SESSION1),
                "carried forced>0 - the fast-forward engaged on no movie":
                    state(SD, GOOD_OPEN, NOT_FORCED_CLOSE, SESSION1),
            }[token]
            iii = verdict(criteria_ok(mod, variant(
                "blind-%d.log" % blind.index(token), blind_log))[1],
                "iii forcing-bounded")[1]
            caught = any(b in iii for b in blind)
            live = token in iii and caught
            check("the blind token %r is still emittable, and still caught" % token,
                  live,
                  "" if live else
                  "criterion iii did not emit it, so this element of the "
                  "forbidden list can no longer detect anything: "
                  + (iii or "<none>"))
        # ...and the counterpart, on the log the list exists for: a close line
        # that DID parse and DID carry forced>0, so none of the blind strings
        # can be present. This is the direction the bad-reason case above
        # asserts, and it is checked here over the same two strings so the two
        # cannot drift apart.
        check("...and a parsed, forced close line trips none of them",
              not any(b in verdict(criteria_ok(
                  mod, variant("named-good-close.log",
                               state(SD, GOOD_OPEN, GOOD_CLOSE, SESSION1)))[1],
                  "iii forcing-bounded")[1] for b in blind))

        # 7 - this tool is proven able to fail. Restore the pre-2026-09-27
        # field-strict RE_OPEN in a COPY of the module and require the untouched
        # fixture to go red against it. Without this, "NEGTEST-VALIDATOR-OK" is
        # a string this file can print no matter what the criteria do.
        src = open(VALIDATOR, encoding="utf-8", newline="").read()
        check("the strict RE_OPEN still matches this file's source",
              src.count(TOLERANT_RE_OPEN_MARK) == 1)
        broken = src.replace(TOLERANT_RE_OPEN_MARK, "", 1)
        bpath = os.path.join(tmp, "broken_validator.py")
        with open(bpath, "w", encoding="utf-8", newline="") as f:
            f.write(broken)
        bmod = load_validator(bpath)
        ok, out = criteria_ok(bmod, FIXTURE)
        check("a field-strict validator copy FAILS the control",
              not ok and bmod.RE_OPEN.groups == 10,
              "the control passed against the broken copy, so nothing above is "
              "proving anything" if ok else
              "red on: " + ", ".join(t for t, s, _ in out if s == "FAIL"))

        # The same discipline for the cut-short branch, which the first
        # broken copy does not touch. Deleting the total-skipped arm must send
        # the total-skipped-far case GREEN again - if it stayed red, the case
        # above would be red for some other reason and would not be evidence
        # about total-skipped at all.
        #
        # This is what keeps the tripwire alive. The reason the writer cannot emit
        # means no boot will ever exercise that arm again, so the ONLY thing
        # standing between it and deletion is a case here that goes red if it
        # goes. Neither case is deleted with the latch: the arm is the guard, and
        # these are the teeth.
        arm = 'elif c["reason"] == "total-skipped":'
        check("the total-skipped arm is present in the validator source",
              src.count(arm) == 1)
        bpath2 = os.path.join(tmp, "no_total_skipped_arm.py")
        with open(bpath2, "w", encoding="utf-8", newline="") as f:
            f.write(src.replace(arm, "elif False and c[\"reason\"] == "
                                     "\"total-skipped\":", 1))
        amod = load_validator(bpath2)
        ok, _ = criteria_ok(amod, FIXTURE)
        check("a validator copy with no total-skipped arm still passes the control",
              ok)
        ok, _ = criteria_ok(amod, variant("ts-far.log",
                                          retime_forced(original, "total-skipped", 66)))
        check("and lets the total-skipped-far case through - so that case really "
              "tests that arm", ok,
              "it stayed red without the arm, so the case is red for some other "
              "reason and proves nothing" if not ok else "")

        # The third broken copy, and the one that covers the report-state cases.
        # The criterion-(iv) evidence said the probe was not a per-boot
        # requirement while `bool(probes)` folded it into the verdict anyway, so
        # a healthy boot with Diagnostics=0 went red. Revert exactly that arm in
        # a COPY and require the Diagnostics=0 case to go red against it: if it
        # stayed green, that case would be green for some other reason and would
        # not be evidence about the gate at all.
        iv_verdict = 'all_ok &= verdict("iv probe-fired", probe_ok, probe_detail)'
        iv_blind = 'all_ok &= verdict("iv probe-fired", bool(probes), probe_detail)'
        check("the criterion-iv verdict line is present in the validator source",
              src.count(iv_verdict) == 1,
              "found %d copies" % src.count(iv_verdict))
        bpath3 = os.path.join(tmp, "blind_probe_arm.py")
        with open(bpath3, "w", encoding="utf-8", newline="") as f:
            f.write(src.replace(iv_verdict, iv_blind, 1))
        pmod = load_validator(bpath3)
        ok, _ = criteria_ok(pmod, FIXTURE)
        check("the blind-probe copy still passes the control, so the revert moved "
              "criterion iv and nothing else", ok,
              "" if ok else
              "the control went red against a copy that differs only in the "
              "criterion-iv arm")
        _, pout = criteria_ok(pmod, diag_off)
        iv_s, iv = verdict(pout, "iv probe-fired")
        check("a validator copy that judges the probe UNCONDITIONALLY fails a "
              "Diagnostics=0 boot - so that case really tests the arm",
              iv_s == "FAIL",
              "" if iv_s == "FAIL" else
              "criterion iv still passed against the blind copy, so the "
              "Diagnostics=0 case is green for some other reason: "
              + (iv or "<none>"))
        _, out = criteria_ok(pmod, diag_on)
        iv_s, _ = verdict(out, "iv probe-fired")
        check("...while that copy still fails the Diagnostics=1 boot, as it must",
              iv_s == "FAIL")
        # The fourth broken copy, and the one that guards the INVERSION rather
        # than the branch it replaced. The Enabled=0 arm is the only thing
        # keeping a boot on which the writer installed nothing from being
        # demanded a B5 probe. Remove it in a COPY and require the Enabled=0
        # case to go red while the control and 8f stand: that is the direction
        # 8g alone cannot prove, since a case that is green for the same reason
        # as its mutant is not evidence of anything.
        en_arm = "if enabled == 0:"
        check("the criterion-iv Enabled=0 arm is present in the validator source",
              src.count(en_arm) == 1,
              "found %d copies" % src.count(en_arm))
        bpath4 = os.path.join(tmp, "no_enabled0_arm.py")
        with open(bpath4, "w", encoding="utf-8", newline="") as f:
            f.write(src.replace(en_arm, "if False and enabled == 0:", 1))
        emod = load_validator(bpath4)
        ok, _ = criteria_ok(emod, FIXTURE)
        check("a validator copy with no Enabled=0 arm still passes the control, "
              "so removing that arm moved criterion iv and nothing else", ok,
              "" if ok else
              "the control went red against a copy that differs only in the "
              "criterion-iv Enabled=0 arm")
        iv_s, iv = verdict(criteria_ok(emod, enabled0)[1], "iv probe-fired")
        check("...and sends the Enabled=0 case red, naming the read failure - "
              "so 8g really tests that arm",
              iv_s == "FAIL" and says(iv, "HARNESS READ FAILURE"),
              "" if iv_s == "FAIL" else
              "criterion iv still passed against the copy with no Enabled=0 "
              "arm, so 8g is green for some other reason: " + (iv or "<none>"))
        check("...and 8f still fails it, so the mutation moved the Enabled=0 "
              "arm and not the read-failure arm",
              verdict(criteria_ok(emod, variant("no-cfg-copy.log",
                                                state(GOOD_OPEN, GOOD_CLOSE,
                                                      SESSION1, SD)))[1],
                      "iv probe-fired")[0] == "FAIL")
        # The fifth broken copy, and the teeth for 8h. The `elif not closes:`
        # arm is the only thing keeping a boot that closed no film from being
        # told the B5 walk is not firing. Remove it in a COPY and require 8h to
        # go red while the control and 8e stand: 8e is the direction 8h cannot
        # prove on its own, and between them the two say the walk must fire
        # exactly when a close line exists, and are never claimed to have
        # failed otherwise.
        # "elif not closes:" occurs TWICE in the validator - criterion
        # (iii) has one too - so the arm is anchored on the first words of
        # its own comment. A bare replace(..., 1) would mutate (iii) and
        # leave the arm under test untouched, and the count check below is
        # what catches exactly that.
        cl_arm = ("elif not closes:\n"
                  "        # NO FILM WAS EVER CLOSED")
        check("the criterion-iv closes arm is present in the validator source",
              src.count(cl_arm) == 1,
              "found %d copies" % src.count(cl_arm))
        bpath5 = os.path.join(tmp, "no_closes_arm.py")
        with open(bpath5, "w", encoding="utf-8", newline="") as f:
            f.write(src.replace(cl_arm, "elif False and not closes:\n"
                                    "        # NO FILM WAS EVER CLOSED", 1))
        cmod = load_validator(bpath5)
        ok, _ = criteria_ok(cmod, FIXTURE)
        check("a validator copy with no closes arm still passes the control, so "
              "removing that arm moved criterion iv and nothing else", ok,
              "" if ok else
              "the control went red against a copy that differs only in the "
              "criterion-iv closes arm")
        iv_s, iv = verdict(criteria_ok(cmod, no_close)[1], "iv probe-fired")
        check("...and sends 8h red, naming the walk - so 8h really tests that "
              "arm", iv_s == "FAIL" and says(iv, "the B5 walk is not firing"),
              "" if iv_s == "FAIL" else
              "criterion iv still passed against the copy with no closes arm, so "
              "8h is green for some other reason: " + (iv or "<none>"))
        check("...and 8e still fails it, so the mutation moved the closes arm "
              "and not the walk-not-firing arm",
              verdict(criteria_ok(cmod, diag_on)[1], "iv probe-fired")[0] == "FAIL")

    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    after = hashlib.sha256(open(FIXTURE, "rb").read()).hexdigest()
    check("the real fixture is byte-identical after the run", before == after,
          "%s -> %s" % (before[:12], after[:12]))

    if failures:
        print("NEGTEST-VALIDATOR-FAIL: %d check(s) failed: %s"
              % (len(failures), ", ".join(failures)))
        return 1
    print("NEGTEST-VALIDATOR-OK: the control passes; an unknown field on the "
          "open line, an unknown field on the close line, and an unrecognised "
          "stop reason each turn the criteria red, and an entirely unknown "
          "reason token fails NAMED - UNRECOGNISED, token quoted, and not as a "
          "read failure; a MISSING end=/polls= still "
          "passes so the archived pre-field boots keep being judged; a film left "
          "far short of its own end fails under budget-exhausted AND under "
          "total-skipped while wall-capped and at-last-frame still pass, and "
          "total-skipped near the end still passes; the six REPORT STATES are each "
          "named by their own text - a boot that played no film is told to launch "
          "COLD and is NOT called a harness problem, an open line that is present "
          "but unparseable IS, a readable open with no close line points at "
          "RE_CLOSE, and criterion iv decides itself from the boot's own cfg "
          "line in FIVE states - NOT APPLICABLE and a PASS at Enabled=0, at "
          "Diagnostics=0, and on a boot that closed no film (the probe is "
          "written inside the close handler, so there was nothing to walk), a "
          "FAIL naming the probe at Diagnostics=1 with a film closed, and a "
          "FAIL NAMED as a HARNESS READ FAILURE when no cfg: line can be read "
          "at all, the state that used to print a pass it had not earned - with "
          "RE_CFG_DIAG asserted to read both the older and the current cfg "
          "shape; and FIVE broken copies of the validator - "
          "one field-strict, one with the total-skipped arm removed, one judging "
          "the probe unconditionally, one with the Enabled=0 arm removed, one "
          "with the closes arm removed - each "
          "change a verdict, so these assertions "
          "are able to fail. The real fixture is byte-identical.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
