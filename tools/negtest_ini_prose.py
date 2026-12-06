#!/usr/bin/env python3
"""negtest_ini_prose.py - prove check_ini_prose.py can actually fail.

Why this exists
---------------
A gate that has lost its teeth fails OPEN: it prints OK forever, and because the
thing it stopped catching is the thing nobody checks by hand, nothing notices.
The project already carries that scar as G18b for the doc-facts gate. This is
the same pattern for the INI prose gate.

Three properties make this test honest, each of which was got wrong first:

1. IT NEVER TOUCHES THE SHIPPED INI. Every case writes a mutated copy to a temp
   directory and passes the path to the checker as an argument. An earlier
   version swapped the real file and restored it in a `finally`; that put the
   shipped INI at risk on every run and made "did the test corrupt the file" a
   standing question. The checker takes a path for exactly this reason.

2. IT REQUIRES THE SPECIFIC DIAGNOSTIC, NOT JUST A NON-ZERO EXIT. A checker
   that goes red for an unrelated reason - a missing snapshot, a syntax error
   anywhere - would satisfy every teeth case while testing nothing. Each case
   names the tag its defect must produce, and the case fails if the checker is
   red for any other reason.

3. IT ASSERTS EACH MUTATION CHANGED THE TEXT. A mutator whose anchor has
   drifted rewrites nothing, the checker sees a clean file, and the case reports
   PASS having tested nothing. That is this project's recurring failure mode, and
   the first version of this test had four such silent no-ops.

Diagnostic tags are defined in check_ini_prose.py's docstring; the two files
share that vocabulary and a rename in one must be made in the other.

usage: bash tools/py.sh tools/negtest_ini_prose.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INI = os.path.join(ROOT, "WPatch.ini")
CHECK = os.path.join(ROOT, "tools", "check_ini_prose.py")
# THE PIN IS READ FROM THE GATE, NOT COPIED HERE. This file used to name
# `2026-09-27-user-hand-edit.pre-wave22-deploy.ini` literally, and when the pin
# legitimately moved on 2026-10-05 the hardcoded name went stale: the negtest then
# compared the shipped INI against a PIN THE GATE NO LONGER USES, so its CONTROL
# case - "an untouched file must still pass" - failed with KEY-EXTRA on the new
# key. The 19 mutation cases all still passed, which is the shape of a test that
# proves its checker has teeth while disagreeing with the checker about what the
# subject is.
#
# Two copies of one fact is the duplicate-source defect this repo keeps paying
# for, and here it produced a red gate that named the wrong thing. So the pin is
# now DERIVED: if the gate cannot be imported, this test refuses rather than
# guessing a path, because a teeth test with the wrong subject is worse than none.
def _pin_from_gate():
    """check_ini_prose.SNAP, read by executing the gate with --repin's dry twin.

    Importing the module would run its module-level code; instead the path is
    parsed out of its source, which is a single assignment by construction and is
    exactly the thing that has to stay in step with the gate."""
    src = open(CHECK, encoding="utf-8", errors="replace").read()
    m = re.search(r'SNAP\s*=\s*os\.path\.join\(\s*\n?\s*SNAP_DIR,\s*"([^"]+)"',
                  src)
    if not m:
        return None
    return os.path.join(ROOT, "analysis", "ini-snapshots", m.group(1))


SNAP = _pin_from_gate()
if SNAP is None or not os.path.isfile(SNAP):
    print("NEGTEST-FAILED: the INI prose pin could not be derived from "
          "tools/check_ini_prose.py, so this teeth test cannot know what the gate "
          "compares against. Refusing rather than guessing a path.")
    raise SystemExit(1)
PY = sys.executable

# The diagnostic vocabulary is owned by the checker and imported here, never
# retyped. Two hand-copied lists are how a test ends up requiring a string the
# code under test never emits.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_ini_prose import tag  # noqa: E402

# A prose line that is certainly in the shipped file, asserted before use.
ANCHOR = "; WPatch for WWE 2K23"
KEY = "Diagnostics"
# A prose line inside a key's block, for the per-key comparison case.
KEY_PROSE = "; Write a progress snapshot to WPatch.log while the game runs."
EM = chr(0x2014)
TAB = chr(9)


def read(path=INI):
    with open(path, "rb") as fh:
        return fh.read().decode("utf-8")


def m_em_dash(t):
    return t.replace(ANCHOR, ANCHOR + " " + EM + " see notes", 1)


def m_truncate(t):
    """Keep the key, drop the prose block above it: an undocumented key.

    The earlier version replaced the key line with a blank, which deleted the
    key and tripped KEY-MISSING - a real detection, but not the one this case
    claims to test. A test that passes for the wrong reason is the defect this
    whole file exists to prevent, so each case must isolate its own defect.
    """
    out, pending = [], []
    for line in t.split("\n"):
        if line.strip().startswith(";"):
            pending.append(line)
            continue
        if line.strip().startswith(KEY + "="):
            pending = []          # discard the block, KEEP the key
        else:
            out.extend(pending)
        out.append(line)
        pending = []
    out.extend(pending)
    return "\n".join(out)


def m_orphan(t):
    """Leave a prose block that no key claims, WITHOUT deleting any key.

    Deleting the key is a different defect (KEY-MISSING, covered separately by
    m_missing_key). This one keeps every key intact and strands a block, which
    is what a hand-edit that trims a comment block in the wrong place leaves.
    """
    out, pending = [], []
    for line in t.split("\n"):
        if line.strip().startswith(";"):
            pending.append(line)
            continue
        if line.strip().startswith(KEY + "="):
            # keep the key, but strand `pending` above a blank line so no key
            # ever claims it
            out.extend(pending)
            out.append("")
            out.append(line)
            pending = []
            continue
        out.extend(pending)
        out.append(line)
        pending = []
    out.extend(pending)
    return "\n".join(out)


def m_reword(t):
    """Change ONE character inside a key's prose block.

    Deliberately not the ANCHOR: the anchor is in the file header, so rewording
    it trips HEADER-DIFFERS and the case would pass without ever exercising the
    per-key PROSE-DIFFERS comparison. It edits a known prose line instead.
    """
    return t.replace(
        "; Write a progress snapshot to WPatch.log while the game runs.",
        "; Write a progress snapshot to WPatch.log while the game runss.",
        1,
    )


def m_retired(t):
    return t + "\n;SkipSplashScreen=1\n"


def m_longline(t):
    return t.replace(ANCHOR, "; " + ("x" * 200), 1)


def m_tab(t):
    return t.replace(ANCHOR, ";" + TAB + ANCHOR.lstrip("; "), 1)


def m_trailing_ws(t):
    return t.replace(ANCHOR, ANCHOR + "   ", 1)


# --- the eleven predicates that had no case, added 2026-09-27 ---------------
# Each names a check the checker makes but nothing proved. Grouped by what has
# to change: the file's bytes, the file's structure, the invocation.

def m_crlf(t):
    """CR line endings. The repo is LF-only and a CRLF file would be a
    different file to every line-oriented tool that reads it."""
    return t.replace(chr(10), chr(13) + chr(10), 3)


def m_no_eof_newline(t):
    return t.rstrip(chr(10))


def m_syntax(t):
    """A line that is neither prose, nor a key, nor a section, nor blank."""
    lines = t.split(chr(10))
    for i, line in enumerate(lines):
        if line.startswith(KEY + "="):
            lines.insert(i, "this is not a valid ini line")
            break
    return chr(10).join(lines)


def m_inline_comment(t):
    """A comment after a value. This format forbids it: prose goes above."""
    return t.replace(KEY + "=0", KEY + "=0 ; and here is a comment", 1)


def m_no_header(t):
    """Strip the file header, leaving the section header with no prose above."""
    lines = t.split(chr(10))
    for i, line in enumerate(lines):
        if line.strip().startswith("["):
            return chr(10).join(lines[i:])
    return t


def m_no_section(t):
    """Remove the [WPatch] section header entirely."""
    return t.replace("[WPatch]", "", 1)


def m_key_extra(t):
    """A key the snapshot does not have: a new feature added without a re-pin."""
    return t.replace(
        KEY + "=0",
        KEY + "=0" + chr(10) + chr(10) + "; A key nobody pinned." + chr(10)
        + "BrandNewOption=1",
        1,
    )


def m_header_differs(t):
    """Reword the FILE HEADER, which is separate from every key's prose."""
    return t.replace(
        "; WPatch for WWE 2K23",
        "; WPatch for WWE 2K24",
        1,
    )


def m_missing_key(t):
    """Delete a key AND its prose: nothing left to notice it was there.

    This is the case a prose-only gate cannot catch, which is why the key SET
    is pinned and not just each key's comment block.
    """
    out, drop = [], False
    for line in t.split("\n"):
        if line.strip().startswith(KEY + "="):
            drop = True
            continue
        if drop:
            if line.strip().startswith(";"):
                continue
            drop = False
        out.append(line)
    return "\n".join(out)


# (name, mutator, diagnostic tag required, must_pass, is_control)
# (name, mutator, required tag, must_pass, is_control, extra_argv)
# extra_argv covers the two predicates that are about the INVOCATION rather than
# the file's text: a missing snapshot and a missing file cannot be produced by
# editing the INI.
CASES = [
    ("CRLF line endings", m_crlf, tag("crlf"), False, False, None),
    ("no newline at EOF", m_no_eof_newline, tag("no_eof_newline"), False, False, None),
    ("unrecognised line", m_syntax, tag("syntax"), False, False, None),
    ("inline comment after a value", m_inline_comment, tag("inline_comment"), False, False, None),
    ("no file header prose", m_no_header, tag("no_header"), False, False, None),
    ("no section header", m_no_section, tag("no_section"), False, False, None),
    ("key not in the snapshot", m_key_extra, tag("key_extra"), False, False, None),
    ("file header reworded", m_header_differs, tag("header_differs"), False, False, None),
    ("snapshot missing", lambda t: t, tag("no_snapshot"), False, False, "NO_SNAPSHOT"),
    ("file missing", lambda t: t, tag("no_file"), False, False, "NO_FILE"),
    ("em dash in a comment", m_em_dash, tag("smart_punct"), False, False, None),
    ("prose truncated away", m_truncate, tag("no_prose"), False, False, None),
    ("key deleted, prose orphaned", m_orphan, tag("orphan"), False, False, None),
    ("one character reworded", m_reword, tag("prose_differs"), False, False, None),
    ("retired key name reintroduced", m_retired, tag("retired_name"), False, False, None),
    ("over-long line", m_longline, tag("long_line"), False, False, None),
    ("tab character", m_tab, tag("tab"), False, False, None),
    ("trailing whitespace", m_trailing_ws, tag("trailing_ws"), False, False, None),
    ("key and prose both deleted", m_missing_key, tag("key_missing"), False, False, None),
    ("CONTROL untouched file", lambda t: t, None, True, True, None),
]


def run_case(name, mutate, tag, must_pass, is_control, tmp, extra=None):
    original = read()
    if not is_control and ANCHOR not in original:
        raise SystemExit(
            "negtest anchor %r is absent from WPatch.ini; every case using it "
            "would be a silent no-op reporting a false PASS" % ANCHOR
        )
    if not is_control and KEY_PROSE not in original:
        raise SystemExit(
            "negtest key-prose anchor %r is absent from WPatch.ini; the reword "
            "case would be a silent no-op reporting a false PASS" % KEY_PROSE
        )
    mutated = mutate(original)
    # The two invocation-scoped cases change the ARGUMENTS, not the text, so an
    # unchanged file is correct for them and is not a no-op.
    if mutated == original and not is_control and extra is None:
        print("  FAIL %-36s mutation was a NO-OP" % name)
        return False

    target = os.path.join(tmp, "case.ini")
    with open(target, "w", encoding="utf-8", newline="") as fh:
        fh.write(mutated)

    argv = [PY, CHECK, target, "--snapshot", SNAP]
    if extra == "NO_SNAPSHOT":
        # point at a path that does not exist
        argv[argv.index("--snapshot") + 1] = os.path.join(tmp, "absent.ini")
    elif extra == "NO_FILE":
        absent = os.path.join(tmp, "absent.ini")
        if os.path.exists(absent):
            os.remove(absent)
        argv[2] = absent          # argv[1] is the checker script itself
        if not os.path.exists(absent):
            # the file-missing case must not leave one behind
            proc = subprocess.run(argv, capture_output=True, text=True)
            out = (proc.stdout or "") + (proc.stderr or "")
            if proc.returncode == 0 or tag not in out:
                print(
                    "  FAIL %-36s wrong verdict; wanted %s, got: %s"
                    % (name, tag, out.strip().replace(chr(10), " ")[:150])
                )
                return False
            print("  PASS %-36s caught by %s" % (name, tag))
            return True

    proc = subprocess.run(argv, capture_output=True, text=True)
    out = (proc.stdout or "") + (proc.stderr or "")

    if must_pass:
        if proc.returncode == 0:
            print("  PASS %-36s clean file accepted" % name)
            return True
        print("  FAIL %-36s clean file rejected: %s" % (name, out.strip()[:150]))
        return False

    if proc.returncode == 0:
        print("  FAIL %-36s gate stayed GREEN on this defect" % name)
        return False
    if tag not in out:
        print(
            "  FAIL %-36s red for the wrong reason; wanted %s, got: %s"
            % (name, tag, out.strip().replace("\n", " ")[:150])
        )
        return False
    print("  PASS %-36s caught by %s" % (name, tag))
    return True


def main():
    if not os.path.exists(INI):
        print("INI-PROSE-NEGTEST-FAILED: %s missing" % INI)
        return 1
    before = read()
    tmp = tempfile.mkdtemp(prefix="ini-prose-negtest-")
    try:
        print("=== check_ini_prose.py teeth test (temp copies, shipped INI untouched) ===")
        results = [
            run_case(nm, m, tg, pas, ctl, tmp, ex)
            for nm, m, tg, pas, ctl, ex in CASES
        ]
        if read() != before:
            print("INI-PROSE-NEGTEST-FAILED: the shipped WPatch.ini changed")
            return 1
        if not all(results):
            print("INI-PROSE-NEGTEST-FAILED")
            return 1
        print(
            "INI-PROSE-NEGTEST-OK %d cases (%d defects caught by tag, 1 control)"
            % (len(results), len(results) - 1)
        )
        # Coverage closure: every predicate the checker can emit must be wanted
        # by exactly one case. An uncovered predicate could be an always-true
        # expression and this test would still pass - the fail-open hazard one
        # level down, which is why it is asserted rather than assumed.
        import check_ini_prose as cip
        wanted = {tg for nm, m, tg, pas, ctl, ex in CASES if tg}
        uncovered = sorted(set(cip.DIAG.values()) - {t.strip("[]") for t in wanted})
        if uncovered:
            print(
                "INI-PROSE-NEGTEST-FAILED: no teeth case for %s - each could be "
                "an always-true predicate" % ", ".join(uncovered)
            )
            return 1
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
