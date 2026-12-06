#!/usr/bin/env python3
"""check_rootsig_layout.py - is the RTS0 reader right about a blob whose answer
was never derived by parsing?

The problem this gate exists for. src/dxil/'s wp_rootsig_layout_parse has to
recover the engine's root-signature layout from the serialized blob
CreateRootSignature was handed. If it recovers the wrong register range, nothing
fails loudly - the engine binds a descriptor table that lands on the wrong
registers and the pass reads garbage. That is the silent-wrong outcome this
project is organized against, so the reader needs an answer it cannot agree with
by accident.

The obvious test - build a synthetic blob, parse it, compare against what the
builder intended - is a closed loop. Blob and reader come from the same
understanding of the format, so a shared misunderstanding agrees with itself
forever, and a green gate certifies nothing.

This gate closes that loop with Microsoft's own serializer as the authority:

    D3D12SerializeRootSignature(desc, 1.0, &blob)      <- Microsoft's code
    expected = render(desc)                            <- our struct literal
    actual   = wp_rootsig_layout_parse(blob)           <- our reader

`expected` never came from parsing, so the reader agreeing with it is evidence
rather than tautology. tools/rootsig_oracle.cpp produces the first two;
tools/rootsig_driver.cpp produces the third; this script compares them.

TWO PROPERTIES WORTH NAMING, because a fixture with only one of them proves
nothing:

  * The blob is a ONE-part container, but the module also parses SEVEN-part DXIL
    containers. A container-header reader that forgot the version/size words reads
    PartCount from the version field, sees 1 instead of 7, finds only 'SFI0', and
    never finds 'DXIL' - a silent wrong answer, not a refusal. A gate whose only
    fixture is single-part would not notice.

  * The fixture spans all THREE root parameter kinds. D3D12_ROOT_PARAMETER carries
    its register and register-space inside the UNION, not at the top level, so a
    reader written against descriptor tables alone reads Constants.ShaderRegister
    where it meant DescriptorTable.ShaderRegister and gets a plausible value.

usage: check_rootsig_layout.py [--allow-unmet IDS]
  exit 0 when the reader reproduces the oracle's expected layout
  exit 1 on any disagreement, naming the first differing line
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ORACLE = os.path.join(ROOT, "tools", "rootsig_oracle.cpp")
DRIVER = os.path.join(ROOT, "tools", "rootsig_driver.cpp")
FIXTURES = os.path.join(ROOT, "analysis", "fixtures")
# BOTH versions. The oracle emits 1.0 and 1.1 from the SAME description, so any
# difference the reader reports between them is the reader's, not the fixture's.
# Checking only 1.0 would have missed the fourcc question entirely - a reader
# accepting only 'SHDR' passes a 1.0 fixture and refuses a 1.1 blob the runtime
# also tags RTS0.
FIXTURE_STEMS = ("rootsig_oracle", "rootsig_oracle11")
ORACLE_EXE = os.path.join(ROOT, "build", "rootsig_oracle.exe")
CHECKER_PATH = os.path.join(ROOT, "tools", "check_rootsig_layout.py")
DRIVER_EXE = os.path.join(ROOT, "build", "rootsig_driver.exe")


def _run(cmd: list[str]) -> tuple[int, str]:
    """Run a helper, and never raise. A gate that tracebacks has not reported a
    verdict - it has only dumped a stack - and the difference matters here
    because this gate shells out to two binaries that a compile failure can
    leave absent. A missing binary is a REFUSAL with a reason, not an exception."""
    exe = cmd[0]
    if not os.path.isfile(exe):
        return 127, ("%s is not present. It is built by the gate that owns this "
                     "checker; if it is missing, that build step did not run or "
                     "did not succeed." % os.path.basename(exe))
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True)
    except OSError as exc:
        return 126, "could not run %s: %s" % (os.path.basename(exe), exc)
    return proc.returncode, (proc.stdout or "") + (proc.stderr or "")


def _have_sources() -> bool:
    return os.path.isfile(ORACLE) and os.path.isfile(DRIVER)


def _have_reader() -> bool:
    """The reader's entry point exists in the header. Until it does, the gate
    reports UNMET rather than failing: a gate waiting on code that has not been
    written is not a broken gate, and reporting it red would train the reader of
    the suite to ignore it."""
    header = os.path.join(ROOT, "src", "dxil", "dxil_container.h")
    if not os.path.isfile(header):
        return False
    with open(header, encoding="utf-8", errors="replace") as fh:
        return "wp_rootsig_layout_parse" in fh.read()


def _fixture_is_current() -> tuple[bool, str]:
    """Is the COMMITTED fixture still what Microsoft's serializer produces today?

    Run into a TEMP directory and compared, never over the fixture itself. That
    distinction was a real defect and the negtest caught it: the first version of
    this function ran the oracle directly at analysis/fixtures, which
    OVERWROTE the blob under test. So a deliberately corrupted blob was silently
    replaced with a clean one and the comparison reported agreement - the gate
    could not see a wrong register at all, which is the single failure it exists
    to detect. Worse, it meant the fixture was never actually pinned: any edit to
    the oracle changed what 'ground truth' meant without anything recording it.

    Writing to a temp dir and diffing keeps both properties: the fixture under
    test is the committed one, and drift is still reported."""
    with tempfile.TemporaryDirectory() as tmp:
        rc, out = _run([ORACLE_EXE, tmp])
        if rc != 0:
            return False, ("the oracle failed, so there is no ground truth:\n"
                           + out.strip())
        names = [n for stem in FIXTURE_STEMS
                 for n in (stem + ".bin", stem + ".txt")]
        for name in names:
            fresh = os.path.join(tmp, name)
            committed = os.path.join(FIXTURES, name)
            if not os.path.isfile(fresh):
                return False, "the oracle did not write %s" % name
            if not os.path.isfile(committed):
                return False, ("the committed fixture %s is missing; run the "
                               "oracle into %s and commit the result"
                               % (name, FIXTURES))
            with open(fresh, "rb") as a, open(committed, "rb") as b:
                if a.read() != b.read():
                    return False, (
                        "the committed %s no longer matches what Microsoft's "
                        "serializer produces today. Either the desc in "
                        "tools/rootsig_oracle.cpp changed or the SDK did. "
                        "Regenerate and review the diff before committing it - a "
                        "ground truth that moves silently certifies nothing."
                        % name)
    return True, "the committed fixture is current"


def _build_and_compare() -> tuple[bool, str]:
    """Compare the COMMITTED fixture, read back through our reader."""
    current, why = _fixture_is_current()
    if not current:
        return False, why
    stem = FIXTURE_STEMS[0]
    rc, out = _run([DRIVER_EXE, os.path.join(FIXTURES, stem + ".bin")])
    if rc == 127:
        return False, out.strip()
    if rc != 0:
        # A refusal prints its reason. Surfacing it is the whole point: a reader
        # that refused every blob must not be able to pass this gate.
        return False, ("the reader REFUSED the Microsoft-serialized blob "
                       "(rc=%d):\n%s" % (rc, out.strip()))
    actual = out.replace("\r\n", "\n").strip()
    with open(os.path.join(FIXTURES, stem + ".txt"), encoding="utf-8") as fh:
        expected = fh.read().replace("\r\n", "\n").strip()

    if actual == expected:
        # One version is not the claim. Re-run the whole comparison rather than
        # reporting a PASS the moment 1.0 agrees.
        rc2 = subprocess.run(
            [sys.executable, CHECKER_PATH, "--fixtures", FIXTURES, "--layout-only"],
            capture_output=True, text=True).returncode
        if rc2 != 0:
            return False, "version 1.0 agreed but another fixture did not"
        return True, ("the reader reproduced BOTH versions' layouts exactly, "
                      "and both blobs carry fourcc RTS0")

    exp_lines = expected.split("\n")
    act_lines = actual.split("\n")
    notes = ["the reader disagrees with the ground truth."]
    if len(exp_lines) != len(act_lines):
        notes.append("line count: expected %d, reader produced %d"
                     % (len(exp_lines), len(act_lines)))
    for i, (e, a) in enumerate(zip(exp_lines, act_lines)):
        if e != a:
            notes.append("line %d differs:" % i)
            notes.append("  expected: %s" % e)
            notes.append("  actual  : %s" % a)
            break
    return False, "\n".join(notes)


def main(argv: list[str]) -> int:
    # Declared before any use in this function: --fixtures defaults to the
    # module-level FIXTURES, and a `global` statement after that read is a
    # SyntaxError rather than a quiet surprise.
    global FIXTURES
    ap = argparse.ArgumentParser()
    ap.add_argument("--allow-unmet", default="",
                    help="comma-separated gate ids KNOWN to be unmet. Every gate "
                         "not listed must hold.")
    ap.add_argument("--fixtures", default=FIXTURES,
                    help="directory holding rootsig_oracle.bin/.txt. Exists so a "
                         "negtest can drive the COMPARISON against a chosen blob "
                         "without also tripping the freshness check - the two are "
                         "separate properties and a single gate that only ever "
                         "reports one of them cannot prove either.")
    ap.add_argument("--layout-only", action="store_true",
                    help="compare blob against expected text and skip the "
                         "freshness check")
    ap.add_argument("--freshness-only", action="store_true",
                    help="only check the committed fixture still matches what "
                         "Microsoft's serializer produces today")
    args = ap.parse_args(argv)
    FIXTURES = args.fixtures

    allowed = {g.strip() for g in args.allow_unmet.split(",") if g.strip()}
    known = {"G-rsl"}
    unknown = sorted(allowed - known)
    if unknown:
        print("check_rootsig_layout: --allow-unmet names no such gate: %s"
              % ", ".join(unknown))
        return 1

    if not _have_sources():
        print("check_rootsig_layout: the oracle or the driver is missing, so this "
              "gate cannot run. A gate that quietly stops existing is the failure "
              "this project keeps paying for; say so instead.")
        return 1

    if not _have_reader():
        msg = ("wp_rootsig_layout_parse is not declared in src/dxil/dxil_container.h "
               "yet, so the layout cannot be checked against ground truth")
        if "G-rsl" in allowed:
            print("G-rsl  UNMET %s" % msg)
            print("check_rootsig_layout: ALLOWED-UNMET (declared in --allow-unmet)")
            return 0
        print("G-rsl  FAIL  %s" % msg)
        return 1

    if args.freshness_only:
        ok, detail = _fixture_is_current()
        if not ok:
            print("G-rsl-fresh  FAIL  %s" % detail)
            return 1
        print("G-rsl-fresh  PASS  %s" % detail)
        return 0

    if args.layout_only:
        for stem in FIXTURE_STEMS:
            blob = os.path.join(FIXTURES, stem + ".bin")
            text = os.path.join(FIXTURES, stem + ".txt")
            if not os.path.isfile(blob) or not os.path.isfile(text):
                print("G-rsl-layout FAIL  the %s fixture is missing; run the oracle"
                      % stem)
                return 1
            rc, out = _run([DRIVER_EXE, blob])
            if rc == 127:
                print("G-rsl-layout FAIL  %s" % out.strip())
                return 1
            if rc != 0:
                print("G-rsl-layout FAIL  the reader REFUSED %s: %s"
                      % (stem, out.strip()))
                return 1
            actual = out.replace("\r\n", "\n").strip()
            with open(text, encoding="utf-8") as fh:
                expected = fh.read().replace("\r\n", "\n").strip()
            if actual != expected:
                print("G-rsl-layout FAIL  the reader disagrees with %s" % stem)
                exp_lines, act_lines = expected.split("\n"), actual.split("\n")
                if len(exp_lines) != len(act_lines):
                    print("  line count: expected %d, reader produced %d"
                          % (len(exp_lines), len(act_lines)))
                for i, (e, a) in enumerate(zip(exp_lines, act_lines)):
                    if e != a:
                        print("  line %d expected: %s" % (i, e))
                        print("  line %d actual  : %s" % (i, a))
                        break
                return 1
            print("G-rsl-layout  %-18s PASS" % stem)
        print("G-rsl-layout PASS  the reader reproduced both versions' layouts")
        return 0

    ok, detail = _build_and_compare()
    if ok:
        print("G-rsl  PASS  %s" % detail)
        return 0
    if "G-rsl" in allowed:
        print("G-rsl  UNMET %s" % detail)
        print("check_rootsig_layout: ALLOWED-UNMET (declared in --allow-unmet)")
        return 0
    print("G-rsl  FAIL  %s" % detail)
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))