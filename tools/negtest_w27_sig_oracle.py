#!/usr/bin/env python3
"""negtest_w27_sig_oracle.py - prove G34 can fail.

G34 was a REPORT for eight waves. It printed MISMATCH for the two GetDesc
typedefs' return type, the TU set rc=1, the Python wrapper returned 0 anyway, and
the game crashed on the next boot. A gate that has only ever been observed
passing is indistinguishable from a gate that does nothing, so this file exists to
show the failure path - and it is the only evidence anyone will have that the
report-to-gate conversion was more than a change of wording.

Two layers, because either alone is weak:

  PURE (cases 1-4) exercise `classify()` directly, on lists of strings. Every
       branch - fatal, exempt, stale - is reachable without a compiler. This is
       why the verdict was extracted out of main() in the first place.
  END TO END (case 5-6) run the real gate as a subprocess against a MUTATED COPY
       of src/d3d12/d3d12.cpp and require a non-zero exit. This is the layer that
       catches the failure mode nobody writes a unit test for: the pipeline
       silently judging nothing, or judging the wrong file, and reporting green.

The source under test is never modified. Every hazard lives in a temp directory
and is removed in a finally block, so an interrupted run cannot leave a broken
typedef in the tree - which would turn a test failure into a shipped defect.

The mutation is a dropped trailing parameter on WP_CL_DISPATCH_FN, which changes
its arity from 4 to 3 against `ID3D12GraphicsCommandList::Dispatch`. It is
deliberately the mildest possible mismatch: one fewer u32 in a dispatch helper.
If the gate cannot catch THAT, it is not a gate.
"""
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ORACLE = os.path.join(ROOT, "tools", "w27_sig_oracle.py")
# WAVE 36: the anchor moved from d3d12.cpp to d3d12.h. The GTAO/SSS call-chain
# typedefs - including WP_CL_DISPATCH_FN, the one this test plants a defect into -
# moved to the header so the selftest could drive stubs through the SAME
# declarations the dispatch path uses. The anchor correctly stopped matching the
# moment they did and fired ANCHOR-MISSING, naming the reason: a stale anchor
# mutates nothing and reports a green run having proved nothing.
#
# The mutation now goes through the oracle's `--hdr` seam rather than `--cpp`.
# Pointing `--cpp` at the header was the obvious fix and it was WRONG: `--cpp`
# REPLACES the module slot, so fifteen typedefs still declared in the .cpp stopped
# being seen and the gate reported them missing. Two seams, two files.
CPP = os.path.join(ROOT, "src", "d3d12", "d3d12.cpp")
SRC = os.path.join(ROOT, "src", "d3d12", "d3d12.h")
PY = sys.executable

# The exact current text. If d3d12.h changes shape, this anchor stops matching
# and the negtest FAILS LOUDLY rather than silently mutating nothing and reporting
# a green run having proved nothing.
GOOD_DISPATCH = ("typedef void (__stdcall* WP_CL_DISPATCH_FN)"
                 "(void* cl, u32 x, u32 y, u32 z);")
BAD_DISPATCH = ("typedef void (__stdcall* WP_CL_DISPATCH_FN)"
                "(void* cl, u32 x, u32 y);")


def load_oracle():
    spec = importlib.util.spec_from_file_location("sig_oracle", ORACLE)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def run_gate(hdr_path):
    """The .cpp slot always stays the REAL one; only the header is overridden."""
    cp = subprocess.run([PY, ORACLE, "--cpp", CPP, "--hdr", hdr_path],
                        capture_output=True, text=True, cwd=ROOT)
    return cp.returncode, cp.stdout + cp.stderr


def main():
    if not os.path.isfile(ORACLE) or not os.path.isfile(SRC) or not os.path.isfile(CPP):
        print("MISSING: %s, %s or %s" % (ORACLE, SRC, CPP))
        return 2

    pristine = open(SRC, "r", encoding="utf-8").read()
    if GOOD_DISPATCH not in pristine:
        print("ANCHOR-MISSING: %s no longer contains the expected "
              "WP_CL_DISPATCH_FN typedef, so case 5 would mutate nothing and pass "
              "vacuously. Update this file." % SRC)
        return 2

    mod = load_oracle()
    ok = True

    # ---- PURE CASES -------------------------------------------------------
    def sig(label, verdict):
        return "WP_SIG %s %s sdk(arity=4) ours(arity=4)" % (label, verdict)

    # 1. clean: nothing differs, no exemption in play.
    fatal, exempted, stale = mod.classify([sig("A_FN", "OK")], {})
    if fatal or exempted or stale:
        ok = False
        print("  [BAD] PURE-CLEAN  reported %r/%r/%r on a clean run"
              % (fatal, exempted, stale))
    else:
        print("  [ok ] PURE-CLEAN  clean lines produce no verdict at all")

    # 2. a real difference that is NOT exempt must be fatal.
    fatal, exempted, stale = mod.classify([sig("B_FN", "MISMATCH")], {})
    if len(fatal) != 1 or exempted or stale:
        ok = False
        print("  [BAD] PURE-FATAL  a non-exempt MISMATCH gave %r/%r/%r"
              % (fatal, exempted, stale))
    else:
        print("  [ok ] PURE-FATAL  a non-exempt MISMATCH is fatal")

    # 3. an exempt difference is absorbed, and ONLY that row.
    fatal, exempted, stale = mod.classify([sig("C_FN", "MISMATCH")], {"C_FN": "why"})
    if fatal or len(exempted) != 1 or stale:
        ok = False
        print("  [BAD] PURE-EXEMPT a named exemption gave %r/%r/%r"
              % (fatal, exempted, stale))
    else:
        print("  [ok ] PURE-EXEMPT a named exemption absorbs its own row only")

    # 4. an exemption nobody needs is itself a failure - the rot guard. Both
    #    sub-cases: a corrected signature, and a name that does not exist.
    fatal, exempted, stale = mod.classify(
        [sig("D_FN", "OK")], {"D_FN": "was needed once", "NO_SUCH_FN": "typo"})
    if not stale or set(stale) != {"D_FN", "NO_SUCH_FN"} or fatal:
        ok = False
        print("  [BAD] PURE-STALE  unused exemptions gave stale=%r fatal=%r"
              % (stale, fatal))
    else:
        print("  [ok ] PURE-STALE  both an unnecessary and a misspelt exemption "
              "are reported stale")

    # ---- END TO END -------------------------------------------------------
    tmp = tempfile.mkdtemp(prefix="wp_g34_negtest_")
    try:
        # 5. POSITIVE CONTROL first: the real tree must pass, or every failure
        #    below would be explained by a permanently red gate.
        rc, out = run_gate(SRC)
        if rc != 0:
            ok = False
            print("  [BAD] E2E-CLEAN   the real tree FAILS the gate (rc=%d):" % rc)
            for line in out.strip().split("\n")[-12:]:
                print("           %s" % line)
        else:
            print("  [ok ] E2E-CLEAN   the real tree passes (rc=0)")

        # 6. the planted defect must turn it red.
        bad = os.path.join(tmp, "d3d12_planted.h")
        with open(bad, "w", encoding="utf-8", newline="") as fh:
            fh.write(pristine.replace(GOOD_DISPATCH, BAD_DISPATCH, 1))
        rc, out = run_gate(bad)
        if rc == 0:
            ok = False
            print("  [BAD] E2E-PLANTED a dropped parameter passed the gate (rc=0). "
                  "G34 is a report again.")
        else:
            named = "WP_CL_DISPATCH_FN" in out
            if not named:
                ok = False
                print("  [BAD] E2E-PLANTED the gate went red (rc=%d) but never named "
                      "the offending typedef" % rc)
            else:
                print("  [ok ] E2E-PLANTED rc=%d and names WP_CL_DISPATCH_FN" % rc)

        # The tree under test must be untouched.
        if open(SRC, "r", encoding="utf-8").read() != pristine:
            ok = False
            print("  [BAD] %s was MODIFIED by this run" % SRC)
        else:
            print("  [ok ] ORIGINAL    %s byte-for-byte unchanged" % SRC)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())