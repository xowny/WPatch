#!/usr/bin/env python
"""check_artifact_pin.py - the validator's artifact pin names the CURRENT build.

WHY THIS EXISTS
---------------
tools/validate_w18_boot.py holds `ARTIFACT = analysis/artifacts/WPatch.asi.0x<id>`,
a literal that decides which build a boot's `self:` id is compared against. The
script's docstring calls it "a one-line update here" on every build bump - and the
bump that added the report assertions did not carry it out. The pin was left
naming 0xc59ee61f while the build was 0x352f06ad, so a perfectly healthy boot of
the wave-18 build would have failed criterion (i) on IDENTITY, reported as a build
mismatch, pointing the hunt at the wrong artifact. The user would have spent a
launch on it.

For about a day that mistake was caught by accident, and then the accident was
removed. W3's rehearsal originally compared the pin against an unstamped fixture,
so a stale pin turned W3 red - that is how the original blocker surfaced. Making
the rehearsal stamp its synthetic fixture from the pin (one source, no second
literal to forget) was the right fix and it removed the last thing exercising the
pin: W3 now agrees with the pin by construction, G19 passes `--artifact
build/WPatch.asi` and so bypasses it, and G7/G8/G14/G17 pin an archived boot to
that boot's own historical artifact, which is correct and unrelated. Only V1 - a
real boot, launched by the user - still reads the pin.

So the accidental coverage is gone and the pin needs a gate that re-runs on every
build bump, which is precisely what would have caught the original blocker.

WHAT IT CHECKS
--------------
The pin is read from the validator module itself rather than parsed out of the
source, so this cannot drift from the constant it audits. Three things, all
reported:

  1. the pinned path exists - a pin naming a file that was never archived fails on
     the file, not later on a confusing criterion (i);
  2. its PE timestamp equals build/WPatch.asi's, i.e. it names the current build;
  3. build/WPatch.asi exists at all, since (2) is meaningless without it.

Reading the PE timestamp rather than the filename: the archive is NAMED for the
build id, but the stamp is what the validator and analyze_boot.py actually
compare against, so the stamp is the fact that has to be right.

usage: bash tools/py.sh tools/check_artifact_pin.py
"""
import importlib
import importlib.util
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VALIDATOR = os.path.join(ROOT, "tools", "validate_w18_boot.py")
BUILD = os.path.join(ROOT, "build", "WPatch.asi")


def _drop_stale_bytecode():
    """CPython's freshness test is (mtime, size). Repointing ARTIFACT is a
    same-length edit by construction - `0x` plus eight hex digits either way - so a
    cached .pyc from a previous pin can still look fresh and the gate would audit
    the PREVIOUS build id while the source on disk is correct. That is the exact
    failure this gate exists to catch, arriving through the gate itself, so the
    cache is dropped before the module is loaded. Found by the teeth run: a fault
    injection repointed the pin twice in a row, the second time by the same number
    of bytes, and the gate reported the first pin."""
    cache = os.path.join(ROOT, "tools", "__pycache__")
    try:
        for name in os.listdir(cache):
            if name.startswith("validate_w18_boot.") and name.endswith(".pyc"):
                os.remove(os.path.join(cache, name))
    except OSError:
        pass                      # no cache yet, or not writable: not this gate's problem
    importlib.invalidate_caches()


def main():
    _drop_stale_bytecode()
    spec = importlib.util.spec_from_file_location("_wp_validate", VALIDATOR)
    if spec is None or spec.loader is None:
        print("PIN-FAILED: could not load %s" % VALIDATOR)
        return 1
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)

    pinned = mod.ARTIFACT
    if not os.path.isfile(BUILD):
        print("PIN-FAILED: no build to compare against: %s" % BUILD)
        print("  build/WPatch.asi is written by build.sh, which runs as G1 - this gate "
              "must run after it")
        return 1
    if not os.path.isfile(pinned):
        print("PIN-FAILED: the pinned artifact does not exist: %s" % pinned)
        print("  ARTIFACT in tools/validate_w18_boot.py names a file that was never "
              "archived. A boot would be judged against nothing.")
        return 1

    want, got = mod.pe_stamp(BUILD), mod.pe_stamp(pinned)
    if want != got:
        print("PIN-FAILED: the validator's artifact pin does not name the current build.")
        print("  pinned    : %s  (PE stamp 0x%08x)" % (os.path.basename(pinned), got))
        print("  build/    : %s  (PE stamp 0x%08x)" % (os.path.basename(BUILD), want))
        print("  a boot of the current build would fail criterion (i) on identity, not "
              "behaviour, and be reported as a build mismatch.")
        print("  FIX: repoint ARTIFACT in tools/validate_w18_boot.py at the build above. "
              "It is a one-line update on every build bump.")
        return 1

    print("PIN-MATCHES-BUILD: the validator judges boots against build/WPatch.asi "
          "(0x%08x, %s)" % (want, os.path.basename(pinned)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
