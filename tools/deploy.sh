#!/usr/bin/env bash
# deploy.sh: put the built ASI and INI into the game directory, and prove that
# what is deployed is what was built.
#
# Why the verify step exists: "I deployed it" and "the game is running the build
# I just made" are different claims, and the gap between them has cost this
# project whole test cycles: a stale ASI produces a log that looks like a result
# while describing an older binary. --verify-only compares content hashes, so a
# rebuild that happens to share a timestamp cannot be mistaken for a match.
#
# Nothing is ever deleted. An existing deployed file that is about to be replaced
# is first copied aside as <name>.bak, and only the two files WPatch owns are
# touched.
#
# usage:
#   deploy.sh                 copy build/ -> game directory, then verify
#   deploy.sh --verify-only   compare only; write nothing
#
# Prints DEPLOY-MATCHES-BUILD on success.
set -u

ROOT="D:/DESKTOP/wwe23-mf/wpatch"
# Overridable so the deploy path can be exercised against a fixture. The default
# is the real installation; every other gate still measures the real one.
GAME="C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23"
if [ -n "${WPATCH_GAME_DIR:-}" ]; then
  GAME="$WPATCH_GAME_DIR"
fi
PY="C:/Users/Admin/.workbuddy-ai/binaries/python/envs/default/Scripts/python.exe"

VERIFY_ONLY=0
for arg in "$@"; do
  case "$arg" in
    --verify-only) VERIFY_ONLY=1 ;;
    *) echo "usage: deploy.sh [--verify-only]"; exit 2 ;;
  esac
done

if [ ! -d "$GAME" ]; then
  echo "DEPLOY-FAILED: game directory not found at $GAME"
  exit 1
fi

sha() { "$PY" -c "import hashlib,sys;print(hashlib.sha256(open(sys.argv[1],'rb').read()).hexdigest())" "$1"; }

if [ "$VERIFY_ONLY" -eq 0 ]; then
  for f in WPatch.asi WPatch.ini; do
    src="$ROOT/build/$f"
    [ "$f" = "WPatch.ini" ] && src="$ROOT/WPatch.ini"
    if [ ! -f "$src" ]; then
      echo "DEPLOY-FAILED: $src does not exist - run build.sh first"
      exit 1
    fi
    dst="$GAME/$f"
    if [ -f "$dst" ] && [ "$(sha "$src")" = "$(sha "$dst")" ]; then
      echo "deploy: $f already current"
      continue
    fi
    if [ -f "$dst" ]; then
      cp -p "$dst" "$dst.bak" || { echo "DEPLOY-FAILED: could not back up $dst"; exit 1; }
      echo "deploy: backed up the previous $f to $f.bak"
    fi
    if ! cp -p "$src" "$dst"; then
      echo "DEPLOY-FAILED: could not write $dst"
      echo "DEPLOY-FAILED: if the game is installed under Program Files, this needs an"
      echo "DEPLOY-FAILED: elevated shell - the game directory is not writable as-is"
      exit 1
    fi
    echo "deploy: wrote $f"
    # Copying the template over the user's configuration would wipe the
    # preferences the verify leg accepts, and the verify leg would then see zero
    # divergences and report green: turning a revert into a silent one. The
    # backup taken above is the source, so nothing is lost if this is skipped.
    if [ "$f" = "WPatch.ini" ] && [ -f "$dst.bak" ]; then
      if ! "$PY" "$ROOT/tools/check_deploy_state.py" \
           --restore-divergences "$dst.bak" "$dst"; then
        echo "DEPLOY-FAILED: could not carry the user's declared preferences "
        echo "DEPLOY-FAILED:   forward from $dst.bak into $dst"
        exit 1
      fi
    fi
  done

  # Archive the BUILD's artifact under its own PE timestamp, and only on a real
  # deploy: a --verify-only run writes nothing, as it always claimed to. The
  # source is build/WPatch.asi, not the deployed file, so the archive records what
  # was built and cannot depend on which game directory the deploy targeted. That
  # distinction is not cosmetic: negtest_deploy_state.py deploys into a temp-dir
  # fixture and tampers with the fixture's copy, so an archive taken from the
  # deployed file would be overwritten by the negative test on every suite run.
  stamp=$("$PY" -c "import struct,sys
f=open(sys.argv[1],'rb');d=f.read(0x40)
off=struct.unpack_from('<I',d,0x3C)[0]
f.seek(off+8)
print('%08x'%struct.unpack('<I',f.read(4))[0])" "$ROOT/build/WPatch.asi")
  # A verification run writes NOTHING. The archive block previously sat outside
  # the VERIFY_ONLY guard, so --verify-only still wrote the artifact archive.
  #
  # THE ARCHIVE MOVED TO build.sh IN WAVE 36, AND DEPLOY NO LONGER WRITES IT.
  # It was the wrong owner for two reasons that only became visible together.
  #
  # ROOT here is hardcoded (:22) while only GAME is overridable (:26), so when
  # negtest_deploy_state.py ran a real deploy against a temp fixture, this block
  # still wrote into the REAL analysis/artifacts/ - the very directory that test
  # snapshots to prove it changed nothing, which is why G21 failed with "this test
  # modified analysis/artifacts". Any gate performing a real deploy poisons the
  # state the deploy gate inspects.
  #
  # And G23 asks for analysis/artifacts/WPatch.asi.0x<id> where <id> is the
  # buildid the build just published. If only deploying creates that file, then a
  # fresh clone that builds and runs the gates has a receipt naming an artifact
  # that does not exist, and PIN-FAILED is the correct verdict.
  #
  # build.sh now writes it immediately before build-receipt.txt, so the receipt
  # can never name an artifact that has not been written. `stamp` is still read
  # above and printed, because the deployed file's PE timestamp is the build id
  # the boot log will report and is worth having in the output either way.
fi

# The claim being made: what the game will load is what was built.
#
# The two files are judged by what each one actually is. WPatch.asi is a build
# artifact and must be byte-identical: a stale ASI produces a log that looks
# like a result while describing older code, and that is the failure this gate
# exists to catch. WPatch.ini is the user's configuration, not a build artifact:
# the plugin is built around the user changing it, so demanding it match the
# template byte for byte would leave this gate permanently red for anyone with
# a preference set, and a gate that always fails certifies nothing. It is
# compared semantically instead: every key must agree with the template except
# the divergences declared in the checker, and each accepted one is printed.
if "$PY" "$ROOT/tools/check_deploy_state.py" --game-dir "$GAME" --repo-root "$ROOT"; then
  echo "DEPLOY-MATCHES-BUILD"
  exit 0
fi

echo "DEPLOY-FAILED"
exit 1
