#!/usr/bin/env bash
# run_gates.sh: run every gate that does not need the game running, in order.
#
# The order matters: the build has to exist before its imports can be checked,
# and the slots have to be verified before anything is deployed. Running them one
# at a time is how a stale artifact gets checked and reported as good.
#
# G7/G8/G14/G17 read an ARCHIVED boot, not the live log, so they run here too. That
# distinction cost four gates their honesty: they used to read the game directory's
# WPatch.log, which every launch rewrites, so taking the next boot silently turned four
# green gates red while nobody had touched them: and because they were excluded from
# this runner, nothing noticed. The boot has to have HAPPENED; the check does not have to
# read the live file to verify it. Only G10 needs the user, and only it is absent.
#
# Python is invoked through tools/py.sh, never as a bare `python`. That script pins
# the interpreter the tools are verified against; two of them need `pefile`, which
# exists only in that venv, so a bare `python` fails on a good build. Pinning it in
# one file also means the runner and the ledger's CHECK lines cannot disagree about
# which interpreter they mean: which is how the ledger's own CHECKs came to be
# unexecutable in the first place.
#
# usage: bash tools/run_gates.sh
set -u
# MSYS_NO_PATHCONV, for the same reason build.sh sets it and no softer reason.
# G22 and G22b execute the ledgers' own CHECK lines, and several of those are
# written `cmd.exe /c py.cmd tools/<tool>.py`. Under Git Bash without this, `/c`
# is a POSIX path and gets rewritten before cmd.exe ever sees it, so the command
# arrives as .../Git/c and the real tool is never run: the gate reports
# MISMATCH with "'heck_doc_artifacts.py' is not recognized", which reads like a
# broken tool and is actually a mangled command line. Verified: with this set,
# G22 goes from 14/21 to 21/21 with no other change. The variable is set for this
# script only; the caller's environment is left alone.
export MSYS_NO_PATHCONV=1

ROOT="D:/DESKTOP/wwe23-mf/wpatch"
cd "$ROOT" || exit 1

pass=0
fail=0
failed_names=()

run() {
  name="$1"; shift
  echo
  echo "=================== $name ==================="
  if "$@"; then
    echo "--> $name PASSED"
    pass=$((pass + 1))
  else
    echo "--> $name FAILED"
    fail=$((fail + 1))
    failed_names+=("$name")
  fi
}

# Pre-flight. The ledger IS the contract the rest of these gates come from. A wrapped
# CHECK is silently truncated by the ledger parser, and a bare `python` picks an
# interpreter that cannot import pefile: in both cases the ledger tool would execute
# something other than what the ledger shows, and the gate would still look green.
# Validate the contract before running anything it describes.
# EVERY LEDGER, NOT THE DEFAULT ONE.
#
# check_ledger.py defaults to .unlazy/v0.1/GATES.md and G16 called it bare, so the
# lint ran against exactly one file: the one that passes. There are now SEVEN
# gate ledgers under .unlazy/ and the six others were never structurally checked
# by anything. Two of them (GATES-w27.md, GATES-wave24.md) carry 216 and 149
# findings respectively and no lint had ever looked at them.
#
# DISCOVERED BY WALKING, NOT BY A NAMED LIST. A named list is the defect this
# session already fixed once, in repoint_doc_facts.py: the list goes stale when a
# ledger is added, the new one is silently skipped, and nothing fails. Walking
# means a new ledger is linted the day it is created: which is the whole reason
# to prefer it. The glob is anchored on .unlazy/ and the pattern is GATES*.md, so
# a PLAN or scratch file is not mistaken for a ledger.
#
# NO LEDGER FOUND IS A FAILURE, NOT A PASS. An empty loop exits 0 and prints
# nothing, which is the exact shape of "the lint ran and found nothing" - so a
# rename that moved every ledger would turn this gate green while auditing zero
# files. The count is checked instead.
gates_ledger_count=0
for led in .unlazy/*/GATES*.md; do
  [ -f "$led" ] || continue
  gates_ledger_count=$((gates_ledger_count + 1))
  run "G16 ledger attributes: $led"  bash tools/py.sh tools/check_ledger.py --ledger "$led"
done
# THE COUNTER IS `fail`, NOT `FAILED`. This line said FAILED=$((FAILED + 1)), and
# FAILED is assigned here and read NOWHERE: the suite's counters are pass / fail /
# failed_names (lines 38-40, incremented inside run). So the guard printed its
# warning, incremented a variable that does not exist as far as the summary is
# concerned, and the suite reported GREEN while auditing zero ledgers. That is the
# exact false pass the guard exists to prevent, reached by writing the guard.
# It was caught because the comment above it CLAIMED a property the script did not
# have: the same defect as documenting a number the code does not enforce.
if [ "$gates_ledger_count" -eq 0 ]; then
  fail=$((fail + 1))
  failed_names+=("G16 ledger glob matched no ledger")
  echo "  G16 audited 0 ledger(s) - the glob matched nothing, which is not a pass"
fi
run "G1  build + selftest"        bash build.sh
# Must follow G1. build.sh writes build/build-receipt.txt from the same variables it
# used to print the artifact facts, on the path that reaches BUILD-OK, so this gate
# compares the documents against the artifact that was just built. Seven surfaces in
# this project quoted an artifact fact: size, sha256[:16], build id, selftest count -
# and went stale when a later build moved the fact. Reading the ledger instead would
# inherit the defect: gate-check honours a met gate from its recorded EVIDENCE, which
# is a claim about a past build, not a measurement of the present.
run "G18 doc facts match build"    bash tools/py.sh tools/check_doc_artifacts.py
# Must follow G18, and exists because a gate that has lost its teeth fails OPEN:
# it prints OK forever and nobody notices, since the thing it stopped catching is
# the thing nobody checks by hand. This injects a known-wrong value of each fact
# kind into a real document, requires the gate to catch it, and restores the file
# byte-for-byte: so a red run cannot leave a document corrupted.
run "G18b doc-facts gate has teeth"  bash tools/py.sh tools/negtest_doc_artifacts.py

# G23 reads the INI's COMMENT PROSE, which nothing else here does. Every other
# gate in this project reads keys and values: ini_contract_check.sh compares
# the template against the selftest contract and patchkeys.h, and both are
# key/value work. That left the file's documentation ungated, so a truncated
# or mis-attached comment block would pass the whole suite and ship: and the
# prose is what an end user reads to decide whether a feature is worth turning
# on. The user had to hand-edit this file to fix prose defects twice; this gate
# is why that class of defect has a mechanical check now.
run "G23 INI prose structure"       bash tools/py.sh tools/check_ini_prose.py
# Same reason as G18b: a gate that has lost its teeth fails OPEN, printing OK
# forever while the thing it stopped catching is the thing nobody checks by
# hand. This injects each defect class into the real file, requires the gate to
# catch it, and restores the file byte-for-byte in a finally: so a red run
# cannot leave the shipped INI corrupted. It also asserts each mutation
# actually changed the text, because a mutator whose anchor has drifted
# rewrites nothing and reports a false PASS. That is not hypothetical: the
# first version of this test had four silent no-ops and looked 4/8 green.
run "G23b INI prose gate has teeth" bash tools/py.sh tools/negtest_ini_prose.py
# Proves the gate this wave is waiting on is SATISFIABLE, without a boot: the
# same judge() and the same criteria-and-analyzer conjunction that main() uses,
# run against a synthetic healthy log pinned to the current artifact. Without
# this, a gate that turned out to be unsatisfiable would look exactly like a gate
# that is merely waiting, right up until the user's boot.
run "G19 V1 pass path reachable"     bash tools/py.sh tools/validate_w18_boot.py \
      --selftest-analyze analysis/fixtures/w18-healthy-boot-synthetic.log \
      --artifact build/WPatch.asi
# The validator judges a real boot against a LITERAL artifact pin, and that pin is a
# one-line update on every build bump. It was left naming a superseded artifact for one
# bump, and the only thing that noticed was the user's launch: a healthy boot of the
# current build would have failed criterion (i) on identity, reported as a build
# mismatch. W3 used to catch that by accident, because its rehearsal compared the pin
# against an unstamped fixture; making the rehearsal derive its fixture from the pin
# (one source, no second literal to forget) removed the accident, so the pin needs a
# gate that re-runs every bump: which is what would have caught it in the first place.
# Must follow G1: it compares against build/WPatch.asi.
run "G23 validator pin matches build"  bash tools/py.sh tools/check_artifact_pin.py
# G41b: the doc-fact repointer refuses out-of-scope lines.
#
# It rewrites the very files G18 polices, from another tool's stdout, so a mis-parse
# corrupts the record silently rather than failing loudly: the same failure class
# G18b and G23b exist to catch. It is therefore gated on its OWN selftest, weighted
# toward refusal so that a version broken toward refusing everything cannot score a
# clean sheet. Runs with no build and no receipt.
run "G41b doc-fact repointer selftest" bash tools/py.sh tools/repoint_doc_facts.py --selftest
run "G2  imports"                 bash tools/check_imports.sh
run "G3  IAT sites vs the exe"    bash tools/py.sh tools/verify_sites.py
run "G3b vtable subscripts"       bash tools/py.sh tools/w27_check_vtable_subscript.py
run "G4  INI lint"                bash tools/lint_ini.sh
run "G5  INI contract"            bash tools/ini_contract_check.sh
run "G11 exception barrier"       bash tools/py.sh tools/check_seh.py \
      --obj build/hooks.obj build/host_hooks.obj build/selftest.obj build/host_selftest.obj \
            build/patches.obj build/host_patches.obj \
      --src src/hooks.cpp src/selftest.cpp src/patches.cpp
run "G12 loadable image"          bash tools/py.sh tools/check_loadable.py --pe build/WPatch.asi
run "G9a over-budget control"     bash tools/py.sh tools/analyze_boot.py \
      --log analysis/fixtures/over_budget.log --require-budget-respected --expect-fail
run "G9b unverifiable control"    bash tools/py.sh tools/analyze_boot.py \
      --log analysis/fixtures/unverifiable_budget.log --require-budget-respected --expect-fail
run "G13 log writer<->reader"     bash tools/py.sh tools/check_log_contract.py

# G13 proves the ui:/net: lines survive writer->reader. It cannot see the VERDICT
# logic, and the verdict is what the one-shot boot's answer rests on: if a regex is
# wrong the answer is silently wrong and there is no second boot to catch it. So the
# four wave-24 fixtures are driven to their own verdicts, and an archived boot with
# no sampler line is asserted to be REJECTED: a flag that always passes proves
# nothing. It also asserts the analyzer still refuses to decide which plateau is the
# menu, because the log carries no pause boundaries and only the user can supply them.
run "G13b ui/net trace verdicts"   bash tools/py.sh tools/check_ui_net_trace.py
# Must follow G13: that checker GENERATES analysis/fixtures/g13-build-id-wrong.log
# from the built ASI's own format strings. This control proves the build-id guard
# rejects a log that names a different artifact, at ledger level rather than only
# inside G13's internal control set.
run "G15 build-id guard control"  bash tools/py.sh tools/analyze_boot.py \
      --log analysis/fixtures/g13-build-id-wrong.log --require-budget-respected \
      --expect-build-id 0x29fcbf7a --expect-fail
# The four boot gates. Their CHECK lines in the ledger are the same commands, against the
# same archived boot and the same archived artifact: so a ledger that says these are met
# and a suite that runs them cannot drift apart. BOOT/ASI are named once, here.
BOOT="analysis/boots/2026-09-12-0750-boot-1c6fa7af.log"
ASI="analysis/artifacts/WPatch.asi.0xf391e870"
run "G7  live boot, hooks fired"  bash tools/py.sh tools/analyze_boot.py \
      --log "$BOOT" --expect-build-id-from "$ASI"
run "G8  fast-forward bounded"    bash tools/py.sh tools/analyze_boot.py \
      --log "$BOOT" --require-budget-respected --expect-build-id-from "$ASI"
run "G14 cut did not wedge"       bash tools/py.sh tools/analyze_boot.py \
      --log "$BOOT" --require-sequence-continues --expect-build-id-from "$ASI"
run "G17 burst accounting"        bash tools/py.sh tools/analyze_boot.py \
      --log "$BOOT" --require-burst-accounting --expect-build-id-from "$ASI"
run "G6  deploy matches build"    bash tools/deploy.sh --verify-only
run "G21 deploy gate has teeth" bash tools/py.sh tools/negtest_deploy_state.py

# W27. Same reason as G18b/G23b/G21 above: a gate that has lost its teeth fails
# OPEN, printing OK forever while the thing it stopped catching is the thing
# nobody checks by hand. This one earned the gate by needing it -
# w27_check_generated.py first matched only `vtbl[N]`, and this negtest's
# planted `((void**)o)[7]` sailed through it with NO-HAND-TYPED-INDEX and exit 0,
# while a document cited the coverage as if it existed. It plants all three
# vtable forms and requires the clean source to still pass, so a rule broad
# enough to flag everything cannot score a false 3/3 here.
run "G28 index-check gate has teeth" bash tools/py.sh tools/negtest_w27_index_check.py

# -----------------------------------------------------------------------
# LAST, deliberately. This runs the real ledger, and the real ledger's B1
# and C4 CHECKs both invoke build.sh: so this gate rebuilds. Placed after
# G1 it rebuilt MID-RUN, moving the ground under G18, G11, G12, G15 and G19,
# every one of which judges build/WPatch.asi, and G12 in particular against a
# hardcoded --expect-build-id. It goes last so a rebuild here cannot disturb
# any gate still to come.
#
# And G22's own CHECK: inside the ledger this runs: audits a FIXTURE, not
# this ledger. That asymmetry is what makes the arrangement terminate: had
# G22's CHECK audited this same ledger, this line would recurse without bound
# (measured at 301 process roots before it was found).
# Must be a GATE, not a command the agent runs by hand beside the suite. For this
# entire session it was the latter, and the signature was visible in the logs:
# its output kept appearing directly above the suite summary, which is what a
# manual invocation looks like. A tool whose exit code never lands in the suite
# total enforces nothing: a CHECK that stops printing its EXPECT left the suite
# at 21 passed / 0 failed, and the only record was a transcript somebody had to
# remember to read. That is W4's failure one level up, and it is the reason a
# green suite could sit next to a broken ledger.
#
# V1 is allowed-unmet on purpose: it is the user's boot, which has not happened
# yet, and a gate legitimately waiting for evidence is not a failed gate. The
# list is named here rather than derived, so widening it stays a reviewed
# decision: a gate that silently exempts itself is exactly the thing G22 exists
# to catch. V1 is also the only gate a broken CHECK could hide behind, which is
# why it is spelled out instead of blanket-exempted.
# This runs the real ledger, and G22's own CHECK: inside that ledger: runs the
# tool against a FIXTURE instead. That asymmetry is deliberate and it is what
# makes the arrangement terminate: had G22's CHECK audited this same ledger, this
# line would recurse without bound.
run "G22 ledger CHECKs reproduce"  bash tools/py.sh tools/verify_ledger_checks.py \
  --ledger analysis/scratch/GATES-impl-w18.md --allow-unmet V1

# The LIVE ledger, not just the archived one. G22 audits analysis/scratch/GATES-impl-w18.md;
# nothing in this suite reproduced .unlazy/v0.1/GATES-wave24.md's own CHECKs, so a broken
# CHECK in the ledger people actually work from was checked only by the external
# gate-check skill: it could sit next to a green suite, the exact failure class this
# runner exists to prevent.
# Recursion is the thing to get right here, and the reasoning is not "no wave-24 gate id
# matches ^G2[0-9]" - that was the first argument and it was wrong. What recurses is a
# CHECK that invokes THIS SCRIPT: wave-24's E1 ran `bash tools/run_gates.sh`, so a
# suite-level run of the ledger re-enters the suite, which re-runs the ledger, which runs
# E1 again. G22 escaped only because its own CHECK lives INSIDE the ledger it audits and
# so had to point at a fixture. A CHECK that audits the whole suite, run from inside the
# suite, checks that the checker works and buys no assurance: the point this file's own
# comments make when they say a tool whose exit code never reaches the suite total enforces
# nothing. E1 therefore becomes EVIDENCE-only, and its coverage is the suite's own green.
# --allow-unmet D2, not V1: D2 is the only unchecked box in wave-24 and it is the user's
# boot. Named, not blanket-exempted, for the reason spelled out above.
run "G22b live ledger CHECKs reproduce"  bash tools/py.sh tools/verify_ledger_checks.py \
  --ledger .unlazy/v0.1/GATES-wave24.md --allow-unmet D2

# THE WAVE-27 LEDGER, and it is here because it was left out and that cost a day.
# G22 audits the w18 ledger, G22b the wave-24 one, and this runner therefore read
# NO w27 gate: while .unlazy/v0.1/GATES-w27.md was the acceptance ledger for the
# work in flight. Every drift in it was caught by hand: a CHECK that printed
# False against its EXPECT, a census grep that matched its own prose and returned
# a false green on the one gate the wave exists for. A ledger nobody runs is a
# ledger nobody checks. Same asymmetry rule as above: no w27 CHECK invokes
# run_gates.sh, so this terminates.
# --allow-unmet names the five open gates explicitly rather than exempting a
# prefix, so a gate that silently exempts itself cannot join the list unnoticed.
# READ THIS BEFORE TRUSTING A GREEN: while those five are open their CHECKs are
# ALLOWED to mismatch, not passing. G6a is the sharp one: its EXPECT is False
# today, so "G22c green" does NOT mean the census gate is covered; it means the
# census gate is exempt. If someone broke its anchored regex tomorrow this gate
# would still print PASSED. It starts enforcing the moment G6a is ticked, which
# is the first thing to do once the user's boot lands in analysis/boots/.
run "G22c wave-27 ledger CHECKs reproduce"  bash tools/py.sh tools/verify_ledger_checks.py \
  --ledger .unlazy/v0.1/GATES-w27.md --allow-unmet G6a,G6b,G6c,G6d,G10

# The engine-level PSO-substitution deliverable, whose ledger is
# .unlazy/v0.3/GATES-pso-substitution.md. Added because seven gates with proven
# teeth enforced NOTHING: the checker existed and no gate called it, so every one
# of them was documentation.
#
# EVERY GATE IS DECLARED UNMET TODAY, and that is stated rather than hidden. The
# --allow-unmet list is the same convention .unlazy/v0.1/GATES-w27.md uses for
# G6a: a gate whose EXPECT is currently false is ALLOWED TO MISMATCH, not
# passing, and it starts enforcing the moment it is dropped from that list. So
# this is not a gate that prints OK forever: an id that stops being met WITHOUT
# having been declared makes it RED (an undeclared regression): and the ledger's
# own CHECKs are audited separately, by the gate named "PSO-SUB ledger CHECKs
# reproduce" below.
#
# WHY THIS LEDGER IS NOT THE ONLY ONE, and why neither supersedes the other. There
# are two ledgers for this deliverable and the relationship is deliberate:
#
#   .unlazy/v0.2/GATES-engine-level.md  the DELIVERABLE-level ledger. It encodes
#       docs/ENGINE-LEVEL-DECISION.md section 7, which is the user's own acceptance
#       criteria, and it carries two MANUAL gates (G25/G26) that are the user's
#       eyes and cannot be satisfied by any tool in this repo. Registered as G22d,
#       under the name that ledger asked for.
#   .unlazy/v0.3/GATES-pso-substitution.md  the SUBSTITUTION-MECHANISM ledger. It
#       covers only the blob-swap machinery and is enforced by
#       tools/check_pso_substitution.py.
#
# v0.2 is broader and v0.3 is narrower; dropping either loses something real, so
# both are registered. The risk two ledgers carry is drift: one being ticked
# while the other is not: which is why G16 (check_ledger.py) and G22/G22b/G22c/G22d
# all run over the real files rather than over a summary of either.
#
# THE PROOF THAT THESE GATES CAN FAIL is tools/check_pso_substitution.py --prove,
# which runs each one against a deliberately broken fixture and reports the ones
# that would not have noticed. That is why they are worth calling at all.
# G22d: THE DELIVERABLE-LEVEL LEDGER, registered under the name
# .unlazy/v0.2/GATES-engine-level.md asked for. It was written and never wired,
# which meant every criterion in docs/ENGINE-LEVEL-DECISION.md section 7 - the
# user's own acceptance criteria, including two MANUAL gates that are their eyes
# and that no tool in this repo can satisfy: was enforced by nothing at all.
#
# --allow-unmet names the five open gates whose CHECK is ALLOWED TO MISMATCH. It
# does not exempt them from being run, and G22/G28 are deliberately NOT on it
# because they are ticked and their CHECKs reproduce. G25/G26 cannot appear on
# any list: they are manual, carrying neither CHECK nor EXPECT, because giving
# them a CHECK would assert that a command can see the screen.
#
# It is placed here, in the ledger-audit family, rather than at the end: it
# re-executes a ledger, exactly as G22/G22b/G22c do.
run "G22d engine-level ledger CHECKs reproduce"  bash tools/py.sh \
  tools/verify_ledger_checks.py \
  --ledger .unlazy/v0.2/GATES-engine-level.md --allow-unmet G20,G21,G23,G24,G27

run "PSO-SUB engine-level substitution gates"  bash tools/py.sh \
  tools/check_pso_substitution.py --allow-unmet G-a,G-b,G-c,G-d,G-e,G-f,G-g

# And the ledger's CHECKs, which are separate assertions from the checker's own
# predicates. Audited for the same reason G22/G22b/G22c are: a ledger whose CHECKs
# no longer print their EXPECT is coverage that verifies nothing.
run "PSO-SUB ledger CHECKs reproduce"  bash tools/py.sh tools/verify_ledger_checks.py \
  --ledger .unlazy/v0.3/GATES-pso-substitution.md --allow-unmet G-a,G-b,G-c,G-d,G-e,G-f,G-g

# G29 and G30 are GREEN, and the reason they were wired red first is worth
# keeping. They were originally registered deliberately failing, on a recorded
# claim that three generated indices were wrong. That claim was FALSE, and
# chasing it introduced a real defect:
#
#   The SDK declares some COM vtable methods TWICE inside
#   `#if !defined(_WIN32) / #else / #endif`, because C++ cannot overload on return
#   type: the _WIN32 branch takes the result as an out-parameter and returns a
#   pointer to it. Only that branch compiles. A parser reading raw text counted
#   BOTH and invented a phantom slot, shifting every later index.
#
#   The de-duplication in the generator was ACCIDENTALLY correct: dropping the
#   second same-named entry cancelled exactly the phantom: so the values read as
#   wrong were right. The "three wrong indices" finding came from comparing the
#   generator against a SECOND parser built the same way: two tools, one shared
#   blind spot, and their agreement read as confirmation. Acting on it moved three
#   correct indices into wrong ones and inflated four WP_VT_*_TOTAL values, which
#   feed the runtime slot-safety guard.
#
# Both parsers now derive slots from DECLSPEC_XFGVIRT, which the SDK emits once
# per method and OUTSIDE the conditional. G29 is an independent check rather than
# a mirror.
run "G29 dispatch indices vs SDK"  bash tools/py.sh tools/w27_verify_dispatch_indices.py

# G30 asks something that is not a parser at all: it compiles
# tools/w27_vtbl_oracle.c with the same clang the module is built with and reads
# back what the compiler laid out: sizeof(Vtbl)/sizeof(void*) for each TOTAL and
# offsetof(Vtbl, Method)/sizeof(void*) for each of the 35 WP_IDX_* values.
#
# G29 re-parses the same bytes a second way, which is much better than the old
# mirror but is still a text parser, and two parsers agreeing is not evidence.
# A parser cannot rule out a class of parser bug. The compiler can.
#
# The offsetof form is not optional. A size-only oracle would confirm each struct
# has the right number of entries while leaving every index inside it regex-
# derived: and the defect this project suffered was a plausible-looking table
# with entries shifted: correct length, wrong position. That shape is planted
# for real by G31 below, not merely asserted here.
#
# COVERAGE IS ENFORCED: any WP_IDX_* or WP_VT_*_TOTAL in the generated header with
# no line in the oracle TU is a failure, not a skip, so adding a macro without
# adding it here cannot quietly reduce what this gate claims to check.
run "G30 vtable indices vs the compiler"  bash tools/py.sh tools/w27_vtbl_oracle.py --strict

# G31 proves G30 can fail. It was written because "G30 is proven RED on exactly
# that shape" lived only in a transcript: the same defect class one level up:
# an unverifiable claim written into a comment and trusted. G31 plants four
# hazards into the generated header and requires G30 to catch each:
#   1. a wrong WP_VT_*_TOTAL                       (any count check catches this)
#   2. an index shifted with the TOTAL left CORRECT (a size-only oracle would
#      sail past it: this is the shape the real defect had)
#   3. an index shifted inside a dispatch-path interface
#   4. a macro with no line in the oracle TU        (the coverage rule, tripped)
# plus a POSITIVE CONTROL, since a gate that rejects everything would otherwise
# score 4/4 here while being useless in the build. The header is restored
# byte-for-byte in a finally block.
run "G31 vtable-oracle gate has teeth"  bash tools/py.sh tools/negtest_w27_vtbl_oracle.py

# G32 keeps the dispatch-readiness report honest. The report answers "could
# wp_gfx_dispatch run" from a hand-written slot list, and such a list rots: add
# a guarded call without adding the slot and the report keeps saying "every slot
# the pass needs is reachable" while the pass is refused at the new call. This
# gate found exactly that on its first run: GetDescriptorHandleIncrementSize was
# guarded, load-bearing for every descriptor stride, and reported by nothing.
run "G32 guarded slots are all readiness-reported"  bash tools/py.sh tools/w27_check_dispatch_coverage.py

# G32b proves G32 can fail. Two organic catches are evidence the gate works today
# and say nothing about tomorrow, which is the same defect G31 was written for. The
# hazard that matters is the WINDOW: at its original 6 the gate could not see the
# census's own GetDesc, nine lines below its fetch, while reporting that every
# guard was covered. Case 3 pins exactly that: narrow the window and the census
# site must disappear: so it cannot quietly shrink again. Cases 1 and 2 plant far
# and near hazards, and a positive control requires the clean source to pass, so a
# gate that rejected everything could not score the set.
run "G32b dispatch-coverage gate has teeth"  bash tools/py.sh tools/negtest_w27_dispatch_coverage.py

# G33 covers the defence against a foreign GetDesc that writes only part of the
# struct. `sd` and `dd` are handed to someone else's function pointer, so both are
# pre-zeroed and both must stay in step. They drifted on 2026-10-01: the edit that
# added the dst guard replaced the dd initialiser line instead of inserting before
# it, so four fields went to a foreign call uninitialised while sd kept all ten -
# green build, shipped artifact, and `dd.Dimension` then reaching gfx_uav_dim.
# Checked mechanically because nothing in the compiler relates the two blocks.
run "G33 foreign-filled descs zeroed symmetrically"  bash tools/py.sh tools/w27_check_dispatch_desc_init.py

# G33b gives G33 what the comment above G32b says every gate needs: proof it can fail.
# G33 was first registered on an inline script whose output lived only in a
# transcript: the same defect, and the harness comment for G31 exists because of it.
# Case 3 is the one that earns its keep: a regression in ZEROED that extracted the
# same EMPTY set from both sides satisfies `a == b` trivially, so only the ten-field
# floor stops the gate false-greening. That case cannot be produced by editing the
# C++ at all, which is exactly why it needs a test rather than a code review.
run "G33b desc-init gate has teeth"  bash tools/py.sh tools/negtest_w27_dispatch_desc_init.py

# G34 compiles every WP_*_FN hook typedef against the SDK headers and is a HARD
# GATE: a mismatch returns 1 and fails the build (w27_sig_oracle.py:485). It is not
# a checklist and it WAS one for eight waves: see the correction below, which is
# why the sentence this one replaced was load-bearing rather than merely stale.
#
# The demotion was reasoned, not careless: by-value struct returns and a phantom
# trailing index made blanket strict comparison unsound, and a gate that fires on
# correct code gets switched off. The mistake was answering that with "report, do
# not fail" instead of "compare only what is comparable, and name every exception".
# The gate now does the latter: mismatches fail, and what cannot be compared is
# carried as a NAMED exemption rather than as silence.
#
# What it earned: it forced every hook signature to be looked at, and that is how
# the ID3D12Resource::GetDesc ABI bug was found on 2026-10-01. GetDesc returns
# D3D12_RESOURCE_DESC BY VALUE under _MSC_VER, so on x64 MSVC the destination is a
# HIDDEN RETURN BUFFER. The order was wrong, but not the way this comment first
# said: it used to read "the typedefs said (self, out); the correct call is
# (out, self)", and (out, self) is ALSO wrong. The hidden-return-buffer rule puts
# the buffer FIRST only for FREE functions. GetDesc is a virtual MEMBER call, so
# `this` stays in RCX and the destination arrives in RDX: the game's own site at
# exe+0x1b31263 is `mov rcx, rdi` / `lea rdx, [rsp+0x98]`: and the hand-written
# order is (self, out). One wrong answer was replaced by another, which is why the
# calls are now REMOVED rather than re-ordered. Either order gets it wrong: 56
# bytes written over a live resource object.
#
# CORRECTION 2026-10-02: this comment used to say "It never fired only because the
# guard refuses before the call". THAT IS FALSE, and it was load-bearing: it
# described a near miss that would have been harmless. The call DID execute and the
# game DID crash, at 0x56 = 6 + 0x50. Worse, the oracle printed MISMATCH for both
# typedefs on the return type and set rc=1; `w27_sig_oracle.py` prints the diffs and
# returns 0, so the correct verdict was non-blocking and went unread. A demoted gate
# is not coverage, however sound the reasoning that demoted it.
#
# RESOLVED 2026-10-02 (wave 36). That defect is closed, and the fix was to enforce
# the verdict rather than to keep explaining it: `w27_sig_oracle.py` returns 1 on a
# mismatch instead of printing the diffs and returning 0, `--strict` was deleted so
# there is no opt-out path, and G34b runs the real gate against a MUTATED COPY of
# d3d12.cpp to prove it goes red. The paragraph above is kept deliberately: the
# demotion is the reason the GetDesc ABI defect reached a boot, and a record that
# deletes the reason cannot stop the next one.
run "G34 hook signatures vs the SDK"  bash tools/py.sh tools/w27_sig_oracle.py

# G34b gives G34 what the G32b comment says every gate needs: proof it can fail.
# This one is not ceremony. G34 spent EIGHT WAVES as a report: it printed
# MISMATCH for the GetDesc return type, the TU set rc=1, the Python returned 0,
# and the game crashed on the next boot. A gate nobody has ever watched go red is
# indistinguishable from a gate that does nothing.
#
# Four cases reach the verdict through `classify()` on plain lists of strings -
# fatal, exempt, and the two ways an exemption rots: which is only possible
# because the verdict was lifted out of main(). The last two run the real gate as
# a subprocess against a MUTATED COPY of d3d12.cpp and require rc != 0. The
# planted defect is the mildest available: one dropped trailing u32 on
# WP_CL_DISPATCH_FN. A positive control runs first, because a permanently-red gate
# would otherwise "pass" every failure case for the wrong reason.
run "G34b signature-gate has teeth"  bash tools/py.sh tools/negtest_w27_sig_oracle.py

# G36 is about the document findings are recorded in, not about code.
# docs/FINDINGS-LEDGER.md had NO structural check of any kind: G16 audits the
# acceptance ledgers' runnable attributes, which is a different file in a different
# format: so the one file carrying each finding's evidence, confidence and STATE
# was the one file nothing validated.
#
# The measured instance. W29-08's row ended mid-word at "and a s", with 4 of its 5
# columns (its header is `| id | what | evidence | confidence | state |`).
# It named the exact memory-corruption bug that killed the game on boot
# and it had no recorded verdict. W29-05 carries the mechanism in its own state
# cell: the edit which inserted W29-08 "briefly deleted" W29-05. The same edit
# truncated W29-08, only one of the two was noticed, and a finding with no state
# cell reads as an unfinished draft rather than as an adjudicated one.
#
# On first contact it found a SECOND defect nobody had recorded: section C's header
# declared 4 columns while its row supplied 5. Both are fixed. The rule is
# deliberately narrow: a row must terminate with `|` and must carry its header's
# cell count: because this judges STRUCTURE and never whether a finding is true.
run "G36 findings-ledger rows are whole"  bash tools/py.sh tools/check_findings_rows.py \
  docs/FINDINGS-LEDGER.md
# The ReShade effect gates (G37 through G42) went with reshade/, which this
# repository does not ship. The numbering below skips them on purpose.

# G36b gives G36 what the G32b comment says every gate needs: proof it can fail.
# Without it a checker that silently matched nothing scores exactly like a working
# one: and that is not hypothetical here. The first version of this tool tested a
# separator row with strip("|"), which removes pipes from the two ends only. Every
# header went undetected, all five fixtures reported rows=0, and the checker then
# printed FINDINGS-ROWS-OK on a ledger that STILL CARRIED W29-08. It passed
# because it saw nothing, not because it was right: and my first draft of this
# comment claimed it had caught the truncation "by luck", which the negtest's own
# data disproves: with no header adopted, `expected` stays None and every row hits
# the `continue` above the checks. Case 2 of G36b pins that exact shape, and the
# acceptance controls pin the two anti-false-positive cases (escaped pipes in
# evidence cells, a document with no table at all) so a gate that rejected
# everything could not score the set.
run "G36b findings-rows gate has teeth"  bash tools/py.sh tools/negtest_findings_rows.py


# G44 - the RTS0 layout reader, checked against MICROSOFT'S OWN SERIALIZER.
#
# wp_rootsig_layout_parse has to recover the engine's root-signature layout from
# the blob CreateRootSignature was handed, because our shader is compiled against
# the ENGINE's signature rather than one we chose. A wrong register range does not
# fail loudly: the engine binds a descriptor table onto the wrong registers and
# the pass reads garbage. That is the silent-wrong outcome this project is
# organized against, and it is why this gate is not optional.
#
# THE CLOSED LOOP THIS AVOIDS. The obvious test builds a synthetic blob, parses
# it, and compares against what the builder intended: but the blob and the reader
# then come from the SAME understanding of the format, so a shared
# misunderstanding agrees with itself forever and a green gate certifies nothing.
# G29/G30 record that failure for this repo already: "two parsers agreeing is not
# evidence".
#
# So the ground truth is produced by a route that never parses:
#
#   D3D12SerializeRootSignature(desc, 1.0, &blob)   <- Microsoft's own code
#   expected = render(desc)                         <- our struct literal
#   actual   = wp_rootsig_layout_parse(blob)        <- our reader
#
# `expected` never came from parsing, so the reader agreeing with it is evidence
# rather than tautology. D3D12SerializeRootSignature is a pure function in
# d3d12.dll needing no device, adapter or GPU, so this runs in the suite.
#
# WHY THE TWO HELPERS ARE BUILT HERE AND NOT BY build.sh. build.sh enforces that
# WPatch.asi imports KERNEL32 and USER32 and nothing else; the oracle links
# d3d12.lib on purpose. Pulling it into the plugin would fail that import
# contract: which is the correct outcome, since the plugin resolves the engine's
# own imports and has no business linking D3D12 itself.
#
# G44 IS NOW ENFORCED, not declared unmet. It went green the moment the reader
# landed and reproduced Microsoft's layout exactly, so it dropped out of the
# --allow-unmet list on the same day it was written rather than sitting red until
# someone remembered. The line was only ever here to keep the gate callable from
# day one.
run "G44 RTS0 reader vs Microsoft's serializer"  bash -c '
  set -u
  export MSYS_NO_PATHCONV=1
  SDK="C:/Program Files (x86)/Windows Kits/10"
  CC="C:/Program Files/LLVM/bin/clang++.exe"
  mkdir -p build analysis/fixtures
  "$CC" -target x86_64-pc-windows-msvc -std=c++17 -O1 -o build/rootsig_oracle.exe \
      tools/rootsig_oracle.cpp \
      "$SDK/Lib/10.0.26100.0/um/x64/d3d12.lib" || exit 1
  "$CC" -target x86_64-pc-windows-msvc -std=c++17 -O1 -o build/rootsig_driver.exe \
      tools/rootsig_driver.cpp src/dxil/dxil_container.cpp src/crt.cpp || exit 1
  bash tools/py.sh tools/check_rootsig_layout.py
'

# G44b proves G44 can fail. G44 had only ever been observed PASSING, which is the
# state this runner exists to distrust: "a checker nothing calls", "a gate that
# cannot fail", and here a brand-new gate whose first run was green.
#
# Five cases, and C3 is the one that earned the file. tools/rootsig_driver.cpp
# originally printed a descriptor table's register from the PARAMETER rather than
# from the parameter's RANGES, which is always 0/0 - correct for a table whose
# range sits at register 0 in space 0, wrong for every other. The fixture's only
# zero table would have let that driver pass forever; it fails only because the
# desc also carries a table at register 5 in space 1. C3 plants that exact defect
# and requires the gate to notice.
#
# C2 flips one register byte and requires the comparison to name it. C4 requires
# the freshness check to bite when the committed blob stops matching today's
# serializer. C5 truncates the blob mid-payload and requires a NAMED refusal -
# "refused every blob" and "refused this blob for a stated reason" are different,
# and only the second is evidence.
run "G44b RTS0 layout gate has teeth"  bash tools/py.sh tools/negtest_rootsig_layout.py

# The arming-site emitter. Its whole value is removing a hand-transcription step
# between a captured root-signature layout and a C struct, so a test that only
# checked the happy path would leave the half that MATTERS: the refusals: as
# the untested half. Eight refusal cases: a join that fails, a layout the parser
# declined, a summary-only record, a truncated param list, two pipelines sharing
# an entry point, a non-compute kind, an absent census, and an unknown name -
# the last of which lists what the census actually recovered, because the whole
# point is to turn a guess into a copyable fact.
#
# No build and no receipt: the fixtures are synthetic log text in the shape the
# census emits, and no boot has happened. What is under test is the PARSER and
# the REFUSALS, neither of which claims to know anything about the engine.
run "G45 arming-site emitter has teeth"  bash tools/py.sh tools/negtest_emit_substitute_site.py

# THE RECEIPT. The suite already knows its own count: it is $pass, the same
# variable this summary prints: so it writes it down instead of leaving a
# document to infer it by counting source lines.
#
# That inference is what ran before, and it asserted NOTHING for its entire
# life. It counted `^run "` invocations: 59. The suite executes 66, because some
# gates run inside a `for` loop over the ledgers. And it matched the documents
# with `(\d+) passed, 0 failed`, which appears in no document at all -
# HANDOFF.md writes "1111 passed / 0 failed" with a slash, and states its gate
# count as "N of N gates passed". So `claimed` was None and both branches were
# skipped. A check that cannot fail scores exactly like one that works, and this
# one had been reporting green while verifying nothing.
#
# The receipt makes the number a measurement rather than a resemblance.
mkdir -p build
printf 'passed=%s\nfailed=%s\n' "$pass" "$fail" > build/gates-receipt.txt

# The document check runs AFTER the receipt exists, and is deliberately NOT
# counted in `pass`. A check whose own execution changed the number it verifies
# could never agree with itself; keeping it outside the tally avoids that while
# still gating the exit code, which is the part that enforces anything.
echo
echo "=================== doc gate-count claims ==================="
doc_claims_ok=0
bash tools/py.sh tools/check_gate_claims.py && doc_claims_ok=1

# And its teeth, on the same footing and for a second reason: the negtest mutates
# docs/HANDOFF.md AND build/gates-receipt.txt, restoring both. Running it inside
# the tally would race the very receipt the check above just read.
echo
echo "=================== gate-claims checker has teeth ==================="
gate_claims_teeth=0
bash tools/py.sh tools/negtest_gate_claims.py && gate_claims_teeth=1


# THE SUMMARY, LAST, AND THAT ORDERING IS THE FIX.
#
# This block used to print "N passed, 0 failed" BEFORE the two checks above ran,
# so a red doc-claim or a red negtest left a green-looking summary line sitting
# in the log with GATES-FAILED further down. A reader scanning for the summary
# got the wrong answer, and the gate count and the document count disagreed
# without either saying so. The suite printing a passing tally next to a failing
# check is this project's most repeated defect, and it had just appeared in the
# runner that exists to catch it.
#
# The two checks stay OUT of `pass`: a check whose own execution changed the
# number it verifies could never agree with itself: so they are reported here as
# their own lines rather than folded into the tally.
echo
echo "=================== summary ==================="
echo "  $pass passed, $fail failed"
for n in "${failed_names[@]:-}"; do
  [ -n "$n" ] && echo "  FAILED: $n"
done
[ "$doc_claims_ok" -eq 0 ] && echo "  FAILED: doc gate-count claims"
[ "$gate_claims_teeth" -eq 0 ] && echo "  FAILED: gate-claims checker has teeth"
if [ "$fail" -ne 0 ] || [ "$doc_claims_ok" -eq 0 ] || [ "$gate_claims_teeth" -eq 0 ]; then
  echo "GATES-FAILED"
  exit 1
fi
echo "ALL-STATIC-GATES-PASSED"
exit 0
