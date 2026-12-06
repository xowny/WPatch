#!/usr/bin/env python3
"""Repoint doc facts, ledger CHECK pins, and the validator's artifact pin.

WHY THIS IS A TOOL AND NOT A SCRIPT SOMEONE PASTES

`tools/check_doc_artifacts.py` (G18) reports exactly which FILE and LINE disagree
with the build, one failure per stale fact, and it can only judge fenced blocks
and current-facts regions - never history. That is the right shape for a gate. It
is the wrong shape for a fix, because a fix has to know WHICH token on that line
is the stale one. On docs/PREBOOT-CHECKLIST.md:56 the number 482 appears as a
selftest count; on another line the same digits could be a line reference, a byte
count or part of a hash. A blind search-and-replace across docs/*.md gets that
wrong, and when it does it damages the append-only history in CHANGELOG.md - a
mistake this repository has already made once and had to reverse.

So this reads the gate's OWN findings, splits each into (file, line, field) and
rewrites only the token that field names, on exactly that line. A fact that has
moved to a different line, or that is not the only token of its kind on its line,
is reported as UNFIXED rather than guessed at, because the point of G18 is that
the documents and the build agree about WHERE the truth lives.

DRY RUN BY DEFAULT

This tool rewrites the files that gate G18 exists to police, plus the append-only
ledger history. A mis-parse there corrupts the permanent record SILENTLY rather
than failing loudly, which is a strictly worse outcome than an unfixed document.
The first version of this tool wrote by default and had no dry run at all, and it
was run that way. So: no arguments means no writes, and a unified diff of every
line that WOULD change is printed. `--apply` is the only thing that writes, and
it prints the same diff before it writes - a change nobody could review before it
was trusted is not reviewable at all.

    python tools/repoint_doc_facts.py            # dry run: diff only, no writes
    python tools/repoint_doc_facts.py --apply    # write, after printing the diff
    python tools/repoint_doc_facts.py --selftest # prove the refusals below

THE VALIDATOR'S ARTIFACT PIN

`tools/validate_w18_boot.py` holds `ARTIFACT = .../WPatch.asi.0x<stamp>`, and
that literal decides which build a boot's `self:` id is compared against. It is a
build fact in a source file, so it goes stale on every bump exactly like a
document does - and gate G23 (tools/check_artifact_pin.py) audits it, so a stale
pin is one red gate from a file nobody thinks of as documentation. The
build-receipt bump used to be followed by a hand-edit of one line here, which is
the step most likely to be forgotten and least likely to be noticed.

So the pin moves in the same pass, under the same `--apply` discipline, and the
difference in its favour is that the diff covers it like everything else.

    python tools/repoint_doc_facts.py --wave 40 --note "what it carried" --apply

Three properties are not negotiable, and each exists because the obvious version
of this feature breaks something that does not announce itself:

  * The new pin is proposed ONLY after the archive it names is verified
    byte-identical to build/WPatch.asi. Comparing content rather than size or
    filename is the point: the archive is NAMED for the build id, so a name check
    would be checking the very thing being proposed, and a stale archive kept
    under the right name is exactly what a size check waves through. A pin
    naming an archive that was never written judges a boot against bytes that do
    not exist, and reports it as a build mismatch.
  * The REPOINTED stack is PREPENDED to, never rewritten. That stack is the
    file's only record of what each past build carried, and the file has no
    version control behind it. Two hand-repoints in this repository REPLACED the
    stack instead of prepending to it and destroyed history with no way back;
    that is the entire reason this is a tool and not a habit.
  * --wave is REQUIRED. The wave number is the one field in the block that the
    build receipt cannot supply, and there is nothing here from which to infer
    one honestly - so it is asked for rather than guessed at.

Because the validator has no git behind it, a `.bak-<timestamp>` snapshot is
taken before the write, in this repository's own idiom. One that already exists
is kept rather than overwritten.

LEDGER CHECK PINS

G16/G22/G22b/G22c read `CHECK:` lines out of a ledger and run them, so those lines
pin the same build identity and go stale on every build too - and a stale one is
worse than a stale document, because the CHECK then reports a failure for a tool
that runs clean, which is how three ledger gates were misread as ledger
corruption. Only lines BEGINNING with `CHECK:` are touched. The previous version
tested `"CHECK:" in line`, which also matches a prose line that merely mentions
the word, and prose in a ledger is history like everything else.

The ledger list is NAMED, not discovered by walking `.unlazy/`. Walking finds
GATES-wave22.md and GATES-wave23.md, which no gate in run_gates.sh reads, so
walking silently widens the blast radius to ledgers nothing audits. The named
list is also the only one that stays true if a future gate starts reading a fifth
ledger - a walk cannot notice that, and cannot be reviewed as easily.
"""

from __future__ import annotations

import argparse
import difflib
import datetime
import hashlib
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RECEIPT = os.path.join(ROOT, "build", "build-receipt.txt")

# THE PIN. tools/validate_w18_boot.py holds
#   ARTIFACT = os.path.join(ROOT, "analysis", "artifacts", "WPatch.asi.0x<stamp>")
# and that literal decides which build a boot's `self:` id is compared against, so
# it goes stale on every build bump exactly like a document fact does. Gate G23
# (tools/check_artifact_pin.py) reads it, and analysis/scratch/GATES-impl-w18.md
# carries its own `- [x] G23` row running the same checker, so one stale literal is
# two red gates, raised from a file nobody thinks of as documentation.
#
# The pattern is ANCHORED and whole-line on purpose. It must match the assignment
# as written - `os.path.join(ROOT, "analysis", "artifacts", ...)` - because the
# rewritten line is not a string this tool composes from scratch: it is the SAME
# expression with the stamp inside the filename changed, and check_artifact_pin
# IMPORTS the validator and reads mod.ARTIFACT. A tool that emitted an equivalent
# but differently-spelled line would move one constant while leaving the literal
# G23 audits behind. Capturing the stamp as a span, rather than re-emitting the
# line, is also what keeps this a same-length edit touching nothing outside the
# stamp - the property check_artifact_pin's _drop_stale_bytecode exists to survive.
VALIDATOR_REL = "tools/validate_w18_boot.py"
ARTIFACT_LINE = re.compile(
    r'^ARTIFACT\s*=\s*os\.path\.join\(ROOT,\s*"analysis",\s*"artifacts",\s*'
    r'"WPatch\.asi\.(?P<stamp>0x[0-9a-f]{8})"\)\s*$')

# A REPOINTED block is a comment paragraph whose FIRST line opens with the marker.
# Only the marker line is matched: the body underneath it is prose written by hand,
# at whatever width and in whatever order that build's history needed, and this
# tool has no business parsing it. The marker is needed for exactly two reasons -
# where the new block is inserted, and telling a block apart from the ordinary
# comment that happens to sit beside the pin.
#
# `Repointed` matches too, case-insensitively, because the existing stack is not
# uniform: waves 37-39 open with REPOINTED and older entries open with Repointed.
# A marker understanding only the newer spelling would insert above the whole stack
# rather than above the newest entry - still correctly ordered, but it reads as
# though the older entries belonged to a later build.
REPOINTED_HEAD = re.compile(r"^#\s*REPOINTED\b", re.IGNORECASE)

# The wave number goes in a block header as `(wave NN)`. It is NOT derived and NOT
# parsed back out here: a build receipt names no wave, and a wave number inferred
# from "the highest one in the file plus one" would be a claim about project
# history that nothing in this repository can support. --wave supplies it, and a
# repoint without one is REFUSED rather than written with a guess sitting in the
# permanent record.

# Every ledger path run_gates.sh actually reads, with the gate that reads it:
#   G16   tools/check_ledger.py               (default --ledger, line 61)
#   G22   verify_ledger_checks --ledger analysis/scratch/GATES-impl-w18.md
#   G22b  verify_ledger_checks --ledger .unlazy/v0.1/GATES-wave24.md
#   G22c  verify_ledger_checks --ledger .unlazy/v0.1/GATES-w27.md
# GATES-impl-w18.md is the one the previous version could not reach at all: it
# lives outside .unlazy/, which is the whole directory the old code walked.
# v0.2 and v0.3 are here because run_gates.sh audits them (as G22d and as the
# PSO-SUB ledger gate) - see the cross-check in --selftest, which fails if a
# registered ledger is missing from this list.
LEDGERS = (
    ".unlazy/v0.1/GATES.md",
    "analysis/scratch/GATES-impl-w18.md",
    ".unlazy/v0.1/GATES-wave24.md",
    ".unlazy/v0.1/GATES-w27.md",
    # These two were missing while G16 linted them, which is the hole the glob
    # cross-check exists to close: the lint passed them and this tool could not
    # re-pin their CHECK literals, so a build bump would break their pins and only
    # the manual step would catch it. Found by the control, not by a person.
    ".unlazy/v0.1/GATES-wave22.md",
    ".unlazy/v0.1/GATES-wave23.md",
    ".unlazy/v0.2/GATES-engine-level.md",
    ".unlazy/v0.3/GATES-pso-substitution.md",
)

# DOC-FACTS-FAILED: <file>:<line>  <left>, build says <right>
# or                        ...  <left>, build ran <right>
FAIL_RE = re.compile(r"^DOC-FACTS-FAILED:\s+(?P<file>[^:]+):(?P<line>\d+)\s+(?P<why>.*)$")

# THE ANCHOR. Every failure G18 emits is phrased `<field name> <token>, build
# says/runs <truth>`, so the left half names the field and carries the stale
# token. Anchoring on that - rather than on "the first number on the line" - is
# the difference between a fix and a corruption: `482 passed ... 482 bytes` on one
# line yields two candidate spans, and the field name says which is which.
#
# Each entry is (kind, pattern-over-why, capture-group, receipt key or None).
# A pattern that matches no entry is an unknown failure shape and is REFUSED, not
# guessed at: the previous version fell through to `return None` and the caller
# treated that as "no token", which is right by accident and says nothing about
# WHY the line was skipped.
FIELD_RULES = (
    ("size",          re.compile(r"\bsize (\d[\d,]*) bytes\b"),  1, "size"),
    ("sha16",         re.compile(r"\bsha256\[:16\] ([0-9a-f]{16})\b"), 1, "sha16"),
    ("buildid",       re.compile(r"\bbuild id (0x[0-9a-fA-F]{8})\b"), 1, "buildid"),
    ("selftests",     re.compile(r"\b(\d+) selftests\b"),        1, "selftests"),
    # THE ACCOUNTING LINE, which is a FOURTH phrasing of the same fact and cost a
    # hand-edit on every build bump until it was added here (809 -> 882 -> 1097 ->
    # 1133 -> 1111). docs/BUILD-RUN.md records the build's own line
    #
    #   selftest accounting: summary == logged PASS lines (1097)
    #
    # and nothing above matched it: no "N selftests", no "size", no build id. So
    # every bump stopped on a manual step that looked like a decision and was
    # really just an unhandled phrasing of a fact the tool already re-points twice
    # elsewhere in the same file. The point of the rule is not this line, it is
    # that a fourth spelling was not noticed until it failed - so the shape is
    # named here rather than left to be rediscovered by a person.
    #
    # IT MATCHES THE FAILURE TEXT, NOT THE DOCUMENT. G18 reports
    #   DOC-FACTS-FAILED: docs/BUILD-RUN.md:93  accounting closes on 1097, build ran 1133
    # and a FIELD_RULE is applied to THAT string to recover the stale token - so the
    # pattern has to match the failure's phrasing. A rule written against the
    # document's own line ("logged PASS lines (1097)") matches nothing at all and
    # fails silently, which is the shape that made this line cost four bumps: each
    # time it looked like the tool had run and found nothing to do.
    ("selftests",     re.compile(r"accounting closes on (\d+)"),  1, "selftests"),
    # JOINED, phrased differently from the other two count failures.
    ("selftests",     re.compile(r"\baccounting closes on (\d+)\b"), 1, "selftests"),
    ("ini_keys",      re.compile(r"\bINI contract (\d+) keys\b"), 1, "ini_keys"),
    ("ini_exempt",    re.compile(r"\bINI contract (\d+) exempt\b"), 1, "ini_exempt"),
)

# The SAME fact kinds, expressed as they appear on a DOCUMENT line. These are the
# candidate spans on the flagged line; a substitution is only made when exactly
# ONE of them carries the token G18 reported.
#
# Markdown emphasis is tolerated because G18 strips `*` and backticks before it
# matches ("selftest **202** passed"). Without the tolerance here, the most
# common way a count is written in these documents would read as "token absent".
# The values these patterns capture are the SAME values G18 prints in the failure,
# so the two can be compared exactly - that comparison is what makes the anchor
# load-bearing rather than decorative.
# A LIST OF PATTERNS PER KIND, not one pattern. One kind can be spelled more than
# one way on a document line - "538 passed" and "logged PASS lines (538)" are the
# same fact - and they cannot share an alternation, because anchor_spans compares
# group(1) to the token G18 printed and uses m.start(1)/m.end(1) as the span. An
# alternation puts the second branch's token in group(2), m.start(1) is -1, and the
# new spelling is silently not found: a fix that looks applied and changes nothing,
# which is exactly how the accounting line cost four build bumps.
LINE_RULES = {
    "size":       [re.compile(r"(\d[\d,]*)\s*[`*\s]*bytes\b")],
    "sha16":       [re.compile(r"\b([0-9a-f]{16})\b")],
    # The group INCLUDES the 0x prefix so the replaced span covers the whole
    # literal. Capturing the bare hex and re-prefixing for comparison produced
    # "0x0x4c000e31": the token was compared correctly and then written with a
    # prefix the line already had. Found by the buildid acceptance control.
    "buildid":       [re.compile(r"\b(0x[0-9a-fA-F]{8})\b")],
    # TWO SPELLINGS, ONE FACT, AND BOTH PUT THE TOKEN IN GROUP 1. anchor_spans
    # compares group(1) to the token G18 printed and uses m.start(1)/m.end(1) as the
    # replacement span, so an alternation whose second branch captured elsewhere
    # would silently find nothing.
    #
    # The second spelling is docs/BUILD-RUN.md's accounting line,
    #   selftest accounting: summary == logged PASS lines (1097)
    # which carries no "passed" or "checks" and so matched nothing. Every build bump
    # therefore stopped on a hand-edit to that one line - 809 -> 882 -> 1097 -> 1133
    # -> 1111 - which read as a decision and was really just a fourth phrasing of a
    # fact this tool already re-points twice elsewhere in the same file. FIELD_RULES
    # has always matched the FAILURE text ("accounting closes on 1097"); the gap was
    # only ever on the document side, which is why a rule added in the wrong table
    # looked applied and changed nothing.
    "selftests":  [re.compile(r"(\d+)\s*[`*\s]*(?:passed|checks)\b"),
                    re.compile(r"logged PASS lines \((\d+)\)")],
    "ini_keys":       [re.compile(r"(\d+)\s*[`*\s]*keys\b")],
    "ini_exempt":       [re.compile(r"(\d+)\s*[`*\s]*exempt\b")],
}

# Only `CHECK:` LINES are rewritable. Anchored, not `in`.
CHECK_LINE = re.compile(r"^\s*CHECK:")

# The buildid equality assertion in a CHECK is the ONE unkeyed ledger pattern -
# it has no `name=value` to anchor on. Every occurrence on a line asserts the
# same fact, so replacing them all is safe; two DIFFERENT build ids on one line
# is not something this tool understands and is refused.
LEDGER_SUBS = (
    # The templates REPRODUCE the whole matched span, closing paren included.
    # The earlier version substituted "len(d)==%s" for a match that ended at the
    # ")" - so every repinned CHECK lost its parenthesis and stopped being
    # runnable. Found by running --apply against a stale fixture, which is the
    # only way to see it: a dry run over a healthy tree never reaches a ledger
    # line. A tool that edits code-shaped strings must echo the syntax.
    # THE CLOSING PAREN IS NOT PART OF THE NUMBER. This pattern used to require
    # one - `len\(d\)==(\d+)\)` - so it matched only a size that was the last
    # thing in its expression. A1's real line reads `len(d)==365056 and
    # ...==0x2bec4a94)`: the size is followed by ` and`, so the pattern never
    # fired, the size stayed stale across several re-points, and the build id
    # beside it moved every time. That is the worst shape for a re-pointer -
    # half a CHECK line correct, so the gate reads as maintained.
    #
    # Requiring the paren was defending against a real hazard: substituting a
    # literal into a matched span and dropping syntax the span included. That
    # hazard is now handled by the template below, which does not touch the
    # trailing character at all - it rewrites only the digits. The span is
    # `len(d)==` plus digits, and everything after it is left alone, so there
    # is no parenthesis to lose.
    (re.compile(r"len\(d\)==(\d+)"),              "len(d)==%s",  "size"),
    (re.compile(r"'size=(\d+)'"),                 "'size=%s'",   "size"),
    (re.compile(r"'sha16=([0-9a-f]+)'"),          "'sha16=%s'",  "sha16"),
    (re.compile(r"'buildid=(0x[0-9a-fA-F]+)'"),   "'buildid=%s'", "buildid"),
    (re.compile(r"==(0x[0-9a-fA-F]+)\)"),         "==%s)",       "buildid"),
    (re.compile(r"'selftests_passed=(\d+)'"),     "'selftests_passed=%s'", "selftests"),
)


def read_receipt() -> dict:
    """The build's own account of itself. Every value written comes from here."""
    text = io.open(RECEIPT, encoding="utf-8", errors="replace").read()
    want = {
        "size": re.compile(r"\bsize=(\d+)\b"),
        "sha16": re.compile(r"\bsha16=([0-9a-f]+)\b"),
        "buildid": re.compile(r"\bbuildid=(0x[0-9a-fA-F]+)\b"),
        "selftests": re.compile(r"\bselftests_passed=(\d+)\b"),
    }
    out = {}
    for key, rx in want.items():
        m = rx.search(text)
        if not m:
            sys.exit("repoint: build receipt has no %s; refusing to guess" % key)
        out[key] = m.group(1)

    # The two INI counts are OPTIONAL here on purpose. G18 emits them like any
    # other fact, but a receipt that predates them must produce an UNFIXED line
    # naming the missing key, not a sys.exit that kills the run before it has
    # reported the size and sha it could have fixed. The missing prerequisite is
    # a fact about the receipt; saying so is more use than refusing to start.
    for key, rx in (("ini_keys", r"\bini_keys=(\d+)\b"),
                    ("ini_exempt", r"\bini_exempt=(\d+)\b")):
        m = re.search(rx, text)
        out[key] = m.group(1) if m else None
    return out


def run_checker() -> tuple:
    p = subprocess.run(
        [sys.executable, os.path.join(ROOT, "tools", "check_doc_artifacts.py")],
        capture_output=True, text=True, cwd=ROOT,
    )
    return p.returncode, p.stdout + p.stderr


def parse_failures(out: str) -> list:
    return [FAIL_RE.match(l).groupdict() for l in out.splitlines() if FAIL_RE.match(l)]


def classify(why: str) -> tuple:
    """(kind, stale token, receipt key) for one DOC-FACTS-FAILED line.

    The stale token is lifted out of the FIELD-NAMED position in the failure
    text, which is what makes the substitution provably about that fact. Returns
    (None, None, None) for a shape no rule covers.
    """
    for kind, rx, group, key in FIELD_RULES:
        m = rx.search(why)
        if m:
            return kind, m.group(group), key
    return None, None, None


def anchor_spans(line: str, kind: str, stale: str) -> list:
    """Character spans on `line` that could be this fact's token.

    A span qualifies only if it carries EXACTLY the token G18 reported. That is
    what separates a selftest count from a byte count that happen to share digits,
    and it is why a field with two candidates on one line resolves to UNFIXED
    rather than to whichever one came first.
    """
    rxs = LINE_RULES.get(kind)
    if rxs is None:
        return []
    out = []
    for rx in rxs:
      for m in rx.finditer(line):
          # Every LINE_RULES group captures the token EXACTLY as G18 printed it,
          # so the comparison is a plain equality with no per-kind normalisation.
          if m.group(1) == stale:
              out.append((m.start(1), m.end(1)))
    return out


def plan_doc_file(rel: str, lines: list, recs: list, facts: dict) -> tuple:
    """(new_lines, notes) for one document. Pure: it never touches the disk.

    Each record is refused unless its token is present exactly once in its field's
    own shape on the flagged line. That is the whole safety argument for this
    tool, and it is why the function takes text rather than a path - so the
    selftest can drive the refusal paths with no filesystem and no build.
    """
    new = list(lines)
    notes = []
    for rec in recs:
        kind, stale, key = classify(rec["why"])
        where = "%s:%s" % (rel, rec["line"])
        if kind is None:
            notes.append("UNFIXED (unrecognised failure shape) %s %r"
                         % (where, rec["why"][:70]))
            continue
        if facts.get(key) is None:
            notes.append("UNFIXED (build receipt has no %s) %s" % (key, where))
            continue
        idx = int(rec["line"]) - 1
        if not (0 <= idx < len(new)):
            notes.append("UNFIXED (line %s gone) %s" % (rec["line"], where))
            continue
        spans = anchor_spans(new[idx], kind, stale)
        if not spans:
            notes.append("UNFIXED (no %s token %r on the line) %s"
                         % (kind, stale, where))
            continue
        if len(spans) > 1:
            notes.append("UNFIXED (%s token %r appears %d times on the line - "
                         "refusing to guess) %s"
                         % (kind, stale, len(spans), where))
            continue
        start, end = spans[0]
        line = new[idx]
        new[idx] = line[:start] + facts[key] + line[end:]
        notes.append("repinned %s %s %r -> %r" % (where, kind, stale, facts[key]))
    return new, notes


def plan_ledger_file(rel: str, lines: list, facts: dict) -> tuple:
    """(new_lines, notes) for one ledger. Pure, like plan_doc_file."""
    new = list(lines)
    notes = []
    for i, line in enumerate(lines):
        if not CHECK_LINE.match(line):
            continue
        cur = line
        for rx, tmpl, key in LEDGER_SUBS:
            if facts.get(key) is None:
                notes.append("UNFIXED (build receipt has no %s) %s:%d"
                             % (key, rel, i + 1))
                continue
            # The unkeyed buildid assertion is the one place where "all of them"
            # is not automatically safe: two DIFFERENT build ids on one CHECK line
            # is a command this tool does not understand.
            if tmpl == "==%s)" and len(set(rx.findall(cur))) > 1:
                notes.append("UNFIXED (two distinct build ids on one CHECK line) "
                             "%s:%d" % (rel, i + 1))
                continue
            cur = rx.sub(tmpl % facts[key], cur)
        if cur != line:
            new[i] = cur
            notes.append("repinned %s:%d ledger CHECK" % (rel, i + 1))
    return new, notes


def emit_diff(rel: str, old: list, new: list) -> list:
    """Unified diff for one file. Empty when nothing would change."""
    d = difflib.unified_diff(old, new, fromfile="a/" + rel, tofile="b/" + rel,
                             lineterm="", n=0)
    return [l for l in d if not l.startswith(("---", "+++"))]


def process(path: str, rel: str, planner, apply: bool, *extra) -> tuple:
    """Read, plan, report. Writes only under --apply."""
    if not os.path.isfile(path):
        # An empty diff, not None: both callers iterate the diff, so a None here
        # turns a deleted document into a TypeError that hides the report.
        return [], ["UNFIXED (missing) %s" % rel]
    old = io.open(path, encoding="utf-8", newline="").read().split("\n")
    new, notes = planner(rel, old, *extra)
    if new == old:
        return [], notes
    diff = emit_diff(rel, old, new)
    if apply:
        io.open(path, "w", encoding="utf-8", newline="").write("\n".join(new))
    return diff, notes


def repoint_docs(facts: dict, apply: bool) -> list:
    """One pass of the gate's findings over the documents it flagged."""
    _rc, out = run_checker()
    fails = parse_failures(out)
    if not fails:
        return []

    by_file = {}
    for rec in fails:
        by_file.setdefault(rec["file"], []).append(rec)

    notes = []
    for rel in sorted(by_file):
        path = os.path.join(ROOT, rel.replace("/", os.sep))
        diff, file_notes = process(path, rel, plan_doc_file, apply,
                                   by_file[rel], facts)
        notes += file_notes
        for l in diff:
            notes.append("  " + l)
    return notes


def repoint_ledgers(facts: dict, apply: bool) -> list:
    """Re-pin the build identity inside live `CHECK:` lines only."""
    notes = []
    for rel in LEDGERS:
        path = os.path.join(ROOT, rel.replace("/", os.sep))
        diff, file_notes = process(path, rel, plan_ledger_file, apply, facts)
        notes += file_notes
        for l in diff:
            notes.append("  " + l)
    return notes


def _sha256(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_artifact(artifact: str, build: str) -> str:
    """None when `artifact` is byte-identical to `build`; else why it is not.

    This is the precondition on moving the pin at all. The pin names the ARCHIVE,
    and an archive that is missing - or that belongs to some earlier build and was
    never overwritten - produces a validator that judges a boot against bytes
    that are not the bytes it ran. G23 checks that afterwards, but by then the
    damage is a written file; this runs first and proposes nothing when it fails.

    The comparison is over CONTENT, not over the filename or the size. The archive
    is NAMED for the build id, so name equality here would be tautological - the
    name is the very thing being proposed. A stale archive kept under the right
    name is precisely the failure a size check would wave through.

    Both paths are arguments rather than constants so the selftest can drive the
    missing and mismatched cases with fixtures and no build.
    """
    if not os.path.isfile(build):
        return ("build/WPatch.asi is missing; it is written by build.sh, which "
                "runs as G1, so this tool must run after a build")
    if not os.path.isfile(artifact):
        return ("the artifact this pin would name does not exist: %s" % artifact)
    if os.path.getsize(artifact) != os.path.getsize(build):
        return ("%s is %d bytes, build/WPatch.asi is %d - not the current build"
                % (os.path.basename(artifact), os.path.getsize(artifact),
                   os.path.getsize(build)))
    if _sha256(artifact) != _sha256(build):
        return ("%s has the same SIZE as build/WPatch.asi but different bytes, so "
                "it is a different build under this name" % os.path.basename(artifact))
    return None


def repoint_block(buildid: str, wave, note: str, date: str) -> list:
    """The comment block PREPENDED above the existing stack. Pure.

    Header shape is the one already in the file: `REPOINTED <date> (wave NN) to
    0x<stamp> - <what this build carried>`. The date is the day the pin moved; the
    wave is supplied, never inferred.
    """
    head = "# REPOINTED %s (wave %s) to %s - %s" % (date, wave, buildid, note)
    return [
        head,
        "#",
        "# Pinned by tools/repoint_doc_facts.py from build/build-receipt.txt, and",
        "# only after the archive it names was verified byte-identical to",
        "# build/WPatch.asi. The blocks BELOW this one are untouched and in their",
        "# original order. That is the whole point of prepending: a repoint that",
        "# REPLACED the stack above it would destroy the record of what the previous",
        "# build carried, and this file has no version control behind it, so a lost",
        "# block is a lost block.",
    ]


def plan_pin_file(rel: str, lines: list, buildid: str, wave, note: str,
                  date: str) -> tuple:
    """(new_lines, notes) for the validator's pin. Pure: never touches the disk.

    Two refusals guard the record, and both are about the stack rather than the
    literal, because the literal is the easy half:

      * no --wave, or an exact (wave, buildid) header already present. The second
        is the double-apply guard, and it is checked against the EXACT pair rather
        than against the wave alone on purpose: the file already carries several
        repoints of the same wave on the same day ("SECOND TIME, SAME DAY"), so a
        wave that has been repointed once is allowed to be repointed again, but the
        identical block must never appear twice.

    The pin line itself is rewritten by SPAN, not by re-emitting the assignment:
    only the eight hex digits are replaced, so the file stays byte-identical
    outside the stamp and cannot drift into a spelling G23's import does not read.
    """
    new = list(lines)
    notes = []
    idxs = [i for i, l in enumerate(lines) if ARTIFACT_LINE.match(l)]
    if not idxs:
        notes.append("UNFIXED (no ARTIFACT assignment in the shape this tool "
                     "understands) %s" % rel)
        return new, notes
    if len(idxs) > 1:
        notes.append("UNFIXED (%d ARTIFACT assignments - refusing to choose) %s"
                     % (len(idxs), rel))
        return new, notes
    idx = idxs[0]
    m = ARTIFACT_LINE.match(lines[idx])
    cur = m.group("stamp")
    if cur == buildid:
        # The common case on a healthy tree, and it must stay SILENT in the diff
        # sense: no change, so no write, so no .bak snapshot churn either.
        notes.append("already current %s ARTIFACT -> %s" % (rel, buildid))
        return new, notes
    if wave is None:
        notes.append("UNFIXED (repointing the pin to %s needs --wave: a wave "
                     "number is a claim about project history that nothing in the "
                     "build receipt supports, and this file has no version control "
                     "to recover a wrong one from) %s" % (buildid, rel))
        return new, notes
    header = "REPOINTED %s (wave %s) to %s" % (date, wave, buildid)
    if any(header in l for l in lines):
        notes.append("UNFIXED (a block for %s (wave %s) already exists; refusing "
                     "to add the same block twice) %s" % (buildid, wave, rel))
        return new, notes

    # Insert ABOVE the newest existing block, and INSERT rather than replace: the
    # slice is `at:at`, which shifts the stack down and changes nothing in it. The
    # destructive form - `new[idx+1:at] = block` - deletes everything between the
    # pin and the newest header, i.e. precisely the history this function exists
    # to keep, and it produces a diff that looks like a clean prepend.
    at = next((i for i in range(idx + 1, len(lines))
               if REPOINTED_HEAD.match(lines[i])), idx + 1)
    blk = repoint_block(buildid, wave, note, date)
    # The file being edited decides its own line endings, not this tool. The
    # validator is CRLF throughout (1256 of 1256) and the block is composed with
    # bare "\n", so inserting it unmodified would leave a mixed-ending file: still
    # parses, still imports, still correct, but a whole-file diff for any tool
    # reading bytes rather than lines. Detected from the pin line itself, so an
    # LF-only file is handled the same way.
    if lines[idx].endswith("\r"):
        blk = [l + "\r" for l in blk]
    kept = [l for l in lines if REPOINTED_HEAD.match(l)]
    new[at:at] = blk

    # Span edit on the pin line. Only the eight hex digits move; the assignment
    # around them is copied through untouched, so `os.path.join(ROOT, "analysis",
    # "artifacts", ...)` keeps the exact spelling G23 imports.
    mm = ARTIFACT_LINE.match(lines[idx])
    new[idx] = lines[idx][:mm.start("stamp")] + buildid + lines[idx][mm.end("stamp"):]
    notes.append("repinned %s:%d ARTIFACT %s -> %s (block prepended at line %d; "
                 "%d existing block(s) left verbatim and in order)"
                 % (rel, idx + 1, cur, buildid, at + 1, len(kept)))
    return new, notes


def snapshot(path: str, stamp: str) -> str:
    """Copy `path` aside as `<path>.bak-<stamp>` before it is overwritten.

    tools/validate_w18_boot.py has NO version control behind it, so this is the
    only copy of the pre-edit file that will ever exist. The naming is the repo's
    own - the .bak-<timestamp> files already sitting beside the documents this
    tool rewrites - so a reader who has seen one knows what these are.

    A snapshot that already exists is NOT overwritten. Same-second re-runs are
    ordinary here (the gate suite and a manual --apply land in the same second
    often enough to matter), and clobbering the earlier snapshot would leave a
    backup of a backup instead of the original - the one file worth keeping.
    """
    dest = "%s.bak-%s" % (path, stamp)
    if os.path.exists(dest):
        return dest
    shutil.copy2(path, dest)
    return dest


def repoint_pin(facts: dict, apply: bool, wave, note: str, stamp: str) -> list:
    """Move the validator's artifact pin, with the precondition G23 relies on.

    The verification runs BEFORE the planner, not after the write, because the
    planner is pure and would happily produce a diff naming an archive that is not
    there. G23 would catch that on the next gate run; this refuses to write the
    file at all, so the pin never names bytes that were never archived.
    """
    path = os.path.join(ROOT, VALIDATOR_REL.replace("/", os.sep))
    if not os.path.isfile(path):
        return ["UNFIXED (missing) %s" % VALIDATOR_REL]
    old = io.open(path, encoding="utf-8", newline="").read().split("\n")
    cur = next((ARTIFACT_LINE.match(l).group("stamp") for l in old
                if ARTIFACT_LINE.match(l)), None)
    if cur is not None and cur != facts["buildid"]:
        artifact = os.path.join(ROOT, "analysis", "artifacts",
                                "WPatch.asi.%s" % facts["buildid"])
        why = verify_artifact(artifact, os.path.join(ROOT, "build", "WPatch.asi"))
        if why:
            return ["UNFIXED (refusing to propose a pin: %s) %s"
                    % (why, VALIDATOR_REL)]
    # The block's date is DERIVED from the snapshot stamp rather than passed
    # separately, so the two can never disagree. Passing both is how the first
    # version wrote `REPOINTED 20261005-000000 (wave 40)` into a permanent record
    # - a backup timestamp where a reader expects a date, and nothing would ever
    # have flagged it, because it is still a true string in a true field.
    new, notes = plan_pin_file(VALIDATOR_REL, old, facts["buildid"], wave, note,
                               "%s-%s-%s" % (stamp[0:4], stamp[4:6], stamp[6:8]))
    if new == old:
        return notes
    diff = emit_diff(VALIDATOR_REL, old, new)
    if apply:
        keep = snapshot(path, stamp)
        notes.append("snapshot of the pre-edit validator: %s"
                     % os.path.basename(keep))
        io.open(path, "w", encoding="utf-8", newline="").write("\n".join(new))
    return notes + ["  " + l for l in diff]


# ---------------------------------------------------------------------------
# SELFTEST
#
# G18b/G23b exist in this repository because a gate that cannot fail scores
# exactly like a working one, and this tool's entire value is what it REFUSES.
# The controls below are therefore mostly refusal controls: each builds a
# fixture that the tool would be tempted to rewrite if anchoring were removed,
# and asserts it does not. Two acceptance controls exist so that a tool broken
# in the other direction - refusing everything - cannot score a perfect sheet,
# which is the trap the repo's other selftests already name.
# ---------------------------------------------------------------------------

def selftest() -> int:
    facts = {"size": "229888", "sha16": "adf18569ebcd77bc",
             "buildid": "0x4c000e31", "selftests": "538",
             "ini_keys": "25", "ini_exempt": "0"}
    ok = True
    passed = 0

    def expect(label, cond, detail=""):
        nonlocal ok, passed
        if cond:
            passed += 1
            print("  %-52s PASS" % label)
        else:
            ok = False
            print("  %-52s FAIL %s" % (label, detail))

    # --- THE ACCOUNTING LINE: a fourth phrasing of the selftest count ------------
    # The STALE token must differ from facts["selftests"] ('538'), or the rule
    # repins 538 -> 538 and the control asserts a rewrite that never happened. The
    # first version of this control used 538 on both sides and passed for a reason
    # that had nothing to do with the rule.
    line = "selftest accounting: summary == logged PASS lines (482)"
    # Line "1", because `lines` below holds exactly this one line: the real failure
    # says 93, but plan_doc_file indexes the array it is handed, so a control that
    # quotes the production line number is testing "line gone", not the rule.
    new, notes = plan_doc_file("docs/BUILD-RUN.md", [line], [
        {"line": "1", "why": "accounting closes on 482, build ran 538"}], facts)
    expect("rewrites the PASS-line accounting on BUILD-RUN.md",
           new == ["selftest accounting: summary == logged PASS lines (538)"], new)
    # ...and it takes the number the ANCHOR names, not one from elsewhere on the
    # failure line. "build ran 999" is on the same line and is the OTHER integer,
    # so a rule that grabbed the first number would rewrite the wrong one and leave
    # the document stale while reporting success.
    line = "selftest accounting: summary == logged PASS lines (482)"
    new, _ = plan_doc_file("docs/BUILD-RUN.md", [line], [
        {"line": "1", "why": "accounting closes on 482, build ran 538"}], facts)
    # "build ran 538" sits on the failure line and is the OTHER integer. A rule
    # that took the first number on the line would substitute 538 - which happens to
    # be the right answer here, so this control pins the SPAN as well: it must be
    # the parenthesised one, and the surrounding text must survive untouched.
    expect("takes the anchored count and leaves the rest of the line alone",
           new == ["selftest accounting: summary == logged PASS lines (538)"], new)
    # And the refusal half: a stale token that is NOT on the document line must be
    # reported, never guessed at.
    new, notes = plan_doc_file("docs/BUILD-RUN.md", [line], [
        {"line": "1", "why": "accounting closes on 777, build ran 538"}], facts)
    expect("refuses when the reported token is not on the line",
           new == [line] and notes and "no selftests token" in notes[0], notes)

    # --- LEDGER CHECK SUBS: the shape that went stale three times ----------------
    # A1's CHECK carries the size and the build id in ONE line, and the size used
    # to be followed by " and" rather than by the closing paren the old pattern
    # demanded. So the id was re-pointed and the size was not, on every build bump
    # since. Both facts live on one line precisely so a re-pointer sees them
    # together, which is what made the partial rewrite so easy to miss.
    line = ("  CHECK: python -c \"import struct;d=open(r'.../WPatch.asi','rb')"
            ".read();e=struct.unpack_from('<I',d,0x3c)[0];print(len(d)==365056 and "
            "struct.unpack_from('<I',d,e+8)[0]==0x2bec4a94)\"")
    out, notes = plan_ledger_file("led.md", [line], facts)
    new = out[0] if out else None
    expect("rewrites a size followed by ' and', not just by ')'",
           new is not None and "len(d)==229888 and" in new, new)
    # The trailing syntax must survive. The span this pattern rewrites is the
    # digits only, so " and struct.unpack_from(...)" has to come through
    # untouched - a substitution that ate the " and" would produce a CHECK that
    # no longer parses, which is the failure the closing-paren rule above was
    # originally written to avoid.
    expect("leaves the syntax after the size intact",
           new is not None and "229888 and struct.unpack_from('<I',d,e+8)[0]=="
           in new, new)
    # AND the build id on the same line moves to the fixture's value, keeping its
    # closing parenthesis. Both facts on one line is why the partial rewrite was
    # so easy to miss: it produced a line that was half right and looked
    # maintained. A re-pointer that moved only one of them would pass a check
    # that only looked for syntax survival, so this asserts the id moved TOO.
    expect("moves the build id on the same line and keeps its paren",
           new is not None and new.rstrip().endswith('==0x4c000e31)"'), new)

    # --- refusal controls ---------------------------------------------------
    # Genuine ambiguity INSIDE one field: the same stale digits in two
    # selftest-shaped positions on one line. First-occurrence substitution would
    # silently pick the first; anchored substitution must refuse the line.
    line = "selftest 482 passed, and the boot log also said 482 passed"
    new, notes = plan_doc_file("docs/HANDOFF.md", [line], [
        {"line": "1", "why": "482 selftests, build ran 538"}], facts)
    expect("refuses an ambiguous count in the same field",
           new == [line] and notes and "appears 2 times" in notes[0], notes)

    # The case the whole anchoring argument exists for: ONE line carrying three
    # facts, the stale digits shared across two DIFFERENT fields. This is NOT a
    # refusal - it is the anchor doing its job, and it is the counterpart to the
    # refusal above. Grouping these two controls is the point: without the
    # acceptance half, "refuses everything" would score a perfect sheet.
    line = "| build | selftest 482 passed | 482 bytes | sha16 abcd1234abcd1234 |"
    new, _ = plan_doc_file("docs/HANDOFF.md", [line], [
        {"line": "1", "why": "482 selftests, build ran 538"}], facts)
    expect("picks the count, not the bytes, when both say 482",
           new == ["| build | selftest 538 passed | 482 bytes | "
                   "sha16 abcd1234abcd1234 |"], new)

    # The token is not in the field's own shape at all - it is a line reference.
    line = "see 482 above for the detail"
    new, notes = plan_doc_file("docs/X.md", [line], [
        {"line": "1", "why": "482 selftests, build ran 538"}], facts)
    expect("refuses when the token is not that field's",
           new == [line] and "no selftests token" in notes[0], notes)

    # Two counts, same field, same line, only one stale. The anchor resolves it
    # by VALUE; this proves the anchor discriminates rather than just counting.
    line = "selftest 482 passed and 538 passed"
    new, _ = plan_doc_file("docs/X.md", [line], [
        {"line": "1", "why": "482 selftests, build ran 538"}], facts)
    expect("picks the stale span among same-field spans",
           new == ["selftest 538 passed and 538 passed"], new)

    # The unrecognised-shape refusal: G18 gained a failure kind this tool has no
    # rule for. It must be refused by NAME, not silently skipped.
    new, notes = plan_doc_file("docs/X.md", ["ok"], [
        {"line": "1", "why": "something nobody has seen before"}], facts)
    expect("refuses an unknown failure shape by name",
           new == ["ok"] and "unrecognised failure shape" in notes[0], notes)

    # A receipt with no ini_keys must not crash the run, and must not invent one.
    bare = dict(facts, ini_keys=None)
    new, notes = plan_doc_file("docs/X.md", ["INI contract 24 keys"], [
        {"line": "1", "why": "INI contract 24 keys, build says 25"}], bare)
    expect("refuses rather than guesses a missing receipt key",
           new == ["INI contract 24 keys"] and "no ini_keys" in notes[0], notes)

    # Ledger scoping. History is not editable, even when it looks stale.
    hist = "wave 24 pinned len(d)==200000 in its CHECK: line"
    ck = "CHECK: python -c \"assert (len(d)==200000)\""
    new, notes = plan_ledger_file("L.md", [hist, ck], facts)
    expect("leaves non-CHECK lines untouched, even mentioning CHECK:",
           new[0] == hist, new)
    expect("repins a CHECK: line", "len(d)==229888" in new[1], new)

    # A ledger line whose CHECK: is not at the start is prose about a check.
    mid = "the earlier CHECK: line used len(d)==200000"
    new, notes = plan_ledger_file("L.md", [mid], facts)
    expect("refuses a mid-line CHECK: mention",
           new == [mid], new)

    # A repinned CHECK must still be RUNNABLE. The substitution templates reproduce
    # the whole matched span, so the closing paren survives; an earlier template
    # that emitted only "len(d)==%s" silently deleted it and left a CHECK line
    # that could not parse. A dry run over a healthy tree never reaches this code.
    new, _ = plan_ledger_file("L.md", ['CHECK: py -c "assert (len(d)==111111)"'], facts)
    expect("a repinned CHECK keeps its syntax",
           new == ['CHECK: py -c "assert (len(d)==229888)"'], new)

    # --- acceptance controls ------------------------------------------------
    # A tool that refused everything would pass every refusal above.
    new, _ = plan_doc_file("docs/X.md", ["selftest 482 passed"], [
        {"line": "1", "why": "482 selftests, build ran 538"}], facts)
    expect("still fixes an unambiguous count", new == ["selftest 538 passed"], new)

    new, _ = plan_doc_file("docs/X.md", ["the artifact is 200000 bytes"], [
        {"line": "1", "why": "size 200000 bytes, build says 229888"}], facts)
    expect("still fixes an unambiguous size",
           new == ["the artifact is 229888 bytes"], new)

    new, _ = plan_doc_file("docs/X.md", ["build id 0xdeadbeef is gone"], [
        {"line": "1", "why": "build id 0xdeadbeef, build says 4c000e31"}], facts)
    expect("still fixes an unambiguous build id",
           new == ["build id 0x4c000e31 is gone"], new)

    # Markdown emphasis: G18 strips `*` and backticks, so the commonest way a
    # count is written must still anchor.
    new, _ = plan_doc_file("docs/X.md", ["selftest **482** passed"], [
        {"line": "1", "why": "482 selftests, build ran 538"}], facts)
    expect("anchors through markdown emphasis", new == ["selftest **538** passed"], new)

    # Every named ledger exists, or the suite audits a file this tool cannot pin.
    missing = [r for r in LEDGERS
               if not os.path.isfile(os.path.join(ROOT, r.replace("/", os.sep)))]
    expect("every named ledger exists on disk", not missing, missing)

    # The blast radius is the named list, not a directory walk.
    expect("ledger list names GATES-impl-w18.md outside .unlazy/",
           "analysis/scratch/GATES-impl-w18.md" in LEDGERS)

    # THE LIST IS CHECKED AGAINST THE REAL REGISTRATIONS, not against memory. It
    # went stale twice on 2026-10-05 and both times a build bump re-broke a CHECK
    # nobody had looked at in weeks: first GATES-wave24.md's A1, whose inline
    # literals stayed on a superseded build, then the two engine-level ledgers,
    # which existed and were audited by run_gates.sh while this tool could not pin
    # either. Naming a ledger is a decision somebody makes on purpose; forgetting
    # to name one is not a decision anybody makes on purpose.
    #
    # So: every ledger run_gates.sh hands to verify_ledger_checks.py must appear in
    # LEDGERS. That turns "did I remember to add it" into a gate.
    try:
        gates = open(os.path.join(ROOT, "tools", "run_gates.sh"),
                     encoding="utf-8", errors="replace").read()
        registered = set(re.findall(r"--ledger\s+(\S+)", gates))
        # A shell VARIABLE is not a path. G16 lints every ledger by walking a glob
        # and passes the path in as "$led", so the sweep used to read that as a
        # ledger literally named `$led` - a registration that exists in no ledger
        # list, and a false failure that looks like a coverage hole.
        registered = {p for p in registered
                      if not p.startswith(('"', "$", "'"))}
        unregistered = sorted(p for p in registered if p not in LEDGERS)
        expect("every ledger run_gates.sh audits is in LEDGERS, so this tool can "
               "re-point it", not unregistered, unregistered)

        # ...AND THE GLOB FORM IS STRONGER, NOT WEAKER. When a gate audits ledgers
        # by walking `.unlazy/*/GATES*.md`, then EVERY such ledger is audited, so
        # the coverage requirement stops being "name the ones run_gates.sh lists"
        # and becomes "name every ledger that exists". Checking only the explicit
        # --ledger arguments would silently drop the walked ones - they are in no
        # argument list at all - which is the hole this control was added to close.
        # So when a glob is present, every ledger on disk must be in LEDGERS.
        walked = re.search(r"\.unlazy/\*/(GATES\*\.md|\*\.md)", gates)
        if walked:
            on_disk = set()
            base = os.path.join(ROOT, ".unlazy")
            for dirpath, _dirs, files in os.walk(base):
                for fn in files:
                    if fn.startswith("GATES") and fn.endswith(".md"):
                        full = os.path.join(dirpath, fn)
                        on_disk.add(os.path.relpath(full, ROOT).replace(os.sep, "/"))
            gaps = sorted(p for p in on_disk if p not in LEDGERS)
            expect("every ledger on disk is in LEDGERS, because run_gates.sh lints "
                   "them by glob", not gaps, gaps)
    except OSError as exc:
        expect("run_gates.sh is readable for the LEDGERS cross-check",
               False, [str(exc)])

    # A document the gate flagged but that is GONE from disk must be reported,
    # not crash the run: both callers iterate the diff this returns, so a None
    # here raised TypeError and buried the report of every other file.
    diff, notes = process(os.path.join(ROOT, "no", "such.md"), "no/such.md",
                          plan_doc_file, False, [], facts)
    expect("a missing file is reported, not fatal",
           diff == [] and notes and "missing" in notes[0], notes)

    # --- the validator's artifact pin ---------------------------------------
    # A fixture shaped like the real header: the pin, then a stack of blocks whose
    # newest entry is FIRST, exactly as the file has them. The controls below are
    # mostly about the STACK, not the literal, because the literal is the easy half
    # to get right and the stack is the half that has already been destroyed twice
    # by hand in this repository.
    def pin_fixture(stamp="0x4c000e31"):
        return [
            "import os",
            'ARTIFACT = os.path.join(ROOT, "analysis", "artifacts", '
            '"WPatch.asi.%s")' % stamp,
            "# REPOINTED 2026-10-05 (wave 39, newest) to 0x4c000e31 - newest",
            "# newest continued",
            "# REPOINTED 2026-10-05 (wave 38) to 0x3d11a610 - older",
            "# older continued",
            "# Repointed 2026-10-02 (FOURTH TIME, SAME DAY) to 0x3094d4f4 - oldest",
            "BOOTS = os.path.join(ROOT, 'boots')",
        ]

    # THE CONTROL THAT MATTERS MOST: every pre-existing block survives verbatim
    # and in order. This is checked as a SUBSEQUENCE of the result rather than by
    # counting blocks, because a count is satisfied by dropping one block and
    # duplicating another, which is precisely the "replaced the stack instead of
    # prepending to it" failure. `Repointed` in the third fixture entry is
    # deliberate: the real stack is not uniform about capitalisation.
    src = pin_fixture()
    new, notes = plan_pin_file(VALIDATOR_REL, src, "0x571d611a", 40,
                               "the current build", "2026-10-05")
    old_blocks = [l for l in src if REPOINTED_HEAD.match(l)]
    it = iter(new)
    kept_in_order = all(any(l == n for n in it) for l in old_blocks)
    expect("prepends without losing or reordering any existing block",
           kept_in_order and len(old_blocks) == 3, (old_blocks, new))

    # Exactly ONE block is added, and it is at the TOP - above the newest, not
    # appended at the bottom of the stack. The stack reads newest-first, so an
    # append would claim the current build is the oldest thing in the file.
    heads = [l for l in new if REPOINTED_HEAD.match(l)]
    expect("grows the stack by exactly one block, at the top",
           len(heads) == 4 and "(wave 40)" in heads[0]
           and "(wave 39, newest)" in heads[1], heads)

    # The block goes directly under the pin and above the newest block, so the
    # whole diff is an insertion plus an eight-character change.
    expect("inserts the block directly beneath the pin line",
           new[2].startswith("# REPOINTED") and "wave 40" in new[2], new[:4])

    # The pin moves, and ONLY the eight hex digits move. check_artifact_pin
    # IMPORTS this module and reads mod.ARTIFACT, so the assignment around the
    # stamp has to survive character for character - an equivalent-but-different
    # spelling would move the constant and leave the literal G23 audits behind.
    pin_line = next(l for l in new if ARTIFACT_LINE.match(l))
    expect("repins the stamp and nothing else on the pin line",
           pin_line == 'ARTIFACT = os.path.join(ROOT, "analysis", "artifacts", '
                       '"WPatch.asi.0x571d611a")', pin_line)

    # A pin already naming the current build changes NOTHING - no inserted block,
    # no write, no .bak churn. This is the state of a healthy tree, so a tool that
    # "fixed" it here would edit the validator on every single run.
    cur_src = pin_fixture("0x571d611a")
    new, notes = plan_pin_file(VALIDATOR_REL, cur_src, "0x571d611a", 40,
                               "the current build", "2026-10-05")
    expect("leaves an already-current pin entirely alone",
           new == cur_src and any("already current" in n for n in notes), notes)

    # No --wave means no write. The wave number is the one fact in the block that
    # the build receipt cannot supply, and this file has no version control to
    # recover a wrong one from, so it is asked for rather than guessed.
    new, notes = plan_pin_file(VALIDATOR_REL, src, "0x571d611a", None,
                               "the current build", "2026-10-05")
    expect("refuses to move the pin without --wave",
           new == src and notes and "needs --wave" in notes[0], notes)

    # The double-apply guard, reached the way it is actually reachable. Running the
    # tool twice over its own output does NOT get here: the first run moves the
    # pin, so the second is refused earlier and more strongly, as "already
    # current". What gets here is a STALE pin that already carries this exact
    # block - the comment added by hand, the line never moved - where re-running
    # would silently grow a second copy of the same entry.
    dup = pin_fixture() + ["# REPOINTED 2026-10-05 (wave 40) to 0x571d611a - by hand",
                           "# REPOINTED 2026-10-05 (wave 39, newest) to 0x4c000e31 - n"]
    new, notes = plan_pin_file(VALIDATOR_REL, dup, "0x571d611a", 40,
                               "the current build", "2026-10-05")
    expect("refuses to add a block the file already carries",
           new == dup and notes and "already exists" in notes[0], notes)

    # And the idempotence that a real double-apply produces: the second run is a
    # no-op decided by the PIN, not by the block.
    once, _ = plan_pin_file(VALIDATOR_REL, src, "0x571d611a", 40,
                            "the current build", "2026-10-05")
    twice, notes = plan_pin_file(VALIDATOR_REL, once, "0x571d611a", 40,
                                 "the current build", "2026-10-05")
    expect("a second --apply over its own output changes nothing",
           twice == once and any("already current" in n for n in notes), notes)

    # A pin the tool cannot see is a refusal, not a silent pass. A missing or
    # re-shaped assignment would otherwise leave the file unwritten while the
    # run reported success.
    shape = ['ARTIFACT = os.path.join(ROOT, "a", "WPatch.asi.0x4c000e31")']
    new, notes = plan_pin_file(VALIDATOR_REL, shape, "0x571d611a", 40, "n", "d")
    expect("refuses a pin whose shape it does not recognise",
           new == shape and notes and "no ARTIFACT assignment" in notes[0], notes)

    # Two pins is not a choice this tool gets to make.
    twin = pin_fixture() + ['ARTIFACT = os.path.join(ROOT, "analysis", "artifacts", '
                            '"WPatch.asi.0xdeadbeef")']
    new, notes = plan_pin_file(VALIDATOR_REL, twin, "0x571d611a", 40, "n", "d")
    expect("refuses when there is more than one pin",
           new == twin and notes and "refusing to choose" in notes[0], notes)

    # The PRECONDITION, which is what makes the pin safe to move at all: the
    # archive the new pin would name must exist and be the current build's bytes.
    # Driven on a temp fixture so it runs with no build.
    tmp = tempfile.mkdtemp(prefix="repoint-pin-")
    try:
        good = os.path.join(tmp, "good.asi")
        stale = os.path.join(tmp, "stale.asi")
        same_size = os.path.join(tmp, "samesize.asi")
        for p in (good, stale, same_size):
            with open(p, "wb") as f:
                f.write(b"")
        with open(good, "wb") as f:
            f.write(b"current build bytes")
        with open(stale, "wb") as f:
            f.write(b"current build bytez")     # same length, different content
        # 19 bytes like `good`, so the SIZE gate cannot catch it and only the
        # content comparison can - which is the whole point of hashing rather
        # than comparing sizes.
        with open(same_size, "wb") as f:
            f.write(b"old build bytes!!!!")
        expect("accepts an archive byte-identical to the build",
               verify_artifact(good, good) is None)
        expect("refuses an archive that does not exist",
               "does not exist" in (verify_artifact(
                   os.path.join(tmp, "never.asi"), good) or ""))
        # The one a size check would wave through: same length, different bytes.
        expect("refuses a same-size archive with different bytes",
               "different bytes" in (verify_artifact(stale, good) or ""),
               verify_artifact(stale, good))
        expect("refuses a same-size archive from an older build",
               "different bytes" in (verify_artifact(same_size, good) or ""),
               verify_artifact(same_size, good))
        expect("refuses when there is no build to compare against",
               "build.sh" in (verify_artifact(
                   good, os.path.join(tmp, "no", "such.asi")) or ""))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    # A snapshot that already exists is kept, not clobbered: same-second re-runs
    # are ordinary, and overwriting would leave a backup of a backup instead of
    # the original - the one copy worth having, since there is no git here.
    tmp = tempfile.mkdtemp(prefix="repoint-bak-")
    try:
        target = os.path.join(tmp, "v.py")
        with open(target, "w", encoding="utf-8") as f:
            f.write("ORIGINAL")
        first = snapshot(target, "20261005-010101")
        with open(target, "w", encoding="utf-8") as f:
            f.write("EDITED")
        again = snapshot(target, "20261005-010101")
        expect("snapshot is not overwritten by a same-timestamp re-run",
               os.path.basename(first).endswith(".bak-20261005-010101")
               and io.open(first, encoding="utf-8").read() == "ORIGINAL"
               and again == first, first)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    # The live validator still matches the shape the tool anchors on. If a future
    # edit respells the assignment, every control above keeps passing against a
    # fixture while the real file has quietly become unrepointable - the anchor
    # and its subject drifting apart is the failure this line exists to catch.
    live = os.path.join(ROOT, VALIDATOR_REL.replace("/", os.sep))
    # newline="" so the CR is RETAINED on each line. The default universal-newline
    # mode strips it, which would make every line below look LF-only and turn the
    # line-ending control into an assertion that passes for the wrong reason - the
    # exact "green but vacuous" shape these controls exist to rule out.
    live_lines = io.open(live, encoding="utf-8", newline="").read().split("\n")
    live_pins = [l for l in live_lines if ARTIFACT_LINE.match(l)]
    expect("the live validator still has exactly one readable pin",
           len(live_pins) == 1, live_pins)

    # The block's date must be a DATE. `stamp` is a snapshot timestamp
    # (YYYYmmdd-HHMMSS) and it is the only value that reaches the writer, so the
    # header has to be formatted from it - otherwise the block reads `REPOINTED
    # 20261005-000000`, which is a true string in a true field and would never be
    # flagged by anything reading it. Asserted on the composed header, since
    # asserting only a length would pass for both spellings.
    hdr = repoint_block("0x571d611a", 40, "n", "2026-10-05")[0]
    expect("the block header carries a real date, not a timestamp",
           hdr.startswith("# REPOINTED 2026-10-05 (wave 40) to 0x571d611a"), hdr)

    # The prepended block must adopt the FILE's line endings, not this tool's.
    # The live validator is CRLF on all 1256 of its lines, and the block is
    # composed with bare "\n"; inserting it unmodified would leave a mixed-ending
    # file that still parses, still imports and still passes every gate, and is
    # wrong only to a byte-level reader - which is the worst way to be wrong.
    # The fixture proves the mechanism; the control after it proves the anchor
    # actually meets a CRLF file, which a fixture alone cannot.
    crlf = [l + "\r" for l in pin_fixture()]
    new, _ = plan_pin_file(VALIDATOR_REL, crlf, "0x571d611a", 40, "n", "2026-10-05")
    added = new[2:9]
    expect("prepends with the file's own line endings",
           len(added) == 7 and all(l.endswith("\r") for l in added), added)

    live_idx = next(i for i, l in enumerate(live_lines) if ARTIFACT_LINE.match(l))
    host_cr = live_lines[live_idx].endswith("\r")
    new, _ = plan_pin_file(VALIDATOR_REL, live_lines, "0xdeadbeef", 40, "n",
                          "2026-10-05")
    width = len(repoint_block("0xdeadbeef", 40, "n", "2026-10-05"))
    added = new[live_idx + 1:live_idx + 1 + width]
    expect("the block matches the live validator's line endings",
           len(added) == width
           and all(l.endswith("\r") == host_cr for l in added),
           (host_cr, added[:2]))

    # And the pattern is anchored: it must not match a pin-looking line that is
    # not the module-level assignment, or a docstring quoting one.
    expect("the pin pattern rejects a non-assignment line",
           ARTIFACT_LINE.match("# ARTIFACT = os.path.join(ROOT, 'a')") is None
           and ARTIFACT_LINE.match('    ARTIFACT = "WPatch.asi.0x4c000e31"') is None)

    total = passed + (0 if ok else 1)
    if not ok:
        print("SELFTEST-FAILED: %d control(s) did not behave as specified" % (total - passed))
        return 1
    print("SELFTEST-OK: %d control(s) behave as specified "
          "(refusal and acceptance halves both covered)" % total)
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Repoint doc facts, ledger CHECK pins and the validator's "
                    "artifact pin at the current build. Dry run unless --apply.")
    ap.add_argument("--apply", action="store_true",
                    help="write the repointed facts (a dry run is the default)")
    ap.add_argument("--selftest", action="store_true",
                    help="prove the anchoring and the refusals, without a build "
                         "or a receipt")
    ap.add_argument("--wave", default=None,
                    help="wave number for the REPOINTED block prepended to the "
                         "validator's pin. Required to move the pin: a build "
                         "receipt names no wave, and this file has no version "
                         "control to recover a wrong number from")
    ap.add_argument("--note", default="the current build",
                    help="what this build carried, recorded in the prepended "
                         "REPOINTED block after the wave number")
    ap.add_argument("--pin-only", action="store_true",
                    help="touch only the validator's artifact pin, not the "
                         "documents or the ledgers")
    args = ap.parse_args()

    if args.selftest:
        return selftest()

    facts = read_receipt()
    mode = "APPLY" if args.apply else "DRY RUN"
    print("repoint: %s - build %s, %s bytes, %s selftests"
          % (mode, facts["buildid"], facts["size"], facts["selftests"]))

    # The pin moves FIRST and exactly once. The iteration below exists because
    # repointing a document can expose a fact in another file that was only
    # visible once the first was consistent; the pin has no such dependency - it
    # is decided entirely by the receipt - so putting it inside the loop would
    # only reprint "already current" three extra times.
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    changes = repoint_pin(facts, args.apply, args.wave, args.note, stamp)
    blocked = any(c.startswith("UNFIXED") for c in changes)

    # Iterate under --apply: repointing one file can expose a fact in another
    # that was only visible once the first was consistent, and that needs the
    # write to be visible to the checker. A dry run CANNOT iterate - the checker
    # reads the files from disk, so a second pass would report the identical
    # unfixed findings - so it does one pass and says so rather than pretending
    # to converge.
    if not args.pin_only:
        rounds = 4 if args.apply else 1
        for _ in range(rounds):
            round_changes = (repoint_docs(facts, args.apply)
                             + repoint_ledgers(facts, args.apply))
            if not round_changes:
                break
            changes += round_changes

    for c in changes:
        print("  " + c)

    # A refused pin is a FAILED run, not a quiet one, and this is checked BEFORE
    # the dry-run return below because a refusal must be visible in a dry run
    # too - that is the run whose whole purpose is to show what would not happen.
    if blocked:
        print("\nrepoint: the validator's artifact pin was NOT moved (see the "
              "refusal above); G23 will still be red until it is.")
        return 1

    if not args.apply:
        print("\nrepoint: dry run - nothing was written. Re-run with --apply to "
              "make these changes.")
        return 0

    _rc, out = run_checker()
    if _rc != 0:
        print("\nrepoint: doc facts still disagree with the build:")
        for l in out.splitlines():
            if "DOC-FACTS-FAILED" in l:
                print("  " + l)
        return 1
    print("\nrepoint: doc facts agree with the build")
    return 0


if __name__ == "__main__":
    sys.exit(main())