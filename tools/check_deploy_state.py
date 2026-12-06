#!/usr/bin/env python
"""Prove that what the game will load is what was built - without demanding
that the user never touch their own configuration.

Why this tool exists: tools/deploy.sh compared WPatch.ini to the repo template
byte for byte, and that made the deploy gate permanently red. The INI is not a
build artifact. It is the user's configuration file, and the plugin is built
around the user changing it - ini.cpp's own rule is that every default is
deliberately safe, so a missing or altered key must degrade rather than enable
anything. A gate that fails the moment the user sets a preference therefore
certifies nothing: it goes red for a good deploy and would hide a bad one.

So the two files are judged by what each one actually claims:

  WPatch.asi  the build artifact. Must be byte-identical. Any difference is a
              stale binary, which is the failure that produces a log that looks
              like a result while describing older code. This is the leg that
              matters and it stays strict.

  WPatch.ini   user configuration. Must agree with the template everywhere
              except the divergences declared in USER_DIVERGENCES below, each
              with its reason. An undeclared difference is a failure: it is
              either a typo or an unreviewed behaviour change, and both deserve
              to stop the deploy rather than ride along to a boot.

Every allowed divergence is printed, so a green run still shows what was
accepted instead of hiding it. Both sides' parsed key counts are printed and a
side that parses to zero is a failure, because an unread file would otherwise
diff clean and be certified.

--restore-divergences SRC DST rewrites DST in place, carrying the declared
divergence values from SRC. The deploy path uses it so that copying the template
over the user's configuration preserves the preferences this checker accepts -
without it, a plain deploy would wipe them and, now that the gate tolerates
those keys, do so silently. The values come from SRC, which on the deploy path
is the backup of the file that was just replaced, i.e. from the user's own file
as it stood a moment ago. Nothing here reads a value out of this script.

The accepted value is likewise read from the deployed file, not asserted here.
A literal in this file is a snapshot of the user's INI taken at some past
moment, and it goes stale the moment the user changes their mind - which is
exactly what happened: ClampBodyPartIndex was pinned to 0, the user set it to 1,
and the next deploy went red calling their own preference "a review". A gate that
must be hand-edited every time someone changes a preference is a gate that will
eventually be hand-edited wrongly, or not at all. What survives the loosening is
the check the literal was really for: a value that is not a value at all.
Diagnostics=11 still fails, because 11 is not in the declared domain.

The movie keys are additionally required to be armed. A deploy whose INI has
SkipIntroMovies=0 would pass a byte comparison against an older template and
then produce a boot that silently does not exercise the feature under test -
the same false-green this gate exists to prevent.

usage: check_deploy_state.py [--game-dir DIR] [--repo-root DIR]
prints: DEPLOY-STATE-OK, or DEPLOY-FAILED with the reason.
"""
import hashlib
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = r"C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23"

# Keys the user owns. Each entry is (accepted values, why) - the accepted set
# is a DOMAIN, not the value the user happens to have today.
#
# The split is deliberate and it is the whole point: the KEY SET is declared,
# because adding a key is a deliberate act and this is the review record of
# which keys the user is entitled to move; the VALUE is not declared, because it
# belongs to the user and changes whenever they change their mind. Nothing in
# this file has to be edited when a preference is flipped.
#
# The domain is not decoration either. It is what still fails when the value is
# not a value: a typo like Diagnostics=11 is not "some user value the gate
# learned to live with", it is a typo, and a gate that accepts it is a gate that
# has stopped reading.
USER_DIVERGENCES = {
    # LOAD-BEARING, NOT A PREFERENCE - and the reason below is the whole reason
    # this key is in the file at all. main.cpp:328 gates the ENTIRE engine-level
    # capture behind it: wp_patch_gfx_install is not called when it is 0, so
    # there is no device patch, no CreateRootSignature hook, no PSO rows and no
    # root-signature layouts. Phase 6 cannot start without a boot that captures
    # them. It is 1 in the deployed INI and the template ships 0, which is correct
    # for a shipped default and wrong for a capture boot - which is what
    # REQUIRED_ARMED below now enforces, so a deploy cannot quietly revert it and
    # hand the user a boot whose census reads SUSPENDED with zero rows.
    "Diagnostics": (
        ("0", "1"),
        "REQUIRED for the engine-level capture, which is gated behind it at "
        "main.cpp:328. With 0 the census is never installed and Boot 1 produces "
        "no AO/SSS entry-point names or root signatures.",
    ),
    "ClampBodyPartIndex": (
        ("0", "1"),
        "user preference: body-part index clamping. The user owns which way this "
        "goes and has changed it; the gate follows the file.",
    ),
    # NOT a user preference -- a deliberately armed diagnostic, declared here
    # so the mechanism and the review record have one home. The template ships
    # 0 because the repo removed key W15-07 for the same reason: a dump
    # switch no user can evaluate should not ship on. It is 1 in the game
    # directory only for the one boot that captures the Big Show roster record
    # through the game's own Oodle call, and it is removed in the same wave
    # that consumes that capture. Removal condition: the roster record is in
    # hand, i.e. validate_w18_boot.py has read a D1_OODLE capture.
    "DumpDecodedOodle": (
        ("0", "1"),
        "deliberately armed diagnostic for the Big Show roster capture, with a "
        "stated removal condition; ships 0 and must not outlive that capture.",
    ),
}

# Keys the boot under validation cannot do its job without. There are two
# unrelated reasons a key lands here and the list does not distinguish them, which
# is why each entry carries its own note: the movie keys exist so the movie
# feature is exercised at all, and Diagnostics exists because the engine-level
# capture hangs off it. The old one-line comment named only the movie feature,
# which described half the set.
REQUIRED_ARMED = {
    "SkipIntroMovies": "1",
    "IntroWindowSeconds": None,  # any positive value
    # NOT a user preference. The engine-level capture hangs entirely off this
    # key, so a deployed 0 means the next boot cannot produce the data Phase 6 is
    # waiting on - and it would not fail loudly: the shutdown summary reads
    # SUSPENDED with zero rows, which is what a healthy-but-quiet session looks
    # like. Failing the deploy here is the only place this can be caught without
    # spending the user's boot. src/main.cpp logs the same fact at startup.
    "Diagnostics": "1",
}


def sha256(path):
    with open(path, "rb") as fh:
        return hashlib.sha256(fh.read()).hexdigest()


def read_live_keys(path):
    """Return {key: value} for uncommented assignments. Comments, blanks and
    [section] headers are ignored, so a key that the template ships commented
    out is simply absent rather than a spurious difference."""
    out = {}
    if not os.path.exists(path):
        return None
    with open(path, encoding="utf-8", errors="replace") as fh:
        for raw in fh:
            line = raw.strip()
            if not line or line.startswith(";") or line.startswith("#"):
                continue
            if line.startswith("["):
                continue
            if "=" not in line:
                continue
            key, value = line.split("=", 1)
            key = key.strip()
            if key:
                out[key] = value.strip()
    return out


def restore_divergences(source, target):
    """Copy the declared-divergence values from `source` into `target`.

    Called by the deploy path after the template has been written over the user's
    file, so that a plain deploy does not silently wipe preferences the gate
    accepts. Only keys named in USER_DIVERGENCES are touched; every other line
    of the target is left exactly as the template wrote it. Returns the keys
    restored, for the caller to print.

    The VALUE is read from `source` and nowhere else - on the deploy path that
    file is the .bak of the INI this call is about to replace, so it is the
    user's own setting as of a moment ago. This leg has never asserted a value
    and must not start: a hand-typed expectation here is a second place for the
    user's preference to be contradicted from, and the first one has already had
    to be corrected by hand once.
    """
    src = read_live_keys(source)
    dst = read_live_keys(target)
    if src is None or dst is None:
        print("DIVERGENCE-RESTORE-FAILED: %s or %s does not exist"
              % (source, target))
        return None
    moved = {}
    for key in USER_DIVERGENCES:
        if key in src:
            moved[key] = src[key]

    with open(target, encoding="utf-8", newline="") as fh:
        lines = fh.read().split("\n")
    out = []
    seen = set()
    for line in lines:
        stripped = line.strip()
        if stripped and not stripped.startswith(";") and "=" in stripped:
            key = stripped.split("=", 1)[0].strip()
            if key in moved:
                out.append("%s=%s" % (key, moved[key]))
                seen.add(key)
                continue
        out.append(line)
    missing = [k for k in moved if k not in seen]
    for key in missing:
        # The template did not carry the key as a live line; add it so the user's
        # setting survives rather than being dropped with the overwrite.
        out.append("%s=%s" % (key, moved[key]))
    with open(target, "w", encoding="utf-8", newline="") as fh:
        fh.write("\n".join(out))
    return moved


def main(argv):
    game = GAME
    repo = ROOT
    args = list(argv[1:])
    restore_from = restore_to = None
    while args:
        flag = args.pop(0)
        if flag == "--game-dir" and args:
            game = args.pop(0)
        elif flag == "--repo-root" and args:
            repo = args.pop(0)
        elif flag == "--restore-divergences" and len(args) >= 2:
            restore_from = args.pop(0)
            restore_to = args.pop(0)
        else:
            print("UNAVAILABLE: unknown argument %r" % flag)
            return 2

    if restore_from:
        moved = restore_divergences(restore_from, restore_to)
        if moved is None:
            return 1
        for key in sorted(moved):
            print("deploy: carried forward %s=%s from the previous deployed INI"
                  % (key, moved[key]))
        print("DIVERGENCES-RESTORED")
        return 0

    problems = []
    binary_verdict = "deploy: WPatch.asi NOT VERIFIED (see the failure below)"

    # --- the binary: strict, byte for byte ---
    built_asi = os.path.join(repo, "build", "WPatch.asi")
    game_asi = os.path.join(game, "WPatch.asi")
    for path in (built_asi, game_asi):
        if not os.path.exists(path):
            problems.append("%s does not exist" % path)
    if not problems:
        a, b = sha256(built_asi), sha256(game_asi)
        if a != b:
            problems.append(
                "WPatch.asi is not the built binary: build %s, deployed %s "
                "(a boot would run the older code)" % (a[:16], b[:16])
            )
        else:
            binary_verdict = "deploy: WPatch.asi matches the build (%s)" % a[:16]

    # --- the INI: agree everywhere except declared divergences ---
    built_ini = os.path.join(repo, "WPatch.ini")
    game_ini = os.path.join(game, "WPatch.ini")
    for path in (built_ini, game_ini):
        if not os.path.exists(path):
            problems.append("%s does not exist" % path)
    if not problems:
        tpl = read_live_keys(built_ini)
        dep = read_live_keys(game_ini)
        # An empty parse diffs clean against anything, so a file that was never
        # really read would otherwise be reported as a perfect match. Both counts
        # are printed so the reader can see the comparison actually had input.
        print("deploy: WPatch.ini parsed %d live key(s) from the template, "
              "%d from the deployed file" % (len(tpl), len(dep)))
        if not tpl:
            problems.append("WPatch.ini: the template parsed to 0 live keys - "
                            "refusing to certify a file that was not read")
        if not dep:
            problems.append("WPatch.ini: the deployed file parsed to 0 live keys "
                            "- refusing to certify a file that was not read")
        if not tpl or not dep:
            tpl, dep = (tpl or {}), (dep or {})
        differing = sorted(k for k in set(tpl) | set(dep) if tpl.get(k) != dep.get(k))
        # The value is the deployed file's own, read just above. What is checked
        # against the declaration is the KEY (is this divergence declared at all?)
        # and the SHAPE of the value (is it one this key can actually take?), never
        # a remembered number. That is the whole difference between a gate that
        # follows the user and one that has to be re-told their preferences.
        for key in differing:
            domain, reason = USER_DIVERGENCES.get(key, (None, None))
            if domain is None:
                problems.append(
                    "WPatch.ini: undeclared divergence in %r (template=%r deployed=%r) "
                    "- declare it in USER_DIVERGENCES or restore it"
                    % (key, tpl.get(key), dep.get(key))
                )
            elif dep.get(key) not in domain:
                problems.append(
                    "WPatch.ini: %r is a declared divergence and its value is the "
                    "user's to choose, but %r is not one of %s - that is a typo, "
                    "not a preference"
                    % (key, dep.get(key), "/".join(domain))
                )
            else:
                print("deploy: WPatch.ini divergence accepted - %s=%s (the user's own "
                      "setting; %s)" % (key, dep.get(key), reason))
        if not differing:
            print("deploy: WPatch.ini matches the template")

        for key, want in REQUIRED_ARMED.items():
            if key not in dep:
                problems.append("WPatch.ini: %s is not set - the boot under "
                                "validation would not exercise the feature" % key)
            elif want is not None and dep[key] != want:
                problems.append("WPatch.ini: %s=%s, expected %s"
                                % (key, dep[key], want))
            elif want is None:
                try:
                    if int(dep[key]) <= 0:
                        problems.append("WPatch.ini: %s=%s is not positive"
                                        % (key, dep[key]))
                except ValueError:
                    problems.append("WPatch.ini: %s=%r is not a number"
                                    % (key, dep[key]))
        if not any("not set" in p or "expected" in p or "not positive" in p
                   or "not a number" in p for p in problems):
            print("deploy: movie keys armed (%s)"
                  % ", ".join("%s=%s" % (k, dep[k]) for k in sorted(REQUIRED_ARMED)))

    # The binary verdict is printed after the INI detail, so that any window onto
    # the tail of this output still contains the line that actually matters. A
    # reader (or a gate) must not depend on how many divergences happen to exist
    # today to find out whether the deployed binary is the built one.
    print(binary_verdict)

    if problems:
        for p in problems:
            print("DEPLOY-FAILED: %s" % p)
        print("DEPLOY-FAILED")
        return 1

    print("DEPLOY-STATE-OK")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
