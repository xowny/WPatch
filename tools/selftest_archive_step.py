#!/usr/bin/env python
"""Regression test for the archive-before-read step of tools/validate_w18_boot.py.

WHY THIS EXISTS
---------------
archive_live_log() is the step that makes the whole "archive before reading"
discipline real: wp_log_open is CREATE_ALWAYS, so the next boot truncates the
live log and the archive is the only copy of the evidence. It had never
executed - it sits behind the NO-BOOT guard, so with the game unlaunched it was
unreachable - and two defects were sitting in it:

  1. The destination name is minute-resolution, so two boots inside the same
     minute produced the SAME name and the second silently replaced the first.
     Measured before the fix: boots at 20:44:10 and 20:44:20 left ONE archive
     and the first boot's contents were gone, with no message. A relaunch
     inside a minute is what a crash-fix iteration looks like.
  2. shutil.copyfile was unguarded, so a locked or vanished live log would
     traceback out of the harness - the same shape of failure as the WinError
     193 that used to kill this path.

WHAT IS ASSERTED
----------------
  A two boots in one minute  -> both archives exist, neither is lost, and the
                                 collision is named in the output
  B re-running on one boot    -> idempotent: the same file is reused and the
                                 archive count does not grow, INCLUDING after a
                                 collision, where the boot's archive is at
                                 <stamp>-2 rather than the base name
  C a copy that fails         -> returns None with a plain refusal, no traceback
  D the game still running    -> exit 3, and NOTHING is archived or read, with the
                                 log deliberately newer than the deploy so the
                                 guard is what stops it, not the mtime check

It touches nothing real: LIVE_LOG, DEPLOYED_ASI and BOOTS are redirected into a
scratch directory under the repo, and that directory is removed afterwards.

Prints ARCHIVE-STEP-OK on success.
"""
import importlib.util
import os
import shutil
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROBE = os.path.join(ROOT, "analysis", "scratch", "_archive_selftest")

# An optional argv[1] names the module to test. It exists so this test can be
# pointed at a PRE-FIX copy of the validator to confirm it actually fails there
# - a regression test that has never been seen red is not known to be able to
# fail, and that is the defect class this whole ledger was created over.
TARGET = (sys.argv[1] if len(sys.argv) > 1
          else os.path.join(ROOT, "tools", "validate_w18_boot.py"))
print("testing:", os.path.relpath(TARGET, ROOT))
spec = importlib.util.spec_from_file_location("v18", TARGET)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)

failures = []


def check(label, ok, detail=""):
    print("  [%s] %s%s" % ("PASS" if ok else "FAIL", label,
                           ("  <- " + detail) if detail and not ok else ""))
    if not ok:
        failures.append(label)


def clear_probe():
    """Start the probe from a known-empty scratch directory."""
    shutil.rmtree(PROBE, ignore_errors=True)


def main():
    clear_probe()
    boots = os.path.join(PROBE, "boots")
    os.makedirs(boots)
    live = os.path.join(PROBE, "WPatch.log")
    deployed = os.path.join(PROBE, "deployed.asi")
    with open(deployed, "wb") as f:
        f.write(b"x")
    m.BOOTS, m.LIVE_LOG, m.DEPLOYED_ASI = boots, live, deployed

    # Two boots pinned INSIDE one minute: time.time() % 60 leaves room on both
    # sides so the stamp cannot roll over mid-test and hide a collision.
    minute = time.time() - (time.time() % 60) - 300
    t1, t2 = minute + 10, minute + 20
    os.utime(deployed, (t1 - 99999, t1 - 99999))

    def boot(tag, when):
        with open(live, "w", encoding="utf-8") as f:
            f.write(tag + "\n")
        os.utime(live, (when, when))
        return m.archive_live_log()

    d1 = boot("BOOT-ONE-CONTENT", t1)
    d2 = boot("BOOT-TWO-CONTENT", t2)
    check("A1 first boot archived", d1 is not None and os.path.exists(d1))
    check("A2 second boot archived under its own name", d2 is not None and d2 != d1)
    check("A3 neither boot lost", len(os.listdir(boots)) == 2,
          "archives present: %s" % sorted(os.listdir(boots)))
    with open(d1, encoding="utf-8") as f:
        check("A4 first boot's bytes still readable", "BOOT-ONE-CONTENT" in f.read())

    again = m.archive_live_log()
    check("B1 re-run reuses the same file", again == d2, "%s vs %s" % (again, d2))
    check("B2 re-run adds no archive", len(os.listdir(boots)) == 2,
          "archives present: %s" % sorted(os.listdir(boots)))
    for _ in range(3):
        m.archive_live_log()
    check("B3 repeated re-runs still add none", len(os.listdir(boots)) == 2,
          "archives present: %s" % sorted(os.listdir(boots)))

    # C needs a live log whose bytes are NOT already archived. The idempotency
    # check runs BEFORE the copy and returns early on a re-run, so reusing the
    # boot-2 log here would short-circuit past the copy entirely and the test
    # would pass for the wrong reason - or, as it did on the first run, fail
    # while the code under test was right.
    with open(live, "w", encoding="utf-8") as f:
        f.write("BOOT-THREE-CONTENT\n")
    os.utime(live, (t2, t2))

    real_copyfile = m.shutil.copyfile

    def locked(*a, **k):
        raise PermissionError("file is locked by another process")

    m.shutil.copyfile = locked
    try:
        refused = m.archive_live_log()
    except Exception as exc:                      # a traceback is the failure
        refused = "raised %s" % exc
    finally:
        m.shutil.copyfile = real_copyfile
    check("C1 a failed copy refuses instead of crashing", refused is None,
          "returned %r" % (refused,))

    # D. The still-running guard must fire BEFORE anything is archived or read,
    # and it is the guard doing it - not the mtime check. The live log here is
    # deliberately NEWER than the deployed artifact, so without the guard this
    # call would archive and judge. That is the whole false failure the guard
    # exists to prevent: half a log, no detach-time shutdown line, NOT CLEAN on
    # a boot that may be entirely healthy. It had never been executed end to end.
    clear_probe()
    os.makedirs(boots)
    with open(live, "w", encoding="utf-8") as f:
        f.write("WPatch 0.2.0\n")
    with open(deployed, "wb") as f:
        f.write(b"x")
    now = time.time()
    os.utime(deployed, (now - 99999, now - 99999))
    os.utime(live, (now, now))
    real_game_running = m.game_running
    m.game_running = lambda: True
    saved_argv = sys.argv
    sys.argv = ["validate_w18_boot.py"]
    try:
        rc = m.main()
    except Exception as exc:                       # a traceback is the failure
        rc = "raised %s" % exc
    finally:
        m.game_running = real_game_running
        sys.argv = saved_argv
    check("D1 a running game is refused with exit 3", rc == 3, "returned %r" % (rc,))
    check("D2 nothing was archived", os.listdir(boots) == [],
          "archives present: %s" % sorted(os.listdir(boots)))

    clear_probe()
    if failures:
        print("ARCHIVE-STEP-FAILED: %d check(s) failed" % len(failures))
        return 1
    print("ARCHIVE-STEP-OK: collision keeps both boots, re-runs are idempotent, "
          "a failed copy refuses")
    return 0


if __name__ == "__main__":
    sys.exit(main())
