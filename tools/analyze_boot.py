#!/usr/bin/env python3
"""analyze_boot.py - read a WPatch log from a real session and say what happened.

The log is the only evidence a live boot produces, so it has to answer three
questions rather than merely exist:

  1. did the plugin load, and did the movie hooks install? A log where every
     patch reports "off" and a log where the install block was never reached look
     identical unless the status lines are read, so they are read.
  2. did the hooks fire on real Bink calls? "Installed" is a claim about a
     pointer; "a movie opened, advanced frames and closed" is a claim about the
     game. Only the second one is evidence.
  3. with --require-budget-respected, was the fast-forward bounded? Every movie
     that closed must show forced <= budget. This is the check that stands
     between a bounded fast-forward and a hang, so a movie whose close line has no
     matching open line is reported as unverifiable and fails - not knowing is
     not the same as being fine.
  4. with --require-sequence-continues, did the fast-forward leave the movie
     subsystem working? A matched movie whose close line shows a spent bound, a
     frame counter that stopped moving, or the wall cap is one the plugin stopped,
     and the question is whether the GAME recovered from that. Such a movie
     satisfies "bounded", so this is a separate gate rather than one folded into
     the last. It is also no longer a single outcome. An earlier revision of the
     hook forced BinkShouldSkip until forced == budget and overrode the real return
     for the whole run, so being cut at its bound was the only thing it could
     produce - and that is precisely the bug the 05:15 boot reported: the catch-up
     loop only leaves on a zero, so the entire budget ran inside one pump call and
     the screen held one frozen frame for 12s. The hook now yields once per pump
     tick AND stops forcing where the library itself says the film ends, so a
     matched movie ends at its own last frame, or on the wall cap, or on a spent
     budget, and the close line's `frame`/`end`/`stall` say which. See the note in
     check().

What the log cannot answer, and must not be asked to
----------------------------------------------------
Whether the game reached the main menu. No line in this log is about the menu. The
shutdown line is not a substitute: it is written on DLL_PROCESS_DETACH, so a session
killed inside the first startup movie produces it just as a completed one does. That
claim is G10 in the gate ledger and the user confirms it by looking at the screen.
An earlier revision of check() used the shutdown line as evidence that the game "ran
on past the movies", which is how the 2026-09-12 03:07 boot - 2 movies opened, 1
closed, the second left with its bound spent - came to be reported as BUDGET-RESPECTED.

Similarly, the movie table is dumped twice, once after the 180s monitor window and
once at process detach. Only the dump written after the shutdown line says anything
about how the run ended, so slots carry an `at_exit` flag rather than being trusted
by shape. The at-exit dump is then REPORTED and not scored, because the claim it was
once made to carry - "this movie was left mid-fast-forward" - is not decidable from
this log: a spent bound means the plugin had already stopped forcing it, and an unspent
bound is equally consistent with the 30s wall cap having stopped it. Both were read as
that claim at different times and neither supports it. See the note in check().

One class of line in this log is not evidence about the game at all. `advances`, `skips`,
`forced` and the `budget-exhausted` suffix on a close line are every one of them functions
of the frame budget the plugin chose: the close reason is literally `forced >= budget`,
and `advances == forced + 1` is the catch-up loop's own exit iteration rather than anything
about the movie. Those fields restate the bound; they do not measure the film.

The +1 is not even a constant any more. It holds only when the plugin stopped a movie by
spending its budget. A movie that the frame-stall bound stops - the counter in [bink+0xc]
frozen for WP_SKIP_STALL_LIMIT reads - closes with `forced` short of `budget` and the
catch-up loop never ran its exit iteration, so `advances == forced` there. The close line
now carries `frame`, `end` and `stall` alongside, which is what lets a reader tell the
two apart instead of inferring it: the film's own end is `frame + END_MARGIN >= end`, the
library's rule, and a budget that ran out with frames left over is one the plugin cut short.

What is left in the log that the budget cannot manufacture is the movie names, the open
flags, `waits`, the wall-clock `dur`, the frame counters read straight out of the Bink
handle, and the bare fact that an open or a close happened - and the opens and closes are
the game's own calls, which the plugin cannot invent. That is why the sequence check asks
about opens and closes and nothing else.

usage:
  analyze_boot.py --log <path>
  analyze_boot.py --log <path> --require-budget-respected
  analyze_boot.py --log <path> --require-sequence-continues
  analyze_boot.py --log <path> --require-budget-respected --expect-fail
  analyze_boot.py --log <path> --expect-build-id 0x434f9735
  analyze_boot.py --log <path> --expect-build-id-from build/WPatch.asi
  analyze_boot.py --log <path> --require-ui-trace
  analyze_boot.py --log <path> --require-net-trace

Prints BOOT-ANALYSIS-OK, BUDGET-RESPECTED with --require-budget-respected, or
SEQUENCE-CONTINUES with --require-sequence-continues.
--expect-fail inverts the verdict and prints CONTROL-FAILS-AS-EXPECTED when the
log is rejected, which is how the checker proves it can see the defect it guards.

--expect-build-id / --expect-build-id-from bind the run to one artifact
-----------------------------------------------------------------------
The build id a log reports is the only thing in it that says WHICH binary wrote
it. Without one of these flags the analyzer will happily certify a log from any
build, so analysing an archived log against the wrong artifact reads green. The
check is opt-in: with neither flag the behaviour is unchanged, because the
archived superseded log and the fixtures have to keep working in the modes gates
G9a/G9b use. When either flag is supplied the run FAILS if the log's build id
differs from the expectation OR if the log carries no `self: build id=` line at
all - a log that does not identify its artifact must never be accepted as if it
did. --expect-build-id-from reads the PE TimeDateStamp out of a file, so the
ledger can pin the deployed ASI itself instead of a literal that can drift from
the bytes.

--require-ui-trace / --require-net-trace read the wave-24 observations
--------------------------------------------------------------------------
Two questions a single boot has to be able to answer, both of which used to need
someone reading a log by eye. `ui:` is the screen-state trace: a sampler thread
reads one dword at rva 0x359c328 every 250ms and writes a line on every CHANGE,
so a boot that pauses in the main menu and then in a match produces two plateaus
and the question is whether the value differs between them. `net:` is the WinHTTP
observation, and the question is which request ran and whether one failed.

Both are scored on the INSTRUMENT and never on the finding. --require-ui-trace
fails when the sampler never started or wrote no sample; it does NOT fail when the
value never moved, and it does NOT fail when the 256-change cap stopped the
sampler. Both of those are measurements, and reporting either as a defect would
report a fact about the game as a failure of this tool. --require-net-trace fails
when no `net:` line was written at all or a WINHTTP slot refused to hook; it does
NOT fail when a request failed, because that failed request is the candidate a
suppression patch would be written against, and gating on it would gate on the
condition the next change is here to remove.

A log carrying neither subsystem is NORMAL. Every boot archived under
analysis/boots/ predates them, G7/G8/G14/G17 read those boots, and their
verdicts are byte-for-byte what they were before either trace was parsed.

One limit is stated by the report rather than left to be assumed away: no wrapper
in src/patches/net.cpp calls WinHttpQueryHeaders, so the log carries no HTTP
status code. A server that answered 404 or 500 is recorded exactly like one that
answered 200, as ok=1 err=0. "No failing net: line" therefore means no request
failed in TRANSPORT; it does not mean every request succeeded.
"""
import argparse
import os
import re
import sys

NAME = r'((?:[^"\\]|\\.)*)'
# The same shape without a capture group. RE_OPEN and RE_OPEN_FAIL name every field
# including the movie name, because a regex that mixes named and positional groups
# is a trap: adding a named group shifts the positional numbering, so a consumer
# reading group(1) silently starts reading a different field. That is not
# hypothetical - it happened here, and it turned every open's name into the movie's
# own index, which quietly broke the close-to-open budget cross-check.
NAME_INNER = r'(?:[^"\\]|\\.)*'
# The banner gained and then lost a "| build <date> <time>" suffix when the clock
# stamp was removed from the binary, so the suffix is optional rather than
# required. A parser that insists on the old shape reports "the plugin never
# loaded" about a log that plainly shows it loading.
RE_BANNER = re.compile(r"^WPatch (\S+)(?: \| build (.+))?\s*$")
RE_SELF = re.compile(r"^self: build id=0x([0-9a-f]+) checksum=0x([0-9a-f]+) "
                     r"image_size=0x([0-9a-f]+)")
RE_SEH = re.compile(r"^seh: exception handler resolved: (\S+)")
# `SkipMovieNames` is the count of the configured match list, written by log_config()
# in src/main.cpp. It is optional here for the same reason `memory=` is optional on an
# open line: builds before 2026-09-27 did not write it, and every boot archived under
# analysis/boots/ predates it. A log that carries no count parses with names=None, which
# is reported as such and is NOT read as a measurement of the list.
#
# Wave 22 retired the `SkipSplashScreen=` field: src/hooks.cpp records that the
# retail build cannot satisfy the image load the key suppressed, so it was
# taking a probe that could only fail. The field is matched OPTIONALLY here, and
# non-capturing so that nothing in this reader stores a value no build writes
# any more.
#
# Optional rather than deleted, and the reason is the archived boots: every one of
# them that carries a config line at all carries this field too, because every
# build up to this one wrote it, and G7/G8/G14/G17 read one of those logs. A
# regex that simply stopped matching it would leave b.cfg None on all of them,
# check() would skip every clause that depends on the config, and those gates
# would report green on a log this reader had quietly stopped reading - the same
# false green that made `end=` and `polls=` optional in the first place, with the
# sign flipped. The number of archived boots is not written down here on purpose;
# it grows every time a boot is kept, and a count in this comment would be a
# stale one by the next wave.
#
# Deleting the field from the WRITER is the named change. Tolerating it in the
# READER is the cost of not rewriting history, and analysis/boots/ is history.
RE_CFG = re.compile(r"^cfg: Enabled=(\d+) SkipIntroMovies=(\d+) IntroWindowSeconds=(\d+)"
                    r"(?: SkipMovieNames=(\d+))?"
                    r"(?: SkipSplashScreen=\d+)?"
                    r" Diagnostics=(\d+) ConfigVersion=(\d+)")
RE_HOOK_OK = re.compile(r"^hook: (\S+) installed slot=0x([0-9a-f]+) real=(\S+) -> (\S+) \((\S+)\)")
RE_HOOK_BAD = re.compile(r"^hook: (\S+) FAILED - (.+)$")
# Named groups rather than positional ones, and new fields optional. Both choices
# are deliberate.
#
# On 2026-09-12 a `memory=` field was added to the writer and this regex - anchored
# with `$` - stopped matching every `movie: open` line, which would have made the
# next boot report "no movie was opened" on a boot where the feature worked. A
# positional-group regex makes that failure worse rather than better: adding a field
# shifts every index and the fields silently swap places instead of the match
# failing. Named groups mean a new field can be added here without renumbering.
#
# `memory=` is derived from the flags word; `binary=` is derived from the bytes the
# argument actually points at. Keeping both is what lets a log disagree with the
# code's reading of bit 26, instead of only ever agreeing with itself.
# tools/check_log_contract.py fails the build if these two disagree with the format
# strings in the built ASI.
RE_OPEN = re.compile(
    r"^movie: open #(?P<n>\d+) name=\"(?P<name>" + NAME_INNER +
    r")\" flags=0x(?P<flags>[0-9a-f]+)(?: memory=(?P<memory>\d+))?"
    r"(?: binary=(?P<binary>-?\d+))? handle=(?P<handle>\S+)"
    r" matched=(?P<matched>-?\d+) window=(?P<window>-?\d+)"
    # end= is optional because the archived boots this same analyzer parses -
    # 2026-09-12 and 2026-09-27 - predate the field. Requiring it would stop
    # every archived log from parsing and turn G7/G8/G14/G17 red over a change
    # that has nothing to do with them. Same habit as memory= and binary= above.
    r"(?: end=(?P<end>\d+))?"
    r" budget=(?P<budget>\d+) t=(?P<t>\d+)ms$")
RE_OPEN_FAIL = re.compile(
    r"^movie: open FAILED name=\"(?P<name>" + NAME_INNER +
    r")\" flags=0x(?P<flags>[0-9a-f]+)(?: memory=(?P<memory>\d+))?"
    r"(?: binary=(?P<binary>-?\d+))? t=(?P<t>\d+)ms$")
# `polls` is optional so this one regex reads both shapes: logs written before
# 2026-09-26 have no polls= field, and the archived boots still have it. Same
# habit as `stop` below - normalising here beats keeping a second regex.
RE_CLOSE = re.compile(r"^movie: close name=\"" + NAME +
                      r"\" advances=(\d+) waits=(\d+) skips=(\d+) forced=(\d+) "
                      r"(?:polls=(\d+) )?dur=(\d+)ms"
                      r"(?: frame=(\d+) end=(\d+) stall=(\d+))?"
                      r"( ?[a-z-]+)?$")
RE_STATUS = re.compile(r"^status: (.+?) = (installed|off|FAILED|NOT-TRIED)\s*(.*)$")
# Wave 22: the reader for a suppressed image load, and the `splash skip` status
# row behind it, are gone along with the USER32 LoadImageA hook that wrote them.
# The logs under analysis/boots/ still carry both, and they reach the same
# verdict without them: nothing here ever scored one of those lines, so this
# changes no gate - it only stops the report printing a count about a hook that
# is no longer installed.
#
# The shutdown slot dump carries forced and budget side by side, which is a more
# direct statement about the bound than matching an open line to a close line by
# name - and it is written at Diagnostics=0, so it is present on a normal boot.
#
# `frame`, `end` and `stall` are the movie's OWN numbers, read out of the Bink object
# (+0xc, +8 and a count kept by the hook), and they are the one part of these lines the
# plugin's frame budget cannot manufacture. `end` is the frame the library itself treats as
# the end of the film - bink2w64.dll's BinkShouldSkip compares `[bink+0xc] + 2` against it,
# and BinkNextFrame compares `[bink+0xc]` against it - so it settles what the counters never
# could: how long the film actually is, and therefore whether the plugin stopped because the
# film ended or because its own budget ran out. `stall` counts consecutive advances that
# found the frame counter standing still, which is the backstop for a counter that stops
# rather than wraps; it is reported, never scored, because which of the two the counter does
# was not established.
#
# They are OPTIONAL in both regexes, and that is not laxity. Three boot logs written by
# earlier builds are archived under analysis/boots/ and their re-checkability is the whole
# point of archiving them - G7's evidence line says so in as many words. Those logs have
# no frame counters because the build that wrote them had none, and a reader that refused
# them would turn every archived result into a remembered one. A missing field parses as
# None and is REPORTED as such; it is never silently read as a zero. What stops a future
# writer from dropping the fields without anyone noticing is G13, not this regex: G13
# renders the line from the built ASI's own format string and asserts the values come back,
# so a writer that stopped emitting them fails there rather than here.
# The census lines. These are the ONLY evidence that the render-target census ran,
# so the triage reads them rather than inferring from the install-time status row.
#
# `census_source` is the one that decides whether the creation-time descriptor map
# worked: "N answered from the creation-time map" against "N answered by calling
# ID3D12Resource::GetDesc". A boot where the map answered everything means the
# refused vtable slot was bypassed; a non-zero GetDesc figure means resources
# existed that the engine had not just created, so the refusal is still
# load-bearing for those and still unexplained.
RE_CENSUS_SUMMARY = re.compile(r"^gfx: census: (.*)$")
RE_CENSUS_SOURCE = re.compile(r"^gfx: census: descriptor source - (.*)$")
RE_CENSUS_INVARIANT = re.compile(r"^gfx: census: (invariant holds.*|INVARIANT VIOLATED.*)$")
# One described target. Anchored on the line start because the module writes these
# lines many thousands of times and the "census-armed" prose elsewhere contains the
# bare substring "gfx: rtv" - which would make a naive count return 1 on a boot
# that produced nothing at all. That false green is why this is a full-line match.
RE_CENSUS_TARGET = re.compile(r"^gfx: (rtv|dsv) res=.*$")
RE_SLOT = re.compile(r"^slot\[(\d+)\] name=\"" + NAME +
                     r"\" advances=(\d+) waits=(\d+) skips=(\d+) forced=(\d+)/(\d+) "
                     r"matched=(-?\d+) window=(-?\d+) closed=(-?\d+)"
                     r"(?: frame=(\d+) end=(\d+) stall=(\d+))?$")
# The two session summaries. They restate facts that are also written per movie,
# from a different place in the writer, so they are a cross-check rather than a
# convenience: `session:` counts every open of the run and survives slot reuse,
# while the `slot[...]` lines describe only what the table still holds at the
# moment it is dumped.
RE_LIVE_TABLE = re.compile(r"^slots \(live table\): (\d+) open, (\d+) matched, (\d+) advances, "
                           r"(\d+) forced \(budget (\d+) per movie\)$")
RE_SESSION_TOTALS = re.compile(r"^session: (\d+) movie\(s\) opened, (\d+) fast-forwarded, "
                               r"(\d+) advances, (\d+) forced advances, (\d+) not matched$")
RE_MONITOR = re.compile(r"^monitor: ")
RE_FAULT = re.compile(r"^FAULT: ")
RE_SHUTDOWN = re.compile(r"^shutdown: ")
# The complete fault count for the session. A `FAULT:` line is written for the
# FIRST fault only - log.cpp stays quiet after that on purpose, because a faulting
# hook can run tens of thousands of times a second and a log line per fault would
# itself become the failure. So the shutdown line is the only place the total
# appears, and a checker that read only `FAULT:` would accept a session with any
# number of faults.
RE_SHUTDOWN_FAULTS = re.compile(r"hook faults seen this session: (\d+)")
RE_SELFTEST_DONE = re.compile(r"^selftest: done - (\d+) passed, (\d+) failed")
# Burst timing. A "burst" is one run of consecutive forced advances - the game's catch-up
# loop entered, kept turning because the hook returned 1, and left when it stopped forcing.
# One line is written per completed run.
#
# WHY THESE LINES EXIST, because they are the only lines in this log whose purpose is to
# price the feature rather than to prove it ran. The 06:15 boot measured 830 advances in
# 17531 ms for movie #1 and could not say where the time went: every other field here is a
# COUNT, and a count has no clock in it. `dur` on a close line is one wall-clock number for a
# whole movie and cannot separate time spent decoding from time spent waiting for the game to
# come back - two explanations with different fixes. Summing `dur` and `since` over these
# lines does separate them, and the arithmetic is exact rather than approximate:
#
#     sum(dur) + sum(since) == last line's t - the movie's open t
#
# because each run's `since` is measured from the previous run's end and the first one from
# the movie's open. check() asserts that identity, so a writer that lost or double-counted a
# run is caught here rather than being read as a measurement. See GATES.md R10.
RE_BURST = re.compile(r"^burst #(\d+) open=(\d+) name=\"" + NAME +
                      r"\" frames=(\d+) dur=(\d+)ms since=(\d+)ms polls=(\d+) t=(\d+)ms$")
RE_BURST_CAP = re.compile(r"^burst: further runs for name=\"" + NAME +
                          r"\" are not logged \(per-movie cap (\d+)\)")
# ---------------------------------------------------------------------------
# Wave 24: the screen-state trace and the network observation, both written by
# src/patches/net.cpp. Every `wp_logf` format string in that file that this
# reader uses is pinned below, read off the source rather than paraphrased -
# the shape of a log line is the part a reader scans by eye, and a paraphrase
# here would parse a line the writer never emits while rejecting one it does.
#
# Both subsystems are OBSERVATION: no patch depends on either. So a log with
# none of these lines is a normal log - every archived boot under
# analysis/boots/ predates them - and every clause that scores them below is
# opt-in. Nothing here may be added to the unconditional checks.
#
# Named groups, for the reason spelled out above RE_OPEN: a field added to one
# of these lines later must not renumber the fields already read here.
#
# `change N/M` is read because M is the cap the sampler stopped at, and N is how
# close this session came to it. The `t=` on a sample line is read because the
# question this trace exists to answer is about two PLATEAUS, and a plateau is
# an interval: the time between one change and the next.
RE_UI_STATE = re.compile(r"^ui: screen-state rva 0x(?P<rva>[0-9a-f]+) = (?P<value>\d+) "
                         r"\(t=(?P<t>\d+)ms, change (?P<change>\d+)/(?P<cap>\d+)\)$")
RE_UI_SAMPLER_STARTED = re.compile(r"^ui: screen-state sampler started "
                                  r"\(tid=(?P<tid>\d+)\) on rva 0x(?P<rva>[0-9a-f]+) "
                                  r"every (?P<every>\d+)ms - ")
RE_UI_SAMPLER_REFUSED = re.compile(r"^ui: screen-state sampler REFUSED - "
                                   r"rva 0x(?P<rva>[0-9a-f]+) \+ 4 is past the host image "
                                   r"\((?P<image>\d+) bytes\)")
RE_UI_SAMPLER_STOPPED = re.compile(r"^ui: screen-state sampler STOPPED after "
                                   r"(?P<changes>\d+) changes - ")
RE_UI_SAMPLER_FAILED = re.compile(r"^ui: screen-state sampler FAILED to start "
                                  r"\(gle=(?P<gle>\d+)\)")
# The path in a request line is `.*?` rather than `\S+` because the writer
# truncates a field at 96 characters rather than at a space, so a long path CAN
# arrive with a space in it. Matching it as a non-space run would silently drop
# every request over that length.
RE_NET_INSTALLED = re.compile(r"^net: observation installed on (?P<slots>\d+) "
                              r"WINHTTP slot\(s\)")
RE_NET_REFUSED = re.compile(r"^net: (?P<fn>\S+) refused - (?P<why>.+)$")
RE_NET_CRACK = re.compile(r"^net: crack url=\"(?P<url>.*)\"$")
RE_NET_CONNECT = re.compile(r"^net: connect host=(?P<host>\S+) port=(?P<port>\d+) "
                            r"handle=(?P<handle>\S+)$")
RE_NET_REQUEST = re.compile(r"^net: request (?P<verb>\S+) (?P<host>\S+) (?P<path>.*?) "
                            r"handle=(?P<handle>\S+)$")
RE_NET_SEND = re.compile(r"^net: send handle=(?P<handle>\S+) headers=(?P<headers>\d+) "
                         r"body=(?P<body>\d+)$")
RE_NET_RECEIVE = re.compile(r"^net: receive handle=(?P<handle>\S+) ok=(?P<ok>-?\d+) "
                            r"err=(?P<err>\d+)$")


def opt_int(value):
    """An optional numeric group: absent stays None rather than becoming 0.

    The distinction matters. `memory=0` and "this log predates the memory field"
    are different statements, and collapsing them would let a log with no evidence
    read as a log with negative evidence.
    """
    return None if value is None else int(value)


# How close to its end frame the library considers a movie finished. This is not a
# convention invented here: bink2w64.dll's own BinkShouldSkip (export 0x38b0) does
#
#     0x38d3  mov eax, [rcx + 0xc]      ; current frame
#     0x38d6  add eax, 2
#     0x38d9  cmp eax, [rcx + 8]        ; the movie's end frame
#     0x38dc  jae 0x38f2                ; -> return 0, do NOT skip
#
# and src/wpatch.h carries the same constant as WP_SKIP_END_MARGIN, where the hook uses it
# to decide when to stop forcing. It is duplicated here rather than read from the header
# because this tool must be able to read a log whose writer it did not compile - but the
# two are pinned together by check_log_contract.py, which fails if the ASI's own `end=`
# field stops being rendered, and by the display below, which says out loud which side of
# the margin a close line fell on instead of leaving it to be recomputed by hand.
END_MARGIN = 2

RE_MIN_SKIP_FRAMES = re.compile(r"^#define\s+WP_MOVIE_MIN_SKIP_FRAMES\s+(\d+)u\s*$", re.M)
RE_OPEN_MEMORY = re.compile(r"^#define\s+WP_BINK_OPEN_MEMORY\s+(0[xX][0-9a-fA-F]+)u\s*$", re.M)


def _read_hooks_cpp():
    """The one copy of src/hooks.cpp that every derived constant below is read out of.

    Shared so there is a single place that decides what "read it from the source"
    means, including what happens when the source cannot be read.
    """
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                        os.pardir, "src", "hooks.cpp")
    try:
        with open(path, encoding="utf-8", errors="replace") as fh:
            return fh.read(), path
    except OSError as exc:
        raise SystemExit("cannot read %s: %s" % (path, exc))


def _read_threshold():
    """Read WP_MOVIE_MIN_SKIP_FRAMES out of src/hooks.cpp.

    A literal here is the same defect check_doc_artifacts.py exists to remove: a
    copy of a number that someone changes in one place and forgets in the other.
    When the constant moves, a stale copy does not fail loudly - it reports the
    rule as broken on every boot, and a check that cries wolf is a check that
    gets ignored. Raising is the right failure: a boot is worth more than a
    convenience.
    """
    text, path = _read_hooks_cpp()
    m = RE_MIN_SKIP_FRAMES.search(text)
    if m is None:
        raise SystemExit(
            "%s does not define WP_MOVIE_MIN_SKIP_FRAMES as <digits>u - the length-rule "
            "cross-check has no threshold to compare against, and inventing one here is "
            "the mistake this reader exists to prevent" % path)
    return int(m.group(1))


def _read_memory_mask():
    """Read WP_BINK_OPEN_MEMORY - the flags bit that means "this movie is in memory".

    Derived rather than written out here, for the reason _read_threshold gives, and
    because the alternative is worse than a stale number: this bit is the
    DISCRIMINATOR the tool judges the log against, so a copy that drifts does not
    merely report a stale number, it reports a contradiction that is not there.
    """
    text, path = _read_hooks_cpp()
    m = RE_OPEN_MEMORY.search(text)
    if m is None:
        raise SystemExit(
            "%s does not define WP_BINK_OPEN_MEMORY as 0x<u - the memory-backed "
            "cross-check has no bit to compare the log's flags word against, and "
            "inventing one here is the mistake this reader exists to prevent" % path)
    return int(m.group(1), 16)


# The length rule itself: with no configured name list, a film matches exactly when
# it is at least this long. See wp_movie_matches() in src/hooks.cpp.
LENGTH_RULE_MIN_FRAMES = _read_threshold()

# The bit in BinkOpen's flags word that says the first argument is a pointer to the
# file image rather than a name. hook_BinkOpen() derives `memory` from it, so this is
# the same number read from the same source and the two cannot drift apart.
BINK_OPEN_MEMORY_MASK = _read_memory_mask()
BINK_OPEN_MEMORY_BIT = BINK_OPEN_MEMORY_MASK.bit_length() - 1


def movie_reached_end(rec):
    """Did this movie stop because the film ended, rather than because a bound fired?

    False when the log predates the frame counters, because the question is then
    undecidable - and an undecidable question must not be answered "yes".
    """
    if rec.get("frame") is None or rec.get("end") is None:
        return False
    return (rec["frame"] + END_MARGIN) >= rec["end"]


def normalize_build_id(text):
    """Normalise a build id to lowercase hex with no `0x` prefix.

    Accepts both `0x434f9735` and a bare `434f9735`, because the value is copied
    from a log in the first shape and typed from a ledger in the second. Anything
    that is not hex is rejected here rather than silently compared as a string:
    a typo in the expectation would otherwise read as "the log is from the wrong
    build" and send someone hunting a defect in the artifact.
    """
    s = text.strip()
    if s[:2].lower() == "0x":
        s = s[2:]
    s = s.lower()
    if not s or any(c not in "0123456789abcdef" for c in s):
        raise ValueError("%r is not a hexadecimal build id (expected e.g. 0x434f9735)" % text)
    return s


def read_pe_timestamp(path):
    """Return the PE TimeDateStamp of `path` as lowercase hex with no `0x` prefix.

    The build id a boot log reports is the module's own PE timestamp: G1 in the
    gate ledger records that the clock was removed from the binary and /Brepro
    used, so the timestamp is content-derived rather than a build-time constant.
    Reading it back from the deployed file is what lets a gate pin the ARTIFACT
    instead of a literal, because the expectation is then taken from the same
    bytes the game will load and cannot silently drift away from them.

    Raises ValueError, naming the path, for anything that is not a readable PE
    image - a missing file, a short file, a bad signature, or a file that ends
    before the timestamp. The caller turns that into a hard failure: a run that
    cannot establish its expectation must not fall back to checking nothing.
    """
    try:
        with open(path, "rb") as fh:
            head = fh.read(0x40)
            if len(head) < 0x40:
                raise ValueError("%s is not a PE image: it is too short to hold a DOS "
                                 "header (%d bytes)" % (path, len(head)))
            e_lfanew = int.from_bytes(head[0x3C:0x40], "little")
            fh.seek(e_lfanew)
            sig = fh.read(4)
            if sig != b"PE\0\0":
                raise ValueError("%s is not a PE image: no 'PE\\0\\0' signature at offset "
                                 "0x%x (found %r)" % (path, e_lfanew, sig))
            # The timestamp sits at e_lfanew + 8: 4 bytes of signature, then the
            # COFF header's Machine (u16) and NumberOfSections (u16). Reading on
            # from just after the signature would land on those two fields and
            # return 0x0005_8664 for a valid x64 image - a wrong number that looks
            # plausible, which is exactly the failure mode this flag exists to stop.
            fh.seek(e_lfanew + 8)
            stamp = fh.read(4)
            if len(stamp) < 4:
                raise ValueError("%s is not a PE image: the file ends before the PE "
                                 "TimeDateStamp" % path)
            return format(int.from_bytes(stamp, "little"), "x")
    except OSError as exc:
        raise ValueError("cannot read %s: %s" % (path, exc))


def check_build_id(b, expected_build_id):
    """Problems for a log that does not come from the build this run expects.

    Both directions are failures, and the second one is the easy one to forget:
    a log with no `self: build id=` line cannot be tied to ANY artifact, so it
    must not be accepted merely because there is nothing to disagree with.
    `expected_build_id` is an int, and both sides are compared as ints, so a
    leading zero in either spelling does not turn an agreeing pair into a mismatch.
    """
    want = format(expected_build_id, "08x")
    if b.build_id is None:
        return ["the log has no 'self: build id=' line, so it does not identify the "
                "artifact this run expected (0x%s) - a log that names no build cannot be "
                "tied to one" % want]
    got = format(int(b.build_id, 16), "08x")
    if got != want:
        return ["the log is from build 0x%s but this run expected 0x%s" % (got, want)]
    return []


def pair_opens_to_closes(b):
    """Pair each close with the OLDEST unmatched open of the same name.

    Order matters, and the obvious implementation gets it wrong. Binding every close to
    the newest open of that name - `[o for o in b.opens if o["name"] == c["name"]][-1]` -
    makes a movie that was opened twice with different budgets mis-pair. A menu video
    re-opened after the intro window is the realistic case: opened at t=12s with the
    in-window budget, then again at t=95s with the out-of-window one. An audit built that
    log and the analyzer reported "the fast-forward was NOT bounded" about a session where
    nothing was wrong - a false failure, and a boot spent chasing it.

    FIFO is the correct pairing for a sequential open/close log, and it is what the writer
    does: BinkOpen and BinkClose come in pairs in time order. Returns a list parallel to
    b.closes, holding the paired open or None where the log gives no open for that close.
    """
    queues = {}
    for o in b.opens:
        queues.setdefault(o["name"], []).append(o)
    paired = []
    for c in b.closes:
        queue = queues.get(c["name"])
        paired.append(queue.pop(0) if queue else None)
    return paired


class Boot:
    def __init__(self):
        self.version = None
        self.build = None
        self.build_id = None
        self.seh_ok = None
        self.cfg = None
        self.hooks = {}          # label -> slot
        self.hook_failures = []  # (label, reason)
        self.status = {}         # what -> (word, detail)
        self.opens = []          # dicts
        self.open_failures = []
        self.closes = []         # dicts
        self.slots = []          # slot dump: forced/budget per movie, tagged at_exit
        self.live = None         # the "slots (live table):" summary
        self.session = None      # the "session:" totals
        self.slot_dumps = 0      # how many times the movie table was dumped
        self.monitor_lines = 0
        self.faults = 0
        # The render-target census. This is the WHOLE POINT of the gfx module, and
        # until this was added the triage reported "gfx-census installed ... census
        # live, dispatch unfired" - a static install-time message - and then said
        # nothing about what the census actually observed. A boot that ran perfectly
        # and described nothing looked identical to a boot that never worked.
        self.census = {}            # the "census: ..." summary line, verbatim
        self.census_source = None   # the "descriptor source - ..." line
        self.census_targets = []    # per-resource "gfx: rtv|dsv res=" lines
        self.census_invariant = None  # "invariant holds" / "INVARIANT VIOLATED"
        self.census_cap = False     # the descriptor map reported CAP REACHED
        self.shutdown = False
        self.shutdown_faults = None
        self.selftest = None
        self.bursts = []         # burst-timing lines, in the order written
        self.burst_caps = []     # (name, cap) for a movie whose later runs were not logged
        # Wave 24, the screen-state trace. `ui_states` holds one entry per CHANGE, in the
        # order written, each carrying the value, the millisecond it was seen at, and the
        # sampler's own change counter. The other four hold the one-off lines: the sampler
        # announcing itself, the install-time refusal, a CreateThread that failed, and the
        # cap stopping the thread. All four default to None because "the log does not carry
        # this line" and "this line says 0" are different facts.
        self.ui_states = []
        self.ui_sampler = None         # {tid, rva, every} from `sampler started`
        self.ui_refused = None         # {rva, image} from `sampler REFUSED`
        self.ui_sampler_failed = None  # gle from a sampler thread that never started
        self.ui_stopped = None         # changes, at the point the cap stopped the sampler
        # Wave 24, the network observation. Requests and receives are the two that can fail;
        # crack/connect/send carry the context that names WHICH request a failed receive
        # belongs to, because a handle on its own says nothing.
        self.net_installed = None
        self.net_refused = []
        self.net_crack = []
        self.net_connects = []
        self.net_requests = []
        self.net_sends = []
        self.net_receives = []


def parse(path):
    b = Boot()
    try:
        text = open(path, "r", encoding="utf-8", errors="replace").read()
    except OSError as exc:
        print(f"BOOT-ANALYSIS-FAILED: cannot read {path}: {exc}")
        sys.exit(1)

    for raw in text.splitlines():
        line = raw.rstrip("\r")
        if not line:
            continue

        m = RE_BANNER.match(line)
        if m:
            b.version, b.build = m.group(1), m.group(2)
            continue
        m = RE_SELF.match(line)
        if m:
            b.build_id = m.group(1)
            continue
        m = RE_SEH.match(line)
        if m:
            b.seh_ok = m.group(1).lower().startswith("yes")
            continue
        m = RE_CFG.match(line)
        if m:
            b.cfg = dict(zip(
                ("enabled", "skip_intro", "window", "names", "diag", "version"),
                (opt_int(x) for x in m.groups())))
            continue
        m = RE_HOOK_OK.match(line)
        if m:
            b.hooks[m.group(1)] = int(m.group(2), 16)
            continue
        m = RE_HOOK_BAD.match(line)
        if m:
            b.hook_failures.append((m.group(1), m.group(2)))
            continue
        m = RE_OPEN.match(line)
        if m:
            b.opens.append({"n": int(m.group("n")), "name": m.group("name"),
                            "flags": int(m.group("flags"), 16),
                            "memory": opt_int(m.group("memory")),
                            "binary": opt_int(m.group("binary")),
                            "matched": int(m.group("matched")),
                            "window": int(m.group("window")),
                            # Absent on the archived boots, hence 0 rather than None:
                            # this is a frame count and a count of zero is a real
                            # value, so a missing field is normalised to it and the
                            # open line is judged on its other fields.
                            "end": int(m.group("end")) if m.group("end") else 0,
                            "budget": int(m.group("budget")), "t": int(m.group("t"))})
            continue
        m = RE_OPEN_FAIL.match(line)
        if m:
            b.open_failures.append(m.group("name"))
            continue
        m = RE_CLOSE.match(line)
        if m:
            # `stop` is the writer's own word for what ended the fast-forward, and it is kept
            # as a string rather than a boolean because there are four of them now and they
            # mean different things: a spent budget is the plugin's bound, while
            # `at-last-frame` is the movie having genuinely finished. The value is stripped
            # because the current writer emits a leading space and the older one did not -
            # normalising here is what lets one regex read both. `exhausted` survives for
            # the checks that only ever cared about the budget case.
            stop = (m.group(11) or "").strip()
            b.closes.append({"name": m.group(1), "advances": int(m.group(2)),
                             "waits": int(m.group(3)), "skips": int(m.group(4)),
                             "forced": int(m.group(5)),
                             # polls is the forced ShouldSkip returns, kept apart from
                             # forced so a reader can tell a budget spent on real frames
                             # from one spent spinning. None, not 0, when the log
                             # predates the field - see the note on frame below.
                             "polls": opt_int(m.group(6)),
                             "dur": int(m.group(7)),
                             # None, not 0, for a log written before the frame counters
                             # existed. A zero would be a claim about the movie; None is the
                             # absence of one, and the report says which.
                             "frame": opt_int(m.group(8)),
                             "end": opt_int(m.group(9)),
                             "stall": opt_int(m.group(10)), "stop": stop,
                             "exhausted": stop == "budget-exhausted"})
            continue
        m = RE_STATUS.match(line)
        if m:
            b.status[m.group(1)] = (m.group(2), m.group(3).strip())
            continue
        # The census. Checked with full-line regexes and no fallthrough, so a
        # `census:` line is never also counted as a described target.
        #
        # `census_source` is what decides whether the creation-time descriptor map
        # worked: "N answered from the creation-time map" against "N answered by
        # calling ID3D12Resource::GetDesc". A boot where the map answered everything
        # means the refused vtable slot was bypassed; a non-zero GetDesc figure
        # means resources existed that the engine had not just created, so the
        # refusal is still load-bearing for those and still unexplained.
        if RE_CENSUS_TARGET.match(line):
            b.census_targets.append(line)
            continue
        # NOTE: the mixed-log test is NOT here, and putting it here was a bug.
        # A whole-file consistency claim cannot be made while streaming: on a
        # HEALTHY boot the target lines are emitted through the session and the
        # summary arrives at shutdown, at which point census_source is still None -
        # and the descriptor line that would clear it is one line further on. Tested
        # at scan time this fired on every GOOD log. It lives in _print_census,
        # which runs after the file has been fully read.
        #
        # CAP REACHED is tested BEFORE the specific line types, because the text
        # rides on the DESCRIPTOR SOURCE line and not on the summary - and that line
        # matches RE_CENSUS_SOURCE and continues, so a check living in the summary
        # branch never runs. That was a real bug in this file, found by TESTING the
        # branch rather than by reading it: the warning silently did not print for
        # the one case it exists to warn about.
        if "CAP REACHED" in line:
            b.census_cap = True
        m = RE_CENSUS_SOURCE.match(line)
        if m:
            b.census_source = m.group(1).strip()
            continue
        m = RE_CENSUS_INVARIANT.match(line)
        if m:
            b.census_invariant = m.group(1).strip()
            continue
        m = RE_CENSUS_SUMMARY.match(line)
        if m:
            b.census["summary"] = m.group(1).strip()

            continue
        m = RE_SLOT.match(line)
        if m:
            # `at_exit` is positional, and it has to be. The movie table is dumped from
            # two places in main.cpp - once after the 180s monitor window, once on
            # DLL_PROCESS_DETACH - so a slot with closed=0 in the FIRST dump is a movie
            # that is simply still playing, not a movie the session ended inside. Only
            # a dump written after the shutdown line says anything about how the run
            # ended.
            b.slots.append({"i": int(m.group(1)), "name": m.group(2),
                            "advances": int(m.group(3)), "waits": int(m.group(4)),
                            "skips": int(m.group(5)), "forced": int(m.group(6)),
                            "budget": int(m.group(7)), "matched": int(m.group(8)),
                            "window": int(m.group(9)), "closed": int(m.group(10)),
                            # The movie's own numbers. Kept on the slot as well as on the
                            # close line because a slot dumped at exit for a movie that
                            # never closed is the one place these survive at all. None on a
                            # log written before the counters existed - see the note on
                            # RE_SLOT.
                            "frame": opt_int(m.group(11)),
                            "end": opt_int(m.group(12)),
                            "stall": opt_int(m.group(13)),
                            "at_exit": b.shutdown,
                            # The live-table line is written after the slot lines of the
                            # same dump, so a slot seen while N dumps have completed
                            # belongs to dump N+1. Without this the cross-check in
                            # check() would compare the last summary against slots from
                            # an earlier dump and report a writer bug that is not there.
                            "dump": b.slot_dumps + 1})
            continue
        m = RE_LIVE_TABLE.match(line)
        if m:
            b.slot_dumps += 1
            b.live = {"open": int(m.group(1)), "matched": int(m.group(2)),
                      "advances": int(m.group(3)), "forced": int(m.group(4)),
                      "budget": int(m.group(5)), "at_exit": b.shutdown,
                      "dump": b.slot_dumps}
            continue
        m = RE_SESSION_TOTALS.match(line)
        if m:
            b.session = {"opens": int(m.group(1)), "matched": int(m.group(2)),
                         "advances": int(m.group(3)), "forced": int(m.group(4)),
                         "not_matched": int(m.group(5))}
            continue
        if RE_MONITOR.match(line):
            b.monitor_lines += 1
            continue
        if RE_FAULT.match(line):
            b.faults += 1
            continue
        if RE_SHUTDOWN.match(line):
            b.shutdown = True
            m = RE_SHUTDOWN_FAULTS.search(line)
            if m:
                b.shutdown_faults = int(m.group(1))
            continue
        m = RE_SELFTEST_DONE.match(line)
        if m:
            b.selftest = (int(m.group(1)), int(m.group(2)))
            continue
        m = RE_BURST.match(line)
        if m:
            b.bursts.append({"index": int(m.group(1)), "open": int(m.group(2)),
                             "name": m.group(3), "frames": int(m.group(4)),
                             "dur": int(m.group(5)), "since": int(m.group(6)),
                             "polls": int(m.group(7)), "t": int(m.group(8))})
            continue
        m = RE_BURST_CAP.match(line)
        if m:
            b.burst_caps.append((m.group(1), int(m.group(2))))
            continue
        m = RE_UI_STATE.match(line)
        if m:
            b.ui_states.append({"rva": int(m.group("rva"), 16),
                                "value": int(m.group("value")),
                                "t": int(m.group("t")),
                                "change": int(m.group("change")),
                                "cap": int(m.group("cap"))})
            continue
        m = RE_UI_SAMPLER_STARTED.match(line)
        if m:
            b.ui_sampler = {"tid": int(m.group("tid")),
                            "rva": int(m.group("rva"), 16),
                            "every": int(m.group("every"))}
            continue
        m = RE_UI_SAMPLER_REFUSED.match(line)
        if m:
            b.ui_refused = {"rva": int(m.group("rva"), 16),
                            "image": int(m.group("image"))}
            continue
        m = RE_UI_SAMPLER_STOPPED.match(line)
        if m:
            b.ui_stopped = int(m.group("changes"))
            continue
        m = RE_UI_SAMPLER_FAILED.match(line)
        if m:
            b.ui_sampler_failed = int(m.group("gle"))
            continue
        m = RE_NET_INSTALLED.match(line)
        if m:
            b.net_installed = int(m.group("slots"))
            continue
        m = RE_NET_REFUSED.match(line)
        if m:
            b.net_refused.append((m.group("fn"), m.group("why")))
            continue
        m = RE_NET_CRACK.match(line)
        if m:
            b.net_crack.append(m.group("url"))
            continue
        m = RE_NET_CONNECT.match(line)
        if m:
            b.net_connects.append({"host": m.group("host"), "port": int(m.group("port")),
                                   "handle": m.group("handle")})
            continue
        m = RE_NET_REQUEST.match(line)
        if m:
            b.net_requests.append({"verb": m.group("verb"), "host": m.group("host"),
                                   "path": m.group("path"), "handle": m.group("handle")})
            continue
        m = RE_NET_SEND.match(line)
        if m:
            b.net_sends.append({"handle": m.group("handle"),
                                "headers": int(m.group("headers")),
                                "body": int(m.group("body"))})
            continue
        m = RE_NET_RECEIVE.match(line)
        if m:
            b.net_receives.append({"handle": m.group("handle"), "ok": int(m.group("ok")),
                                   "err": int(m.group("err"))})
            continue
    return b


def burst_by_movie(b):
    """Per-open burst aggregates, in the order the runs first appear.

    Grouped by the OPEN NUMBER rather than by name, because a name is not an identity: the
    plugin matches any movie opened inside IntroWindowSeconds, so the same movie can be
    opened twice in one session and its two sets of runs would otherwise be summed together -
    which silently breaks the run-to-run chain the arithmetic below depends on. The name is
    carried alongside for the report, and the open number is what the checks use.

    `inside_ms` is the time the plugin spent inside the game's catch-up loop and `between_ms`
    the time it spent waiting for the game to come back; together they account for the window
    from the movie's open to its last logged run. `truncated` marks an open whose later runs
    were suppressed by WP_BURST_LOG_MAX, which is reported rather than silently summed over.
    """
    order, agg = [], {}
    for x in b.bursts:
        key = (x["open"], x["name"])
        a = agg.get(key)
        if a is None:
            a = {"open": x["open"], "name": x["name"], "lines": 0, "frames": 0,
                 "inside_ms": 0, "between_ms": 0, "polls": 0, "first_t": None, "last_t": None,
                 "first_dur": None, "first_since": None, "indices": [], "zero_runs": [],
                 "max_frames": 0,
                 # The instrument's blind spot, carried explicitly. `covered_ms` is the span the
                 # run lines can see (the open to the last run); `tail_ms` is what follows it,
                 # which no run line can time because nothing follows it to measure against.
                 # `lifetime_ms` is the movie's own open-to-close duration from the close line.
                 # These are None, not 0, when there is no close to bound them: a zero would be
                 # a claim that the tail was measured and was empty.
                 "open_t": None, "close_t": None, "lifetime_ms": None,
                 "covered_ms": None, "tail_ms": None, "closed": False,
                 "waits": None, "advances": None, "close_forced": None}
            agg[key] = a
            order.append(a)
        a["lines"] += 1
        a["frames"] += x["frames"]
        a["inside_ms"] += x["dur"]
        a["between_ms"] += x["since"]
        a["polls"] += x["polls"]
        a["indices"].append(x["index"])
        a["max_frames"] = max(a["max_frames"], x["frames"])
        # Kept per run rather than inferred from `frames < lines` at the end. That aggregate
        # test is NOT equivalent: two runs of 0 and 2 frames sum to 2 and pass it, so a line
        # written for a run that never happened would hide behind a real one. The writer cannot
        # emit frames=0 - a run is only opened by a forced advance - so this is a check on a
        # corrupt or fabricated log, and it has to be able to see the single bad line.
        if x["frames"] == 0:
            a["zero_runs"].append(x["index"])
        if a["first_t"] is None:
            a["first_t"], a["first_dur"], a["first_since"] = x["t"], x["dur"], x["since"]
        a["last_t"] = x["t"]
    capped = {n for n, _ in b.burst_caps}
    # open number -> (open line, close line), via the same FIFO pairing the other checks use, so
    # a movie opened twice with different budgets cannot have its tail bound by the wrong close.
    closes_by_open = {}
    for c, o in zip(b.closes, pair_opens_to_closes(b)):
        if o is not None:
            closes_by_open[o["n"]] = (o, c)
    for a in order:
        a["truncated"] = a["name"] in capped
        a["contiguous"] = a["indices"] == list(range(1, len(a["indices"]) + 1))
        # The FIRST run's `since` is a different quantity from all the others, so it is split
        # out rather than left inside `between`. For run 1 it is the time from the movie's open
        # to the plugin's first forced advance - the game reaching this movie's first tick -
        # while every later `since` is a re-entry gap. Folding the two together would let a slow
        # first tick be read as "the pump is not coming back", which names the wrong lever: a
        # larger WP_SKIP_PER_TICK cannot shorten a gap that happens BEFORE the first burst, and
        # a seek would not either. `between_ms` keeps the full sum so the telescoping identity
        # is unchanged; `between_gap_ms` is the inter-run part, and `first_gap_ms` the other.
        a["first_gap_ms"] = a["first_since"]
        a["between_gap_ms"] = a["between_ms"] - a["first_since"]
        # How much of the movie's life the run lines actually cover. Measured on the first real
        # boot of this instrument (2026-09-12 07:50) the answer was 781ms out of 22140ms - 3.5%
        # - while the report printed inside/between as if they had priced the movie, and the
        # READING under them pointed at a seek. It pointed the wrong way, because the cost was
        # in the 21.4s the instrument cannot see. So the denominator is now computed and printed
        # rather than left to the reader's assumption.
        a["open_t"] = a["first_t"] - a["first_dur"] - a["first_since"]
        pair = closes_by_open.get(a["open"])
        if pair is not None:
            o, c = pair
            a["open_t"] = o["t"]
            a["close_t"] = o["t"] + c["dur"]
            a["lifetime_ms"] = c["dur"]
            a["covered_ms"] = a["last_t"] - o["t"]
            a["tail_ms"] = a["close_t"] - a["last_t"]
            a["closed"] = True
            # The close line's own counters, so the tail can be described in the game's terms
            # rather than only in milliseconds. `waits` is one BinkWait call per pump tick, so
            # waits/lifetime is the rate the game was still pumping this movie while the run
            # lines had nothing left to say - which is the difference between "the game moved
            # on" and "the game kept presenting a finished film".
            a["waits"] = c["waits"]
            a["advances"] = c["advances"]
            a["close_forced"] = c["forced"]
    return order


def _print_census(b):
    """Report the render-target census - the thing the gfx module exists to do.

    Without this the triage printed the install-time status row ("gfx-census
    installed ... census live, dispatch unfired") and stopped, which is a static
    message. A boot where the census ran and described every target, a boot where
    it ran and described nothing, and a boot where it never ran at all were all
    indistinguishable in the output - so the one boot that answers the depth-buffer
    question produced a report that did not contain the answer.

    The formats are printed in full, and deliberately not summarised. G6d needs
    the exact DXGI_FORMAT of each target and the next step is a dispatch bound to
    one of them, so "several R8G8B8A8 targets" would be less useful than the lines
    themselves. The cap is 40 lines: past that a reader wants the distinct formats
    rather than 400 near-identical rows, and the count is stated either way so the
    truncation can never read as "that was all of them".
    """
    has_any = (b.census or b.census_source or b.census_targets
               or b.census_invariant)
    if not has_any:
        print("  census:      NO CENSUS LINES IN THIS LOG.")
        print("                 The gfx module reports 'census live' at install time,")
        print("                 which is a static message. Its absence here means the")
        print("                 census did not run - not that it ran and found nothing.")
        return
    if b.census.get("summary"):
        print(f"  census:      {b.census['summary']}")
    if b.census_source:
        print(f"  descriptor:  {b.census_source}")
    if b.census_cap:
        print("                 ^ CAP REACHED: the creation-time map filled up, so later")
        print("                   resources were NOT recorded and fell back to GetDesc.")
        print("                   A non-zero GetDesc figure with this flag is a DROPPED")
        print("                   RECORD, not a refusal.")
    if b.census_invariant:
        if b.census_invariant.startswith("INVARIANT VIOLATED"):
            print(f"  CENSUS:      {b.census_invariant}")
            print("                 The counters contradict each other. Every count in the")
            print("                 summary above is UNPROVEN - do not read a target list off")
            print("                 this boot.")
        else:
            print(f"  census:      {b.census_invariant}")
    n = len(b.census_targets)
    b.census_mixed = bool(n) and not b.census_source
    if b.census_mixed:
        print("MIXED-LOG: a target list with no descriptor-source line cannot come "
              "from one run - the %d format(s) below and the summary are from "
              "different builds. Re-boot and re-run on a fresh WPatch.log. Do NOT "
              "bind G6d to these." % n)
    print(f"  targets:     {n} described (this is what G6d needs)")
    for line in b.census_targets[:40]:
        print(f"                 {line}")
    if n > 40:
        print(f"                 ... {n - 40} more line(s) not shown.")


def length_rule_disagreements(opens):
    """Films whose matched flag disagrees with the length rule.

    Returns (offenders, checked): the films that disagree - as the open-line dicts
    themselves - and how many films could be checked at all. A film with no
    recorded frame count is not counted either way - the archived boots predate
    the field, and "the rule did not apply" is not the same finding as "the rule
    was applied wrongly".

    The offenders come back whole rather than as a count because the verdict needs
    to name them: "2 decisions disagree" tells a reader there is something to look
    at, while "INTRO_A.bk2 has end=300, so the rule required matched=0 and the open
    line says matched=1" is the finding.
    """
    offenders = []
    checked = 0
    for o in opens:
        end = o.get("end") or 0
        if end <= 0:
            continue
        checked += 1
        if bool(o.get("matched")) != (end >= LENGTH_RULE_MIN_FRAMES):
            offenders.append(o)
    return offenders, checked


def configured_name_count(b):
    """How many names this session's match list holds, per the log's own config line.

    None means the line carries no SkipMovieNames count at all: builds before
    2026-09-27 did not write one, and neither did anything archived under
    analysis/boots/.

    None and 0 are DIFFERENT FACTS and are kept apart all the way through. 0 is the
    ASI reporting that it read zero names, which makes the length rule the whole
    decision and licenses a verdict. None is the log not addressing the question,
    which licenses nothing: the disagreement is reported, never judged. Conflating
    them once had a build convicted of a defect on the strength of a field it was
    never asked to write.

    The earlier reasoning - "a log that does not say a list is configured is not
    evidence that one is" - was the converse of what it needed to show. It argued
    from what the log is silent about to what the config must have been, which is
    a guess wearing the clothes of a default.
    """
    if b.cfg is None:
        return None
    return b.cfg.get("names")


def screen_state_values(b):
    """The distinct screen-state values, in the order the sampler first saw each.

    A list rather than a set, because a set cannot say WHICH value came first and the
    reader is trying to name two plateaus in the order the boot visited them.
    """
    seen = []
    for s in b.ui_states:
        if s["value"] not in seen:
            seen.append(s["value"])
    return seen


def screen_state_plateaus(b):
    """One entry per value RUN: the interval between a change and the next one.

    The sampler writes a line only when the value CHANGES, so the gap between two
    sample lines is exactly one value holding, and its length is the next line's `t`
    minus this one's. That is the whole reason the `t=` is parsed rather than just the
    value: the question the trace exists to answer is whether the value DIFFERS between
    the main-menu plateau and the in-match plateau, and a plateau is an interval, not a
    number. The final run has no closing change, so its length is None and it is
    reported as still held at the end of the log rather than as zero-length.
    """
    out = []
    for i, s in enumerate(b.ui_states):
        nxt = b.ui_states[i + 1]["t"] if i + 1 < len(b.ui_states) else None
        out.append({"value": s["value"], "t0": s["t"], "t1": nxt,
                    "ms": (nxt - s["t"]) if nxt is not None else None,
                    "change": s["change"]})
    return out


def net_request_by_handle(b):
    """hRequest -> the request line that handle belongs to.

    WinHttpSendRequest carries no URL and WinHttpReceiveResponse carries nothing but a
    handle, so a failed receive is anonymous until it is joined back to the OpenRequest
    line that named the verb, host and path. net.cpp says as much in the comment above
    wp_net_send_hook; without this join, "err=12007" would be a number in a log.
    """
    return {r["handle"]: r for r in b.net_requests}


def net_failures(b):
    """Every `net:` line that says something did not get through, in the order written.

    Two shapes count. An IAT slot that refused means a function of this request path was
    never hooked, so the trace is incomplete rather than a request that failed. A receive
    that came back with a non-zero GetLastError, or a zero result from
    WinHttpReceiveResponse itself, is a request that did not get an answer.

    A non-2xx HTTP status is NOT in this list because the log does not carry one: the
    winhttp wrappers record the OUTCOME of WinHttpReceiveResponse, and nothing in
    net.cpp calls WinHttpQueryHeaders to read the status code. A server that answered
    500 produces ok=1 err=0 here and is indistinguishable from a 200. That limit is
    printed by the report rather than left for a reader to assume away, because "no
    failure was logged" must not be read as "no request failed".
    """
    out = []
    for fn, why in b.net_refused:
        out.append({"kind": "refused", "subject": fn, "why": why})
    known = net_request_by_handle(b)
    for r in b.net_receives:
        if r["ok"] <= 0 or r["err"]:
            req = known.get(r["handle"])
            out.append({"kind": "receive", "subject": r["handle"], "ok": r["ok"],
                        "err": r["err"], "request": req})
    return out


def report_screen_state(b):
    """Print the screen-state trace, and say in words whether it discriminates.

    The verdict has to be a finding rather than a pass/fail, because both outcomes are
    real measurements: a cell that changes between menu and match is a usable signal, and
    a cell that never changes is the answer that the cursor design has to hear. Neither is
    a defect in this tool, and printing the second as a tooling failure would misreport it.
    """
    if not (b.ui_states or b.ui_sampler or b.ui_refused or b.ui_stopped
            or b.ui_sampler_failed is not None):
        return

    if b.ui_refused is not None:
        print(f"  screen-state: REFUSED at install - rva 0x{b.ui_refused['rva']:x} + 4 is "
              f"past this build's {b.ui_refused['image']}-byte host image, so the sampler "
              f"never ran and there is no trace in this log")
        return
    if b.ui_sampler is None and b.ui_sampler_failed is not None:
        print(f"  screen-state: the sampler thread never started (CreateError "
              f"{b.ui_sampler_failed}); the network lines are unaffected and the "
              f"screen-state trace is absent from this log")
        return
    if b.ui_sampler is not None and not b.ui_states:
        print(f"  screen-state: the sampler started (tid={b.ui_sampler['tid']}, rva "
              f"0x{b.ui_sampler['rva']:x}, every {b.ui_sampler['every']}ms) but wrote no "
              f"sample line at all")
        return
    if not b.ui_states:
        return

    vals = screen_state_values(b)
    runs = screen_state_plateaus(b)
    rva = b.ui_states[0]["rva"]
    print(f"  screen-state: {len(b.ui_states)} change(s) over {len(vals)} distinct value(s) "
          f"at rva 0x{rva:x}"
          + (f", sampler tid={b.ui_sampler['tid']} every {b.ui_sampler['every']}ms"
             if b.ui_sampler else " (no `sampler started` line in this log)"))
    for r in runs:
        held = (f"held {r['ms']}ms" if r["ms"] is not None
                else "still held at the end of the log (no further change)")
        print(f"                 {r['change']:>3}  value={r['value']:<12} seen at "
              f"t={r['t0']}ms  {held}")

    if b.ui_stopped is not None:
        # The cap is a MEASUREMENT, not a fault, and the writer says so in as many words.
        # It is called out because it inverts the reading of everything above: a trace
        # that stopped is a cell with more than a handful of values, which is a frame
        # counter or a pointer rather than a screen state.
        print(f"  screen-state CAPPED: the sampler STOPPED after {b.ui_stopped} changes, "
              f"which is the whole cap - so this cell is high-cardinality, not a "
              f"screen-state discriminator, and the cursor design needs a different signal. "
              f"A capped trace must NOT be read as 'the value did not change between menu "
              f"and match': the sampler stopped before the session did")
    if len(vals) == 1:
        print(f"  screen-state VERDICT: ONE distinct value ({vals[0]}) across the whole log. "
              f"The cell at rva 0x{rva:x} never changed, so it does NOT discriminate the "
              f"main-menu plateau from the in-match plateau on this boot. That is a finding "
              f"about the cell, not a failure of this tool - the writer logs a line only on "
              f"a change, so a value that sits still produces exactly one line no matter how "
              f"long the boot was")
    else:
        longest = max(runs, key=lambda r: (r["ms"] if r["ms"] is not None else -1))
        print(f"  screen-state VERDICT: the values DIFFER - {len(vals)} distinct values "
              f"({', '.join(str(v) for v in vals)}) over {len(b.ui_states)} change(s). The "
              f"longest run is value={longest['value']} at "
              f"{longest['ms'] if longest['ms'] is not None else 'unknown'}ms, and the two "
              f"plateaus a boot is asked about are the two longest runs - compare them above "
              f"before deciding which is the menu and which is the match")
    if b.ui_sampler is not None and b.ui_states:
        span = b.ui_states[-1]["t"] - b.ui_states[0]["t"]
        print(f"  screen-state window: the first change is at t={b.ui_states[0]['t']}ms and "
              f"the last at t={b.ui_states[-1]['t']}ms, {span}ms apart; the first line is a "
              f"forced sample, so t={b.ui_states[0]['t']}ms is when the sampler first read "
              f"the cell, not when the value changed")


def report_net(b):
    """Print every `net:` request the boot made, and name the ones that failed."""
    if not (b.net_installed is not None or b.net_refused or b.net_crack or b.net_connects
            or b.net_requests or b.net_sends or b.net_receives):
        return

    head = []
    if b.net_installed is not None:
        head.append(f"observation installed on {b.net_installed} WINHTTP slot(s)")
    if b.net_refused:
        head.append(f"{len(b.net_refused)} slot(s) REFUSED")
    if head:
        print(f"  network:      {'; '.join(head)}")
    print(f"  network:      {len(b.net_requests)} request line(s), "
          f"{len(b.net_connects)} connect(s), {len(b.net_sends)} send(s), "
          f"{len(b.net_receives)} receive(s)")
    for c in b.net_crack:
        print(f"                 crack    url=\"{c}\"")
    for c in b.net_connects:
        print(f"                 connect  {c['host']}:{c['port']} handle={c['handle']}")
    for r in b.net_requests:
        print(f"                 request  {r['verb']:<5} {r['host']}{r['path']}  "
              f"handle={r['handle']}")
    for s in b.net_sends:
        print(f"                 send     handle={s['handle']} headers={s['headers']}B "
              f"body={s['body']}B")

    known = net_request_by_handle(b)
    failed_handles = set()
    for r in b.net_receives:
        why = []
        if r["ok"] <= 0:
            why.append(f"WinHttpReceiveResponse returned {r['ok']}")
        if r["err"]:
            why.append(f"GetLastError={r['err']}")
        if why:
            failed_handles.add(r["handle"])
            req = known.get(r["handle"])
            named = (f"{req['verb']} {req['host']}{req['path']}" if req
                     else "a request this log has no OpenRequest line for")
            print(f"                 receive  handle={r['handle']} ok={r['ok']} "
                  f"err={r['err']}  <- FAILED: {', '.join(why)} on {named}")
        else:
            print(f"                 receive  handle={r['handle']} ok={r['ok']} "
                  f"err={r['err']}")

    fails = net_failures(b)
    if fails:
        print(f"  network VERDICT: {len(fails)} failing net: line(s). Each one below is a "
              f"candidate that precedes the 'error retrieving the latest data from the "
              f"server' dialog, because a request that never got an answer is the only "
              f"thing in this log that could have caused it")
        for f in fails:
            if f["kind"] == "refused":
                print(f"                 - {f['subject']} was never hooked: {f['why']} - "
                      f"so this request path is INCOMPLETE, not failed")
            else:
                req = f["request"]
                named = (f"{req['verb']} {req['host']}{req['path']}" if req
                         else "an unnamed request")
                print(f"                 - {named} on handle {f['subject']} FAILED: "
                      f"ok={f['ok']} err={f['err']} - this is the request to suppress or "
                      f"to answer locally")
    elif b.net_receives:
        print("  network VERDICT: no failing net: line - every receive came back with a "
              "non-zero result and a zero GetLastError")
    if b.net_receives:
        print("  network LIMIT: this log carries no HTTP status code. The wrappers record "
              "the OUTCOME of WinHttpReceiveResponse and nothing here calls "
              "WinHttpQueryHeaders, so a server that answered 404 or 500 is recorded "
              "exactly like one that answered 200, as ok=1 err=0. A boot with no failure "
              "above has therefore shown that no request failed in TRANSPORT; it has NOT "
              "shown that every request succeeded")


def report(b):
    print("== what the log says ==")
    print(f"  plugin:      {b.version or 'NOT FOUND'}"
          + (f" (build {b.build})" if b.build else "")
          + (f" build id=0x{b.build_id}" if b.build_id else ""))
    if b.seh_ok is None:
        print("  barrier:     NOT REPORTED")
    else:
        print(f"  barrier:     {'resolved' if b.seh_ok else 'DID NOT RESOLVE'}")
    if b.cfg is None:
        print("  config:      NOT REPORTED")
    else:
        _names = b.cfg['names']
        print(f"  config:      Enabled={b.cfg['enabled']} SkipIntroMovies={b.cfg['skip_intro']} "
              f"IntroWindowSeconds={b.cfg['window']} "
              f"SkipMovieNames={_names if _names is not None else 'not logged'} "
              f"Diagnostics={b.cfg['diag']}")
    print(f"  hooks:       {len(b.hooks)} installed"
          + (f", {len(b.hook_failures)} FAILED" if b.hook_failures else ""))
    for label in sorted(b.hooks):
        print(f"                 {label:<14} slot 0x{b.hooks[label]:x}")
    for label, why in b.hook_failures:
        print(f"                 {label:<14} FAILED: {why}")
    if b.status:
        print("  status:")
        for what in sorted(b.status):
            word, detail = b.status[what]
            print(f"                 {what:<20} {word:<9} {detail}")
    _print_census(b)
    print(f"  movies:      {len(b.opens)} open, {len(b.closes)} close"
          + (f", {len(b.open_failures)} open FAILED" if b.open_failures else ""))
    _off, _chk = length_rule_disagreements(b.opens)
    if _chk:
        _names = configured_name_count(b)
        if not _off:
            _note = ""
        elif _names:
            _note = (f", and the log says {_names} name(s) are configured - a listed name "
                     f"matches whatever its length is, so this is a report and not a verdict")
        elif _names == 0:
            _note = (", and SkipMovieNames=0 - the length rule is then the whole decision, "
                     "so each of these is a defect")
        else:
            _note = (", and the config line carries NO SkipMovieNames count at all - builds "
                     "before 2026-09-27 did not write one, so whether a list was configured is "
                     "unknown and this is reported rather than judged")
        print(f"  length rule:  {_chk} film(s) carried a frame count; "
              f"{len(_off)} decision(s) disagree with 'end >= {LENGTH_RULE_MIN_FRAMES}'"
              f"{_note}")
    for o in b.opens:
        # Three readings of the same argument, printed together: the game's own
        # `flags` word, the `memory=` the hook derived from it, and the `binary=` the
        # bytes at the argument turned out to be. Only one pair of those can disagree
        # and mean anything - see the 1b note in check().
        tag = ""
        if o["memory"] is None:
            tag = "  (no memory field - this log predates it)"
        elif o["binary"] is None:
            tag = "  (no binary field - this log predates it)"
        elif o["memory"] == 0 and o["binary"] == 1:
            tag = ("  CONTRADICTION: the flags word says this argument is a name, and "
                   "the bytes at it are not printable")
        elif o["memory"] == 1 and o["binary"] == 0:
            tag = ("  memory-backed; its first bytes happened to be printable, which "
                   "is what a Bink header looks like, not a disagreement")
        elif o["memory"]:
            tag = "  memory-backed (the name is not a path)"
        print(f"                 #{o['n']} {o['name']:<28} flags=0x{o['flags']:x} "
              f"matched={o['matched']} window={o['window']} budget={o['budget']} "
              f"t={o['t']}ms{tag}")
    for c in b.closes:
        # A log written before the frame counters existed says so rather than showing
        # 0/0: the absent field is reported as absent, which is the whole reason the
        # parse keeps it as None.
        counters = (f"frame={c['frame']}/{c['end']} stall={c['stall']}"
                    if c["frame"] is not None
                    else "frame/end/stall not recorded by this build")
        print(f"                 {c['name']:<28} advances={c['advances']:<6} waits={c['waits']:<6} "
              f"skips={c['skips']:<6} forced={c['forced']:<6} dur={c['dur']}ms "
              f"{counters}"
              + ("  " + c["stop"] if c["stop"] else ""))
        # The ways a fast-forward ends look identical in every counter the plugin owns, so
        # the distinction is printed rather than left to the reader. Reaching the film's own
        # end is decided by the library's rule, not by comparing against a budget; a spent
        # budget with frames left over is the plugin's bound cutting the rush short; neither
        # can be said at all about a log that does not carry the counters, so nothing is
        # claimed there. This block is the reason the two fields exist: the 05:15 boot's
        # frozen picture could only be explained by hand because a close that ended at the
        # film's last frame and one the budget cut short were the same line in the log.
        if c["frame"] is None or c["end"] is None:
            print(f"                   -> this build recorded no frame counters, so WHICH of "
                  f"the bounds ended it cannot be decided from this log")
        elif movie_reached_end(c):
            print(f"                   -> the frame counter reached the film's own end "
                  f"(frame={c['frame']}, end={c['end']}, margin={END_MARGIN}): the library's "
                  f"own BinkShouldSkip returns 0 here, so the movie ended because the film did")
        elif c["stop"] == "budget-exhausted":
            print(f"                   -> the plugin's frame budget ran out with about "
                  f"{c['end'] - c['frame']} frame(s) of film left: this one was cut short by "
                  f"our bound, not by the film")
        elif c["stop"] == "wall-capped":
            print(f"                   -> the wall cap ended it at {c['dur']}ms, not the frame "
                  f"budget: only {c['forced']} advance(s) were forced")
        elif c["stop"]:
            print(f"                   -> stop reason '{c['stop']}' with frame={c['frame']} of "
                  f"end={c['end']}: the reason and the counters disagree about where the film "
                  f"ended, which is worth a look")
    if b.slots:
        at_exit = [s for s in b.slots if s["at_exit"]]
        print(f"  slot dump:   {len(b.slots)} slot line(s), {len(at_exit)} of them written "
              f"after the shutdown line")
        for s in b.slots:
            counters = (f"frame={s['frame']}/{s['end']} stall={s['stall']}"
                        if s["frame"] is not None
                        else "frame/end/stall not recorded by this build")
            print(f"                 [{s['i']}] {s['name']:<24} advances={s['advances']:<6} "
                  f"forced={s['forced']}/{s['budget']:<6} matched={s['matched']} "
                  f"closed={s['closed']} {counters}"
                  + ("" if s["at_exit"] else "   (mid-session dump)"))
        open_at_exit = [s for s in at_exit if s["matched"] and not s["closed"]]
        if open_at_exit:
            # Stated as a fact, not a verdict. A movie can legitimately still be open
            # when the process exits - see the note in check() - so this is reported
            # and the failure, if there is one, is decided there.
            print(f"  still open:  {len(open_at_exit)} matched movie(s) were open when the "
                  f"process exited: {', '.join(s['name'] for s in open_at_exit[:3])}")
            for s in open_at_exit:
                state = ("bound already spent (%d/%d)" % (s["forced"], s["budget"])
                         if s["budget"] > 0 and s["forced"] >= s["budget"]
                         else "bound not spent (%d/%d)" % (s["forced"], s["budget"]))
                print(f"                 {s['name']:<24} {state}")
    if b.bursts or b.burst_caps:
        agg = burst_by_movie(b)
        print(f"  burst timing: {len(b.bursts)} run line(s) across {len(agg)} open(s)")
        for a in agg:
            total = a["inside_ms"] + a["between_ms"]
            pct = (lambda v: (100.0 * v / total) if total else 0.0)
            print(f"                 open #{a['open']} {a['name']:<24} runs={a['lines']:<4} "
                  f"frames={a['frames']:<5} maxrun={a['max_frames']:<4} "
                  f"polls={a['polls']}"
                  + ("   TRUNCATED at the per-movie cap" if a["truncated"] else ""))
            # The denominator, stated. These three numbers are a split of the COVERED window -
            # the open to the last logged run - and printing them without that said, next to a
            # close line carrying a much larger `dur`, invited the reading that they had priced
            # the movie. On the 07:50 boot they priced 781ms of 22140ms and the READING under
            # them named a fix for the wrong 3.5%.
            if a["closed"]:
                life = a["lifetime_ms"]
                cov_pct = (100.0 * a["covered_ms"] / life) if life else 0.0
                tail_pct = (100.0 * a["tail_ms"] / life) if life else 0.0
                print(f"                   covered   {a['covered_ms']}ms of this movie's "
                      f"{life}ms open lifetime ({cov_pct:.1f}%) - last run at t={a['last_t']}ms, "
                      f"movie closed at t={a['close_t']}ms")
                print(f"                   TAIL      {a['tail_ms']}ms ({tail_pct:.1f}%) after the "
                      f"last run, which no run line can time because nothing follows it")
            else:
                print("                   covered   UNKNOWN - this movie was still open at exit, "
                      "so no close line bounds it and the tail is not measurable from this log")
            print(f"                   split of the COVERED window only: "
                  f"inside={a['inside_ms']}ms ({pct(a['inside_ms']):.0f}%) "
                  f"first_gap={a['first_gap_ms']}ms ({pct(a['first_gap_ms']):.0f}%) "
                  f"between={a['between_gap_ms']}ms ({pct(a['between_gap_ms']):.0f}%)")
            # The split is the measurement; the sentence under it is the reading, and it is
            # labelled as one. Which one it is decides the fix - a cost inside the runs is the
            # movie's decode rate and only a seek avoids it, a cost between them is the game not
            # coming back and a larger per-tick quota is the lever, and a cost in the FIRST gap
            # is neither, because it happens before the plugin has had a single chance to force.
            # That third case is why the first gap is not folded into `between`: it is the one
            # component that would otherwise be mislabelled as a lever the plugin can pull.
            inside, between, first_gap = a["inside_ms"], a["between_gap_ms"], a["first_gap_ms"]
            if total == 0:
                print("                   -> no timed window: every run was 0 ms long")
            elif a["closed"] and a["covered_ms"] and a["tail_ms"] >= 2 * a["covered_ms"]:
                print(f"                   -> READING (an inference from these numbers, not a "
                      f"separate measurement): the cost is AFTER the last forced advance - "
                      f"{a['tail_ms']}ms of the movie's {a['lifetime_ms']}ms open lifetime "
                      f"against the {a['covered_ms']}ms this instrument can see, "
                      f"{a['tail_ms'] / a['covered_ms']:.1f}x as much. NEITHER lever applies: a "
                      f"larger per-tick quota cannot shorten a window in which the plugin is not "
                      f"forcing, and a seek changes which frames get decoded, not how long the "
                      f"game keeps the movie open. Whatever ends this movie is outside the "
                      f"plugin's frame forcing, and the split above says nothing about it")
            elif first_gap >= 2 * max(inside, between):
                print("                   -> READING (an inference from these three numbers, "
                      "not a separate measurement): the time is in the gap BEFORE the first "
                      "forced advance, i.e. the game had not reached this movie's first tick "
                      "yet. Neither lever applies - a bigger per-tick quota cannot shorten a "
                      "gap that precedes the first burst, and a seek would not either")
            elif inside >= 2 * between:
                print("                   -> READING (an inference from these numbers, "
                      "not a separate measurement): the cost is inside the runs, i.e. it is "
                      "the movie's own decode rate. Raising WP_SKIP_PER_TICK cannot help; a "
                      "seek is the only shape that avoids the work")
            elif between >= 2 * inside:
                print("                   -> READING (an inference from these numbers, "
                      "not a separate measurement): the cost is BETWEEN the runs, i.e. the "
                      "plugin is waiting for the game's pump to come back to this movie. "
                      "That is a pacing limit the plugin sets, so the per-tick quota is the "
                      "lever and a seek is not needed")
            else:
                print("                   -> READING (an inference from these numbers, "
                      "not a separate measurement): the cost is split between decoding and "
                      "waiting, so neither lever alone accounts for it")
            if a["between_gap_ms"]:
                print(f"                   polls: {a['polls']} BinkWait call(s) in "
                      f"{a['between_gap_ms']}ms of waiting = "
                      f"{a['polls'] * 1000.0 / a['between_gap_ms']:.0f}/s")
            # What the game was doing during the tail, in the game's own counters. A movie held
            # open at ~60 pump ticks per second is the render loop still running normally with
            # nothing changing on screen - which is the shape of a keypress wait, not of a load.
            # It is printed, not asserted: a slow tick rate is equally consistent with the game
            # having moved on to something else while the movie's handle stayed open.
            if a["closed"] and a["lifetime_ms"] and a["waits"]:
                print(f"                   game ticks: {a['waits']} BinkWait call(s) over the "
                      f"{a['lifetime_ms']}ms lifetime = "
                      f"{a['waits'] * 1000.0 / a['lifetime_ms']:.1f}/s, and "
                      f"{a['advances']} BinkNextFrame call(s) of which the plugin forced "
                      f"{a['frames']}")
        # Coverage. The mode's claim is about the movies the plugin forced frames on, and the
        # only gated part of it covers movies that CLOSED - so a movie left open at exit with
        # forced advances and no run lines is REPORTED here rather than silently summed past.
        # It is not gated because a first run may legitimately still be open when the process
        # exits, and failing a good session costs a boot; saying it plainly costs nothing.
        timed = {a["name"] for a in agg}
        seen = set()
        for s in b.slots:
            if not s["at_exit"] or not s["matched"] or s["forced"] <= 0:
                continue
            if s["name"] in timed or s["name"] in seen:
                continue
            seen.add(s["name"])
            print(f"  burst NOT TIMED: '{s['name']}' was fast-forwarded {s['forced']} time(s) "
                  f"and no run line was written for it - so the split above does not cover "
                  f"every movie the plugin forced frames on. A first run still open at exit "
                  f"looks the same, which is why this is reported and not gated")
    if b.burst_caps:
        for name, cap in b.burst_caps:
            print(f"  burst cap:   '{name}' ran more than {cap} run(s); later ones were not "
                  f"logged. The counters on its close and slot lines still count them, but "
                  f"the split above is over the logged prefix only")
    if b.session:
        print(f"  run totals:  {b.session['opens']} opened, {b.session['matched']} fast-forwarded, "
              f"{b.session['advances']} advances, {b.session['forced']} forced, "
              f"{b.session['not_matched']} not matched")
    print(f"  monitor:     {b.monitor_lines} snapshot line(s)")
    print(f"  faults:      {b.faults} contained hook fault(s) reported on a FAULT: line")
    if b.shutdown_faults is not None:
        print(f"  session:     {b.shutdown_faults} hook fault(s) seen in the whole session "
              f"(the shutdown count, which is the complete one)")
    if b.selftest:
        print(f"  selftest:    {b.selftest[0]} passed, {b.selftest[1]} failed")
    report_screen_state(b)
    report_net(b)


def check(b, require_budget, require_sequence_continues=False, expected_build_id=None,
          require_burst_accounting=False, control=False, require_ui_trace=False,
          require_net_trace=False):
    problems = []

    # 0. the log comes from the build this run is about.
    #
    # Opt-in, and first, because it is the one check that qualifies every other one:
    # if the log was written by a different artifact, everything below is a
    # statement about that other build. `expected_build_id` is an int (see
    # normalize_build_id / read_pe_timestamp); None leaves the behaviour of every
    # existing caller unchanged.
    if expected_build_id is not None:
        problems.extend(check_build_id(b, expected_build_id))

    # 1. loaded, barrier up, hooks installed.
    if not b.version:
        problems.append("no WPatch banner - the plugin never loaded into the process")
    if b.seh_ok is None:
        problems.append("the log never reported the exception barrier state")
    elif not b.seh_ok:
        problems.append("the exception barrier did not resolve - the hooks refused to "
                        "install, which is correct but means nothing was patched")
    if b.cfg is None:
        problems.append("no cfg line - the INI was never read")
    elif not b.cfg["enabled"]:
        # Enabled=0 means the plugin deliberately installed nothing. That is a valid
        # configuration and an invalid boot for these gates: the log cannot show any
        # of the outcomes they exist to prove. Accepting it would certify a session
        # that patched nothing, which is the emptiest pass available here.
        problems.append("Enabled=0 in this session - no patch was installed, so this log "
                        "cannot show the hooks doing anything")
    if b.hook_failures:
        for label, why in b.hook_failures:
            problems.append(f"hook {label} failed to install: {why}")
    for what, (word, _) in b.status.items():
        if word == "FAILED":
            problems.append(f"status '{what}' reports FAILED")
        elif word == "NOT-TRIED":
            problems.append(f"status '{what}' was never reached - that is a defect, not a setting")
    if b.faults:
        problems.append(f"{b.faults} contained hook fault(s) - the barrier held, but a hook "
                        f"body is raising an exception and that needs fixing")
    if b.shutdown_faults:
        # The count on the shutdown line is the complete one; the FAULT: line above
        # is only written for the first fault of a session.
        problems.append(f"the shutdown line reports {b.shutdown_faults} hook fault(s) this "
                        f"session - the barrier held, but a hook body is raising an "
                        f"exception and that needs fixing")
    if b.selftest and b.selftest[1]:
        problems.append(f"the in-game selftest reported {b.selftest[1]} failure(s) of "
                        f"{b.selftest[0]} - the logic this build ships is failing inside "
                        f"the game")
    if b.open_failures:
        problems.append(f"{len(b.open_failures)} movie open(s) failed: "
                        f"{', '.join(b.open_failures[:3])}")

    # 1c. every match decision follows the length rule, when nothing else can.
    #
    # wp_movie_matches() is exhaustive: a configured SkipMovieNames list decides by
    # itself and alone, and with no list the only remaining input is the film's own
    # length. So once the log's own config says no list is configured, a decision that
    # contradicts 'end >= threshold' is not an open question - it is the plugin doing
    # something its source does not say it does, and that is a defect worth failing a
    # boot over. It is the 2026-09-27 black screen: a 300-frame billboard, an order of
    # magnitude short of the threshold, matched and fast-forwarded anyway.
    #
    # With a list configured this stays a report, because a listed name matches whatever
    # its length is and the log carries the count but not the names, so it cannot say
    # which film the list caught. Reporting a thing that has a known innocent
    # explanation as a failure is how a gate gets switched off.
    _offenders, _checked = length_rule_disagreements(b.opens)
    _names = configured_name_count(b)
    # Only an EXPLICIT zero licenses a verdict. `not _names` would also be true for
    # None, and None means the log never said - absence of a field is a fact about
    # the build that wrote it, not a claim by the log about the config it ran. A
    # disagreement there is worth saying out loud and is not a defect anyone has
    # earned the right to call one.
    if _offenders and _names == 0:
        _why = ("this session's config says SkipMovieNames=0, so there is no list and the "
                "length rule was the whole decision")
        for _o in _offenders:
            _want = int(_o["end"] >= LENGTH_RULE_MIN_FRAMES)
            problems.append(
                f"movie '{_o['name']}' has end={_o['end']} frames, so the length rule "
                f"('end >= {LENGTH_RULE_MIN_FRAMES}') required matched={_want} and the open "
                f"line says matched={_o['matched']}; {_why}")

    # 1b. BinkOpen's first argument: the flag the game set, and the bytes it pointed at.
    #
    # This used to assert `memory == binary` on the strength of the two readings being
    # independent. They ARE independent - `memory` comes from the flags word and
    # `binary` from the bytes - but independence is not the same as measuring the same
    # thing, and the archived logs say they are not:
    #
    #     5 opens across 3 archived boots carry memory=1 with binary=0:
    #       2026-09-27 18:35  open #5      "KB2j,C%"
    #       2026-09-27 01:27  opens #8, #9 "KB2jpB5"
    #       2026-09-27 01:29  opens #8, #9 "KB2jpB5"
    #
    # All five are `KB2j` - the Bink 2 file magic - followed by a little-endian file
    # size (0x0025432C and 0x00354270) and a NUL. A header is arbitrary bytes, so "the
    # first bytes are not printable" is a fact about the FILM, not about how the game
    # passed it, and every memory-backed open whose header happens to be ASCII is
    # reported as a disagreement about bit 26. It fired 5 times and caught nothing. The
    # 18:35 boot is what the cost looked like: six V1 criteria passing and a red
    # verdict whose remedy pointed at a discriminator IMPL_LOG.md:2638-2640 had
    # already recorded as refuted.
    #
    # What survives is the half that IS an invariant, and it survives because the
    # direction is not symmetric:
    #
    #   memory=0 says the game passed a NAME. Every path it passes is ASCII, so a
    #   memory=0 open whose bytes are not printable is a contradiction. It is also the
    #   shape a bit-26 test reading the wrong bit produces: the film is an image, the
    #   mask misses it, the hook files it as a path, and the bytes say otherwise.
    #   Across all 155 opens in analysis/boots/ this never happens - 41 path opens,
    #   every one of them printable.
    #
    #   memory=1 with printable bytes is NOT a contradiction and is never reported. A
    #   path always has a separator and a printable extension; an image header need
    #   have neither a separator nor a non-printable byte.
    #
    # The mask is read out of src/hooks.cpp (WP_BINK_OPEN_MEMORY) rather than carried
    # here, so the bit this tool judges the log by is the bit the hook uses.
    for o in b.opens:
        if (o["memory"] is not None
                and bool(o["flags"] & BINK_OPEN_MEMORY_MASK) != bool(o["memory"])):
            problems.append(
                f"movie open #{o['n']}: the line reports flags=0x{o['flags']:x} and "
                f"memory={o['memory']}, but bit {BINK_OPEN_MEMORY_BIT} "
                f"(WP_BINK_OPEN_MEMORY=0x{BINK_OPEN_MEMORY_MASK:x}) is "
                f"{'clear' if not o['flags'] & BINK_OPEN_MEMORY_MASK else 'set'} in that "
                f"word - the hook's own two statements about the same argument "
                f"contradict each other, so `memory` is not derived from the `flags` "
                f"this line prints")
        if o["memory"] == 0 and o["binary"] == 1:
            problems.append(
                f"movie open #{o['n']}: bit {BINK_OPEN_MEMORY_BIT} is clear in "
                f"flags=0x{o['flags']:x}, so the game passed a NAME, but the bytes at "
                f"that pointer are not printable (name reads as {o['name']!r}) - an "
                f"asset path is ASCII, so the bit-{BINK_OPEN_MEMORY_BIT} test in "
                f"src/hooks.cpp is reading the wrong bit for this movie")

    # 1c. the summaries agree with the lines they summarise.
    #
    # `session:` and `slots (live table):` restate counts that are also written per
    # movie, and they are computed in different places: the session totals live in
    # hooks.cpp and survive slot reuse, the live table is walked at dump time. A
    # summary that disagrees with the lines under it is a bug in the writer, and it is
    # the kind of bug that makes a log untrustworthy in a way no reader can repair -
    # the 03:07 log's `slots:` line reported 3601 advances for a run that had advanced
    # 7201, because it summed the live table while the first movie's slot had already
    # been reused. Nothing in the reader could have detected that; only the writer
    # knowing how many opens there were can.
    if b.session:
        if b.session["opens"] != len(b.opens):
            problems.append(f"the session line reports {b.session['opens']} movie(s) opened "
                            f"but the log holds {len(b.opens)} open line(s) - the two counts "
                            f"of the same fact disagree")
        matched_opens = sum(1 for o in b.opens if o["matched"])
        if b.session["matched"] != matched_opens:
            problems.append(f"the session line reports {b.session['matched']} fast-forwarded "
                            f"movie(s) but {matched_opens} open line(s) carry matched=1")
        if b.session["not_matched"] != len(b.opens) - matched_opens:
            problems.append(f"the session line reports {b.session['not_matched']} not-matched "
                            f"open(s), which does not account for the "
                            f"{len(b.opens) - matched_opens} unmatched open line(s)")
    if b.live is not None:
        same_dump = [s for s in b.slots if s.get("dump") == b.live.get("dump")]
        if same_dump:
            live_open = sum(1 for s in same_dump if not s["closed"])
            live_matched = sum(1 for s in same_dump if s["matched"])
            if b.live["open"] != live_open:
                problems.append(f"the live-table line reports {b.live['open']} open movie(s) "
                                f"but the slot lines of the same dump show {live_open} with "
                                f"closed=0")
            if b.live["matched"] != live_matched:
                problems.append(f"the live-table line reports {b.live['matched']} matched "
                                f"movie(s) but the slot lines of the same dump show "
                                f"{live_matched}")
    if b.session and b.live is not None:
        # Directional, not equal: the session totals cover every movie of the run while
        # the live table covers only what the table still holds. The session cannot be
        # the smaller of the two, and if it is, a movie's counters went missing.
        if b.session["advances"] < b.live["advances"]:
            problems.append(f"the session line reports {b.session['advances']} advances for "
                            f"the whole run but the live table alone shows "
                            f"{b.live['advances']} - the run total cannot be the smaller one")
        if b.session["forced"] < b.live["forced"]:
            problems.append(f"the session line reports {b.session['forced']} forced advances "
                            f"for the whole run but the live table alone shows "
                            f"{b.live['forced']} - the run total cannot be the smaller one")

    # 1d. the at-exit dump the exit checks depend on is actually present in this log.
    #
    # `at_exit` is positional - a slot line counts only if a `shutdown:` line was already
    # seen - and an audit pointed out that nothing asserted the position ever occurs. That
    # is a real fragility, because every reading of the at-exit dump hangs off it, and if
    # src/main.cpp ever wrote the table before the shutdown line every slot would read as
    # mid-session and the at-exit reporting would silently stop saying anything. A fixture
    # cannot catch that: G13's fixture is hand-ordered, so it would go on asserting the old
    # order forever. So the log itself is asked, using a fact that cannot drift - the
    # at-exit dump writes at least as many slot lines as the mid-session one, because a
    # used slot stays used, so a log with slots and a shutdown line must contain at least
    # one at-exit slot line.
    #
    # It is kept even though the at-exit dump no longer decides any verdict: it is still
    # the only part of the log that says what was open when the process exited, and a
    # report that quietly stopped being produced is worse than no report.
    if b.shutdown and b.slots and not any(s["at_exit"] for s in b.slots):
        problems.append("this log has slot lines and a shutdown line but no slot line that "
                        "follows the shutdown line, so the table is no longer dumped at "
                        "process exit - the at-exit evidence has silently stopped being "
                        "produced (see the DLL_PROCESS_DETACH path in src/main.cpp)")

    # 2. the hooks actually fired on real Bink calls.
    #
    # This block used to be skipped whenever SkipIntroMovies=0, so a 154-byte log
    # holding only a banner, a barrier line and a cfg line printed BOOT-ANALYSIS-OK.
    # A gate must not be satisfied by a session that never attempted the feature, so
    # "the feature was off" is now a problem rather than an exemption.
    if b.cfg is not None and b.cfg["enabled"]:
        if not b.cfg["skip_intro"]:
            problems.append("SkipIntroMovies=0 in this session, so the movie hooks were "
                            "never installed and this log cannot show them firing - boot "
                            "with the shipped INI")
        else:
            # The status line is the direct statement about what was installed, and
            # it separates "off" from "FAILED" from "installed" - distinctions the
            # mere presence of hook lines cannot make. A log whose only installed
            # hook belongs to some other feature has a non-empty b.hooks and would
            # pass this block on the hook count alone.
            mf = b.status.get("movie fast-forward")
            if mf is None:
                problems.append("SkipIntroMovies=1 but no 'movie fast-forward' status line "
                                "was written - the install block never reported")
            elif mf[0] != "installed":
                problems.append(f"the 'movie fast-forward' status is {mf[0]} ({mf[1]}), so "
                                f"the movie hooks were not all installed")
            if not b.hooks:
                problems.append("SkipIntroMovies=1 but no hook installed")
            if not b.opens:
                problems.append("no movie was opened - BinkOpen was never called through the "
                                "hook, so nothing here shows the fast-forward doing anything")
            else:
                if not b.closes:
                    # Kept as a failure: "a movie opened, advanced frames and closed" is what
                    # G7 claims, and with no close line at all that claim is unmet. But the
                    # message called this a hang unconditionally, and an audit pointed out the
                    # case is ambiguous - with a shutdown line present the process exited on
                    # its own, so what the log shows is a session where no movie finished,
                    # not a freeze. Saying "hang" there sends someone hunting for a freeze
                    # that did not happen.
                    if b.shutdown:
                        problems.append(f"no movie ever closed - the log holds {len(b.opens)} "
                                        f"open line(s) and no close line, so nothing shows the "
                                        f"fast-forward carrying a real movie to its end. The "
                                        f"process did exit on its own, so this is a session "
                                        f"where no movie finished rather than a hang")
                    else:
                        problems.append("a movie opened but never closed, and the log has no "
                                        "shutdown line either - it ends inside the movie, "
                                        "which is what a hang looks like")
                elif not any(c["advances"] > 0 for c in b.closes):
                    problems.append("no movie advanced a single frame - BinkNextFrame never "
                                    "ran through the hook")
                # "The hooks fired" and "the feature worked" are different claims, and only
                # the first one was checked. `advances` counts BinkNextFrame calls that came
                # through the hook, and those happen whether or not the plugin ever forces
                # anything - so a session where every hook installed, every movie advanced,
                # and NOT ONE forced advance is recorded satisfied this block, satisfied the
                # budget checks (0 is under every budget) and satisfied the old not-capped check
                # (0 < budget). The log would have certified the plumbing while the feature
                # did nothing, and only the user would have noticed. The sequence check now
                # fails the same log for its own reason - nothing was forced, so nothing was
                # cut, so there is no cut whose aftermath could be checked - which makes it a
                # second guard on this defect rather than the only one.
                forced_any = 0
                for s in b.slots:
                    forced_any = max(forced_any, s["forced"])
                for c in b.closes:
                    forced_any = max(forced_any, c["forced"])
                if control:
                    # --control INVERTS THE CLAUSE BELOW, and the inversion is the whole reason
                    # the mode exists. That clause is right for a feature boot and is a FALSE
                    # NEGATIVE on the one boot that matters most. Measured 2026-09-12 08:15: with
                    # IntroWindowSeconds=0 the plugin forced nothing BY DESIGN - that is what a
                    # baseline IS - and the plain run printed
                    #   "FAIL: no movie was ever fast-forwarded ... the feature doing nothing"
                    # over a log that is exactly what a control should look like. A tool that
                    # calls the control a failure invites someone to go and "fix" the control,
                    # and R12's whole point is that the control is the boot nobody had taken.
                    #
                    # So this mode flips the expectation - and then, the part that keeps the mode
                    # honest, REPLACES it with assertions a control must actually satisfy rather
                    # than with nothing at all. "Forced nothing" is also satisfied by a plugin
                    # that never loaded, which is not a control, it is a missing experiment.
                    if forced_any != 0:
                        problems.append(f"--control but {forced_any} forced advance(s) are "
                                        f"recorded - a control boot forces nothing by "
                                        f"definition, so this log is a feature boot and cannot "
                                        f"be the control it is labelled as")
                    if b.bursts or b.burst_caps:
                        problems.append(f"--control but the log carries {len(b.bursts)} burst "
                                        f"timing line(s) - burst lines exist to time forced "
                                        f"advances, so their presence contradicts a boot that "
                                        f"forced none")
                    # The plugin has to have been LIVE, and this is the assertion that separates
                    # "the plugin loaded and chose not to force" from "the plugin was absent".
                    # Bink calls arriving through the hooks is what makes this a control on the
                    # PLUGIN rather than merely a run of the game.
                    advanced_any = 0
                    for c in b.closes:
                        advanced_any = max(advanced_any, c["advances"])
                    for s in b.slots:
                        advanced_any = max(advanced_any, s["advances"])
                    if advanced_any == 0:
                        problems.append("--control but not one frame was advanced through the "
                                        "hooks - a control has to show the plugin loaded and "
                                        "watched a real movie, otherwise it is a run of the game "
                                        "without the plugin and proves nothing about it")
                    # The window is the knob that decides whether anything is forced, so a
                    # non-zero window in the log's OWN config means the label is wrong.
                    if b.cfg is not None and b.cfg["window"] != 0:
                        problems.append(f"--control but the log's own config says "
                                        f"IntroWindowSeconds={b.cfg['window']}, which is not 0 - "
                                        f"the window is the knob that decides whether anything is "
                                        f"forced, so this is a mislabelled feature boot rather "
                                        f"than a control")
                elif forced_any == 0:
                    problems.append("no movie was ever fast-forwarded - the hooks installed and "
                                    "frames advanced, but not one forced advance is recorded, "
                                    "so this session shows the plumbing working and the feature "
                                    "doing nothing")
                # Every open needs an end, and the process has to have exited on its own.
                # Both halves matter, and the earlier version had the polarity of the
                # second one backwards: it read `unclosed > 0 and not b.shutdown`, so a
                # clean exit EXCUSED a movie that never closed. An audit showed that is
                # the wrong way round. `shutdown:` is written on DLL_PROCESS_DETACH, so
                # every normal exit produces it - including an exit eighteen seconds in,
                # while the second startup movie is still open. The 2026-09-12 03:07 log
                # has exactly that shape (2 opens, 1 close, slot[0] left at closed=0) and
                # this function printed BUDGET-RESPECTED over it.
                #
                # So the shutdown line becomes a requirement rather than an exemption: it
                # is the only line in the log that shows the process reached detach, and
                # a hook that hangs the game is precisely what would prevent that.
                if not b.shutdown:
                    problems.append("the log has no shutdown line - the process never reached "
                                    "detach, which is what a hang inside a hook looks like")

                # An open with no close is REPORTED, not failed, and the reason is
                # concrete rather than generous: wp_movie_matches returns true for ANY
                # movie opened inside IntroWindowSeconds, so a main-menu background video
                # opened at t=25s and still looping when the user quits is matched,
                # unclosed, and entirely normal. Failing on that would make this gate
                # unreliable on good sessions, and an unreliable gate gets ignored - which
                # is how the vacuous pass this check replaced came to exist.
                #
                # AND THE CASE THAT USED TO FAIL HERE WAS THE SAFE STATE. It read
                # `matched and not closed and forced >= budget` and called that "the
                # plugin was still forcing frames on it". The reverse is true:
                # wp_movie_should_force() (src/hooks.cpp) returns WP_FALSE the moment
                # forced >= budget, so a spent bound is exactly the state in which the
                # plugin has STOPPED forcing. The 2026-09-12 04:15 boot failed this on
                # slot[0] with forced=20000/20000 - a movie the plugin had finished with -
                # while the state that would actually mean "still forcing", forced <
                # budget, was accepted. The check selected for the safe case and passed
                # the other one, so it was inverted, not merely mislabelled.
                #
                # The other direction is not a defect either, which is why this is
                # reported rather than re-inverted. The forcing runs inside a hook on the
                # game's own thread, so an exit that reached DLL_PROCESS_DETACH cannot
                # have happened mid-loop; a movie left open with forced < budget is one
                # the 30-second wall cap (WP_FORCE_MAX_MS) stopped, or one that simply had
                # not been pumped since the bound was last checked. Neither is a hang, and
                # the `shutdown:` requirement above is what actually rules a hang out.
                # So the at-exit dump is evidence about the session's shape and is not
                # scored: a claim the log cannot decide must not be a gate. G8's wording
                # drops this clause for the same reason - the ledger records it.
                for s in b.slots:
                    if not s["at_exit"]:
                        continue          # a mid-session dump says nothing about the exit
                    if s["matched"] and not s["closed"] and s["budget"] > 0:
                        if s["forced"] >= s["budget"]:
                            print(f"  at exit:     slot {s['i']} '{s['name']}' was open with "
                                  f"its bound spent ({s['forced']}/{s['budget']}) - the plugin "
                                  f"had stopped forcing it")
                        else:
                            counters = (f" and frame={s['frame']}/{s['end']} "
                                        f"stall={s['stall']}" if s["frame"] is not None else "")
                            print(f"  at exit:     slot {s['i']} '{s['name']}' was open with "
                                  f"{s['budget'] - s['forced']} advance(s) of bound unspent"
                                  f"{counters} - the movie's own end, the wall cap or the "
                                  f"frame-stall bound stopped it, or it had not been pumped "
                                  f"since; the log cannot tell which")
                unclosed = len(b.opens) - len(b.closes)
                if unclosed > 0:
                    print(f"note: {unclosed} movie(s) opened and never closed. That is not "
                          f"fatal on its own - a menu video still playing at exit looks the "
                          f"same - and the at-exit slot dump above says only whether its "
                          f"bound was spent, which is not the same question.")

    # 3. the fast-forward was bounded.
    if require_budget:
        evidence = 0

        # Preferred evidence: the shutdown slot dump states forced and budget
        # together, so there is nothing to match up and nothing to infer.
        for s in b.slots:
            evidence += 1
            if s["budget"] == 0:
                if s["matched"]:
                    problems.append(f"slot {s['i']} '{s['name']}' is matched but has budget=0, "
                                    f"so it can never be fast-forwarded at all")
            elif s["forced"] > s["budget"]:
                problems.append(f"slot {s['i']} '{s['name']}' forced {s['forced']} advances "
                                f"against a budget of {s['budget']} - the fast-forward was "
                                f"NOT bounded")
            else:
                print(f"budget: {s['name']} forced {s['forced']}/{s['budget']} "
                      f"({'at the cap' if s['forced'] == s['budget'] else 'under the cap'})")

        # Second, independent evidence: the close line, matched to the open that
        # gave it its budget. Kept because a log that has closes but no slot dump
        # still has to be checkable. The pairing is FIFO by name, not "newest open of
        # that name" - see pair_opens_to_closes() for the false failure that caused.
        for c, prior in zip(b.closes, pair_opens_to_closes(b)):
            evidence += 1
            if prior is None:
                problems.append(f"movie '{c['name']}' closed with forced={c['forced']} but no "
                                f"open line gives its budget - unverifiable, which is not a pass")
                continue
            budget = prior["budget"]
            if budget == 0:
                problems.append(f"movie '{c['name']}' has budget=0, so it can never be "
                                f"fast-forwarded at all")
            elif c["forced"] > budget:
                problems.append(f"movie '{c['name']}' forced {c['forced']} advances against a "
                                f"budget of {budget} - the fast-forward was NOT bounded")

        if evidence == 0:
            problems.append("--require-budget-respected but the log has neither a slot dump nor "
                            "a movie close line, so the budget cannot be checked at all")

    # 3b. a plugin-imposed stop did not wedge the movie subsystem.
    #
    # This block used to ask whether the bound was ever the thing that stopped a movie, and
    # that question has no answer here. hook_BinkShouldSkip forces its return to 1 while the
    # budget is unspent, OVERRIDING whatever the real BinkShouldSkip said, so on the old
    # design a matched movie was cut at its bound in every session that pumped one:
    # forced == budget was the only outcome it could produce. Both archived boots say so -
    # 3601 advances against a 3600 budget and 20001 against a 20000 one, advances == forced
    # + 1 in each, and "budget-exhausted" on both close lines. Raising the budget 5.6x moved
    # the number and changed nothing else, at a cost of 13 seconds of startup. A check that
    # no boot can ever satisfy is not a gate, and leaving one in place sends the next person
    # to boot a game for a result that cannot come.
    #
    # The 05:15 boot showed the other edge of that design, which is why the hook changed: a
    # budget spent in one pump call holds the screen on a single frame for its whole
    # duration. The hook now yields once per pump tick, so a matched movie can end at its
    # last frame, on the wall cap, or on a spent budget - three outcomes, not one. Testing
    # `forced >= budget` alone would therefore make this gate unsatisfiable in the opposite
    # direction, failing a boot that behaved. Any close the plugin had a hand in counts, and
    # `forced > 0` is the honest test for that: it says the plugin was forcing frames on
    # this movie at some point, whatever ended it.
    #
    # What a log CAN settle is whether the stop was survivable, and that is a question about
    # the GAME rather than about our own counters. Two lines in it are the game's own
    # actions: `movie: close` is written when the game calls BinkClose, and `movie: open`
    # when it calls BinkOpen. The plugin cannot fabricate either. So: for every matched movie
    # the plugin forced frames on, the game must have closed it, and must have gone on to
    # open a further movie after that stop ended. A wedged movie subsystem shows up as the
    # second one missing.
    if require_sequence_continues:
        cuts = []                 # (name, the ms at which the stop ended, the stop reason)
        for c, prior in zip(b.closes, pair_opens_to_closes(b)):
            if prior is None or not prior["matched"]:
                continue
            if c["forced"] > 0:
                # The close line existing IS the game having closed the movie, so the first
                # half of the claim is in hand by the time a stop is found at all.
                cuts.append((c["name"], prior["t"] + c["dur"], c["stop"] or "unstated"))
        if not cuts:
            problems.append("--require-sequence-continues but no matched movie in this log had "
                            "frames forced on it at all, so there is no stop whose aftermath "
                            "could be checked - this run demonstrates nothing about surviving "
                            "one")
        for name, end_ms, reason in cuts:
            if not [o for o in b.opens if o["t"] > end_ms]:
                problems.append(f"movie '{name}' was stopped by the plugin ({reason}) and no "
                                f"further movie was opened after that - either the stop wedged "
                                f"the game's movie subsystem or the session ended inside it, and "
                                f"this log cannot tell those two apart")
        if cuts and not b.shutdown:
            problems.append("--require-sequence-continues: the process never reached detach, so "
                            "a hang after the cut cannot be ruled out")

    # 4. the session continued past the movie sequence.
    #
    # This used to be `if b.closes and not (b.monitor_lines or b.shutdown)`, which let
    # the shutdown line stand in for evidence that the game got past the movies. It
    # cannot: the line is written on DLL_PROCESS_DETACH, so a session killed inside the
    # first startup movie satisfies it just as well as one that reached the menu.
    #
    # What is left is deliberately weaker than what the old comment claimed. The log
    # can show that the process exited on its own (checked above), and it can show that
    # no movie's fast-forward ran past its bound (also checked above). It cannot show
    # that no movie was left MID-fast-forward - that needs a clock reading the log does
    # not carry, see check()'s at-exit note - and it cannot show that the main menu
    # appeared, because no line in it is about the menu. That claim is G10, which the
    # user confirms by looking at the screen, and it is not asserted here rather than
    # being asserted from something that does not support it.
    if b.closes and not b.monitor_lines and not b.shutdown:
        problems.append("nothing in the log shows the process running after the movies "
                        "closed - no monitor snapshot and no shutdown line")

    # 5. the burst instrument ran, and its arithmetic closes.
    #
    # These lines exist to price the feature, so what is worth checking is not a threshold but
    # that the instrument fired at all and that its bookkeeping is internally consistent. A
    # writer that dropped a run, counted one twice, or never fired would still produce a log
    # that reads like a measurement - and its two numbers would then be quoted as one. Which
    # of the two explanations the split supports is REPORTED, not gated: no expectation can
    # say in advance where a movie's time goes, and a gate that pretended to would be the
    # same defect as a check that no boot can satisfy.
    #
    # Both identities below are exact rather than approximate. Each run's `since` is measured
    # from the previous run's end, and the first one from the movie's open, so the sum
    # telescopes to (last logged run's end - the movie's open). The second one pins the other
    # end of that chain: the first run's own three numbers imply when the movie opened, and an
    # `movie: open` line - written from a different place in the writer - must say exactly
    # that. Truncation by WP_BURST_LOG_MAX does not weaken either check, because the cap
    # suppresses the TAIL: the logged prefix still telescopes and still holds the first run.
    if require_burst_accounting:
        agg = burst_by_movie(b)
        if b.session:
            forced_seen = b.session["forced"]
        else:
            # Summed, not maxed: the number is quoted in the message below, and with two movies
            # forced `max` would report the larger one as though it were the session's total.
            # The session line is present in every real log; this is the fallback for a
            # truncated one, and a fallback that under-reports is worse than one that says so.
            forced_seen = sum([c["forced"] for c in b.closes]
                              + [s["forced"] for s in b.slots if s["at_exit"]])
        if forced_seen > 0 and not agg:
            problems.append(f"--require-burst-accounting but {forced_seen} forced advance(s) are "
                            f"recorded and no burst line was written at all - the instrument did "
                            f"not run, so this log cannot price the feature")
        if agg and forced_seen == 0:
            problems.append("--require-burst-accounting: burst lines are present while no forced "
                            "advance is recorded anywhere, and both cannot be true")
        opens_by_n = {o["n"]: o for o in b.opens}
        # Every movie that CLOSED with frames forced on it must have produced at least one run
        # line. Without this the mode passes as soon as ANY movie produced lines, so an
        # instrument that ran for one movie and not another would be reported as having timed
        # "every movie" - a claim in the verdict text that the code did not make. That is this
        # project's most expensive defect class arriving inside the check itself.
        #
        # Restricted to closes deliberately, and the restriction is not laziness: the game's
        # catch-up loop leaves only on a non-forced BinkShouldSkip, and that call is what
        # closes a run, so the last forced advance of a movie that CLOSES is always followed by
        # the call that writes its line. A movie still open at exit is not checked because its
        # last run may legitimately still be open - the at-exit dump deliberately does not
        # flush it - so requiring a line there would be a false failure on a good session.
        #
        # Skipped entirely when NO movie produced a line: the check above already reports that,
        # in the one message that is true for that shape. Running this one as well would repeat
        # it AND justify itself with "the instrument did run for another movie", which is
        # exactly false in that case - a second, wrong reason for a verdict that was already
        # correct, which is how a report stops being trustworthy in detail while staying right
        # in its headline.
        if agg:
            grouped = {a["open"] for a in agg}
            for c, prior in zip(b.closes, pair_opens_to_closes(b)):
                if c["forced"] <= 0 or prior is None:
                    continue
                if prior["n"] not in grouped:
                    problems.append(
                        f"open #{prior['n']} ('{c['name']}') closed with {c['forced']} forced "
                        f"advance(s) and no burst line was written for it, although the "
                        f"instrument did run for another movie in this session - so the split "
                        f"reported above is not about every movie the plugin forced frames on")
        for a in agg:
            tag = f"open #{a['open']} ('{a['name']}')"
            if not a["contiguous"]:
                problems.append(f"{tag}: burst indices {a['indices']} are not 1..N in order, so "
                                f"a run was dropped or written twice")
            if a["zero_runs"]:
                problems.append(f"{tag}: run(s) {a['zero_runs']} recorded no forced advance at "
                                f"all, so a line was written for a run that never happened")
            implied_open = a["first_t"] - a["first_dur"] - a["first_since"]
            o = opens_by_n.get(a["open"])
            if o is None:
                problems.append(f"{tag}: burst lines name an open number this session never "
                                f"logged an open line for")
            elif o["name"] != a["name"]:
                problems.append(f"{tag}: the open line for #{a['open']} names '{o['name']}' but "
                                f"the burst lines name '{a['name']}'")
            elif implied_open != o["t"]:
                problems.append(f"{tag}: its first run implies the movie opened at "
                                f"t={implied_open}ms, but open #{a['open']} says t={o['t']}ms - "
                                f"the burst lines and the open line disagree about when the "
                                f"movie started")
            # An upper bound on a single run, taken from the log rather than from a constant.
            # The writer cannot emit a run longer than WP_SKIP_PER_TICK, and that quota is far
            # below any budget - so `frames > budget` is a sound ceiling with no new number to
            # drift. The exact quota is deliberately NOT hardcoded here: a reader constant that
            # fell behind WP_SKIP_PER_TICK would fail a GOOD boot, which is the expensive
            # direction, and this project has already paid for one false failure. The observed
            # maximum is printed in the report instead, so a reader can see it.
            if o is not None and o["budget"] and a["max_frames"] > o["budget"]:
                problems.append(f"{tag}: its longest run recorded {a['max_frames']} forced "
                                f"advance(s) against a budget of {o['budget']} - a run cannot "
                                f"outlast the bound it is counted against, so the frames field "
                                f"is not a run length")
            accounted = a["inside_ms"] + a["between_ms"]
            span = a["last_t"] - implied_open
            if accounted != span:
                problems.append(f"{tag}: sum(dur)+sum(since) is {accounted}ms but the last "
                                f"logged run ends {span}ms after the open - the run bookkeeping "
                                f"does not close, so the inside/between split reported above is "
                                f"not a measurement")
            # The one way the tail can be incoherent: the window the runs cover cannot be longer
            # than the movie it is a window on. Stated once, because the alternative phrasing -
            # "the last run is later than the close" - is the same condition rearranged, and a
            # second clause for it would be a check that can never fire on its own. This is
            # impossible for the current writer (the timing is taken after the branch and the
            # close line is written from BinkClose), so it can only fire on a corrupt or
            # fabricated log - which is exactly what this mode is for, and it cannot false-fail
            # a good boot.
            if a["closed"] and a["covered_ms"] > a["lifetime_ms"]:
                problems.append(f"{tag}: the runs cover {a['covered_ms']}ms "
                                f"(open t={a['open_t']}ms to last run t={a['last_t']}ms) of a "
                                f"movie whose whole open lifetime is {a['lifetime_ms']}ms - a "
                                f"window cannot be longer than the thing it is a window on, so "
                                f"the close line's duration and the run lines' timestamps are "
                                f"not about the same movie")
            # The run counter must account for every forced advance the close line claims. The
            # writer increments s->forced and burst_frames in the same guarded block, so the two
            # are equal by construction - which makes this the check that catches a run line
            # DROPPED from the log, the one failure the two identities cannot see because they
            # only ever compare the logged prefix against itself. Skipped when the per-movie cap
            # suppressed runs, because then the missing count is expected and its size is not
            # recoverable from the log.
            if a["closed"] and not a["truncated"] and a["close_forced"] is not None:
                if a["frames"] != a["close_forced"]:
                    problems.append(f"{tag}: its run lines account for {a['frames']} forced "
                                    f"advance(s) but the close line claims "
                                    f"{a['close_forced']} - the writer counts both in the same "
                                    f"block, so a run line was dropped, duplicated, or its "
                                    f"frames field altered")

    # 6. the wave-24 traces, and only when this run asked about them.
    #
    # Both subsystems are observation, so the ONLY thing these modes can fail on is the
    # instrument not having run. What the instrument FOUND is reported, never scored:
    #
    #   - a screen-state trace that never changed, and one that hit the 256 cap, are both
    #     the answer to the question the trace was taken to ask. Failing the boot for
    #     either would make the next boot un-analalyzable, and would report a finding
    #     about the game as a defect in the tooling.
    #   - a request that failed IS the thing a suppression patch would be written
    #     against. Gating on it would gate on the very condition the next wave is here
    #     to remove.
    #
    # A log with no `ui:` or `net:` line at all is a NORMAL log: every boot archived
    # under analysis/boots/ predates both subsystems, and G7/G8/G14/G17 read those. So
    # these clauses are opt-in and default False, exactly like the other --require modes.
    if require_ui_trace:
        if b.ui_refused is not None:
            problems.append(
                f"--require-ui-trace: the sampler REFUSED at install - rva "
                f"0x{b.ui_refused['rva']:x} + 4 is past this build's "
                f"{b.ui_refused['image']}-byte host image - so this build's screen-state "
                f"global is not where the trace expected it and there is nothing to read")
        elif b.ui_sampler is None and b.ui_sampler_failed is not None:
            problems.append(
                f"--require-ui-trace: the sampler thread never started (CreateError "
                f"{b.ui_sampler_failed}), so this log carries no screen-state trace")
        elif b.ui_sampler is None:
            problems.append(
                "--require-ui-trace but the log carries no `ui: screen-state sampler "
                "started` line - the sampler never ran, so this log cannot answer whether "
                "the cell separates the menu from a match")
        elif not b.ui_states:
            problems.append(
                f"--require-ui-trace: the sampler started (tid={b.ui_sampler['tid']}) and "
                f"wrote no sample line at all, so the trace it announced is not in the log")
    if require_net_trace:
        if b.net_installed is None and not b.net_refused:
            problems.append(
                "--require-net-trace but the log carries no `net:` line at all - the "
                "WINHTTP observation never installed, so this log cannot say which request "
                "ran or whether it failed")
        if b.net_refused:
            problems.append(
                f"--require-net-trace: {len(b.net_refused)} WINHTTP slot(s) refused to hook "
                f"({', '.join(fn for fn, _ in b.net_refused[:3])}) - the trace is "
                f"incomplete, so a request on an unhooked path would not appear in it")
    return problems


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--log", required=True)
    ap.add_argument("--require-budget-respected", action="store_true")
    ap.add_argument("--require-sequence-continues", action="store_true")
    ap.add_argument("--require-burst-accounting", action="store_true")
    ap.add_argument("--require-ui-trace", action="store_true",
                    help="fail unless the log carries a screen-state trace: the sampler "
                         "started and wrote at least one sample. Scored on the INSTRUMENT "
                         "only - whether the value changed, and whether it hit the 256 "
                         "cap, is reported and never failed, because both are findings "
                         "about the cell rather than defects")
    ap.add_argument("--require-net-trace", action="store_true",
                    help="fail unless the log carries `net:` lines and no WINHTTP slot "
                         "refused to hook. A request that FAILED is reported and named, "
                         "not failed: it is the candidate a suppression patch would be "
                         "written against")
    ap.add_argument("--control", action="store_true",
                    help="this log is a BASELINE boot: require that nothing was forced, and "
                         "replace the 'no movie was ever fast-forwarded' failure with the "
                         "assertions a control has to satisfy (plugin live, frames advanced "
                         "through the hooks, no burst lines, the log's own window is 0)")
    ap.add_argument("--expect-fail", action="store_true")
    # Mutually exclusive: two ways of stating one expectation, and supplying both
    # would leave it ambiguous which one the run was checked against.
    expect = ap.add_mutually_exclusive_group()
    expect.add_argument("--expect-build-id", metavar="HEX", default=None,
                        help="fail unless the log's 'self: build id=' equals HEX "
                             "(0x-prefixed or bare, e.g. 0x434f9735)")
    expect.add_argument("--expect-build-id-from", metavar="PATH", default=None,
                        help="fail unless the log's build id equals the PE "
                             "TimeDateStamp of the file at PATH (e.g. build/WPatch.asi)")
    args = ap.parse_args()

    # --control asserts the OPPOSITE of these two, so combining them is a contradiction rather
    # than a stricter run: one requires that nothing was forced, the others require the forced
    # cut and the instrument that only runs when something was. Refused explicitly, because
    # silently honouring one of them would produce a green run that means nothing.
    if args.control and args.require_burst_accounting:
        print("BOOT-ANALYSIS-FAILED: --control and --require-burst-accounting assert opposite "
              "things about the same log - one requires that nothing was forced, the other "
              "requires the instrument that only runs when something was")
        return 1
    if args.control and args.require_sequence_continues:
        print("BOOT-ANALYSIS-FAILED: --control and --require-sequence-continues assert opposite "
              "things about the same log - the sequence check needs a matched movie that was "
              "stopped, and a control stops nothing")
        return 1

    expected_build_id = None
    if args.expect_build_id is not None:
        try:
            expected_build_id = int(normalize_build_id(args.expect_build_id), 16)
        except ValueError as exc:
            print(f"BOOT-ANALYSIS-FAILED: --expect-build-id: {exc}")
            return 1
    elif args.expect_build_id_from is not None:
        try:
            expected_build_id = int(read_pe_timestamp(args.expect_build_id_from), 16)
        except ValueError as exc:
            print(f"BOOT-ANALYSIS-FAILED: --expect-build-id-from: {exc}")
            return 1

    if not os.path.exists(args.log):
        print(f"BOOT-ANALYSIS-FAILED: no log at {args.log}")
        print("BOOT-ANALYSIS-FAILED: nothing has been booted with this build yet")
        return 1

    boot = parse(args.log)
    report(boot)
    problems = check(boot, args.require_budget_respected, args.require_sequence_continues,
                     expected_build_id, args.require_burst_accounting, args.control,
                     args.require_ui_trace, args.require_net_trace)

    print("== verdict ==")
    if problems:
        for p in problems:
            print(f"  FAIL: {p}")
        if args.expect_fail:
            print("CONTROL-FAILS-AS-EXPECTED")
            return 0
        print(f"BOOT-ANALYSIS-FAILED: {len(problems)} problem(s)")
        return 1

    if args.expect_fail:
        print("  the log was accepted, but this run expected it to be rejected")
        print("CONTROL-PASSED-UNEXPECTEDLY: the checker cannot see the defect it guards")
        return 1

    if args.control:
        print("CONTROL-OK: the plugin loaded, hooked a real movie, advanced its frames through "
              "those hooks, and forced nothing - which is what a baseline has to do. The log's "
              "own config says IntroWindowSeconds=0, so the knob that decides forcing was off; "
              "no forced advance and no burst line appears anywhere in the log; and every "
              "structural check this tool makes (budget, the shutdown line, the telescoping "
              "identities) still ran over it. WHAT THIS MODE DOES NOT CLAIM: that the game "
              "reached the main menu, and that the control is faster or slower than the feature. "
              "Both are read from the report above and from the user's report of the session, "
              "not asserted here")
    elif args.require_burst_accounting:
        print("BURST-ACCOUNTING-OK: the instrument ran, every movie that CLOSED with forced "
              "advances has at least one timed run, the run indices are 1..N in order, no run is "
              "empty, no run outlasts the budget it is counted against, the first run's own "
              "numbers agree with the movie's open line about when the movie started, and "
              "sum(dur)+sum(since) closes on the last logged run. A movie still open at exit is "
              "NOT covered by the per-movie clause, because its first run may legitimately still "
              "be open; a coverage gap there is reported as a `burst NOT TIMED` line instead. "
              "Which explanation the inside / first_gap / between split supports is reported "
              "above as a READING and is deliberately not asserted here: no expectation can "
              "state in advance where a movie's time goes")
    elif args.require_sequence_continues:
        print("SEQUENCE-CONTINUES: a matched movie had frames forced on it by the plugin, the "
              "game closed it itself and went on to open a further movie, and the process "
              "reached detach - so the stop did not wedge the movie subsystem. Which stop "
              "reason ended it is on the close line as frame/end/stall and is reported above "
              "rather than assumed here: the hook yields once per pump tick and stops where "
              "the library says the film ends, so a matched movie can run out of film, hit "
              "the wall cap, or spend its budget, and the old design's forced == budget is "
              "only one of the three")
    elif args.require_budget_respected:
        print("BUDGET-RESPECTED: every movie that closed stopped at or before its budget, no "
              "movie's fast-forward ran past its bound, and the process exited on its own. "
              "Whether a movie still open at exit was left mid-fast-forward is NOT claimed "
              "here - the log carries no clock reading that could decide it. That the game "
              "reached the MAIN MENU is not claimed either, because no log line is about "
              "the menu; the user confirms it separately")
    else:
        print("BOOT-ANALYSIS-OK: the plugin loaded, the hooks installed, and real Bink calls "
              "came through them")

    # The wave-24 traces are a different subsystem from the movie hooks above, so their
    # verdicts are printed ALONGSIDE the chain rather than as another branch of it. One
    # boot can answer "was the budget respected" and "did the sampler run" in the same
    # run, and a branch would drop whichever verdict lost the comparison - a green run
    # that quietly said nothing about the trace would be exactly this project's recurring
    # failure mode.
    if args.require_ui_trace:
        _n = len(screen_state_values(boot))
        _capped = boot.ui_stopped is not None
        print("UI-TRACE-OK: the screen-state sampler started, wrote a line on every change, "
              f"and this log holds {_n} distinct value(s) over {len(boot.ui_states)} "
              "change(s), so the trace is readable. WHAT THIS MODE DOES NOT "
              "CLAIM: that the value differs between the main menu and a match - that is "
              "what the report above is for, and a single distinct value is the finding "
              "that the cell does not discriminate, not a failure of this check"
              + (". THE SAMPLER HIT ITS CAP: the trace above is high-cardinality AND "
                 "truncated, so however many values it holds it cannot be read as covering "
                 "the whole session - the report above says so outright" if _capped else ""))
    if args.require_net_trace:
        _f = net_failures(boot)
        print(f"NET-TRACE-OK: the WINHTTP observation installed, {len(boot.net_requests)} "
              f"request(s) were observed, and {len(_f)} failing net: line(s) were reported "
              "above by name. WHAT THIS MODE DOES NOT CLAIM: that no request failed - a "
              "failure is reported rather than failed, because it is the candidate a "
              "suppression patch would be written against, and the log carries no HTTP "
              "status code, so a non-2xx answer is recorded exactly like a 200")
    return 0


if __name__ == "__main__":
    sys.exit(main())
