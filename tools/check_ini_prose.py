#!/usr/bin/env python3
"""check_ini_prose.py - gate the SHIPPED INI's comment prose, not just its keys.

Why this exists
---------------
Every other gate in this project reads WPatch.ini's keys and values.
`ini_contract_check.sh` compares the template against the selftest contract and
`patchkeys.h`; both are key/value work. Nothing in the toolchain reads the
comment blocks, so a truncated, mangled, or mis-attached prose block passed the
whole suite silently and ships to an end user who reads the file to decide
whether a feature is worth turning on. The prose IS the documentation, and the
user had to hand-edit the file to fix prose defects - exactly the class of
defect no automated check here was watching for.

The format, which this file is the definition of
------------------------------------------------
    ; prose line
    ; prose line
    Key=Value
    <blank>

Prose PRECEDES its key. There are no inline comments after a value, and a prose
block is terminated by the key it documents. The block above the first section
header is the file header and documents no key; it is checked too, because it
is the first thing a user reads and nothing else in this repo covers it.

A commented-out key (`;Key=1`) is PROSE, not a key. That is why the retired
SkipSplashScreen block counts as a prose block rather than a missing key, and
why the key set here is 24 and not 27.

Scope: THIS FILE, and only this file. The path is a parameter defaulting to the
repo-root WPatch.ini, and the snapshot is read by exact path. Nothing globs or
walks a tree, so the historical snapshots in analysis/ini-snapshots/ - which
legitimately contain the retired keys - are never read as the subject. A gate
that inspects its own archive is a gate that reports a failure meaning nothing.

Checks, each with a stable diagnostic tag so a test can require the SPECIFIC
defect rather than merely a non-zero exit:
  [CRLF] [NO-EOF-NL] [TRAILING-WS] [TAB]
  [SMART-PUNCT]
  [NO-PROSE]        a key with an empty block above it
  [ORPHAN]          a prose block no key claims
  [INLINE-COMMENT]  a comment after a value, which this format forbids
  [LONG-LINE]
  [RETIRED-NAME]
  [KEY-MISSING]     in the snapshot, absent here
  [KEY-EXTRA]       not in the snapshot - a new key; re-pin deliberately
  [PROSE-DIFFERS]   byte comparison against the pinned hand-edit
  [HEADER-DIFFERS]
  [NO-SNAPSHOT] [NO-HEADER] [NO-SECTION] [SYNTAX]

The prose comparison is PER LIVE KEY, not whole-file. The snapshot legitimately
carries three retired blocks the template does not, so a whole-file comparison
would be born red; comparing the key set and then each key's block is both the
honest shape and the one that survives the retirement.

`--repin` is a tripwire release, meant to be a conscious act: a wave that
legitimately adds or removes a key goes red here until it re-pins, and says so.

usage:
    bash tools/py.sh tools/check_ini_prose.py [FILE] [--snapshot PATH] [--repin]
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_INI = os.path.join(ROOT, "WPatch.ini")
SNAP_DIR = os.path.join(ROOT, "analysis", "ini-snapshots")
# THE PIN MOVED, AND THE FILE IT MOVED FROM IS KEPT AS WHAT IT SAYS IT IS.
#
# `2026-09-27-user-hand-edit.pre-wave22-deploy.ini` is the user's own hand-edited
# INI as it stood on 2026-09-27, before the wave-22 deploy. Wave 40 added
# D3D12PsoSubstitute, which did not exist then, so re-pinning OVER that file would
# have made it assert the user had a setting they could not have had. Editing
# historical evidence to turn a gate green, with nothing failing to say so, is the
# failure this gate exists to catch - so the historical file is left exactly as it
# was and the PIN moved to a second file dated and named for what it contains.
#
# It is worth being precise about what happened here, because `--repin` overwrote
# the 2026-09-27 file before this was noticed. The tool offered exactly one way to
# add a key, and it is the right way for the PIN; it is the wrong way for an
# ARCHIVE. Those are two different jobs and they were sharing one filename.
#
# The gate still does its job: it now compares against the current hand-edit, so a
# future edit that silently rewords a key the user wrote is still caught.
SNAP = os.path.join(
    SNAP_DIR, "2026-10-05-user-hand-edit.post-w40-pso-substitute.ini"
)

SMART = {
    "em dash": chr(0x2014),
    "en dash": chr(0x2013),
    "left single quote": chr(0x2018),
    "right single quote": chr(0x2019),
    "left double quote": chr(0x201C),
    "right double quote": chr(0x201D),
}

RETIRED = ("SkipSplashScreen", "BackgroundCakMount", "EnableDebugDirectorGate")
MAX_LINE = 100  # measured max in the shipped file is 94
HEADER = "\x00header"

# The config keys live under this section; the INI contract is written against it.
REQUIRED_SECTION = "[WPatch]"

# The diagnostic vocabulary, owned here and imported by negtest_ini_prose.py.
# Both files must agree on these strings, and two hand-copied lists are the
# same drift class that cost this project a silent no-op anchor and a
# self-exclusion span that blinded a gate to its own file. One list, imported.
DIAG = {
    "crlf": "CRLF",
    "no_eof_newline": "NO-EOF-NL",
    "trailing_ws": "TRAILING-WS",
    "tab": "TAB",
    "smart_punct": "SMART-PUNCT",
    "no_prose": "NO-PROSE",
    "orphan": "ORPHAN",
    "inline_comment": "INLINE-COMMENT",
    "long_line": "LONG-LINE",
    "retired_name": "RETIRED-NAME",
    "key_missing": "KEY-MISSING",
    "key_extra": "KEY-EXTRA",
    "prose_differs": "PROSE-DIFFERS",
    "header_differs": "HEADER-DIFFERS",
    "no_snapshot": "NO-SNAPSHOT",
    "no_header": "NO-HEADER",
    "no_section": "NO-SECTION",
    "syntax": "SYNTAX",
    "no_file": "NO-FILE",
}


def tag(name):
    """The bracketed diagnostic for a check name, e.g. tag("tab") -> "[TAB]"."""
    return "[%s]" % DIAG[name]


def read(path):
    with open(path, "rb") as fh:
        raw = fh.read()
    if raw.startswith(b"\xef\xbb\xbf"):
        raise SystemExit("%s: has a UTF-8 BOM" % path)
    return raw


def parse(text):
    """Return (keys, prose, problems).

    keys  : ordered live key names, in file order
    prose : key -> list of prose lines from the block ABOVE it; the file header
            is stored under HEADER.
    """
    problems = []
    keys = []
    prose = {}
    pending = []
    block_start = 0
    lines = text.split("\n")

    def orphan(at):
        problems.append(
            tag("orphan") + " L%d: prose block of %d line(s) is claimed by no key - a "
            "truncated edit, or a key that was deleted and left its prose behind"
            % (at, len(pending))
        )

    for i, raw in enumerate(lines):
        line = raw.strip()
        if line.startswith(";"):
            if not pending:
                block_start = i + 1
            pending.append(line[1:].strip())
            continue
        m = re.match(r"^([A-Za-z][A-Za-z0-9_]*)=(.*)$", line)
        if m:
            key, value = m.group(1), m.group(2)
            keys.append(key)
            block = list(pending)
            if ";" in value:
                problems.append(
                    tag("inline_comment") + " L%d: %s has a comment after its value; "
                    "this format puts prose above the key" % (i + 1, key)
                )
                block.append("INLINE:" + value.split(";", 1)[1].strip())
            prose[key] = block
            if not any(p for p in block):
                problems.append(
                    tag("no_prose") + " L%d: %s has no prose above it" % (i + 1, key)
                )
            pending = []
            continue
        if line.startswith("["):
            if pending:
                if HEADER in prose:
                    orphan(block_start)
                else:
                    prose[HEADER] = list(pending)
            pending = []
            continue
        if line == "":
            if pending:
                # Look past the blank: prose, blank, then a KEY is the shape a
                # deleted key leaves. Otherwise it is the file header.
                j = i + 1
                while j < len(lines) and lines[j].strip() == "":
                    j += 1
                nxt = lines[j].strip() if j < len(lines) else ""
                if re.match(r"^[A-Za-z][A-Za-z0-9_]*=", nxt):
                    orphan(block_start)
                elif HEADER not in prose:
                    prose[HEADER] = list(pending)
                pending = []
            continue
        problems.append(tag("syntax") + " L%d: unrecognised line %r" % (i + 1, raw[:60]))
        pending = []

    if pending:
        if HEADER not in prose:
            prose[HEADER] = list(pending)
        else:
            orphan(block_start)
    return keys, prose, problems


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    repin = "--repin" in sys.argv[1:]
    ini = args[0] if args else DEFAULT_INI
    # An explicit --snapshot lets a test check a file that is not the shipped
    # template. Without it the snapshot is resolved relative to ROOT, so a temp
    # copy elsewhere would look unverified rather than unverified-and-typed.
    snap = SNAP
    if "--snapshot" in sys.argv[1:]:
        i = sys.argv[1:].index("--snapshot")
        if i + 1 < len(sys.argv[1:]):
            snap = sys.argv[1:][i + 1]
    problems = []

    if not os.path.exists(ini):
        print("INI-PROSE-FAILED %s %s does not exist" % (tag("no_file"), ini))
        return 1
    raw = read(ini)
    text = raw.decode("utf-8")
    lines = text.split("\n")

    # byte hygiene
    if b"\r" in raw:
        problems.append(tag("crlf") + " file contains CR; the repo is LF-only")
    if not raw.endswith(b"\n"):
        problems.append(tag("no_eof_newline") + " file does not end with a newline")
    for i, line in enumerate(lines, 1):
        if line != line.rstrip():
            problems.append(tag("trailing_ws") + " L%d: trailing whitespace" % i)
        if chr(9) in line:
            problems.append(tag("tab") + " L%d: tab character" % i)
        if len(line) > MAX_LINE:
            problems.append(
                tag("long_line") + " L%d: %d chars, over the %d limit - this file is "
                "read by people" % (i, len(line), MAX_LINE)
            )
        for name, ch in SMART.items():
            if ch in line:
                problems.append(tag("smart_punct") + " L%d: %s U+%04X" % (i, name, ord(ch)))
        for key in RETIRED:
            if key in line:
                problems.append(
                    tag("retired_name") + " L%d: retired key name %s appears" % (i, key)
                )

    keys, prose, structural = parse(text)
    problems.extend(structural)
    if HEADER not in prose:
        problems.append(tag("no_header") + " no file header prose above the first section")
    # The shipped file's first section must be [WPatch]: the config keys live
    # there, and ini_contract_check.sh and every consumer read that header. An
    # "any section exists" test passes when only [Diagnostics] survives, so the
    # required header is named rather than counted.
    sections = [l.strip() for l in lines if l.strip().startswith("[")]
    if not sections:
        problems.append(tag("no_section") + " no [section] header found")
    elif sections[0] != REQUIRED_SECTION:
        problems.append(
            tag("no_section") + " first section is %r, not the required %r"
            % (sections[0], REQUIRED_SECTION)
        )

    # key set + per-key prose, against the pinned hand-edit
    compared = 0
    if not os.path.exists(snap):
        problems.append(tag("no_snapshot") + " pinned snapshot missing: %s" % snap)
    elif not repin:
        want_keys, want, _ = parse(read(snap).decode("utf-8"))
        for key in want_keys:
            if key not in keys:
                problems.append(
                    tag("key_missing") + " %s: in the pinned hand-edit, absent here" % key
                )
        for key in keys:
            if key not in want_keys:
                problems.append(
                    tag("key_extra") + " %s: not in the pinned hand-edit - a new key; "
                    "re-pin deliberately or drop it" % key
                )
                continue
            compared += 1
            if prose[key] != want[key]:
                problems.append(
                    tag("prose_differs") + " %s: prose differs from the user's own "
                    "hand-edited file\n      pinned : %s\n      shipped: %s"
                    % (key, want[key], prose[key])
                )
        if prose.get(HEADER) != want.get(HEADER):
            problems.append(
                tag("header_differs") + " file header differs from the pinned hand-edit\n"
                "      pinned : %s\n      shipped: %s"
                % (want.get(HEADER), prose.get(HEADER))
            )

    if repin:
        if not os.path.isdir(SNAP_DIR):
            os.makedirs(SNAP_DIR)
        with open(SNAP, "wb") as fh:
            fh.write(raw)
        print("INI-PROSE-REPINNED %d bytes, %d keys -> %s" % (len(raw), len(keys), snap))
        return 0

    if problems:
        print("INI-PROSE-FAILED (%d problem(s))" % len(problems))
        for p in problems:
            print("  - %s" % p)
        return 1
    # Every clause is a count measured by the checks above, not a constant: a
    # clause that cannot vary is decoration, and this project has shipped two.
    # relpath raises across drives on Windows, and the teeth test checks a temp
    # copy on another volume, so fall back to the absolute path.
    try:
        shown = os.path.relpath(ini, ROOT).replace("\\", "/")
    except ValueError:
        shown = ini
    print(
        "INI-PROSE-OK file=%s keys=%d documented=%d compared-against-snapshot=%d "
        "header-compared=%s retired-names=0 smart-punct=0 orphans=0"
        % (
            shown,
            len(keys),
            sum(1 for k in keys if any(prose.get(k))),
            compared,
            "yes" if os.path.exists(snap) else "no",
        )
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
