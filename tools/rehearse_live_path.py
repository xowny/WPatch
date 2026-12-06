#!/usr/bin/env python
"""Rehearse the LIVE validation path end to end, without launching the game.

WHY THIS EXISTS
---------------
The live path is archive -> judge -> analyzer -> combined verdict -> exit code.
Every part of that sequence had been executed, but the COMPOSITION had not:
reaching it requires a real boot in the game folder, and the game is launched
by the user, not by this tooling. So the one path an actual boot will take was
the one path never rehearsed - which is how a WinError 193 and a stale-gate
pattern both survived several rounds of testing every component.

This points the harness at scratch stand-ins for LIVE_LOG, DEPLOYED_ASI and
BOOTS, then calls main() with no arguments, which is exactly the code a real
boot takes. It runs twice: a boot that should be clean must exit 0, and a known
bad boot must exit 1 with NOT CLEAN.

It touches nothing real. The probe directory lives under analysis/scratch/ and
is removed after each case.

Prints LIVE-REHEARSAL-OK on success.

usage: bash tools/py.sh tools/rehearse_live_path.py
"""
import importlib.util
import os
import shutil
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# An optional argv[1] names the module to rehearse, so this can be pointed at a
# pre-fix copy and SEEN failing. A regression test never seen red is not known
# to be able to fail - the same rule the archive-step test follows.
TARGET = (sys.argv[1] if len(sys.argv) > 1
          else os.path.join(ROOT, "tools", "validate_w18_boot.py"))
print("rehearsing:", os.path.relpath(TARGET, ROOT))
spec = importlib.util.spec_from_file_location("v18", TARGET)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)

PROBE = os.path.join(ROOT, "analysis", "scratch", "_live_rehearsal")


def rehearse(label, source_log, expect_rc, stamp=False):
    # stamp=True derives a SYNTHETIC stand-in's build id from the artifact the
    # validator pins, so the two cannot drift apart again. Never set it for a
    # real archived boot: rewriting a real boot's id would falsify the evidence,
    # and that half must keep failing the build-id criterion for real.
    shutil.rmtree(PROBE, ignore_errors=True)
    boots = os.path.join(PROBE, "boots")
    os.makedirs(boots)
    live = os.path.join(PROBE, "WPatch.log")
    deployed = os.path.join(PROBE, "deployed.asi")
    if stamp:
        source_log = m.stamp_fixture_build_id(source_log, m.ARTIFACT)
        assert source_log is not None, (
            'stamp_fixture_build_id refused the synthetic fixture - it needs '
            "exactly one 'self: build id=' line to rewrite")
    shutil.copyfile(source_log, live)
    with open(deployed, "wb") as f:
        f.write(b"x")                       # only its mtime matters here
    m.LIVE_LOG, m.DEPLOYED_ASI, m.BOOTS = live, deployed, boots
    now = time.time()
    os.utime(deployed, (now - 600, now - 600))   # log must be NEWER than the ASI
    os.utime(live, (now, now))

    print("\n=== %s ===" % label)
    saved = sys.argv
    sys.argv = ["validate_w18_boot.py"]
    try:
        rc = m.main()
    finally:
        sys.argv = saved
    ok = rc == expect_rc
    print("  exit=%r  expected=%r  %s" % (rc, expect_rc, "OK" if ok else "MISMATCH"))
    print("  archived: %s" % sorted(os.listdir(boots)))
    shutil.rmtree(PROBE, ignore_errors=True)
    return ok


def main():
    ok = True
    ok &= rehearse("a clean boot, end to end",
                   os.path.join(ROOT, "analysis", "fixtures",
                                "w18-healthy-boot-synthetic.log"), 0, stamp=True)
    ok &= rehearse("a boot that is not clean, end to end",
                   os.path.join(ROOT, "analysis", "boots",
                                "2026-09-12-0750-boot-1c6fa7af.log"), 1)
    print("\nLIVE-REHEARSAL-%s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
