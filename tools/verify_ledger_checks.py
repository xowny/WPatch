#!/usr/bin/env python
"""verify_ledger_checks.py - execute every CHECK in a ledger and compare it to
its own EXPECT.

WHY THIS IS NOT THE SAME AS THE LEDGER TOOL

gate-check honours a MET gate from its recorded evidence and only EXECUTES the
unmet ones. That is the right default - re-running a build on every audit is
wasteful - and it has a consequence nobody plans for: a CHECK that has been
edited into something broken keeps reporting "met", because nothing runs it.
tools/check_ledger.py closes the two STRUCTURAL holes - a wrapped CHECK
silently truncated, and a bare `python` that is not the interpreter the tools
are verified against - but it cannot tell whether a CHECK prints what its
EXPECT promises. A well-formed CHECK that measures the wrong thing passes the
linter and fails only when the gate is finally re-run, which for a met gate may
be never.

Measured on 2026-09-26, on this repository's wave-18 ledger: nine CHECKs, none
of which had ever been executed, of which THREE were broken while their gates
read as met -

  C2  counted the substring EXEMPT-ABSENT and printed 2 against an EXPECT of 0.
      The narrative sits INSIDE the block markers, so two of those occurrences
      are prose. Neither a substring count nor a bare line-initial count is the
      real rule: a marker is `EXEMPT-ABSENT Key=Value`, which is what
      tools/ini_contract_check.sh matches.
  C4  piped build.sh into `tail -5`, whose last line is BUILD-OK, and expected
      the selftest summary - which is further up the output. It could never have
      matched.
  D1  raised NameError on every run: a hand-rebuild of the inline python had
      dropped its `import re`.

So this tool exists to make that class visible. It runs each CHECK in the shell
the ledger expects, from the CWD that CHECK declares, and reports what the CHECK
actually printed beside what it promised. A CHECK that cannot run (missing
shell, bad quoting) is reported with its exit code and stderr, never skipped.

THE ACCOUNTING CROSS-CHECK
---------------------------
Running the CHECKs is only half the job, because gate-check tallies from the
checkbox and executes only UNMET gates. So a met gate is never re-run by it, and
two states let a gate claim coverage it does not have:

  - marked [x], carrying a CHECK but no EXPECT. The run loop skips it, so it is
    never executed and never reported - and gate-check counts it as met. It
    verifies nothing.
  - marked [x], carrying a CHECK that no longer prints its EXPECT. The recorded
    evidence does not reproduce against the current tree, and nothing would say so.

Both are reported as LEDGER-ACCOUNTING-PROBLEM and both make this tool exit
non-zero. The allow-unmet list deliberately does not cover them: it exists for
gates someone is waiting on, and a gate that claims to be met and cannot back
that claim is not one.

Parsing mirrors tools/check_ledger.py exactly - the same GATE_RE and ATTR_RE -
so this tool accepts precisely the ledgers the ledger tool accepts. Writing its
own stricter regex was the second bug found here: it required a quoted EXPECT
and silently reported "0/0 CHECK(s), exit 0" on the project's own GATES.md,
whose EXPECTs are unquoted. A verifier that finds nothing to verify must not
report success, and this one now exits non-zero when it does.

usage:
  tools/py.sh tools/verify_ledger_checks.py --ledger analysis/scratch/GATES-impl-w18.md
  tools/py.sh tools/verify_ledger_checks.py --ledger GATES.md --allow-unmet W2,W3
"""
import argparse
import os
import re
import subprocess
import sys

DEFAULT_SHELL = r"C:/Program Files/Git/bin/bash.exe"

# Mirrors tools/check_ledger.py verbatim.
GATE_RE = re.compile(r"^- \[( |x|X)\] (.*)$")
ATTR_RE = re.compile(r"^(\s+)(CHECK|EXPECT|EVIDENCE|CWD):\s?(.*)$")


def parse(text):
    """-> [(state, gate_id, {attr: value}), ...] keeping the first of each attr."""
    gates, cur = [], None
    for line in text.split("\n"):
        m = GATE_RE.match(line)
        if m:
            title = m.group(2)
            gid = title.split(":", 1)[0].strip() if ":" in title else title.split()[0]
            cur = (m.group(1).strip().lower() == "x", gid, {})
            gates.append(cur)
            continue
        a = ATTR_RE.match(line)
        if a and cur is not None and a.group(2) not in cur[2]:
            cur[2][a.group(2)] = a.group(3).strip()
    return gates


def expect_of(value):
    return value[1:-1] if len(value) > 1 and value[0] == '"' and value[-1] == '"' else value


def _write_log(args, report):
    if not args.log:
        return
    with open(args.log, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(report) + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ledger", required=True)
    ap.add_argument("--shell", default=DEFAULT_SHELL)
    ap.add_argument("--allow-unmet", default="",
                    help="comma-separated gate ids whose mismatch is expected")
    ap.add_argument("--log", default=None,
                    help="write the full report here as well as to stdout")
    ap.add_argument("--root", default=None,
                    help="fallback directory for gates that declare no CWD "
                         "(default: the ledger's own directory, as gate-check does)")
    args = ap.parse_args()

    allow = {g.strip() for g in args.allow_unmet.split(",") if g.strip()}
    path = args.ledger.replace("\\", "/")
    if not os.path.isfile(path):
        print(f"verify_ledger_checks: no such ledger: {path}")
        return 2
    ledger_dir = os.path.dirname(os.path.abspath(path))

    gates = parse(open(path, encoding="utf-8", errors="replace").read())
    runnable = [g for g in gates if "CHECK" in g[2] and "EXPECT" in g[2]]

    report = []
    def say(line=""):
        report.append(line)
        print(line)

    say(f"=== executing every CHECK in {path} ===")
    say(f"    shell={args.shell}")
    say(f"    {len(gates)} gate(s), {len(runnable)} runnable\n")
    if not gates or not runnable:
        say("  NOTHING TO VERIFY: no gate carried both CHECK and EXPECT. "
            "Refusing to report success for a run that checked nothing.")
        _write_log(args, report)
        return 2

    # Gates that CLAIM to be met while carrying nothing that could verify them.
    # Selected up front so the report can name them even though they are not
    # runnable - they are otherwise invisible to the run loop.
    #
    # MEASURED, NOT ASSUMED: as of 2026-09-27 this list is EMPTY across every
    # ledger in the tree, and check_ledger.py enforces nothing about CHECK/EXPECT
    # pairing. So this guards a condition that is unreachable by ACCIDENT, not by
    # construction - which is the difference between a guard and dead code, and
    # the reason it is kept rather than deleted. The sibling branch below is the
    # one that fires in practice; this one is insurance on an unenforced gap.
    met_unverifiable = [
        gid for state, gid, attrs in gates
        if state and "CHECK" in attrs and "EXPECT" not in attrs
    ]

    # A MET gate must not record a falsy expectation. Without this, a ticked gate
    # whose CHECK prints False reproduces its EXPECT exactly and is counted as
    # coverage - faithfully reproducing a falsehood is still a falsehood. Only
    # bare falsy tokens are rejected, so compound expectations like `10 0 []`
    # used by the other ledgers keep working, and UNTICKED gates are unaffected
    # because an unmet gate is supposed to expect a failure.
    # Tokens that cannot plausibly BE a success value. Deliberately excludes "0",
    # "[]" and "{}": this project's ledgers gate on absence and on counts, and for
    # "X is absent" zero is the passing result. B2 is exactly that case - EXPECT: 0
    # for a count of banned strings - and a guard that reddens it is worse than
    # no guard, because it trains you to ignore the thing it reports.
    FALSY = {"false", "no", "fail", "failed", "not ok", "none", "null"}
    met_falsy = []
    for state, gid, attrs in runnable:
        if not state or "EXPECT" not in attrs:
            continue
        token = expect_of(attrs["EXPECT"]).strip().strip('"').strip("'").lower()
        if token in FALSY:
            met_falsy.append((gid, token))
    for gid, token in met_falsy:
        say(f"  {gid:6} FALSY-EXPECT  ticked gate records EXPECT: {token!r}")
    if met_falsy:
        say("  LEDGER-FALSY-EXPECT: %d ticked gate(s) record an expectation that says the "
            "claim did NOT hold. A box ticked [x] whose evidence is False is coverage "
            "that verifies nothing - either satisfy it, or untick it." % len(met_falsy))

    bad = []
    met_mismatched = []
    for state, gid, attrs in runnable:
        if attrs.get("CWD"):
            work = os.path.abspath(os.path.join(ledger_dir, attrs["CWD"]))
        else:
            work = os.path.abspath(args.root) if args.root else ledger_dir
        try:
            # MSYS_NO_PATHCONV IS SET HERE, NOT IN EACH CHECK. A CHECK is spawned
            # through Git-bash with -lc, and MSYS rewrites any argument that LOOKS
            # like a POSIX absolute path. `cmd.exe /c py.cmd tools/check_doc_facts.py`
            # carries two such arguments: the `/c` switch itself, and the forward
            # slashes in the script path. MSYS consumed the `/c`, cmd.exe never
            # received the switch the ledger wrote, and the tool name arrived with
            # its first character gone - the ledger reported
            # `heck_doc_artifacts.py is not recognized` for a tool that runs clean
            # by hand. Seven gates "failed to reproduce" without ever executing the
            # command in the ledger, which is this runner's worst failure mode: a
            # gate marked met, verifying nothing, and reading as red.
            #
            # The alternative - prefixing each CHECK with MSYS_NO_PATHCONV=1 - puts
            # the fix in a dozen places across three ledgers, and the next ledger
            # author will not copy it. Setting it once here fixes every CHECK that
            # uses the pattern and leaves the ledger CHECK text alone.
            child_env = dict(os.environ)
            child_env["MSYS_NO_PATHCONV"] = "1"
            proc = subprocess.run([args.shell, "-lc", attrs["CHECK"]],
                                  capture_output=True, text=True, cwd=work,
                                  env=child_env, timeout=1800)
            out, err, rc = proc.stdout.strip(), proc.stderr.strip(), proc.returncode
        except Exception as exc:
            out, err, rc = "", "could not run: %s" % exc, -1

        want = expect_of(attrs["EXPECT"])
        ok = want in out
        last = out.splitlines()[-1][:104] if out else "(no output)"
        say(f"  {gid:6} [{'x' if state else ' '}] {'OK      ' if ok else 'MISMATCH'} printed: {last}")
        if ok:
            continue
        if gid in allow and not state:
            say(f"                allowed-unmet (expected: {want[:90]})")
            continue
        if gid in allow and state:
            say(f"                NOT ALLOWED-UNMET: this gate is marked met, so the "
                f"allow list does not apply - a met gate whose evidence no longer "
                f"reproduces is not a gate anyone is waiting on")
        if state:
            met_mismatched.append(gid)
        bad.append(gid)
        say(f"                expected to contain: {want[:104]}")
        if err:
            say(f"                exit={rc} stderr={err[:200]}")

    # Fold falsy ticked gates in BEFORE the count. Placed after it, the run
    # still printed 8/8 with a ticked gate asserting False and exited 0 - the
    # same hole, just quieter. The report text appeared either way, which is
    # what made the misplacement look like it worked.
    # Falsy gates stay OUT of `bad` and get their own bucket. Folding them in made
    # the summary claim "NOT printing their EXPECT" about gates that printed it
    # exactly - both the count and the label wrong, and a checker that mislabels
    # what it found cannot be trusted on anything else it prints.
    falsy_ids = set(gid for gid, _ in met_falsy)
    repro_fail = [g for g in bad if g not in falsy_ids]
    ok_count = len(runnable) - len(repro_fail) - len(falsy_ids)

    say(f"\n{ok_count}/{len(runnable)} CHECK(s) printed their EXPECT")
    if repro_fail:
        say("  NOT printing their EXPECT: " + ", ".join(repro_fail))
    if met_falsy:
        say("  REPRODUCING A FALSY EXPECT (printed it, but it records a failure): "
            + ", ".join("%s=%s" % (g, v) for g, v in met_falsy))

    # The verdict, and it has to be here rather than folded into `bad`. Falsy
    # gates reproduce their EXPECT by definition, so they never trip a mismatch,
    # and the exit code has to come from this check explicitly or the whole guard
    # is decoration: it would detect, report and pass. Placed after the summary so
    # the operator reads the accounting before the verdict.
    if met_falsy:
        say("LEDGER-FALSY-EXPECT: refusing - %d ticked gate(s) record an expectation "
            "that the claim did not hold." % len(met_falsy))
        return 1

    # The accounting cross-check. gate-check tallies from the checkbox and only
    # executes UNMET gates, so a met gate is never re-run by it. Anything below is
    # a gate contributing no verification while being counted as coverage.
    unverifiable_problems = list(met_unverifiable)
    if unverifiable_problems:
        say("")
        say("LEDGER-ACCOUNTING-PROBLEM: %d gate(s) are marked met but carry a CHECK "
            "with no EXPECT, so nothing can verify them:" % len(unverifiable_problems))
        for gid in unverifiable_problems:
            say("  %s - marked [x], has a CHECK, has no EXPECT" % gid)
    if met_mismatched:
        say("LEDGER-ACCOUNTING-PROBLEM: %d gate(s) are marked met but their CHECK no "
            "longer prints its EXPECT, so the recorded evidence does not reproduce: %s"
            % (len(met_mismatched), ", ".join(met_mismatched)))
    if unverifiable_problems or met_mismatched:
        say("  A gate in this state is counted as coverage by gate-check and verifies "
            "nothing. Give it an EXPECT, or take it out of the tally.")

    # A stable token, and deliberately not the "19/19 CHECK(s)" line above: that is
    # a count, it moves every time a gate is added, and a gate that must be
    # re-pinned on every addition is a gate that goes stale quietly. This is the
    # same token tools/check_ledger.py prints, so the project has one convention
    # rather than two.
    if not (bad or unverifiable_problems or met_mismatched):
        say("LEDGER-CHECK-OK: every CHECK printed the EXPECT it promised, and no "
            "gate claims coverage it cannot verify")

    _write_log(args, report)
    return 1 if (bad or unverifiable_problems or met_mismatched) else 0


if __name__ == "__main__":
    sys.exit(main())
