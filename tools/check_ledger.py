#!/usr/bin/env python3
"""check_ledger.py - will the ledger tool execute what the ledger shows?

TWO WAYS A `CHECK:` LIES ABOUT ITSELF. Both were live in this ledger on 2026-09-12,
both were invisible (the linter said OK and --status said met), and neither was
noticed until the CHECKs were actually executed.

1. A WRAPPED CHECK IS SILENTLY TRUNCATED.
   unlazy's parser attaches an attribute only for lines matching
       ^\\s+(CHECK|EXPECT|EVIDENCE|CWD):
   Every other line is ignored. A continuation line - a wrapped command, the obvious
   way to keep a long CHECK readable - matches none of the branches, so it is dropped,
   `current` stays set, and no error is raised:

       CHECK: python tools/analyze_boot.py --log "..." --require-budget-respected
              --expect-build-id-from "..."
       -> parsed as: python tools/analyze_boot.py --log "..."

   The gate still runs and still looks green; it just runs something else. Measured
   here: G8 and G14 would have FALSE-FAILED a clean boot (their mode flag vanished, so
   the EXPECT they must print was never printed), G15 would have PASSED VACUOUSLY
   (its --expect-fail vanished, so it tested nothing), G7 silently lost its build-id
   guard, and G11 had been running with three of its four objects and no --src.

2. A BARE `python` IS NOT THE INTERPRETER THE GATES ARE VERIFIED AGAINST.
   tools/verify_sites.py (G3) and tools/check_loadable.py (G12) need `pefile`, which
   is installed only in the venv. Bare `python` on this machine resolves to the
   managed 3.13.14, which cannot import it. So the CHECK fails with
   `ModuleNotFoundError: No module named 'pefile'` on a build that is fine - a false
   failure whose diagnostic blames the environment rather than the artifact.
   Python CHECKs must go through `bash tools/py.sh`, which pins the interpreter once.

3. A RUNNABLE GATE WITH NO `CWD:` RESOLVES ITS PATHS IN THE WRONG DIRECTORY.
   For an explicitly named ledger the default CHECK directory is the ledger's OWN
   directory, not the project root. Measured on this project:

       gate-check.mjs .unlazy/v0.1/GATES.md
         CWD:   D:\\DESKTOP\\wwe23-mf\\wpatch\\.unlazy\\v0.1
         SHELL: C:\\WINDOWS\\system32\\cmd.exe

   Every CHECK here names a project-root-relative path - `bash build.sh`,
   `tools/py.sh tools/...`, `build/WPatch.asi`, `analysis/fixtures/...` - and none of
   them exists under `.unlazy/v0.1`. So EVERY gate in this ledger was unexecutable as
   written, which is exactly why it had always been driven by hand through
   tools/run_gates.sh instead of through the ledger tool. `CWD: ../..` resolves to the
   project root; measured, not assumed.

SELF-TEST
---------
`--selftest` renders ledgers that are correct and ledgers carrying each defect, and
asserts this tool accepts the first and rejects the rest. A checker that rejected
everything would satisfy the rejection half, so the acceptance half is what makes the
rejection half mean anything.
"""
import argparse
import re
import sys

# Mirrors lib/gates.mjs: GATE_RE and ATTR_RE.
GATE_RE = re.compile(r"^- \[( |x|X)\] (.*)$")
ATTR_RE = re.compile(r"^(\s+)(CHECK|EXPECT|EVIDENCE|CWD):\s?(.*)$")

# Attributes that are EXECUTED or MATCHED, so truncation changes the verdict.
# EVIDENCE is prose for a human reader; the parser keeps only its first line of it
# too, but nothing is executed or matched from it, so it is not a correctness hazard.
RUNNABLE = ("CHECK", "EXPECT", "CWD")

# A bare interpreter token. Paths are fine (they contain a separator); what is not
# fine is relying on PATH to pick the interpreter.
BARE_PY = re.compile(r"^(python|python3|py)$", re.IGNORECASE)


def _bare_interpreter(command):
    for token in command.split():
        if "/" in token or "\\" in token:
            continue
        if BARE_PY.match(token):
            return token
    return None


def _vacuous_pass(cmd):
    """Why this CHECK could report success regardless, or None.

    Two shapes, both measured rather than imagined:

      - `$?` read AFTER a `$(...)` substitution. The substitution runs first
        and resets the status, so the captured value is the substitution's, not
        the command's. A line written as `echo "$(basename $f) -> rc=$?"` can
        only ever print 0 - which is how a garbage log was once recorded here
        as passing.
      - an unconditional `; echo MARKER` whose MARKER is this gate's own
        EXPECT, so the marker appears whether or not the check worked.
        `&& echo` and `|| echo` are conditional and remain legal.
    """
    sub = cmd.find("$(")
    if sub != -1 and cmd.find("$?", sub) != -1:
        return "substitution"
    m = re.search(r";\s*echo\s+([A-Za-z0-9_.:-]+)", cmd)
    if m:
        return m.group(1)
    return None


def scan(text):
    """Return (errors, stats) for a ledger's runnable attributes."""
    errors = []
    lines = text.split("\n")
    gate = None
    records = []
    stats = {"runnable_attrs": 0, "checks": 0}
    i = 0
    while i < len(lines):
        line = lines[i]
        gate_match = GATE_RE.match(line)
        if gate_match:
            raw = gate_match[2].strip()
            id_match = re.match(r"^(\S+?):(?:\s+|$)", raw)
            gate = id_match.group(1) if id_match else "L%d" % (i + 1)
            records.append({"id": gate, "line": i + 1, "has_check": False,
                            "has_cwd": False, "check": None, "expect": None})
            i += 1
            continue

        attr = ATTR_RE.match(line)
        if attr and attr[2] in RUNNABLE:
            stats["runnable_attrs"] += 1
            if records:
                if attr[2] == "CHECK":
                    records[-1]["has_check"] = True
                    records[-1]["check"] = attr[3]
                elif attr[2] == "CWD":
                    records[-1]["has_cwd"] = True
                elif attr[2] == "EXPECT":
                    records[-1]["expect"] = attr[3].strip().strip('"')
            if attr[2] == "CHECK":
                stats["checks"] += 1
                bare = _bare_interpreter(attr[3])
                if bare:
                    errors.append(
                        "gate %s: the CHECK on line %d invokes `%s`, which is not the "
                        "interpreter the tools are verified against - pefile is installed "
                        "only in the venv, so this fails with ModuleNotFoundError on a good "
                        "build. Use `bash tools/py.sh` instead."
                        % (gate or "?", i + 1, bare)
                    )
            # Everything the parser will NOT attach to this gate: indented, non-blank,
            # and not itself an attribute.
            #
            # AN HTML COMMENT IS NOT A CONTINUATION, AND THIS LOOP USED TO SAY
            # OTHERWISE. The ledgers carry `# Re-pinned <date> for build ...` blocks
            # between a gate's EXPECT and its CWD, and every one of those lines is
            # indented, so this loop flagged all of them: 216 in GATES-w27.md, 149 in
            # GATES-wave24.md, 6 in GATES-wave22.md. All false. The parser
            # (verify_ledger_checks.parse) attaches an attribute only where ATTR_RE
            # matches, so a `#` line is ignored by design and always was - the lint
            # was reporting a defect in the LEDGER that exists only in the LINT.
            #
            # It matters because of what 371 false positives do to a gate. A linter
            # that always fails is one nobody reads, and the day it finds a real
            # defect that is the finding that gets ignored - the exact outcome the
            # rest of this suite spends its gates preventing. The rule itself is
            # sound and stays: a genuinely wrapped CHECK really is truncated to its
            # first line by the parser, which is a real hazard worth catching.
            #
            # `#` after indentation is the ledger comment marker throughout - the
            # build-bump notes, the reconstructed-block notes, the headers - so the
            # test is on the first non-space character.
            j = i + 1
            while j < len(lines):
                nxt = lines[j]
                if nxt.strip() == "":
                    break
                if not nxt[:1].isspace():
                    break
                if ATTR_RE.match(nxt):
                    break
                # BOTH comment syntaxes, because the ledgers use both: `#` in the
                # hand-written ones, and `<!-- ... -->` in the ones repoint_doc_facts
                # rewrites - that tool's own PIN blocks are HTML comments, so a rule
                # that only knew `#` silenced two ledgers and still reported 149
                # defects in the third. The comment marker is the first non-space
                # character, and an HTML comment runs to its `-->` on a later line,
                # which is why this breaks rather than skips: everything until the
                # next attribute is dropped by the parser anyway.
                if nxt.strip().startswith("#") or nxt.strip().startswith("<!--"):
                    break
                errors.append(
                    "gate %s: the %s on line %d is followed by line %d, which the parser "
                    "will silently DROP - the executed command is not the one written here. "
                    "Put the whole %s on one line."
                    % (gate or "?", attr[2], i + 1, j + 1, attr[2])
                )
                j += 1
            i += 1
            continue

        i += 1

    for rec in records:
        if rec["has_check"] and not rec["has_cwd"]:
            errors.append(
                "gate %s: the CHECK on line %d declares no CWD, so it resolves against the "
                "ledger's own directory rather than the project root, where none of its "
                "relative paths exist. Add `CWD: ../..`." % (rec["id"], rec["line"])
            )
    for rec in records:
        cmd, expect = rec.get("check"), rec.get("expect")
        if not cmd:
            continue
        why = _vacuous_pass(cmd)
        if why is None:
            continue
        if why != "substitution" and why != expect:
            continue          # a legal echo of some other token, not the marker
        errors.append(
            "gate %s: the CHECK on line %d can report success regardless of what "
            "it checked - it %s. The gate would go green without the thing it "
            "exists to verify having run."
            % (rec["id"], rec["line"],
               "reads `$?` after a `$(...)` substitution" if why == "substitution"
               else "echoes its own EXPECT (`; echo %s`) unconditionally" % expect)
        )

    return errors, stats


# Each rejection control carries exactly ONE defect. If a control had two, it would
# be rejected for the wrong reason and would not prove the rule it exists to prove -
# so every fixture below declares CWD except the one testing the missing CWD.
GOOD = """- [x] G1: the thing works
  CHECK: bash tools/py.sh tools/thing.py --a 1 --b 2
  EXPECT: THING-OK
  CWD: ../..
  EVIDENCE: 2026-09-12 - THING-OK.
"""

WRAPPED_CHECK = """- [x] G1: the thing works
  CHECK: bash tools/py.sh tools/thing.py --a 1
         --b 2
  EXPECT: THING-OK
  CWD: ../..
"""

WRAPPED_EXPECT = """- [ ] G2: the thing works
  CHECK: bash tools/py.sh tools/thing.py
  EXPECT: THING-OK
          and nothing else
  CWD: ../..
"""

BARE_PYTHON = """- [x] G3: the thing works
  CHECK: python tools/thing.py
  EXPECT: THING-OK
  CWD: ../..
"""

BARE_PYTHON3 = """- [x] G3: the thing works
  CHECK: python3 tools/thing.py
  EXPECT: THING-OK
  CWD: ../..
"""

NO_CWD = """- [x] G4: the thing works
  CHECK: bash tools/py.sh tools/thing.py
  EXPECT: THING-OK
"""

STATUS_AFTER_SUB = """- [x] G5: the thing works
  CHECK: bash tools/py.sh tools/thing.py; echo "rc=$(basename $f) -> $?"
  EXPECT: "THING-OK"
  CWD: ../..
"""

# The ledgers put `#` notes between a gate's EXPECT and its CWD - build-bump
# history, reconstructed-block notices. They are indented, so the continuation rule
# used to read them as dropped command text.
COMMENT_AFTER_EXPECT = """- [x] A1: a gate carrying a build-bump note
  CHECK: bash tools/py.sh tools/thing.py
  EXPECT: True
  # Re-pinned 2026-10-02 for build 0x0fc1a5da (195072 bytes).
  # What moved: the ten GTAO/SSS typedefs moved from d3d12.cpp to d3d12.h, and
  #   test_gtao_chain_shapes drives all ten through stub vtables built from the
  #   generated WP_IDX_* indices.
  CWD: ../.."""

# A comment does NOT make a wrap acceptable. The parser keeps the first line only,
# so this gate's executed command is a prefix of the one written.
WRAPPED_CHECK_WITH_COMMENTS = """- [x] A1: a wrapped command with a note above it
  CHECK: bash tools/py.sh -c "print(
  1)"
  # a note that must not rescue the wrap below
  EXPECT: 1
  CWD: ../.."""

# The OTHER comment syntax. repoint_doc_facts writes `<!-- ... -->` PIN blocks, so
# every ledger it has ever rewritten carries HTML comments rather than `#` ones. A
# rule that only knew `#` would pass two ledgers and still fail the third - which is
# how a fix that looks applied leaves the defect standing.
HTML_COMMENT_AFTER_CHECK = """- [x] A1: a gate carrying a re-pin block
  CHECK: bash tools/py.sh tools/thing.py
  <!-- PIN-MATCHES-BUILD: 2026-10-02
       0xc5be4070 (190976 bytes, sha256[:16] e88f821a782a6d75, 407 selftests).
       What moved: sixteen vtable subscripts corrected. -->
  EXPECT: True
  CWD: ../.."""

CONTROLS = (
    ("rejection: $? after $(...)", STATUS_AFTER_SUB, True),
    ("acceptance: correct ledger", GOOD, False),
    ("rejection: wrapped CHECK", WRAPPED_CHECK, True),
    ("rejection: wrapped EXPECT", WRAPPED_EXPECT, True),
    ("rejection: bare `python`", BARE_PYTHON, True),
    ("rejection: bare `python3`", BARE_PYTHON3, True),
    ("rejection: no CWD", NO_CWD, True),
    # --- added 2026-10-05 ------------------------------------------------------
    # The acceptance half, and it is the load-bearing one here. The fix was to stop
    # reporting something, and a checker that reported NOTHING would pass every
    # rejection control below if they were not still present. Both halves are named
    # for that reason, not as decoration.
    ("acceptance: comment block after EXPECT", COMMENT_AFTER_EXPECT, False),
    ("acceptance: HTML comment block after CHECK", HTML_COMMENT_AFTER_CHECK, False),
    # ...and the teeth: a wrapped CHECK is not a comment, and the parser really does
    # take only its first line. This is the defect the rule was written for.
    ("rejection: wrapped CHECK beside comments", WRAPPED_CHECK_WITH_COMMENTS, True),
)


def selftest():
    ok = True
    for name, doc, should_fail in CONTROLS:
        errs, _ = scan(doc)
        if should_fail and not errs:
            print("SELFTEST FAIL: %s was ACCEPTED - this checker does not detect the "
                  "defect it exists for" % name)
            ok = False
        if not should_fail and errs:
            print("SELFTEST FAIL: %s was REJECTED: %s" % (name, errs[0]))
            ok = False
    if not ok:
        return 1
    print("SELFTEST-OK: %d control(s) behave as specified (1 accepted, %d rejected)"
          % (len(CONTROLS), len(CONTROLS) - 1))
    for name, doc, should_fail in CONTROLS:
        errs, _ = scan(doc)
        print("  %-28s -> %s" % (name, ("REJECTED (%d)" % len(errs)) if errs else "ACCEPTED"))
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ledger", default=".unlazy/v0.1/GATES.md")
    ap.add_argument("--selftest", action="store_true",
                    help="check this tool against known-good and known-bad ledgers")
    args = ap.parse_args()

    if args.selftest:
        return selftest()

    try:
        with open(args.ledger, "r", encoding="utf-8") as fh:
            text = fh.read()
    except OSError as exc:
        print("LEDGER-CHECK-FAILED: cannot read %s: %s" % (args.ledger, exc))
        return 1

    errors, stats = scan(text)
    # A ledger with no runnable CHECK is not a passing ledger. This check
    # returned OK on an EMPTY file - 0 attributes, 0 CHECKs, 0 errors - which is
    # how a ledger that had been truncated to zero bytes still reported success
    # while the suite went 26/27 behind it. Vacuous success on an empty ledger is
    # the failure mode a gates checker must not have.
    if not stats["checks"]:
        print("LEDGER-CHECK-FAILED: %s has 0 CHECK(s) and %d bytes - a ledger with no runnable CHECK proves nothing and must not report OK"
              % (args.ledger, len(text)))
        return 1
    if errors:
        for e in errors:
            print("  FAIL: " + e)
        print("LEDGER-CHECK-FAILED: %d attribute(s) would not run as written - the ledger "
              "tool would execute something other than what the ledger shows" % len(errors))
        return 1

    print("LEDGER-CHECK-OK: %d runnable attribute(s), %d CHECK(s); each is a single line and "
          "each Python CHECK uses the pinned interpreter"
          % (stats["runnable_attrs"], stats["checks"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
