#!/usr/bin/env python3
"""check_log_contract.py - pin the log WRITER against the log READER.

Why this exists
---------------
WPatch's evidence comes from a log, and the log is written by format strings
compiled into the ASI while it is read by the regular expressions in
tools/analyze_boot.py. Nothing connected the two.

On 2026-09-12 that gap bit for real. A field (`memory=%d`) was added to the
`movie: open` format string, and RE_OPEN in the analyzer is anchored with `$` and
did not know about it. Every `movie: open` line in the next boot would have failed
to parse, the analyzer would have reported "no movie was opened - BinkOpen was
never called through the hook", and G7 would have failed on a boot where the
feature worked perfectly. Worse, the failure mode is a *plausible* message about
the game rather than an error about the tooling, which is the shape of defect this
project keeps paying for.

What it does
------------
1. Reads the format strings out of the BUILT ASI, so the writer side is whatever
   the artifact actually contains rather than what a source file claims.
2. Renders each one into a log line using a value table kept here.
3. Feeds the rendered lines through the analyzer's own parser and asserts the
   fields come back with the values that went in.
4. Asserts the analyzer's verdict logic ACCEPTS a synthetic log built only from
   writer-derived lines, and REJECTS a synthetic log carrying each defect.
5. Pins the build-id guard the same way: a log naming the wrong build must be
   REJECTED under --expect-build-id, the same bytes must be ACCEPTED under the id
   they name, and a log with no `self: build id=` line must be REJECTED. The
   discrimination is shown rather than assumed - the wrong-id log is asserted to
   be accepted by the pre-change analyzer, with no flag, so the new control is not
   passing for an unrelated reason.

If a format string changes shape, step 1 or step 2 fails. If a format string
changes but the analyzer's regex is not updated, step 3 fails. Either way the
build stops instead of the next boot producing unreadable evidence.

usage: python tools/check_log_contract.py [--asi build/WPatch.asi]
Prints LOG-CONTRACT-OK on success.
"""

import argparse
import contextlib
import io
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import analyze_boot  # noqa: E402  (the reader under test)
import validate_w18_boot  # noqa: E402  (the SECOND reader - see the pin below)


# --------------------------------------------------------------- printf
def sprintf(fmt, vals):
    """Render `fmt` with `vals`, mirroring the conversions wp_format supports.

    wp_format handles %s %S %d %i %u %x %X %p %llu %lld %% and emits nothing else.
    Anything outside that set is an error here rather than a silent passthrough,
    because an unhandled conversion would produce a line the writer cannot emit
    and the test would then be measuring itself.
    """
    out = []
    it = iter(vals)
    i = 0
    while i < len(fmt):
        c = fmt[i]
        if c != "%":
            out.append(c)
            i += 1
            continue
        i += 1
        if fmt[i] == "%":
            out.append("%")
            i += 1
            continue
        # A zero-padded width, as in %08x. wp_format accepts it and this renderer
        # did not, so the fixture could not reproduce a padded build id - which is
        # why the writer/reader drift below was reported as an unsupported
        # conversion rather than as the mismatch it actually was.
        width = ""
        while i < len(fmt) and (fmt[i].isdigit() or fmt[i] == "0"):
            width += fmt[i]
            i += 1
        while i < len(fmt) and fmt[i] == "l":
            i += 1
        conv = fmt[i]
        i += 1
        try:
            v = next(it)
        except StopIteration:
            raise AssertionError("format string wants more values than supplied: %r" % fmt)
        if conv == "s":
            out.append(str(v))
        elif conv == "S":
            # wp_format's %S quotes and escapes. The names used here are plain, so
            # quoting is the whole of it.
            out.append('"%s"' % str(v))
        elif conv in "diu":
            out.append(str(v))
        elif conv in "xX":
            out.append(format(int(v), "x").zfill(int(width or "0")))
        elif conv == "p":
            out.append("0x%016x" % int(v))
        else:
            raise AssertionError("unsupported conversion %%%s in %r" % (conv, fmt))
    leftover = list(it)
    if leftover:
        raise AssertionError("more values supplied than conversions in %r: %r" % (fmt, leftover))
    return "".join(out)


# ------------------------------------------------------- writer's strings
# Each case: (a distinctive prefix of the format string, values for its
# conversions). The prefix is matched against the strings actually present in the
# built ASI, so the format string - not this table - is the source of truth for
# the line's shape.
OPEN_NAME = "UI/Assets/movies/general/WWE_Signature_open.bk2"
CLOSE_NAME = "UI/Assets/movies/general/WWE_Signature_open.bk2"
SLOT_NAME = "UI/Assets/movies/general/WWE_Signature_open.bk2"
# The second movie: memory-backed, opened at t=18593ms, matched, and still open when the
# process exited. It is the movie the at-exit slot dump names, and the one the burst
# coverage report is about.
TAIL_NAME = "KB2j.....-."
# A movie that is opened twice in one session. Realistic rather than contrived: the plugin
# matches any movie opened inside IntroWindowSeconds, so a menu background video opened at
# t=12s and re-opened at t=95s gets the in-window budget the first time and the out-of-window
# one the second. An audit used this shape to produce a false "NOT bounded" verdict.
REOPEN_NAME = "UI/Assets/movies/general/menu_loop.bk2"

# ------------------------------------------------------- the length-rule band
# WP_MOVIE_MIN_SKIP_FRAMES decides - with no configured name list - whether a film
# matches, and the controls further down are all stated in terms of that decision. The
# number is deliberately NOT written here: analyze_boot reads it out of src/hooks.cpp
# (its own _read_threshold, which raises rather than defaulting), and a second literal
# in this file would be a copy of a constant that has already been moved once in the
# wrong direction - past the intro - which is exactly how a control below came to be
# asserting a band no archived boot lands in.
LENGTH_RULE_MIN = analyze_boot.LENGTH_RULE_MIN_FRAMES

# The two edges of that band, as MEASURED clip lengths, read off the close lines of all
# 24 archived boots:
#     41 47 48 103 106 151 154 161 162 181 220 228 234 240 241 243 247 249 250 253
#     255 266 269 270 272 296 299 300 | 451 | 832 | 3373
# The threshold is only correct if it falls between the two long films, and the width of
# that gap is the entire safety margin. 451 is KB2j.UZ - unnamed, memory-opened, ~15 s,
# the LONGEST clip that must keep playing. 832 is WWE_Signature_open.bk2, the intro, the
# SHORTEST clip that must be matched and fast-forwarded. 3373 is the menu background,
# matched for the same reason as the intro and so not an edge. Everything at 300 and
# below is a titantron sting, a nameplate, a locator, the load screen or an entrance
# cutscene, and none of it may be claimed.
#
# The two edges are named separately because the controls that use them assert OPPOSITE
# verdicts on films either side of one number, and a future move of the constant slides
# that number without touching a single line of this file. EXCLUDE_TIER_MAX rather than a
# rounder number below it: 451 is the real film sitting nearest the edge, so it is the
# control that breaks first, and first with a real clip in it.
EXCLUDE_TIER_MAX = 451
EXCLUDE_TIER_MID = 300     # the top of the 300-and-below tier - stings, nameplates, locators
INCLUDE_TIER_MIN = 832     # the intro

# In a control, `end` is a position in the measured distribution chosen to make the
# expected verdict unambiguous - it is not a reproduction of the named asset's real
# length, and where the two disagree this comment is the authority. That is a change
# from the clean fixture, whose `end` values ARE measurements; the two are held to
# different standards on purpose, because a control has to be readable as a claim about
# the DECISION and re-measuring a control to keep it green is how a control stops
# testing anything.

# Build ids for the build-id controls. CLEAN_BUILD_ID is what the clean log carries
# (see CLEAN_CASES); OTHER_BUILD_ID is the superseded artifact's id from the gate
# ledger, so the "wrong id" control is a real pair of builds rather than an
# arbitrary number, and the expectation it is checked against is the same literal
# a gate would use.
# The id the clean fixture names, read from the build that is actually on disk.
# Typed in, it outlives its own build: this one named a build three revisions old
# while the receipt said another, and nothing caught it because the fixture renders
# its own `self:` line from the same constant and the assertion reads it straight
# back. Self-consistent is not the same as true - a "clean boot" fixture claiming to
# be a build that no longer exists is a small lie that teaches the wrong thing.
CLEAN_BUILD_ID = int(re.search(r"buildid=0x([0-9a-fA-F]+)",
                               open("build/build-receipt.txt", encoding="utf-8",
                                    errors="replace").read()).group(1), 16)
OTHER_BUILD_ID = 0xAF06CBD3

# The values below model the SHIPPED build, and the frame budget is part of that. They
# were pinned at 20000 for as long as the budget was 20000, and that is how this file came
# to hold a fixture whose open line said budget=20000 while its slot and close lines said
# 3600 - two different builds in one log. Nothing caught it, because the checks reading the
# close line and the checks reading the slot dump were looking at different halves of the
# same fixture. The budget is 3600 again (see GATES.md R6), so every budget here is 3600.
# A fixture that disagrees with the shipped build is the deploy-drift defect wearing
# different clothes.
#
# The close and slot lines now also carry `frame`, `end` and `stall`: the movie's own
# frame counter and the frame the library treats as the end of the film, both read out of
# the Bink object, plus the number of consecutive advances that found the counter standing
# still. They are here because they are the only fields on either line that the plugin's
# budget cannot manufacture. `end` is what makes the difference decidable - without it a
# close that ended at the film's own end and one the budget cut short are the same line,
# which is why the 05:15 boot's frozen picture had to be explained by hand. `stall` is the
# backstop for a counter that stops rather than wraps, and which of the two it does was not
# established; it is reported, never scored.
#
# The close line's suffix is the STOP REASON, and it is one of four strings, not the
# single ` budget-exhausted` it used to be: empty (never forced), ` at-last-frame` (the film
# genuinely ended, or the counter stopped moving short of it), ` budget-exhausted` (the
# plugin's own bound), ` wall-capped` (the 30 s safety net had to fire). They mean very
# different things and used to be indistinguishable, which is why the writer names them -
# src/hooks.cpp wp_movie_stop_reason. The expected reason for the clean fixture below is
# `at-last-frame`, because that is the outcome the shipped hook is designed to produce; the
# budget-exhausted shape is carried by the slot line beside it, so both are in one log.
CLEAN_CASES = [
    ("WPatch %s", ["0.2.0"]),
    # 0x%08x, matching src/main.cpp. This fixture re-declares the writer's format
    # strings instead of importing them, so the two can drift - and they did: the
    # writer was fixed to pad the build id and this copy still rendered it unpadded.
    # It stayed invisible through every build whose id began with a non-zero
    # nibble, then CLEAN_BUILD_ID became 0x04ac8413 and the gate reported the log
    # disagreeing with itself. Padded here to match, not to satisfy the
    # comparison below.
    ("self: build id=0x%08x checksum=0x%x image_size=0x%x", [CLEAN_BUILD_ID, 0, 0x13000]),
    ("seh: exception handler resolved: %s", ["yes"]),
    # The pass count is NOT a literal, and that is deliberate. It used to be 131, and the
    # gate ledger recorded the wart: analyze_boot.py prints this fixture's selftest line
    # verbatim, so 131 read as a statement about this project's suite while the real count
    # was 112 and is now 127. "A plausible wrong number in gate output" is named in the
    # ledger as this project's recurring failure mode, and a fixture that disagrees with
    # the artifact it models is the deploy-drift defect wearing different clothes. The
    # value is therefore read out of the run the build itself just did - see
    # read_selftest_count() - and `None` is the hole clean_cases() fills.
    ("selftest: done - %d passed, %d failed", None),
    # SkipMovieNames=0 is the deployed reality and it is load-bearing: with no
    # count, the reader cannot tell a length-driven match from a list-driven one
    # and the length-rule check degrades to a report. A fixture that omitted it
    # would be testing the cautious path.
    ("cfg: Enabled=%d SkipIntroMovies=%d IntroWindowSeconds=%d SkipMovieNames=%d "
     "Diagnostics=%d ConfigVersion=%d", [1, 1, 90, 0, 0, 1]),
    ("hook: %s installed slot=0x%x real=%p -> %p (%s!%s)",
     ["BinkOpen", 0x297E298, 0x7FFEEF996C00, 0x7FFF00EC3E40, "bink2w64.dll", "BinkOpen"]),
    ("status: %s = %s %s", ["exception barrier", "installed", "__C_specific_handler resolved"]),
    ("status: %s = %s %s", ["movie fast-forward", "installed", "5/5 hooks"]),
    ("movie: open #%u name=%S flags=0x%x memory=%d binary=%d handle=%p matched=%d "
     "window=%d end=%u budget=%u t=%ums",
     [1, OPEN_NAME, 0x100400, 0, 0, 0x4AD005000, 1, 1, 2001, 3600, 12437]),
    # The shape the shipped build is DESIGNED to produce, and the reason the close line grew
    # three fields. The hook now stops forcing where bink2w64.dll's own BinkShouldSkip stops
    # skipping - within WP_SKIP_END_MARGIN frames of `end` - so the game's catch-up loop exits
    # on the library's own zero and the movie ends because the FILM ended, with `forced` well
    # short of `budget`. Before those fields existed, this line and one cut short by the budget
    # were identical, and the 05:15 boot's frozen picture had to be explained by hand.
    #
    # `frame + margin == end` and `stall == 0` are what that looks like: the counter arrived at
    # the end rather than standing still, so the stall backstop never had to fire. The three
    # values are consistent with each other on purpose - a fixture whose counters disagreed
    # with its own stop reason would be modelling two different runs, which is the defect the
    # budget field was already caught by.
    ("movie: close name=%S advances=%u waits=%u skips=%u forced=%u "
     "polls=%u dur=%ums frame=%u end=%u stall=%u%s",
     [CLOSE_NAME, 1999, 24, 1999, 1998, 1998, 7210, 2000, 2001, 0, " at-last-frame"]),
    # The memory-backed open, with both of its independent readings set the same
    # way. The real boot logged exactly this shape: bit 26 set, and a first argument
    # that is the Bink file image rather than a path.
    ("movie: open #%u name=%S flags=0x%x memory=%d binary=%d handle=%p matched=%d "
     "window=%d end=%u budget=%u t=%ums",
     [2, "KB2j.....-.", 0x4100400, 1, 1, 0x4AD005000, 1, 1, 4000, 3600, 21000]),
    # The order from here down is the writer's, and it is load-bearing rather than
    # cosmetic. main.cpp writes the shutdown line and THEN dumps the movie table, so a
    # slot line that follows the shutdown line is the only one that says anything about
    # how the run ended - the same dump is also taken mid-session after the 180s monitor
    # window. A fixture that put the dump first would make every slot here look
    # mid-session and silently disable the check that catches a movie left
    # mid-fast-forward, which is the defect this whole file exists to keep visible.
    ("shutdown: %u deliberate selftest probe fault(s) excluded; hook faults seen this "
     "session: %u", [1, 0]),
    # The second movie, still open when the process exited, and the OTHER shape: its bound
    # is spent with frames left over (`frame` 3600 of `end` 4000), so its rush was cut short
    # by the budget rather than by the film. Keeping both shapes in one fixture is what shows
    # the reader distinguishes them, and it is a realistic pair - a memory-backed movie whose
    # header is parsed late is exactly where the end frame could be unavailable.
    ("slot[%u] name=%S advances=%u waits=%u skips=%u forced=%u/%u matched=%d "
     "window=%d closed=%d frame=%u end=%u stall=%u",
     # The movie that is STILL OPEN at exit, which is movie #2 and not the one that closed.
     # This line named the Signature movie - a movie the fixture had already closed with
     # forced=1150 - so the fixture said one movie was fast-forwarded 3600 times at exit and
     # simultaneously that the same movie had been closed at 1150, and neither number could be
     # attributed to anything. Naming the movie that is actually still open is what makes the
     # burst coverage report below able to see it: the report looks for a matched movie left
     # open with forced advances and no timed runs, and under the old name it was looking at a
     # movie that HAD timed runs. A fixture whose incoherence hides the defect it exists to
     # exercise is worse than no fixture - see R8.
     [0, TAIL_NAME, 3601, 200, 3601, 3600, 3600, 1, 1, 0, 3600, 4000, 0]),
    ("slots (live table): %u open, %u matched, %u advances, %u forced (budget %u per movie)",
     [1, 1, 3601, 3600, 3600]),
    ("session: %u movie(s) opened, %u fast-forwarded, %u advances, %u forced advances, "
     "%u not matched", [2, 2, 5600, 5598, 0]),
]

# The burst-timing lines. GENERATED rather than written out, because the fixture has to
# satisfy two constraints at once and hand-writing eighteen lines is how a fixture drifts:
# the runs must sum to the close line's `forced` (1998), and their times must chain so that
# the first run's own three numbers imply exactly the open line's t=12437. Both are asserted
# in main(), so a generator that got either wrong fails here rather than being read as a
# boot's measurement.
#
# A run is at most WP_SKIP_PER_TICK advances, so 1998 frames is thirty-one full runs and one
# of 14 - the shape a real movie produces, and the reason this cannot be three fat lines.
# The gap is the same for every run only because the fixture is synthetic; the numbers the
# instrument actually reports are whatever the game did.
BURST_TOTAL_FRAMES = 1998
BURST_RUN_MAX = 64
BURST_FULL_DUR_MS = 200      # 64 decodes
BURST_MS_PER_FRAME = 3       # a short run decodes proportionally less
BURST_GAP_MS = 30
BURST_POLLS = 12
BURST_OPEN_T = 12437         # the open line's t, which the first run must imply
BURST_FORMAT = ("burst #%u open=%u name=%S frames=%u dur=%ums since=%ums polls=%u t=%ums")

# The second movie's runs, for the fixture that has to show a FULLY COVERED log. Movie #2 is
# opened at t=18593 and is still open when the process exits, but that does not stop its runs
# from being logged: a run line is written when the RUN ends, not when the movie does, and the
# game's catch-up loop returns to the pump between runs. A movie that is never closed can
# therefore have dozens of them, which is exactly what the 06:15 boot's movie #2 would have
# produced had the instrument existed. Its runs must chain from ITS OWN open time, because the
# first-run identity is per open and the reader checks it against open #2's `t=`.
BURST2_TOTAL_FRAMES = 3600
BURST2_OPEN_T = 21000
BURST2_NAME = "KB2j.....-."


def burst_cases_for(open_n, name, total_frames, open_t):
    """Runs for one open, chained so the first implies `open_t` and the runs sum to `total_frames`."""
    cases = []
    remaining, t, index = total_frames, open_t, 0
    while remaining > 0:
        index += 1
        frames = min(BURST_RUN_MAX, remaining)
        remaining -= frames
        dur = BURST_FULL_DUR_MS - (BURST_RUN_MAX - frames) * BURST_MS_PER_FRAME
        t += BURST_GAP_MS + dur
        cases.append((BURST_FORMAT,
                      [index, open_n, name, frames, dur, BURST_GAP_MS, BURST_POLLS, t]))
    return cases


def burst_cases():
    """The burst lines for open #1 of the clean fixture, chained and summing to `forced`."""
    return burst_cases_for(1, OPEN_NAME, BURST_TOTAL_FRAMES, BURST_OPEN_T)


def burst_cases_two_movies():
    """Open #1's runs and open #2's runs, for the fixture that must exercise full coverage.

    Order matters the way the writer's does: a run line is emitted where the run ENDED, and
    movie #2 is opened after movie #1 has closed, so all of #2's runs follow #2's open line.
    """
    return burst_cases() + burst_cases_for(2, BURST2_NAME, BURST2_TOTAL_FRAMES, BURST2_OPEN_T)


# Defect-shaped lines, used to prove the verdict logic can still see them.
DEFECT_CASES = [    ("hook: %s FAILED - %s!%s not resolvable at rva 0x%x",
     ["BinkWait", "bink2w64", "BinkWait", 0x297E278]),
    ("status: %s = %s %s", ["movie fast-forward", "FAILED", "partial hook set"]),
    ("movie: open FAILED name=%S flags=0x%x memory=%d binary=%d t=%ums",
     ["bad.bik", 0x100400, 0, 0, 900]),
    # The first of the two halves of the memory= cross-check, and the half that was
    # already here: the line reports memory=1 while the flags word it prints has bit
    # 26 CLEAR. The hook derives `memory` from that same `flags`, so the two cannot
    # both be right - this is what a bit-26 test reading a different bit looks like
    # from the outside, and the reader has to keep the fields distinct enough to see it.
    ("movie: open #%u name=%S flags=0x%x memory=%d binary=%d handle=%p matched=%d "
     "window=%d end=%u budget=%u t=%ums",
     [9, "contradiction.bk2", 0x100400, 1, 0, 0x6AD005000, 1, 1, 3600, 20000, 30000]),
    # The other half, added 2026-09-27: bit 26 clear (so the game passed a NAME) and
    # the bytes at that pointer are not printable. An asset path is ASCII, so this is
    # a contradiction the game-owned bytes can prove on their own - the reading that
    # survives the rewrite of the check, and the one with the teeth.
    #
    # It is a separate line from the case above on purpose. The check used to be a
    # single `memory == binary` equality, so one contradiction covered it; the
    # equality was false (5 healthy opens carry memory=1 with binary=0, all of them
    # `KB2j` Bink headers whose first bytes happened to be printable) and the check is
    # now two one-directional clauses with different inputs, so each needs its own
    # injected defect or one of them is untested.
    ("movie: open #%u name=%S flags=0x%x memory=%d binary=%d handle=%p matched=%d "
     "window=%d end=%u budget=%u t=%ums",
     [10, "KB2j....-.", 0x100400, 0, 1, 0x6AD005100, 0, 1, 240, 3600, 31000]),
    # A runaway slot: every counter pinned at its ceiling so no bound can be read as
    # having stopped it, and a `stall` that says the counter stood still while `forced`
    # ran past every budget - the two signals disagreeing is the shape the reader has to
    # keep visible rather than resolve.
    ("slot[%u] name=%S advances=%u waits=%u skips=%u forced=%u/%u matched=%d "
     "window=%d closed=%d frame=%u end=%u stall=%u",
     [0, "runaway.bk2", 999999, 1, 999999, 999999, 20000, 1, 1, 0, 3600, 3600, 999999]),
    ("FAULT: a hook body raised an exception (first at %s:%d)",
     ["src/hooks.cpp", 188]),
]


# ------------------------------------------------------------ derived values
def read_selftest_count(path):
    """The pass/fail pair the build's own selftest run reported.

    Read out of testrun/WPatch.testhost.log, which build.sh writes, rather than hardcoded.
    Returns None when the file is absent or carries no summary line; the caller turns that
    into a hard failure rather than a default, because a silent fallback is precisely how
    the fixture came to hold a number the project never had.
    """
    if not os.path.exists(path):
        return None
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        text = fh.read()
    m = re.search(r"^selftest: done - (\d+) passed, (\d+) failed\s*$", text, re.M)
    if not m:
        return None
    return (int(m.group(1)), int(m.group(2)))


def clean_cases(selftest):
    """CLEAN_CASES with its one derived value filled in, and the burst lines inserted.

    A case whose value table is None is asking for the value rather than stating it, and
    there is exactly one such case today. Keeping the hole in the table - instead of
    computing the whole line separately - means the line is still rendered from the ASI's
    own format string like every other, so it cannot drift out of the writer's shape.

    The burst lines go in where the writer puts them: after the movie is opened and before
    its close line. Position matters here for the same reason it does everywhere else in this
    file - the reader tags a slot line by whether a `shutdown:` line has already been seen -
    so a fixture that moved them would be modelling a writer that does not exist.
    """
    cases = [(prefix, list(selftest) if vals is None else vals)
             for prefix, vals in CLEAN_CASES]
    cut = next(i for i, (prefix, _) in enumerate(cases)
               if prefix.startswith("movie: close"))
    return cases[:cut] + burst_cases() + cases[cut:]


def extract_strings(path):
    data = open(path, "rb").read()
    return [m.group().decode("ascii") for m in re.finditer(rb"[\x20-\x7e]{6,}", data)]


def find_format(pool, prefix):
    """Return the format string in `pool` that starts with `prefix`.

    An exact-prefix match is required rather than a substring search: a format
    string that merely contains the prefix could be a different line entirely, and
    accepting it would make this check pass while measuring the wrong thing.
    """
    hits = [s for s in pool if s.startswith(prefix)]
    if not hits:
        return None
    # Longest wins: a prefix can also match a longer string that begins the same.
    return max(hits, key=len)


def build_lines(pool, cases, problems, label):
    lines = []
    for prefix, vals in cases:
        fmt = find_format(pool, prefix)
        if fmt is None:
            problems.append(
                "%s: the built ASI has no format string starting with %r - the writer "
                "changed shape and this checker's table is stale" % (label, prefix[:60]))
            continue
        try:
            lines.append(sprintf(fmt, vals))
        except AssertionError as exc:
            problems.append("%s: %s" % (label, exc))
    return lines


def write_log(path, lines):
    """`lines` may contain None where a render failed. problems already says which.

    A failed render used to reach the writer as a None and kill the process there,
    so the label render() had already recorded never printed and the traceback named
    a list comprehension instead of the control. Dropping the holes keeps the
    recorded reason as the thing the gate reports.
    """
    lines = [ln for ln in lines if ln is not None]
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\r\n") as fh:
        for line in lines:
            fh.write(line + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--asi", default=os.path.join(HERE, "..", "build", "WPatch.asi"))
    args = ap.parse_args()

    if not os.path.exists(args.asi):
        print("LOG-CONTRACT-FAILED: no ASI at %s - build it first" % args.asi)
        return 1

    pool = extract_strings(args.asi)
    problems = []

    # The fixture's selftest line is derived from the build's own run, so the number
    # analyze_boot.py prints for it is this project's real one. Missing log is a failure
    # rather than a skip: silently falling back to a literal is how 131 got there.
    selftest = read_selftest_count(
        os.path.join(HERE, "..", "testrun", "WPatch.testhost.log"))
    if selftest is None:
        print("LOG-CONTRACT-FAILED: testrun/WPatch.testhost.log has no "
              "'selftest: done - N passed, M failed' line - the clean fixture's selftest "
              "count is read from the build's own run, so run build.sh first")
        return 1

    clean = build_lines(pool, clean_cases(selftest), problems, "clean")
    defects = build_lines(pool, DEFECT_CASES, problems, "defect")
    if problems:
        for p in problems:
            print("  FAIL: %s" % p)
        print("LOG-CONTRACT-FAILED")
        return 1

    # --- step 1: the reader recovers what the writer put in.
    clean_path = os.path.join(HERE, "..", "analysis", "fixtures", "log-contract-clean.log")
    write_log(clean_path, clean)
    b = analyze_boot.parse(clean_path)

    def want(cond, msg):
        if not cond:
            problems.append(msg)

    # The SECOND reader, which nothing connected to the writer until 2026-09-27.
    #
    # tools/analyze_boot.py is not the only tool that reads these lines.
    # tools/validate_w18_boot.py keeps its own RE_OPEN and RE_CLOSE, and the two
    # copies drifted apart: the writer gained `end=` on the open line at 16:56 on
    # 2026-09-27 and `polls=` on the close line at 00:39 that morning, the
    # analyzer's regexes were hardened for both, and the validator's were not.
    # The result was a boot whose log contained three `matched=1` opens and two
    # `forced=64` closes being reported by the validator as "no movie was
    # matched" and "the fast-forward never engaged" - with supporting text that
    # sent the reader to an INI that was correct. Four consecutive boots were
    # judged that way before it was found.
    #
    # The checks below are the fix for the CAUSE rather than the instance: the
    # lines rendered here come out of the built ASI's own format strings, so this
    # is the writer and the validator's regexes meeting directly, and a field
    # added to either format string without the other being told fails here. The
    # analyzer needed a contract checker for exactly this reason after
    # `memory=%d` bit on 2026-09-12; the validator was never brought under one.
    _lines = clean_path and open(clean_path, encoding="utf-8",
                                errors="replace").read().splitlines()
    _opens = [l for l in _lines if l.startswith("movie: open ")]
    _closes = [l for l in _lines if l.startswith("movie: close ")]
    _v_open = [l for l in _opens if not validate_w18_boot.RE_OPEN.match(l)]
    _v_close = [l for l in _closes if not validate_w18_boot.RE_CLOSE.match(l)]
    want(not _v_open,
         "the writer's own `movie: open` format string is NOT readable by "
         "RE_OPEN in tools/validate_w18_boot.py: %d of %d line(s) fail to match, "
         "first: %s. The writer and that regex have drifted apart; the validator "
         "would report 'no movie was matched' on a healthy boot. Add the new "
         "field as a NON-CAPTURING optional group - judge() reads groups 1..10 "
         "positionally - and mirror the tolerance analyze_boot.py already has."
         % (len(_v_open), len(_opens), _v_open[0] if _v_open else ""))
    want(not _v_close,
         "the writer's own `movie: close` format string is NOT readable by "
         "RE_CLOSE in tools/validate_w18_boot.py: %d of %d line(s) fail to match, "
         "first: %s. Same drift, same fix; the stop-reason tail must also accept a "
         "reason the writer has started emitting."
         % (len(_v_close), len(_closes), _v_close[0] if _v_close else ""))
    # The group count is the assertion that makes the tolerance above safe.
    # judge() reads m.group(1)..(10) positionally, so a CAPTURING group added for
    # a new field would shift every later index and the criteria would read the
    # wrong number with no exception raised anywhere. Ten is not a style
    # preference; it is the contract those positional reads rest on.
    want(validate_w18_boot.RE_OPEN.groups == 10,
         "RE_OPEN in tools/validate_w18_boot.py has %d capturing groups, expected 10; "
         "judge() reads them positionally, so a new CAPTURING group silently "
         "reassigns every field after it" % validate_w18_boot.RE_OPEN.groups)
    want(validate_w18_boot.RE_CLOSE.groups == 10,
         "RE_CLOSE in tools/validate_w18_boot.py has %d capturing groups, expected 10; "
         "judge() reads them positionally, so a new CAPTURING group silently "
         "reassigns every field after it" % validate_w18_boot.RE_CLOSE.groups)
    if not problems:
        print("  writer<->validator: %d open and %d close line(s) rendered from "
              "the ASI's own format strings all parse under "
              "validate_w18_boot.RE_OPEN/RE_CLOSE, 10 groups each"
              % (len(_opens), len(_closes)))

    want(len(b.opens) == 2, "expected 2 parsed open lines, got %d" % len(b.opens))
    if len(b.opens) == 2:
        o = b.opens[0]
        want(o["name"] == OPEN_NAME, "open name round-trip: %r" % o["name"])
        want(o["n"] == 1, "open index round-trip: %r" % o["n"])
        want(o["flags"] == 0x100400, "open flags round-trip: %r" % hex(o["flags"]))
        want(o["memory"] == 0, "open memory round-trip: %r" % o["memory"])
        want(o["binary"] == 0, "open binary round-trip: %r" % o["binary"])
        want(o["matched"] == 1, "open matched round-trip: %r" % o["matched"])
        want(o["window"] == 1, "open window round-trip: %r" % o["window"])
        want(o["budget"] == 3600, "open budget round-trip: %r" % o["budget"])
        want(o["t"] == 12437, "open t round-trip: %r" % o["t"])

        # The memory-backed open: both readings of the first argument must survive
        # the round trip. `binary` is the game-owned byte evidence the
        # memory=0-with-non-printable-bytes clause is proved by, and a reader that
        # collapsed or swapped the two would destroy the only cross-check there is.
        # (It must NOT be read as "memory == binary": the check is one-directional,
        # and 5 healthy opens in analysis/boots/ carry memory=1 with binary=0.)
        o2 = b.opens[1]
        want(o2["memory"] == 1, "memory-backed open memory round-trip: %r" % o2["memory"])
        want(o2["binary"] == 1, "memory-backed open binary round-trip: %r" % o2["binary"])
        want(o2["flags"] == 0x4100400, "memory-backed open flags round-trip: %r" % hex(o2["flags"]))

    want(len(b.closes) == 1, "expected 1 parsed close line, got %d" % len(b.closes))
    if b.closes:
        c = b.closes[0]
        want(c["name"] == CLOSE_NAME, "close name round-trip: %r" % c["name"])
        want(c["advances"] == 1999, "close advances round-trip: %r" % c["advances"])
        want(c["waits"] == 24, "close waits round-trip: %r" % c["waits"])
        want(c["skips"] == 1999, "close skips round-trip: %r" % c["skips"])
        want(c["forced"] == 1998, "close forced round-trip: %r" % c["forced"])
        want(c["dur"] == 7210, "close dur round-trip: %r" % c["dur"])
        # The stop reason and the counters beside it must survive together, and they must
        # agree. `at-last-frame` with `forced` short of the budget is the shape the shipped
        # build is designed to produce; `exhausted` is False here and that is the assertion -
        # a reader that read every close as a spent budget would still pass every other check
        # in this file, and would then report the film's own end as the plugin's bound.
        want(c["stop"] == "at-last-frame", "close stop round-trip: %r" % c["stop"])
        want(c["exhausted"] is False,
             "a close that stopped at the film's own end was read as a spent budget: %r"
             % c["exhausted"])
        # The three fields the whole shape change exists for, and the derived decision the
        # report prints. `movie_reached_end` is the reader's copy of the library's rule, so a
        # reader that disagreed with the writer about where the film ends would show up here
        # rather than as a wrong line in a boot report.
        want(c["frame"] == 2000, "close frame round-trip: %r" % c["frame"])
        want(c["end"] == 2001, "close end round-trip: %r" % c["end"])
        want(c["stall"] == 0, "close stall round-trip: %r" % c["stall"])
        want(analyze_boot.movie_reached_end(c),
             "the reader does not recognise a close line that stopped at the film's own end: "
             "frame=%r end=%r margin=%r"
             % (c["frame"], c["end"], analyze_boot.END_MARGIN))

    want(len(b.slots) == 1, "expected 1 parsed slot line, got %d" % len(b.slots))
    if b.slots:
        s = b.slots[0]
        want(s["forced"] == 3600 and s["budget"] == 3600,
             "slot forced/budget round-trip: %r/%r" % (s["forced"], s["budget"]))
        want(s["closed"] == 0, "slot closed round-trip: %r" % s["closed"])
        # A slot line is the only place the movie's frame counters appear for a movie the
        # session ended inside, since that movie never produced a close line to carry them.
        # This slot is the OTHER shape from the close line above - a bound spent with frames
        # left over - so the reader has both in hand at once and must not merge them.
        want(s["frame"] == 3600, "slot frame round-trip: %r" % s["frame"])
        want(s["end"] == 4000, "slot end round-trip: %r" % s["end"])
        want(s["stall"] == 0, "slot stall round-trip: %r" % s["stall"])
        want(not analyze_boot.movie_reached_end(s),
             "the reader read a bound spent with frames left over as the film's own end: "
             "frame=%r end=%r" % (s["frame"], s["end"]))
        # The positional claim the at-exit check rests on. If the reader ever stops
        # noticing that this line came after the shutdown line, every movie left open
        # mid-fast-forward becomes invisible and G8 passes vacuously again.
        want(s["at_exit"] is True,
             "the slot line was not recognised as written after the shutdown line - "
             "at_exit=%r" % s["at_exit"])

    want(b.session is not None, "the session totals line was not recognised")
    if b.session:
        want(b.session["opens"] == 2, "session opens round-trip: %r" % b.session["opens"])
        want(b.session["matched"] == 2, "session matched round-trip: %r" % b.session["matched"])
        want(b.session["forced"] == 5598, "session forced round-trip: %r" % b.session["forced"])
        # Directional, and the direction is the one check() enforces: the run total covers
        # every movie of the session while the live table covers only what the table still
        # holds, so the fixture has to keep the run total the larger one or the control
        # would be rejected by a cross-check instead of by the thing it tests.
        want(b.session["advances"] >= b.live["advances"] if b.live else True,
             "session advances round-trip: %r" % b.session["advances"])
    want(b.live is not None, "the live-table summary line was not recognised")
    if b.live:
        want(b.live["open"] == 1, "live-table open round-trip: %r" % b.live["open"])
        want(b.live["budget"] == 3600, "live-table budget round-trip: %r" % b.live["budget"])
        want(b.live["at_exit"] is True,
             "the live-table line was not recognised as written after the shutdown line")

    want(len(b.hooks) == 1, "expected 1 parsed hook line, got %d" % len(b.hooks))
    want(b.hooks.get("BinkOpen") == 0x297E298, "hook slot round-trip: %r" % b.hooks)
    want(b.cfg is not None and b.cfg["window"] == 90, "cfg round-trip: %r" % b.cfg)
    # The name-list count decides whether a match decision can be CHECKED or only
    # reported, so a reader that dropped this group would not look broken - it would
    # look cautious, on every boot, forever.
    want(b.cfg is not None and b.cfg.get("names") == 0,
         "cfg names round-trip: %r - without it the length-rule check can only report"
         % (b.cfg or {}).get("names"))
    # Compared as INTS, not as strings. This assertion used to demand the literal
    # "%08x" of the expected id, which made it a test of zero-padding as well as
    # of identity - so it reported a build disagreeing with itself whenever the
    # id's leading nibble was 0 and the writer rendered it unpadded. Identity is
    # the question being asked here; padding is a separate property, and
    # check_build_id below already compares numerically for exactly this reason.
    # Padding is still asserted, but where it belongs: build.sh writes the receipt
    # as "0x%08x" and src/main.cpp now matches it, and a mismatch between those
    # two is what G23's artifact pin would surface.
    want(b.build_id is not None
         and int(b.build_id, 16) == CLEAN_BUILD_ID,
         "build id round-trip: %r (expected 0x%x)" % (b.build_id, CLEAN_BUILD_ID))
    want(b.version == "0.2.0", "banner round-trip: %r" % b.version)
    want(b.seh_ok is True, "seh round-trip: %r" % b.seh_ok)
    # Wave 22: the `splash skip` status row is no longer written, so the clean log
    # carries two status rows and the reader must still read BOTH of them. This is
    # a count, not a membership test, on purpose: a reader that quietly stopped
    # matching `status:` rows altogether would still satisfy a membership test.
    want(len(b.status) == 2, "expected 2 parsed status lines, got %d" % len(b.status))
    want(sorted(b.status) == ["exception barrier", "movie fast-forward"],
         "the parsed status rows are not the two the writer emits: %r" % sorted(b.status))
    want(b.shutdown is True, "shutdown line was not recognised")
    want(b.selftest == selftest, "selftest round-trip: %r (the build reported %r)"
         % (b.selftest, selftest))

    # The burst-timing lines. Every field is asserted individually, because a reader that
    # transposed two of them would still produce a plausible split - and the split is the one
    # thing in this log whose whole purpose is to be quoted as a measurement.
    want(len(b.bursts) == len(burst_cases()),
         "expected %d parsed burst line(s), got %d" % (len(burst_cases()), len(b.bursts)))
    if b.bursts:
        x = b.bursts[0]
        want(x["index"] == 1, "burst index round-trip: %r" % x["index"])
        want(x["open"] == 1, "burst open round-trip: %r" % x["open"])
        want(x["name"] == OPEN_NAME, "burst name round-trip: %r" % x["name"])
        want(x["frames"] == BURST_RUN_MAX, "burst frames round-trip: %r" % x["frames"])
        want(x["dur"] == BURST_FULL_DUR_MS, "burst dur round-trip: %r" % x["dur"])
        want(x["since"] == BURST_GAP_MS, "burst since round-trip: %r" % x["since"])
        want(x["polls"] == BURST_POLLS, "burst polls round-trip: %r" % x["polls"])
        want(x["t"] == BURST_OPEN_T + BURST_GAP_MS + BURST_FULL_DUR_MS,
             "burst t round-trip: %r" % x["t"])
        # The two identities --require-burst-accounting rests on, asserted here on the parsed
        # fixture rather than only through that mode's verdict. If a reader dropped a field,
        # the mode would fail on the fixture and the failure would read as a writer bug.
        agg = analyze_boot.burst_by_movie(b)
        want(len(agg) == 1,
             "the fixture's burst lines should group into 1 open, got %d" % len(agg))
        if len(agg) == 1:
            a = agg[0]
            want(a["frames"] == BURST_TOTAL_FRAMES,
                 "the fixture's runs must sum to the close line's forced count (%d): got %r"
                 % (BURST_TOTAL_FRAMES, a["frames"]))
            want(a["inside_ms"] + a["between_ms"] == a["last_t"] - BURST_OPEN_T,
                 "the fixture's run bookkeeping does not close: inside+between=%r span=%r"
                 % (a["inside_ms"] + a["between_ms"], a["last_t"] - BURST_OPEN_T))

    if problems:
        for p in problems:
            print("  FAIL: %s" % p)
        print("LOG-CONTRACT-FAILED")
        return 1

    # --- step 2: a log made only of writer-derived lines is ACCEPTED.
    accepted = analyze_boot.parse(clean_path)
    accepted_problems = analyze_boot.check(accepted, True)
    if accepted_problems:
        for p in accepted_problems:
            print("  FAIL: the analyzer rejects a log built from the writer's own format "
                  "strings: %s" % p)
        print("LOG-CONTRACT-FAILED")
        return 1
    print("  writer->reader: %d line(s) rendered from the ASI, parsed, and accepted"
          % len(clean))

    # --- step 3: the verdict logic still SEES each defect.
    defect_path = os.path.join(HERE, "..", "analysis", "fixtures", "log-contract-defects.log")
    write_log(defect_path, list(clean) + defects)
    d = analyze_boot.parse(defect_path)
    found = analyze_boot.check(d, True)
    joined = " | ".join(found)
    for needle, why in [
        ("BinkWait", "a failed hook install"),
        ("FAILED", "a status word of FAILED"),
        ("movie open(s) failed", "a failed movie open"),
        ("NOT bounded", "a slot that exceeded its budget"),
        ("contained hook fault", "a hook fault"),
        ("contradict each other",
         "a memory= that does not follow from the flags word the same line prints"),
        ("asset path is ASCII",
         "a memory=0 open whose bytes are not printable"),
    ]:
        if needle not in joined:
            problems.append("the analyzer did not report %s (looked for %r)" % (why, needle))
    if problems:
        for p in problems:
            print("  FAIL: %s" % p)
        print("LOG-CONTRACT-FAILED")
        return 1
    print("  reader->verdict: all %d injected defects were reported" % len(defects))

    # --- step 4: negative controls, each generated from the same writer strings.
    #
    # Generated rather than hand-written, because a fixture that drifted out of the
    # writer's format would still "fail as expected" - but for the wrong reason, and
    # a control that fails for the wrong reason proves nothing. Each control is the
    # accepted log with exactly one defect introduced, and each must be rejected for
    # the stated reason rather than merely rejected.
    def render(prefix, vals, label):
        fmt = find_format(pool, prefix)
        if fmt is None:
            problems.append("%s: no format string in the ASI starts with %r" % (label, prefix[:60]))
            return None
        try:
            return sprintf(fmt, vals)
        except AssertionError as exc:
            problems.append("%s: %s" % (label, exc))
            return None

    banner = clean[0]
    # A `self: build id=` line naming a build other than the one the clean log names.
    # Rendered from the writer's own format string so the control cannot drift out of
    # the real shape.
    self_other = render("self: build id=0x%08x", [OTHER_BUILD_ID, 0, 0x13000], "ctl-self-other")
    # The name-list count is 0 in both: neither control is about a list, and a line
    # that omitted the field would leave the reader unable to say whether a match was
    # length-driven or list-driven - which is the question these logs exist to answer.
    cfg_no_intro = render("cfg: Enabled=%d", [1, 0, 90, 0, 0, 1], "ctl-cfg-no-intro")
    cfg_disabled = render("cfg: Enabled=%d", [0, 1, 90, 0, 0, 1], "ctl-cfg-disabled")
    status_off = render("status: %s = %s %s",
                        ["movie fast-forward", "off", "SkipIntroMovies=0"], "ctl-status-off")
    # A movie forced PAST its bound. This control used to hold a movie cut AT its bound
    # (forced == budget) and asserted that as a defect. That stopped being one the moment
    # the budget went back to 3600: hook_BinkShouldSkip forces its return to 1 until
    # forced == budget and overrides whatever the real BinkShouldSkip said, so "at the
    # bound" is what EVERY real session produces. The fixture had quietly become a copy of
    # the clean log, and the checker said so by accepting it once the budget revert landed.
    # Over the bound is still a defect - it means the loop ran further than the plugin
    # allocated - so the control is rewritten to that rather than dropped.
    slot_over = render("slot[%u] name=%S",
                       [0, SLOT_NAME, 999999, 189, 999999, 999999, 3600, 1, 1, 0,
                        3600, 4000, 0],
                       "ctl-slot-over")
    # `frame` short of `end` on purpose, so this control exercises the display branch that
    # says the budget cut the rush short rather than the branch that says the film ended. A
    # control whose counters contradicted its own stop reason would leave that branch
    # unexercised while still passing, which is the sort of gap this file exists to close.
    close_over = render("movie: close name=%S",
                        [CLOSE_NAME, 999999, 189, 999999, 999999, 999999, 5953, 3600, 4000, 0, " budget-exhausted"],
                        "ctl-close-over")
    shutdown_faults = render("shutdown: %u deliberate", [1, 5], "ctl-shutdown-faults")
    # A matched movie still open at exit with its bound already spent. This is the
    # 03:07 boot's actual shape and the 04:15 boot's too, and it is now an ACCEPTANCE
    # control rather than a rejection one. It used to be rejected as "left
    # mid-fast-forward", which is the opposite of what it shows: forced >= budget is the
    # state in which wp_movie_should_force() has already returned WP_FALSE, so the plugin
    # had stopped forcing this movie. The fixture is kept because the shape is common -
    # any session ending while a matched movie is still open produces it - and a checker
    # that failed it would fail most real boots. The three summary lines move together so
    # the fixture stays internally consistent: the point is that no check fires, not that
    # unrelated cross-checks do.
    slot_open = render("slot[%u] name=%S",
                       [0, SLOT_NAME, 20001, 189, 20001, 20000, 20000, 1, 1, 0,
                        20000, 20000, 0], "ctl-slot-open")
    live_open = render("slots (live table): %u open, %u matched, %u advances, %u forced "
                       "(budget %u per movie)", [1, 1, 20001, 20000, 20000], "ctl-live-open")
    session_open = render("session: %u movie(s) opened, %u fast-forwarded, %u advances, "
                          "%u forced advances, %u not matched",
                          [2, 2, 21152, 21150, 0], "ctl-session-open")
    # A movie that was never forced, and a movie opened twice with different budgets. Both
    # are built from the writer's strings so neither can drift out of the real format.
    #
    # The stop suffix on each of these is the one the writer would actually emit for the
    # counters beside it, and that is load-bearing rather than tidy: wp_movie_stop_reason
    # returns "" for forced == 0 and one of three named reasons otherwise, so a fixture with
    # forced=9000 and an empty suffix is a line the ASI cannot produce. It is a line an older
    # writer could, which is exactly how these two came to hold it.
    slot_zero = render("slot[%u] name=%S",
                       [0, SLOT_NAME, 3601, 189, 3601, 0, 20000, 1, 1, 1, 3600, 4000, 0],
                       "ctl-slot-zero")
    close_zero = render("movie: close name=%S",
                        [CLOSE_NAME, 3601, 189, 3601, 0, 0, 5953, 3600, 4000, 0, ""],
                        "ctl-close-zero")
    live_zero = render("slots (live table): %u open, %u matched, %u advances, %u forced "
                       "(budget %u per movie)", [0, 1, 3601, 0, 20000], "ctl-live-zero")
    session_zero = render("session: %u movie(s) opened, %u fast-forwarded, %u advances, "
                          "%u forced advances, %u not matched",
                          [2, 2, 7202, 0, 0], "ctl-session-zero")
    open_a = render("movie: open #%u name=%S", [1, REOPEN_NAME, 0x100400, 0, 0, 0x4AD005000,
                                                1, 1, 20000, 20000, 12437], "ctl-open-a")
    close_a = render("movie: close name=%S",
                     [REOPEN_NAME, 9001, 189, 9001, 9000, 9000, 5000, 9000, 20000, 0, " wall-capped"],
                     "ctl-close-a")
    open_b = render("movie: open #%u name=%S", [2, REOPEN_NAME, 0x100400, 0, 0, 0x6AD005000,
                                                1, 0, 6000, 6000, 95000], "ctl-open-b")
    close_b = render("movie: close name=%S",
                     [REOPEN_NAME, 5001, 40, 5001, 5000, 5000, 2000, 5000, 6000, 0, " wall-capped"],
                     "ctl-close-b")
    slot_reopen = render("slot[%u] name=%S",
                         [0, REOPEN_NAME, 5001, 40, 5001, 5000, 6000, 1, 0, 1, 5000, 6000, 0],
                         "ctl-slot-reopen")
    live_reopen = render("slots (live table): %u open, %u matched, %u advances, %u forced "
                         "(budget %u per movie)", [0, 1, 5001, 5000, 6000], "ctl-live-reopen")
    session_reopen = render("session: %u movie(s) opened, %u fast-forwarded, %u advances, "
                            "%u forced advances, %u not matched",
                            [2, 2, 14002, 14000, 0], "ctl-session-reopen")
    if problems:
        for p in problems:
            print("  FAIL: %s" % p)
        print("LOG-CONTRACT-FAILED")
        return 1

    # The clean log without its movie lines, and with the feature switched off. The
    # summary lines go with them: leaving `session: 2 movie(s) opened` in a log that
    # has no open lines would make the control fail on the summary cross-check instead
    # of on the thing it is testing.
    # Wave 22: the suppressed-load row used to be stripped here too. It is gone
    # from `clean`, so there is nothing left for that entry to match.
    no_movie = [banner] + [ln for ln in clean[1:]
                           if not ln.startswith(("movie:", "slot[", "slots (", "session:"))]
    no_movie = [cfg_no_intro if ln.startswith("cfg:") else ln for ln in no_movie]
    no_movie = [status_off if ln.startswith("status: movie") else ln for ln in no_movie]
    # ...and without the shutdown line at all.
    unclosed = [ln for ln in clean if not ln.startswith("shutdown:")]
    # ...and with a shutdown line that reports real faults.
    faults = [shutdown_faults if ln.startswith("shutdown:") else ln for ln in clean]
    # ...and with a matched movie that ran PAST its bound.
    over = [slot_over if ln.startswith("slot[") else ln for ln in clean]
    over = [close_over if ln.startswith("movie: close") else ln for ln in over]
    # ...and with a matched movie still open at exit with its bound spent. That shape is
    # NOT a defect - a spent bound means the plugin had already stopped forcing it - so
    # this control asserts the ACCEPTANCE direction. It was a rejection control until the
    # 04:15 boot failed it on a movie the plugin had finished with; the inverted check is
    # recorded in analyze_boot.py's check().
    open_at_exit = [slot_open if ln.startswith("slot[") else ln for ln in clean]
    open_at_exit = [live_open if ln.startswith("slots (") else ln for ln in open_at_exit]
    open_at_exit = [session_open if ln.startswith("session:") else ln for ln in open_at_exit]
    # ...and a session where every hook installed and nothing was ever forced: the plumbing
    # worked and the feature did nothing. `advances` is non-zero and every budget check is
    # satisfied by 0, so without a dedicated check this log certified the feature.
    nothing_forced = [slot_zero if ln.startswith("slot[") else ln for ln in clean]
    nothing_forced = [live_zero if ln.startswith("slots (") else ln for ln in nothing_forced]
    nothing_forced = [session_zero if ln.startswith("session:") else ln for ln in nothing_forced]
    nothing_forced = [close_zero if ln.startswith("movie: close") else ln
                      for ln in nothing_forced]
    # ...and a session where no movie ever closed, with a clean exit.
    no_close = [ln for ln in clean if not ln.startswith("movie: close")]
    # ...and a session in which the plugin stopped a matched movie and NOTHING was opened
    # after it - the shape a wedged movie subsystem leaves behind, and the rejection direction
    # for --require-sequence-continues. The check fires on any matched movie the plugin forced
    # frames on, whatever ended it, so the wording here is "stopped" rather than "cut at its
    # bound": with the hook yielding per pump tick and stopping at the film's own end, a cut at
    # the bound is no longer the only outcome. The second open is dropped and the session
    # totals move with it, so the only check that can fire is the one about what followed the
    # stop; a fixture that left `2 movie(s) opened` in place would be rejected by the summary
    # cross-check instead, and would then prove nothing about this check.
    session_one = render("session: %u movie(s) opened, %u fast-forwarded, %u advances, "
                         "%u forced advances, %u not matched",
                         [1, 1, 4752, 4750, 0], "ctl-session-one")
    cut_lonely = [ln for ln in clean if not ln.startswith("movie: open #2")]
    cut_lonely = [session_one if ln.startswith("session:") else ln for ln in cut_lonely]
    # ...and a log that names a DIFFERENT build from the one a run expects. Everything
    # else is the clean log, so the only thing that can reject it under
    # --expect-build-id is the build id itself.
    wrong_build = [self_other if ln.startswith("self:") else ln for ln in clean]
    # ...and the same log with its `self: build id=` line removed entirely. It names no
    # artifact at all, which must not be accepted as though it named the right one.
    missing_build = [ln for ln in clean if not ln.startswith("self:")]

    # ...and a log whose run bookkeeping does not close: one run's `since` moved by 1000 ms,
    # which is the shape a writer that lost a run and did not say so would leave. Everything
    # else is the clean log, and the moved value is still inside the movie's window, so no
    # other check in the analyzer objects - which is asserted below, because a control that
    # were rejected for some unrelated reason would prove nothing about the accounting check.
    burst_broken, moved = [], False
    for ln in clean:
        if ln.startswith("burst #2 ") and not moved:
            burst_broken.append(ln.replace("since=%dms" % BURST_GAP_MS,
                                           "since=%dms" % (BURST_GAP_MS + 1000)))
            moved = True
        else:
            burst_broken.append(ln)
    if not moved:
        problems.append("the burst controls could not be built: the clean fixture has no "
                        "burst #2 line to break")

    # ...and a log where the instrument ran for ONE movie and not another: a close line for the
    # second movie carrying forced advances, with no burst line for its open. This is the shape
    # the "no burst line was written at all" check CANNOT see, because movie #1's lines are
    # present - so without a per-movie clause the mode would report that a run was timed for
    # "every movie the plugin forced frames on" while one of them has no line at all. The
    # verdict text over-claiming relative to the enforced check is the same defect class as a
    # check that passes for the wrong reason, so it gets a control rather than a comment.
    close_second = render("movie: close name=%S advances=%u waits=%u skips=%u forced=%u polls=%u "
                          "dur=%ums frame=%u end=%u stall=%u%s",
                          ["KB2j.....-.", 501, 40, 501, 500, 500, 2000, 500, 1200, 0,
                           " wall-capped"], "ctl-g17-close-second")
    burst_missing_movie, spliced = [], False
    for ln in clean:
        if ln.startswith("shutdown:") and not spliced:
            burst_missing_movie.append(close_second)
            spliced = True
        burst_missing_movie.append(ln)
    if not spliced:
        problems.append("the burst controls could not be built: the clean fixture has no "
                        "shutdown line to splice the second close in front of")

    # ...and a log carrying a line for a run that never happened: one run's `frames` set to 0.
    # `frames` is in NEITHER identity - only dur/since/t are - so the chain still closes and no
    # other clause objects, which is what makes this control worth having. A check whose only
    # control is a log that fails for some other reason as well proves nothing about the check.
    burst_zero, zeroed = [], False
    for ln in clean:
        if ln.startswith("burst #2 ") and not zeroed:
            burst_zero.append(ln.replace("frames=%d" % BURST_RUN_MAX, "frames=0"))
            zeroed = True
        else:
            burst_zero.append(ln)
    if not zeroed:
        problems.append("the burst controls could not be built: the clean fixture has no "
                        "burst #2 line to zero out")

    # ...and a log where a run line under-counts: one run's `frames` is one short of what it
    # recorded. This is the DROPPED-RUN direction, and it is the one failure the two identities
    # cannot see - they only ever compare the logged prefix against itself, so a run line that
    # went missing entirely, or was written with the wrong count, leaves both of them closing
    # perfectly. The writer increments `s->forced` and `burst_frames` in the same guarded block,
    # so the two must agree; without this clause the mode would report a split as a measurement
    # over an instrument that had lost a run.
    burst_short, shortened = [], False
    for ln in clean:
        if ln.startswith("burst #2 ") and not shortened:
            burst_short.append(ln.replace("frames=%d" % BURST_RUN_MAX,
                                          "frames=%d" % (BURST_RUN_MAX - 1)))
            shortened = True
        else:
            burst_short.append(ln)
    if not shortened:
        problems.append("the burst controls could not be built: the clean fixture has no "
                        "burst #2 line to shorten")

    # ...and a log whose run lines span a window LONGER than the movie they belong to: the
    # close line's `dur` is shrunk below the span the runs cover. That is the same condition as
    # "the last run is timestamped after the movie closed", which is why it is ONE clause and
    # not two - a second phrasing would be a check that can never fire on its own. The mutation
    # targets `dur` specifically because `frames`/`dur`/`since`/`t` on the run lines are pinned
    # by the identities, so moving the close is the only way to reach this state without also
    # tripping a different clause - which would make the control prove nothing about this one.
    burst_past, shrunk = [], False
    for ln in clean:
        if ln.startswith("movie: close") and not shrunk:
            # 900ms is far below the ~4134ms the clean fixture's 18 runs span.
            burst_past.append(re.sub(r"dur=\d+ms", "dur=900ms", ln))
            shrunk = True
        else:
            burst_past.append(ln)
    if not shrunk:
        problems.append("the burst controls could not be built: the clean fixture has no "
                        "close line to shrink")
    elif not re.search(r"dur=900ms", " ".join(burst_past)):
        problems.append("the window-past-lifetime control was built but its close line still "
                        "carries the original dur, so it does not test what it claims")

    # The clean log WITH movie #2's runs as well, so the ACCEPT direction exercises FULL
    # coverage rather than only the movie that closed. The clean fixture is deliberately left
    # with movie #2 untimed - that is the 06:15 boot's real shape, and it is what exercises the
    # `burst NOT TIMED` report - so a second fixture is needed for the covered case. Its runs
    # are spliced in after open #2 because that is where the writer would emit them.
    covered, spliced_two = [], False
    for ln in clean:
        covered.append(ln)
        if ln.startswith("movie: open #2") and not spliced_two:
            spliced_two = True
            for n, (_pfx, vals) in enumerate(
                    burst_cases_for(2, BURST2_NAME, BURST2_TOTAL_FRAMES, BURST2_OPEN_T), 1):
                rendered = render(BURST_FORMAT, vals, "ctl-g17-burst2-%d" % n)
                if rendered:
                    covered.append(rendered)
    if not spliced_two:
        problems.append("the burst controls could not be built: the clean fixture has no "
                        "`movie: open #2` line to splice movie #2's runs after")

    def pick(*prefixes):
        return [ln for ln in clean if ln.startswith(prefixes)]

    # A valid log with one movie opened twice under two different budgets. This one must be
    # ACCEPTED, and it is the fixture that discriminates FIFO pairing from newest-open
    # pairing: under the old rule close_a's 9000 forced advances get measured against
    # open_b's 6000 budget and the analyzer reports a cap violation that never happened.
    reopen = ([banner] + pick("self:", "seh:", "selftest:", "cfg:", "hook:") + pick("status:")
              + [open_a, close_a, open_b, close_b] + pick("shutdown:")
              + [slot_reopen, live_reopen, session_reopen])

    fixdir = os.path.join(HERE, "..", "analysis", "fixtures")

    # The band is load-bearing, so it is asserted before any control that leans on it.
    # EXCLUDE_TIER_MAX and INCLUDE_TIER_MIN are measured clip lengths and not threshold
    # copies, and nothing stops a later edit to src/hooks.cpp from moving the threshold
    # off the far side of one of them - at which point every control below would still
    # pass, while asserting a band that no archived boot lands in. Failing here says so
    # out loud. The fix is a fresh measurement and a restatement of the two edges; the
    # fix that must never be taken is moving the constant until the suite goes quiet.
    want(EXCLUDE_TIER_MAX < LENGTH_RULE_MIN <= INCLUDE_TIER_MIN,
         "WP_MOVIE_MIN_SKIP_FRAMES is %d, which no longer sits between the two measured "
         "edge films: %d (KB2j.UZ, the longest clip that must KEEP PLAYING) and %d "
         "(WWE_Signature_open.bk2, the intro, the shortest that must be MATCHED). The band "
         "has moved out from under every control that states it - re-measure the "
         "distribution and restate the edges; do not move the edges to agree with the "
         "source, which is how a control ends up green and blind."
         % (LENGTH_RULE_MIN, EXCLUDE_TIER_MAX, INCLUDE_TIER_MIN))

    # A film in the exclude tier, matched, and no list to excuse it. This is the
    # 2026-09-27 failure in one field: the film plays, the plugin claims it, and nothing
    # ever releases it. The count is EXCLUDE_TIER_MAX, and it is a change of intent as
    # much as of number. This control used to carry 832 - which was written down as "too
    # short to match" and was, at the time, correct - but 832 is the INTRO, and once the
    # threshold came down into the measured band the rule began REQUIRING a match for it.
    # The fixture then described a correct decision, the analyzer accepted it, and the
    # control quietly stopped asserting anything. What it protects is "matched, but too
    # short for the rule to have matched it", so the film has to be a real exclude-tier
    # clip, and the longest one is the case worth pinning.
    open_short_matched = render("movie: open #%u name=%S",
                                [1, OPEN_NAME, 0x100400, 0, 0, 0x4AD005000,
                                 1, 1, EXCLUDE_TIER_MAX, 3600, 12437],
                                "ctl-open-short-matched")
    length_rule_broken = [ln if not ln.startswith("movie: open #1") else open_short_matched
                          for ln in clean]

    # ...and the same rule, pointed the other way, which nothing pinned until the move
    # made it possible to pin. An 832-frame film - the intro, the shortest clip the rule
    # requires a match for - logged matched=0: the plugin let the intro play out in full
    # on a session that configured no name list, which is the wait this feature exists to
    # remove. A check that only ever convicts a film matched too readily is half a
    # check, and the two directions fail differently in the field: one leaves a film
    # claimed and never released, the other leaves a film that should have been skipped
    # running to its own end. Restated from the clean log for the same reason as the
    # control above, and paired with it so neither edge can be moved without the other
    # moving too.
    open_long_unmatched = render("movie: open #%u name=%S",
                                 [1, OPEN_NAME, 0x100400, 0, 0, 0x4AD005000,
                                  0, 1, INCLUDE_TIER_MIN, 3600, 12437],
                                 "ctl-open-long-unmatched")
    # Movie #1 is the intro, and this control leaves it unmatched, so the session line's
    # two match columns have to move with it. They are not cosmetic: the summary
    # cross-check is its own check, and a control that trips it as well as the length
    # rule would keep being rejected after the length rule stopped firing - which is the
    # "rejected, but for the wrong reason" shape this file exists to catch, pointed the
    # other way. The rest of movie #1 is left as the clean log wrote it, counters and all:
    # a synthetic log that claims an unmatched film was nevertheless forced has no check
    # reading that pair, and rebuilding the movie to avoid the question would mean
    # inventing a second session rather than restating this one.
    session_long_unmatched = render("session: %u movie(s) opened, %u fast-forwarded, "
                                    "%u advances, %u forced advances, %u not matched",
                                    [2, 1, 5600, 5598, 1], "ctl-session-long-unmatched")
    length_rule_missed = [ln if not ln.startswith("movie: open #1") else open_long_unmatched
                          for ln in clean]
    length_rule_missed = [ln if not ln.startswith("session:") else session_long_unmatched
                          for ln in length_rule_missed]

    # The same defect, in a log that never said whether a list was configured. Builds
    # before 2026-09-27 wrote no count, and neither does anything archived under
    # analysis/boots/ - so a short film that was matched is a REPORT there, not a
    # verdict. Stripping the field out of the clean config line models exactly that,
    # and pairing it with the control above makes the distinction evidence rather
    # than an intention: one field apart, opposite verdicts, and neither can be
    # broken without the other going red.
    _no_count_cfg = [ln.replace(" SkipMovieNames=0", "") for ln in clean
                     if ln.startswith("cfg:")]
    assert _no_count_cfg, "no cfg line in the clean fixture to strip"
    length_rule_uncounted = [ln if not ln.startswith("cfg:") else _no_count_cfg[0]
                             for ln in length_rule_broken]

    controls = [
        ("g7-no-movie-evidence.log", no_movie, False, False,
         "SkipIntroMovies=0", "the movie hooks were never attempted"),
        ("g7-enabled-off.log", [banner] + [ln for ln in clean[1:] if ln.startswith("self:") or
                                           ln.startswith("seh:") or ln.startswith("shutdown:")] +
         [cfg_disabled], False, False, "Enabled=0", "the master switch was off"),
        ("g7-unclosed-no-exit.log", unclosed, True, False,
         "never reached detach", "the process never reached detach"),
        ("g7-no-close.log", no_close, True, False,
         "no movie ever closed", "no movie ever closed although the process exited"),
        ("g7-session-faults.log", faults, True, False,
         "hook fault", "the session fault count was non-zero"),
        ("g8-over-budget.log", over, True, False,
         "NOT bounded", "a movie was forced past its budget"),
        ("g8-open-at-exit.log", open_at_exit, True, False,
         None, "a matched movie open at exit with its bound spent is the state in which "
               "the plugin had STOPPED forcing, so this shape is a valid log"),
        ("g8-nothing-forced.log", nothing_forced, True, False,
         "no movie was ever fast-forwarded", "the hooks installed and nothing was forced"),
        ("g8-same-name-reopened.log", reopen, True, False,
         None, "one movie opened twice under two budgets is a valid log"),
        ("g8-cut-nothing-after.log", cut_lonely, True, True,
         "no further movie was opened", "the plugin stopped a matched movie and nothing was "
         "opened after it, which is the shape a wedged movie subsystem leaves"),
        ("g8-sequence-continues.log", clean, True, True,
         None, "the clean log is ACCEPTED under --require-sequence-continues - the plugin "
               "stopped a matched movie and the game went on to open a further one"),
        # The build-id controls. The first two are the SAME BYTES - the clean log with
        # its `self:` line naming OTHER_BUILD_ID - and they differ only in the id the run
        # expects. That is deliberate: a control that rejected everything would pass the
        # first one and prove nothing, so the acceptance direction is asserted against the
        # same bytes under the id they name. Both entries write the same file.
        ("g13-build-id-wrong.log", wrong_build, True, False,
         "the log is from build 0x%08x but this run expected 0x%08x"
         % (OTHER_BUILD_ID, CLEAN_BUILD_ID),
         "the log names a build other than the one expected", False, CLEAN_BUILD_ID),
        ("g13-build-id-wrong.log", wrong_build, True, False,
         None, "the same bytes are a valid log under the build id they name",
         False, OTHER_BUILD_ID),
        ("g13-build-id-missing.log", missing_build, True, False,
         "no 'self: build id=' line",
         "the log names no artifact at all", False, CLEAN_BUILD_ID),
        # The burst-timing controls. The instrument exists to price the feature, so the failure
        # that matters is not a threshold but a log that reads like a measurement while its
        # arithmetic does not close. The acceptance direction is asserted against the clean log
        # for the same reason as everywhere else in this list: a checker that failed every log
        # would pass the rejection control and prove nothing.
        ("g17-burst-accounting.log", clean, True, False, None,
         "the clean log's run bookkeeping closes and its runs sum to the close line's forced "
         "count", True),
        ("g17-burst-broken-chain.log", burst_broken, True, False,
         "the run bookkeeping does not close",
         "one run's `since` was moved, so the chain no longer adds up", True),
        ("g17-burst-missing-movie.log", burst_missing_movie, True, False,
         "no burst line was written for it",
         "the instrument ran for one movie and not another, which the 'no burst line at all' "
         "check cannot see", True),
        ("g17-burst-zero-run.log", burst_zero, True, False,
         "recorded no forced advance at all",
         "a run line was written for a run that never happened; `frames` is in neither "
         "identity, so nothing else can see this", True),
        ("g17-burst-short-count.log", burst_short, True, False,
         "the writer counts both in the same block",
         "one run line under-counts by a single advance, so the run lines no longer account "
         "for the close line's forced total; the two identities still close, which is why "
         "nothing else can see this", True),
        ("g17-burst-window-past-lifetime.log", burst_past, True, False,
         "a window cannot be longer than the thing it is a window on",
         "the runs span more time than the movie was open, i.e. the last run is timestamped "
         "after the close", True),
        ("g17-burst-two-movies.log", covered, True, False, None,
         "both movies' runs are timed and each open's chain closes on its own open line - the "
         "full-coverage case the mode's claim is about, which the clean fixture does not "
         "exercise because its movie #2 was left open and untimed", True),
        # The length-rule cross-check, asserted in the direction that matters. Everything
        # else in this table proves the reader can tell good logs from bad; this proves the
        # new check can tell a wrong MATCH DECISION from a well-formed log, which is a
        # different question and the one that would have caught the black screen.
        ("length-rule-short-film-matched.log", length_rule_broken, True, False,
         "required matched=0 and the open line says matched=1",
         "a 451-frame film - KB2j.UZ, the longest clip that must keep playing - was "
         "matched with no name list configured; the 2026-09-27 failure, where a short "
         "film is claimed and never released", False, CLEAN_BUILD_ID),
        # ...and the same log with the field the verdict depends on REMOVED. Must be
        # accepted: the log never claimed a list was or was not configured, so nothing
        # here supports calling the match wrong. This is the control that would catch
        # the verdict being reintroduced on absent data - the direction that convicts
        # a build on a field it was never asked to write.
        ("length-rule-uncounted-config.log", length_rule_uncounted, True, False, None,
         "the same short matched film in a log with no SkipMovieNames count - whether a "
         "list was configured is unknown, so the disagreement is reported, not judged",
         False, CLEAN_BUILD_ID),
        # The other band edge, in the other direction: 832 is the shortest clip the rule
        # requires a match for, and this log leaves it unmatched. Added with the restate
        # above rather than because it was ever broken - the two are the same control
        # seen from either side of one constant, and a constant with only one side pinned
        # is a constant that can be moved as far as the pinned side allows.
        ("length-rule-long-film-unmatched.log", length_rule_missed, True, False,
         "required matched=1 and the open line says matched=0",
         "an 832-frame film - WWE_Signature_open.bk2, the intro, the shortest clip the "
         "rule matches - was NOT matched with no name list configured, so the intro played "
         "to its own end instead of being fast-forwarded", False, CLEAN_BUILD_ID),
    ]
    for control in controls:
        name, lines, want_budget, want_capped, needle, why = control[:6]
        want_burst = control[6] if len(control) > 6 else False
        expected = control[7] if len(control) > 7 else None
        path = os.path.join(fixdir, name)
        write_log(path, lines)
        cb = analyze_boot.parse(path)
        found = analyze_boot.check(cb, want_budget, want_capped, expected, want_burst)
        joined = " | ".join(found)
        if needle is None:
            # A control that must be ACCEPTED. This direction is needed because a checker
            # can be made to fail everything and still pass every rejection control - the
            # same "passes for the wrong reason" defect as a checker that passes everything,
            # pointing the other way. A false failure costs a boot spent chasing a defect
            # that is not there.
            if found:
                problems.append("control %s (%s) was REJECTED but it is a valid log; the "
                                "analyzer said: %s" % (name, why, joined))
            else:
                print("  control: %-28s accepted - %s" % (name, why))
            continue
        if needle not in joined:
            problems.append("control %s (%s) was not rejected for the expected reason; looked "
                            "for %r and the analyzer said: %s"
                            % (name, why, needle, joined or "nothing - it was ACCEPTED"))
        else:
            print("  control: %-28s rejected - %s" % (name, why))

    # Both band edges must be rejected for the length rule and for NOTHING ELSE. The
    # table above only asks that the expected reason appears among the findings, which
    # is enough for a control whose whole claim is one clause of one message; these two
    # are the pair that pins a single number, and a second reason arriving on one of them
    # would let the reader keep rejecting it after the length rule went quiet. One
    # finding, and it is the named one.
    for _edge in ("length-rule-short-film-matched.log", "length-rule-long-film-unmatched.log"):
        _only = analyze_boot.check(analyze_boot.parse(os.path.join(fixdir, _edge)),
                                   True, False)
        want(len(_only) == 1,
             "control %s did not produce exactly one finding (it produced %d) - a fixture "
             "that also trips another check is no longer evidence that the length rule "
             "fired, because the reader would go on rejecting it after the length rule "
             "stopped firing, and 0 means the band edge has moved under it entirely. The "
             "analyzer said: %s"
             % (_edge, len(_only), " | ".join(_only) or "nothing - it was ACCEPTED"))

    # The build-id rejection control only proves the new flag discriminates if the OLD
    # behaviour accepts the same bytes. If the analyzer rejected the wrong-id log for
    # some unrelated reason, the control would pass for the wrong reason - the exact
    # defect this file exists to prevent - so the pre-change verdict is asserted rather
    # than assumed. This is the mutation test for --expect-build-id.
    pre_change = analyze_boot.check(
        analyze_boot.parse(os.path.join(fixdir, "g13-build-id-wrong.log")), True, False)
    if pre_change:
        problems.append("the build-id controls do not discriminate: the wrong-id log is "
                        "rejected even WITHOUT --expect-build-id, so the rejection proves "
                        "nothing about the flag. The analyzer said: %s"
                        % " | ".join(pre_change))
    else:
        print("  control: %-28s accepted with NO --expect-build-id - so the flag is what "
              "rejects it under the wrong expectation" % "g13-build-id-wrong.log")

    # The same mutation test for the burst flag, and for the same reason: the broken-chain log
    # must be ACCEPTED without --require-burst-accounting. If it were rejected anyway - because
    # the moved value happened to break a budget or sequence check - then its rejection under
    # the flag would prove nothing about the accounting check, and the control would be
    # passing for the wrong reason.
    pre_burst = analyze_boot.check(
        analyze_boot.parse(os.path.join(fixdir, "g17-burst-broken-chain.log")), True, False)
    if pre_burst:
        problems.append("the burst controls do not discriminate: the broken-chain log is "
                        "rejected even WITHOUT --require-burst-accounting, so its rejection "
                        "proves nothing about the accounting check. The analyzer said: %s"
                        % " | ".join(pre_burst))
    else:
        print("  control: %-28s accepted with NO --require-burst-accounting - so the flag is "
              "what rejects it" % "g17-burst-broken-chain.log")

    # And the same mutation test for the per-movie clause, which is the newest and the one most
    # able to produce a FALSE FAILURE: a second movie that closed with forced advances and no
    # lines must be a defect the flag catches, not a shape the rest of the verdict already
    # rejects. If it were rejected anyway, the control would prove nothing about the clause.
    pre_missing = analyze_boot.check(
        analyze_boot.parse(os.path.join(fixdir, "g17-burst-missing-movie.log")), True, False)
    if pre_missing:
        problems.append("the per-movie burst control does not discriminate: the missing-movie "
                        "log is rejected even WITHOUT --require-burst-accounting, so its "
                        "rejection proves nothing about the per-movie clause. The analyzer "
                        "said: %s" % " | ".join(pre_missing))
    else:
        print("  control: %-28s accepted with NO --require-burst-accounting - so the flag is "
              "what rejects it" % "g17-burst-missing-movie.log")

    # And for the zero-run clause. This one matters most of the three, because `frames` appears
    # in neither identity: if the log were rejected without the flag, the rejection would be
    # coming from somewhere else and the clause would be untested.
    pre_zero = analyze_boot.check(
        analyze_boot.parse(os.path.join(fixdir, "g17-burst-zero-run.log")), True, False)
    if pre_zero:
        problems.append("the zero-run burst control does not discriminate: the zeroed-run log "
                        "is rejected even WITHOUT --require-burst-accounting, so its rejection "
                        "proves nothing about the zero-run clause. The analyzer said: %s"
                        % " | ".join(pre_zero))
    else:
        print("  control: %-28s accepted with NO --require-burst-accounting - so the flag is "
              "what rejects it" % "g17-burst-zero-run.log")

    # The `burst NOT TIMED` report line, which is the ONLY thing that surfaces a forced movie
    # with no timed runs when that movie was left open at exit. It is REPORTED rather than gated
    # because a first run may legitimately still be open, so no verdict would change if it
    # silently stopped being printed - which is exactly why it needs an assertion of its own.
    # Asserted on the rendered report, not on the condition behind it: the condition is also
    # true of logs where the line would not be reached.
    report_buf = io.StringIO()
    with contextlib.redirect_stdout(report_buf):
        analyze_boot.report(analyze_boot.parse(os.path.join(fixdir,
                                                           "g17-burst-accounting.log")))
    if "burst NOT TIMED" not in report_buf.getvalue():
        problems.append("the burst coverage line was NOT printed for a log with a matched movie "
                        "left open at exit carrying forced advances and no timed run for it. "
                        "That line is the only place this shape is surfaced, and nothing else "
                        "in this file would notice it going missing.")
    else:
        print("  control: %-28s reported - a matched movie left open at exit with forced "
              "advances and no timed run is named in the report"
              % "g17-burst-accounting.log")

    # --- the --control fixtures. This mode needs them more than any other, because it exists to
    # INVERT a check, and an inverted check is the shape most able to end up accepting anything.
    #
    # It exists because the plain verdict called a BASELINE boot a FAILURE. Measured 2026-09-12
    # 08:15: with IntroWindowSeconds=0 the plugin forced nothing BY DESIGN - that is what a
    # control IS - and the run printed "FAIL: no movie was ever fast-forwarded ... the feature
    # doing nothing" over the one log in the set that is exactly right. A checker that calls the
    # control a defect is worse than no checker, because the obvious response to a red control is
    # to go and fix the control.
    #
    # So the mode gets what every other check in this file gets: a fixture it must ACCEPT, and
    # fixtures it must REJECT for a named reason - each with the mutation test, so that a
    # rejection is known to come from this flag rather than from somewhere else in the verdict.
    cfg_window0 = render("cfg: Enabled=%d", [1, 1, 0, 0, 0, 1], "ctl-cfg-window0")
    # Both films are restated into the measured exclude tier, and this is the second of
    # the two controls the threshold move broke. A baseline asserts "the plugin loaded,
    # saw these films, and correctly left every one of them alone", so every `end` in it
    # has to be a length the rule does NOT match. The old 832 and 1500 were both inside
    # the include tier the moment the threshold came down to 600, so the reader correctly
    # rejected the fixture for a wrong match decision and the control read as a broken
    # checker; it was the fixture that had stopped being true. The counts are now 451 and
    # 300 - the real boundary clip and the top of the stings/nameplates tier - so the two
    # opens sit at different depths of the same tier, and a control that only excluded the
    # very short films would still pass.
    open_unmatched = render("movie: open #%u name=%S",
                            [1, OPEN_NAME, 0x100400, 0, 0, 0x4AD005000, 0, 0,
                             EXCLUDE_TIER_MAX, 3600, 12437],
                            "ctl-open-unmatched")
    open2_unmatched = render("movie: open #%u name=%S",
                             [2, BURST2_NAME, 0x4100400, 1, 1, 0x4AD005000, 0, 0,
                              EXCLUDE_TIER_MID, 3600, 18593],
                             "ctl-open2-unmatched")
    session_ctl = render("session: %u movie(s) opened, %u fast-forwarded, %u advances, "
                         "%u forced advances, %u not matched", [2, 0, 7202, 0, 2],
                         "ctl-session-ctl")

    def as_baseline(lines, cfg_line):
        """The baseline shape, from a fixture that already has every forced counter at zero."""
        out = [cfg_line if ln.startswith("cfg:") else ln for ln in lines]
        out = [ln for ln in out if not ln.startswith("burst")]
        out = [open_unmatched if ln.startswith("movie: open #1") else ln for ln in out]
        out = [open2_unmatched if ln.startswith("movie: open #2") else ln for ln in out]
        out = [session_ctl if ln.startswith("session:") else ln for ln in out]
        return out

    # A baseline as the plugin really writes one: window 0 in the config, every open unmatched,
    # nothing forced anywhere, no burst lines - and, load-bearingly, ADVANCES STILL NON-ZERO.
    # That last one is the whole difference between "the plugin loaded and chose not to force"
    # and "the plugin was not there", and the second is not a control, it is a missing
    # experiment. `nothing_forced` is the right base precisely because it zeroes the forced
    # counters and leaves advances alone.
    ctl_valid = as_baseline(nothing_forced, cfg_window0)
    # (a) a forced advance survives -> a feature boot wearing a control's label.
    ctl_forced = [cfg_window0 if ln.startswith("cfg:") else ln for ln in clean]
    # (b) the config still says 90 while nothing was forced -> the label is on the wrong log.
    ctl_window = [ln for ln in nothing_forced if not ln.startswith("burst")]
    # (c) nothing was forced AND nothing advanced -> the plugin did nothing at all, so the
    #     session is not a control on it. Every advances counter has to go, because the check
    #     takes the maximum over closes and slots and one survivor would hide the shape.
    ctl_dead = as_baseline(nothing_forced, cfg_window0)
    ctl_dead = [re.sub(r"advances=\d+", "advances=0", ln) for ln in ctl_dead]
    ctl_dead = [re.sub(r"\d+ advances,", "0 advances,", ln) for ln in ctl_dead]

    ctl_cases = [
        ("ctl-baseline.log", ctl_valid, None,
         "a baseline as the plugin really writes one - window 0, every open unmatched, nothing "
         "forced, no burst lines, and frames still advancing through the hooks, which is what "
         "makes it a control on the plugin rather than a session without it"),
        ("ctl-feature-boot.log", ctl_forced, "forced advance(s) are recorded",
         "a forced advance survives, so this is a feature boot under a control's label"),
        ("ctl-window-not-zero.log", ctl_window, "IntroWindowSeconds=90",
         "the config still says 90 while nothing was forced, so the label is on the wrong log"),
        ("ctl-nothing-advanced.log", ctl_dead, "not one frame was advanced",
         "nothing was forced AND nothing advanced - the plugin did nothing at all, so the "
         "session is not a control on it"),
    ]
    for name, lines, needle, why in ctl_cases:
        path = os.path.join(fixdir, name)
        write_log(path, lines)
        cb = analyze_boot.parse(path)
        found = analyze_boot.check(cb, True, False, None, False, True)
        joined = " | ".join(found)
        if needle is None:
            if found:
                problems.append("control %s (%s) was REJECTED but it is a valid control; the "
                                "analyzer said: %s" % (name, why, joined))
            else:
                print("  control: %-28s accepted as a control - %s" % (name, why))
        elif needle not in joined:
            problems.append("control %s (%s) was not rejected for the expected reason; looked "
                            "for %r and the analyzer said: %s"
                            % (name, why, needle, joined or "nothing - it was ACCEPTED"))
        else:
            print("  control: %-28s rejected as a control - %s" % (name, why))

    # The mutation test, and for this mode it is the entire point rather than a formality: the
    # baseline fixture must be REJECTED without the flag, and rejected for the forcing clause
    # specifically. If it were accepted anyway, --control would be changing nothing and the mode
    # would be decorative; if it were rejected for some other reason, the fixture would not be
    # testing the inversion at all.
    pre_ctl = analyze_boot.check(
        analyze_boot.parse(os.path.join(fixdir, "ctl-baseline.log")), True, False)
    if not pre_ctl:
        problems.append("the --control fixture does not discriminate: the baseline log is "
                        "ACCEPTED without --control, so the flag changes nothing about it and "
                        "the mode is decorative. The clause it inverts is the one that rejected "
                        "the real 08:15 baseline boot")
    elif "no movie was ever fast-forwarded" not in " | ".join(pre_ctl):
        problems.append("the --control fixture is rejected WITHOUT the flag, but not for the "
                        "forcing clause, so it does not test the inversion. The analyzer said: "
                        "%s" % " | ".join(pre_ctl))
    else:
        print("  control: %-28s rejected with NO --control, for the forcing clause - so the flag "
              "is what inverts it" % "ctl-baseline.log")

    # The contradiction guards. --control asserts the OPPOSITE of these two flags, so a run that
    # supplies both must be REFUSED rather than quietly resolved in favour of one of them: a
    # green run that means nothing is the defect this whole file exists to catch, and it is
    # worse here than elsewhere because the two modes disagree about what the log should prove.
    for bad_flag in ("--require-burst-accounting", "--require-sequence-continues"):
        buf = io.StringIO()
        saved_argv = sys.argv
        try:
            sys.argv = ["analyze_boot.py", "--log",
                        os.path.join(fixdir, "ctl-baseline.log"), "--control", bad_flag]
            with contextlib.redirect_stdout(buf):
                rc = analyze_boot.main()
        finally:
            sys.argv = saved_argv
        said = buf.getvalue()
        if rc == 0 or "assert opposite things" not in said:
            problems.append("the contradiction guard did not fire for --control with %s: the run "
                            "returned %r and said %r"
                            % (bad_flag, rc, said[-220:]))
        else:
            print("  control: %-28s refused - --control and %s cannot both hold"
                  % ("contradiction guard", bad_flag))

    # What the REPORT says, as opposed to what the verdict decides. Both are claims about
    # the same boot and they are separate code, so a control on one says nothing about
    # the other - a reader told their log has defects while the verdict engine declined to
    # call it one is a tool disagreeing with itself, and the suite would stay green.
    def _report_text(lines, name):
        path = os.path.join(fixdir, name)
        write_log(path, lines)
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            analyze_boot.report(analyze_boot.parse(path))
        return buf.getvalue()

    _unknown_txt = _report_text(length_rule_uncounted, "length-rule-uncounted-report.log")
    want("reported rather than judged" in _unknown_txt,
         "with no SkipMovieNames count the report must say the decision is unjudged, not "
         "claim a verdict it has no standing to reach")
    want("each of these is a defect" not in _unknown_txt,
         "the report calls an UNJUDGED disagreement a defect, while the verdict path "
         "above deliberately declines to - the two must not disagree")

    _zero_txt = _report_text(length_rule_broken, "length-rule-counted-report.log")
    want("each of these is a defect" in _zero_txt,
         "with SkipMovieNames=0 the length rule was the whole decision, so the report "
         "should call the disagreement a defect - otherwise the check above would pass on "
         "a report that had merely stopped saying anything")

    if problems:
        for p in problems:
            print("  FAIL: %s" % p)
        print("LOG-CONTRACT-FAILED")
        return 1

    # Counted from the data rather than from literals, because the first version of this line
    # said "all 25 controls (15 rejected, 7 accepted)" - 15 + 7 is 22, and the three
    # control-mode rejections had been dropped from the tally while the total still counted
    # them. A summary that does not add up is the same defect class as the selftest count that
    # read 131 while the real count was 112: a plausible wrong number in gate output.
    n_ctl_rejected = sum(1 for _n, _l, needle, _w in ctl_cases if needle is not None)
    n_rejected = sum(1 for c in controls if c[4] is not None) + n_ctl_rejected
    n_accepted = sum(1 for c in controls if c[4] is None) + (len(ctl_cases) - n_ctl_rejected)
    if n_rejected + n_accepted != len(controls) + len(ctl_cases):
        problems.append("the control tally does not add up: %d rejected + %d accepted != %d "
                        "controls" % (n_rejected, n_accepted, len(controls) + len(ctl_cases)))
        for p in problems:
            print("  FAIL: %s" % p)
        print("LOG-CONTRACT-FAILED")
        return 1

    # The last drain, and the one that makes the trap above impossible rather than merely
    # avoided. `problems` is read at 1316 and inside the tally check; between there and
    # this point a check can still be appended and go unseen, and the run would print
    # LOG-CONTRACT-OK and return 0 having swallowed it. Anchoring on `return 0` means
    # this cannot itself end up past something, because it is the last statement in the
    # function - and the summary below is downstream of it, so a failing run cannot
    # announce that every control behaved as specified on its way out.
    if problems:
        for p in problems:
            print("  FAIL: %s" % p)
        print("LOG-CONTRACT-FAILED")
        return 1

    print("LOG-CONTRACT-OK: the log format in the built ASI is readable by "
          "tools/analyze_boot.py, the verdict logic still fails on every injected defect, "
          "and all %d controls behave as specified (%d rejected for their stated reason, "
          "%d valid logs accepted)"
          % (len(controls) + len(ctl_cases), n_rejected, n_accepted))
    return 0


if __name__ == "__main__":
    sys.exit(main())
