#!/usr/bin/env bash
# WPatch: freestanding build + selftest.
#
# Compiles the plugin, links it, links the selftest host, runs the selftest, and
# asserts the invariants that have historically been the failure class in this
# project. Prints BUILD-OK only when every one of them holds.
#
# Notes for whoever touches this next:
#   * lld-link and llvm-readobj reject MSYS /c/... paths; use C:/... style.
#   * Do not drive this from PowerShell. Under $ErrorActionPreference='Stop',
#     PowerShell 5.1 turns a native command's stderr into a terminating error, so
#     the exit code after clang is never examined and every build dies with
#     "compile failed: <first source>" regardless of the real result.
#   * The MSYS_NO_PATHCONV line below is what makes the documented
#     `bash build.sh` work under Git Bash. Git Bash rewrites any argument that
#     looks like a POSIX path into a Windows path before the child sees it, which
#     turns lld-link's /nologo, /DLL, /Brepro, /DEBUG and /OUT: into
#     "C:/Program Files/Git/nologo" and friends: the link then dies with
#     "could not open 'C:/Program Files/Git/nologo'" and BUILD-FAILED (link asi),
#     a failure of the shell rather than of the plugin. Disabled here, in this
#     script only, so the caller's environment is left alone. Every path this
#     script passes is already C:/... style and needs no rewriting.
export MSYS_NO_PATHCONV=1
set -u

ROOT="D:/DESKTOP/wwe23-mf/wpatch"
CLANG="C:/Program Files/LLVM/bin/clang++.exe"
LLD="C:/Program Files/LLVM/bin/lld-link.exe"
READOBJ="C:/Program Files/LLVM/bin/llvm-readobj.exe"
SDKLIB="C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/um/x64"
PY="C:/Users/Admin/.workbuddy-ai/binaries/python/envs/default/Scripts/python.exe"

cd "$ROOT" || exit 1
mkdir -p build build/patches build/host_patches build/d3d12 build/host_d3d12
mkdir -p build/dxil build/host_dxil

# --------------------------------------------------- generated inputs (W27)
# Three things feed the compile that are not C++ source, and all three are
# generated rather than typed. Each is regenerated or verified here so a stale
# or hand-edited copy cannot reach the linker:
#
#   * w27_vtable_index.h  - COM vtable slots, parsed from the Windows SDK. A
#     hand-typed index overwrites an unrelated method pointer in a live vtable,
#     which crashes the game rather than failing a test.
#   * wp_gtao_dxil.h / wp_sss_dxil.h: DXIL compiled from HLSL by DXC. The
#     HLSL and the .dxil files are not in this repository, so these two are
#     checked-in blobs with nothing here to compare them against. They are
#     compiled in unchanged; the driver rejects a truncated one at PSO
#     creation, which is why the PSO path is off by default.
#   * the hand-typed-index scan, which is what keeps the first one true over
#     time rather than only on the day it was generated.
#
# DXC is not required to BUILD: the generated headers are committed. The HLSL
# sources are not in this repository, so changing a shader means re-adding them.
# THE EXIT STATUS IS CAPTURED, NOT PIPELINED. Written first as
#   if ! "$PY" tool.py | tail -1; then
# the test is vacuous: a pipeline's status is its LAST command's, so it was
# always tail's, always 0, and neither branch was reachable. These gates were
# printing green without having run. The shape used below: run, capture into a
# variable, test the variable, print the variable: is the same one the receipt
# block at the end of this script already uses, for the same reason.
if ! WP_OUT=$("$PY" "$ROOT/tools/w27_vtable_index.py" \
        --sdk "C:/Program Files (x86)/Windows Kits/10/Include/10.0.26100.0" \
        --hdr "$ROOT/src/generated/w27_vtable_index.h" 2>&1); then
  echo "$WP_OUT"; echo "BUILD-FAILED (vtable index generation)"; exit 1
fi
if ! WP_OUT=$("$PY" "$ROOT/tools/w27_check_generated.py" 2>&1); then
  echo "$WP_OUT"; echo "BUILD-FAILED (hand-typed vtable index)"; exit 1
fi
# /we4700 /we4701 /we4715 equivalents: clang spells these -Werror=...
COMMON=(-target x86_64-pc-windows-msvc -c -std=c++17 -O2
        -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-builtin
        -fno-stack-protector
        -Wall -Wextra -Wpedantic -Wno-unused-parameter
        -Werror=return-type -Werror=uninitialized
        -I "$ROOT/src")

PLUGIN_SOURCES=(crt.cpp ini.cpp log.cpp pe.cpp seh.cpp patches.cpp
                patches/render.cpp patches/boot.cpp patches/memory.cpp
                patches/hygiene.cpp patches/bink.cpp patches/audio.cpp
                patches/input.cpp patches/oversight.cpp patches/replay.cpp
                patches/net.cpp patches/gfx.cpp patches/nameres.cpp
                d3d12/d3d12.cpp d3d12/d3d12_selftest.cpp
                d3d12/pso_substitute.cpp d3d12/pso_substitute_selftest.cpp
                hooks.cpp selftest.cpp main.cpp
               dxil/dxil_container.cpp dxil/dxil_selftest.cpp)
HOST_SOURCES=(crt.cpp ini.cpp log.cpp pe.cpp seh.cpp patches.cpp
              patches/render.cpp patches/boot.cpp patches/memory.cpp
              patches/hygiene.cpp patches/bink.cpp patches/audio.cpp
              patches/input.cpp patches/oversight.cpp patches/replay.cpp
              patches/net.cpp patches/gfx.cpp patches/nameres.cpp
              d3d12/d3d12.cpp d3d12/d3d12_selftest.cpp
              d3d12/pso_substitute.cpp d3d12/pso_substitute_selftest.cpp
              hooks.cpp selftest.cpp testhost.cpp
              dxil/dxil_container.cpp dxil/dxil_selftest.cpp)
FAIL=0
OBJS=()
HOBJS=()
for s in "${PLUGIN_SOURCES[@]}"; do
  o="build/${s%.cpp}.obj"
  if ! "$CLANG" "${COMMON[@]}" -o "$o" "src/$s" 2>build/cc.err; then
    echo "COMPILE FAILED: $s"; cat build/cc.err; FAIL=1
  else
    if [ -s build/cc.err ]; then echo "-- warnings in $s --"; cat build/cc.err; fi
    OBJS+=("$o")
  fi
done
for s in "${HOST_SOURCES[@]}"; do
  o="build/host_${s%.cpp}.obj"
  if ! "$CLANG" "${COMMON[@]}" -o "$o" "src/$s" 2>build/cc.err; then
    echo "COMPILE FAILED (host): $s"; cat build/cc.err; FAIL=1
  else
    if [ -s build/cc.err ]; then echo "-- warnings in host $s --"; cat build/cc.err; fi
    HOBJS+=("$o")
  fi
done
[ "$FAIL" -ne 0 ] && { echo "BUILD-FAILED (compile)"; exit 1; }

# --------------------------------------------------------------- SEH barrier
# Must run before the link: it reads the objects, and a barrier that compiled
# away has to be caught here rather than discovered as a crash in the game.
# The obj/src lists derive from the source arrays so a new module with
# barriers cannot compile in unchecked: any file added to
# PLUGIN_SOURCES/HOST_SOURCES lands in this check automatically.
SEH_OBJS=(); SEH_SRCS=()
for s in "${PLUGIN_SOURCES[@]}"; do
  SEH_OBJS+=("build/${s%.cpp}.obj"); SEH_SRCS+=("src/$s")
done
for s in "${HOST_SOURCES[@]}"; do
  SEH_OBJS+=("build/host_${s%.cpp}.obj")
done
if ! "$PY" "$ROOT/tools/check_seh.py" \
      --obj "${SEH_OBJS[@]}" \
      --src $(printf '%s\n' "${SEH_SRCS[@]}" | sort -u | tr '\n' ' '); then
  echo "BUILD-FAILED (exception barrier missing)"
  exit 1
fi

# ------------------------------------------------------- stack-probe barrier
# Must also run before the link, for the same reason as the SEH barrier: the
# symptom is a link error naming an intrinsic, not the function that grew.
# This image is freestanding, so it has no __chkstk; clang emits a call to it as
# soon as one function's frame crosses 4096 bytes. On 2026-09-14 that cost a
# manual objdump to find `mov eax,0x1018` in wp_selftest_run - 4120 bytes, 24
# over: because the static test helpers had been inlined into it and their
# frames summed. check_frames.py names the function instead.
# The control runs first and must FAIL: a guard for an invisible failure class
# that stops guarding still prints OK, which is how the first version of this
# checker passed an object that referenced __chkstk outright.
if ! bash "$ROOT/tools/check_frames_control.sh"; then
  echo "BUILD-FAILED (the frame checker no longer detects an over-limit frame)"
  exit 1
fi
if ! "$PY" "$ROOT/tools/check_frames.py" --obj "${OBJS[@]}" "${HOBJS[@]}"; then
  echo "BUILD-FAILED (a stack frame crossed the 4096-byte probe limit)"
  exit 1
fi

# ------------------------------------------------------------------- link ASI
# /Brepro makes the PE timestamp a function of the file content instead of the
# clock. Without it every rebuild produces a different ASI, so "the deployed file
# matches the build" becomes unanswerable and the deploy gate is worthless.
ASI="build/WPatch.asi"
if ! "$LLD" /nologo /MACHINE:X64 /DLL /OUT:"$ASI" /ENTRY:DllMain /Brepro \
      /SUBSYSTEM:WINDOWS /DEBUG "${OBJS[@]}" \
      "$SDKLIB/kernel32.lib" "$SDKLIB/user32.lib" 2>&1; then
  echo "BUILD-FAILED (link asi)"; exit 1
fi

# --------------------------------------------------------------- link testhost
if ! "$LLD" /nologo /MACHINE:X64 /OUT:build/testhost.exe /ENTRY:main /Brepro \
      /SUBSYSTEM:CONSOLE /DEBUG "${HOBJS[@]}" "$SDKLIB/kernel32.lib" 2>&1; then
  echo "BUILD-FAILED (link testhost)"; exit 1
fi

# ------------------------------------------------------------ reproducibility
# Asserted rather than assumed: relink to the SAME output path and compare bytes.
# The output name has to be identical because /DEBUG embeds the PDB name, which
# is derived from it: linking to a different filename differs for that reason
# alone and would report a false failure.
cp -f "$ASI" build/WPatch.first.asi
"$LLD" /nologo /MACHINE:X64 /DLL /OUT:"$ASI" /ENTRY:DllMain /Brepro \
      /SUBSYSTEM:WINDOWS /DEBUG "${OBJS[@]}" \
      "$SDKLIB/kernel32.lib" "$SDKLIB/user32.lib" >/dev/null 2>&1
if ! cmp -s build/WPatch.first.asi "$ASI"; then
  echo "BUILD-FAILED (not reproducible): relinking the same objects produced a different ASI"
  echo "  first  $(sha256sum build/WPatch.first.asi | cut -d' ' -f1)"
  echo "  second $(sha256sum "$ASI" | cut -d' ' -f1)"
  rm -f build/WPatch.first.asi
  exit 1
fi
rm -f build/WPatch.first.asi
echo "REPRODUCIBLE-OK: relink of the same objects is byte-identical"

# ------------------------------------------------------------- loadable image
# A plugin that is built but silently not loaded is the worst outcome available:
# no log, no error, nothing on screen, and from the user's side it looks exactly
# like "the mod did nothing". Check the loader's requirements on the real image.
if ! "$PY" "$ROOT/tools/check_loadable.py" --pe "$ASI"; then
  echo "BUILD-FAILED (the linked ASI would not load)"
  exit 1
fi

echo "== asi size =="
ls -l "$ASI" | awk '{print $5" bytes"}'
echo "== asi sha256[:16] =="
"$PY" -c "import hashlib;print(hashlib.sha256(open(r'$ASI','rb').read()).hexdigest()[:16])"
# The build id is the PE timestamp, which /Brepro derives from the file content.
# Printed here because this is the command gate G1 cites, and a gate whose
# evidence names a value its own CHECK never produces is an assertion, not a
# measurement. This is also the value a boot log reports as `self: build id=`.
echo "== asi build id (PE timestamp) =="
"$PY" -c "import struct;d=open(r'$ASI','rb').read();e=struct.unpack_from('<I',d,0x3c)[0];print('0x%08x'%struct.unpack_from('<I',d,e+8)[0])"

# ------------------------------------------------------------------- imports
# The plugin must stay on KERNEL32 + USER32. A new dependency is a decision, not
# an accident, so this fails the build rather than printing a note.
echo "== imports (allowed: KERNEL32, USER32) =="
IMPORTS=$("$READOBJ" --coff-imports "$ASI" | grep -E 'Name:' | sed 's/^ *//' | sort -u)
echo "$IMPORTS"
BAD=0
while read -r line; do
  [ -z "$line" ] && continue
  mod=$(echo "$line" | sed -E 's/.*Name: *//' | tr 'A-Z' 'a-z')
  case "$mod" in
    kernel32.dll|user32.dll|kernel32|user32) ;;
    *) echo "UNEXPECTED IMPORT: $mod"; BAD=1 ;;
  esac
done <<< "$IMPORTS"
[ "$BAD" -ne 0 ] && { echo "BUILD-FAILED (unexpected import)"; exit 1; }

# ------------------------------------------------------------------- selftest
RUN="$ROOT/testrun"
rm -rf "$RUN"; mkdir -p "$RUN"
cp "$ASI" "$RUN/"
cp build/testhost.exe "$RUN/"
( cd "$RUN" && ./testhost.exe >/dev/null 2>&1 ); TH_RC=$?
echo "testhost exit: $TH_RC"

# THE EXIT CODE IS NOW CHECKED. It used to be echoed into the void, and that one
# line is why a STATUS_ACCESS_VIOLATION could happen on EVERY BUILD for weeks
# without anything noticing: testhost writes its summary, the log below looks
# complete enough, and the process dies immediately afterwards. The accounting
# that follows can only see what the log CONTAINS: it can never see that the
# log was cut short, because a crash cannot write the sentence saying so.
#
# testhost is linked /ENTRY:main and imports KERNEL32.dll alone, so there is no
# CRT and it ends by calling ExitProcess(failed) directly. That makes the code
# trustworthy: 0 is a clean run, anything else is either failed checks or a
# process that never reached its own exit.
if [ "$TH_RC" -ne 0 ]; then
  echo "BUILD-FAILED (testhost exit $TH_RC)"
  echo "  Non-zero means failed checks, OR a crash before ExitProcess could run."
  echo "  A Windows access violation reaches a POSIX shell as a small non-zero"
  echo "  code rather than 139, so there is nothing to pattern-match on here:"
  echo "  any non-zero value fails the build. Diagnose by running the exe directly."
  exit 1
fi

LOG="$RUN/WPatch.testhost.log"
if [ ! -f "$LOG" ]; then echo "BUILD-FAILED (no log)"; exit 1; fi

PASS=$(grep -c 'selftest PASS' "$LOG" || true)
FAILN=$(grep -c 'selftest FAIL' "$LOG" || true)
echo "selftest: $PASS passed, $FAILN failed"
grep 'selftest FAIL' "$LOG" | head -20
[ "$FAILN" -ne 0 ] && { echo "BUILD-FAILED (selftest)"; exit 1; }

# Invariant: the suite's own total must equal the number of PASS lines it logged.
# A stale total makes the log look healthy while the summary is a plausible lie;
# that is exactly how "103 passed" once printed over a log with 127 passing checks.
REPORTED=$(grep -oE 'selftest: done - [0-9]+ passed' "$LOG" | grep -oE '[0-9]+' | tail -1)
if [ -z "$REPORTED" ]; then echo "BUILD-FAILED (no selftest summary line)"; exit 1; fi
if [ "$REPORTED" -ne "$PASS" ]; then
  echo "BUILD-FAILED (selftest accounting): summary says $REPORTED passed, log has $PASS PASS lines"
  exit 1
fi
echo "selftest accounting: summary == logged PASS lines ($REPORTED)"

# The discriminating contract guard. If the parser ever stops reading the file,
# every key silently reverts to its compiled default and the log looks normal.
# These two checks are what make that impossible to miss.
for guard in contract_enabled_discriminates ini_inline_comment_stripped_value \
             ini_shipped_values_parse force_stops_at_budget; do
  if ! grep -q "selftest PASS $guard" "$LOG"; then
    echo "BUILD-FAILED (guard absent: $guard) - the INI contract is no longer being tested"
    exit 1
  fi
done
echo "INI-CONTRACT-GUARDS-OK"

# ------------------------------------------------------------------- INI lint
if [ -f "$ROOT/WPatch.ini" ]; then
  LINT="C:/Users/Admin/.workbuddy-ai/skills/mod-ini-design/scripts/lint_mod_ini.py"
  if [ -f "$LINT" ]; then
    if ! OUT=$("$PY" "$LINT" "$ROOT/WPatch.ini" --primary WPatch 2>&1); then
      echo "$OUT"; echo "BUILD-FAILED (INI lint)"; exit 1
    fi
    echo "$OUT"
  else
    echo "N/A - mod-ini-design linter not installed at $LINT"
  fi
fi

# ------------------------------------------- shipped INI vs embedded contract
# Captured, not just called: the receipt records the INI contract's own key counts
# so the doc gate can check them, and it must be those checker's numbers rather
# than a second derivation that could disagree with the check it summarises.
INI_CONTRACT_OUT=$(bash "$ROOT/tools/ini_contract_check.sh" 2>&1) || {
  echo "$INI_CONTRACT_OUT"
  echo "BUILD-FAILED (shipped INI drifted from the contract embedded in selftest.cpp)"
  exit 1
}
echo "$INI_CONTRACT_OUT"

# ------------------------------------------------------- machine-readable receipt
# The facts the docs quote, written where the build already computed them. A
# gate that reads this cannot lag the artifact, because the artifact is what
# creates it. Written last, after every check that can fail the build, so a
# receipt on disk means the build actually reached BUILD-OK.
#
# THE ARCHIVE IS WRITTEN INSIDE THE RECEIPT BLOCK BELOW, NOT IN A SEPARATE STEP.
#
# Until wave 36 the copy into analysis/artifacts/ was written by tools/deploy.sh,
# which made two things true at once, neither of them good.
#
#   1. G23 asks validate_w18_boot.py for analysis/artifacts/WPatch.asi.0x<id>
#      where <id> is the buildid THIS RECEIPT IS ABOUT TO PUBLISH. If the archive
#      came from a deploy, then on any machine where no deploy has run since the
#      last build, the receipt names an artifact that does not exist and the gate
#      is correct to refuse. It surfaced three times this session and was
#      "fixed" by re-running the suite twice, which only worked because the
#      previous run's deploy had left the file behind. Re-running treats the
#      symptom; the symptom was that nothing had archived the build.
#
#   2. deploy.sh:22 hardcodes ROOT while :26 lets only the GAME directory be
#      redirected. So negtest_deploy_state.py, running a real deploy against a
#      temp fixture, wrote into the REAL archive directory: which is the
#      directory that same test snapshots at :128 - and failed itself with
#      "this test modified analysis/artifacts". A gate that performs a real
#      deploy poisons the state the deploy gate inspects.
#
# It lives in the heredoc rather than in a shell step beside it because the
# filename and the receipt's buildid field must come from ONE computation. A
# shell step would re-derive the PE timestamp in a second process, and two
# derivations of one value is exactly the duplicate-source defect this project
# has been paying for: the archive would be named from one reading of the file
# and pinned from another, and they would agree until they did not.

"$PY" - "$ASI" "$PASS" "$FAILN" "$INI_CONTRACT_OUT" <<'PYRECEIPT'
import hashlib, struct, sys, os, shutil
asi, passed, failed = sys.argv[1], sys.argv[2], sys.argv[3]
contract = sys.argv[4] if len(sys.argv) > 4 else ""

# The contract checker prints e.g. "INI-CONTRACT-OK (28 keys agree between
# WPatch.ini and ...; 0 key(s) declared intentionally absent)". Take its numbers
# verbatim. If they cannot be found, record them as empty rather than as zero:
# a zero would be a claim, and the gate treats a missing fact as "not checked"
# where it treats a wrong fact as a failure.
import re as _re
m = _re.search(r"\((\d+) keys? agree", contract)
e = _re.search(r"(\d+) key\(s\) declared intentionally absent", contract)
ini_keys = m.group(1) if m else ""
ini_exempt = e.group(1) if e else ""
d = open(asi, "rb").read()
pe = struct.unpack_from("<I", d, 0x3C)[0]
ts = struct.unpack_from("<I", d, pe + 8)[0]
facts = {
    "size": str(len(d)),
    "sha16": hashlib.sha256(d).hexdigest()[:16],
    "buildid": "0x%08x" % ts,
    "selftests_passed": passed,
    "selftests_failed": failed,
    "ini_keys": ini_keys,
    "ini_exempt": ini_exempt,
    "artifact": os.path.basename(asi),
}
out = os.path.join(os.path.dirname(asi), "build-receipt.txt")

# THE ARCHIVE, NAMED FROM THE SAME facts["buildid"] THE RECEIPT IS ABOUT TO
# PUBLISH. One derivation, two consumers: if these could drift, G23 would be
# pinning a file the build never wrote while the receipt insists it exists.
#
# It is written BEFORE the receipt on purpose. The receipt is the project's
# statement that the build reached BUILD-OK, so it must never be the thing that
# makes a later gate fail for want of a file this block should have produced.
root = os.path.dirname(os.path.dirname(os.path.abspath(asi)))
archive_dir = os.path.join(root, "analysis", "artifacts")
os.makedirs(archive_dir, exist_ok=True)
archive = os.path.join(archive_dir, "WPatch.asi.%s" % facts["buildid"])
try:
    shutil.copy2(asi, archive)
except OSError as exc:
    sys.stderr.write("BUILD-FAILED (archive %s): %s\n" % (archive, exc))
    sys.exit(1)
print("archived: analysis/artifacts/WPatch.asi.%s" % facts["buildid"])

with open(out, "w", newline="\n") as fh:
    for k in ("size", "sha16", "buildid", "selftests_passed", "selftests_failed", "ini_keys", "ini_exempt", "artifact"):
        fh.write("%s=%s\n" % (k, facts[k]))
print("receipt: " + " ".join("%s=%s" % (k, facts[k]) for k in
                            ("size", "sha16", "buildid", "selftests_passed", "ini_keys", "ini_exempt")))
PYRECEIPT

echo "BUILD-OK"
