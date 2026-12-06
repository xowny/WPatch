#!/usr/bin/env bash
# ini_contract_check.sh: the shipped WPatch.ini must agree with the contract the
# sources declare.
#
# WHAT IS COMPARED
#
# Two sources, both read as TEXT, and the union of them is what WPatch.ini must
# ship exactly:
#
#   1. the block between `--- BEGIN SHIPPED INI CONTRACT ---` and
#      `--- END SHIPPED INI CONTRACT ---` in src/selftest.cpp: the keys that are
#      not game-side patch keys, plus the keys marked EXEMPT-ABSENT;
#   2. the WP_GAME_PATCH_KEYS table in src/patchkeys.h: the game-side keys,
#      each with the value the shipped file is supposed to carry, taken from the
#      row itself so that value has exactly one declaration. The NUMBER of those
#      rows is counted below from the table, not written down here; see WHY NO
#      COUNT IS HAND-TYPED.
#
# Why this exists: the selftest asserts that parsing the shipped text produces the
# shipped values. If the INI is edited without updating the contract, that
# assertion silently becomes a test of a file that is no longer shipped, and the
# suite keeps passing while the real file drifts. This compares the two.
#
# WHY THE GAME-SIDE KEYS ARE NOT ALSO WRITTEN IN THE BLOCK
#
# They were, until 2026-09-14 - nineteen key=value lines in selftest.cpp mirroring
# the file by hand, beside the same names spelled out in four other places
# in the code. A list that exists in five places is a list that drifts in one of
# them, and a hand-typed count has already cost this project a boot: main.cpp's
# array bound of 11 outlived the key it counted, and the spare iteration killed
# DllMain while the game ran on unpatched (2026-09-13). So the game-side keys
# live in the table and only there. Adding or removing a key is one row in one
# file.
#
# WHY NO COUNT IS HAND-TYPED
#
# This paragraph used to say "twelve", which was already wrong when it was
# written and is wronger now: and a comment that is wrong about a number is
# exactly the defect the paragraph above is about, committed in the one file
# that argues against it. So the count is not written down anywhere in this
# script: `table_rows` below counts the rows it actually read, `table_parsed`
# counts the ones it could parse, and the two are compared so a row whose shape
# drifted cannot quietly shrink the set under test. That comparison is the count
# check. A literal here would be a second, worse one.
#
# WHY AN EXEMPTION LIST INSTEAD OF DELETING THE LINES
#
# Three keys are deliberately COMMENTED OUT of the shipped WPatch.ini because the
# feature behind them does not work yet: SkipIntroMovies, IntroWindowSeconds and
# SkipMovieNames. There were two tempting fixes and both are wrong:
#
#   * Delete the three lines from the contract block. The gate then passes and the
#     sources no longer mention the keys at all: so the next reader sees a
#     contract that says these keys do not exist, and the record that a feature is
#     half-built and waiting is gone. The file would be claiming something untrue
#     in the other direction, which is the silence this mechanism exists to stop.
#   * Re-enable the three keys in WPatch.ini. That ships a feature the author has
#     measured as not working, which is worse than silence.
#
# So the keys stay visible, marked EXEMPT-ABSENT in the contract block, and the
# exemption is asserted three ways:
#
#   * every key in the EXEMPT list below is marked EXEMPT-ABSENT in the block;
#   * every EXEMPT-ABSENT marker in the block is named in the EXEMPT list;
#   * no exempted key appears as a LIVE key in WPatch.ini.
#
# Those three together are what stops the exemption rotting into "we quietly
# stopped checking these". A marker with no list entry fails; a list entry with no
# marker fails; an exempted key switched back on in the INI fails. Exempting or
# un-exempting a key therefore takes an edit in two files, which is the point.
#
# Each list entry carries a reason. A reason cannot be checked mechanically; it is
# there so the next reader knows why the key is absent without reconstructing it
# from a boot log.
#
# WAVE 22 (2026-09-27): the one divergence that was not an exemption is GONE.
# BackgroundCakMount shipped as 1 and was inert: patch B1 was withdrawn on
# 2026-09-13 after its mount deferral crashed a boot, and on 2026-09-27 the key,
# the marker, the installer that only logged a withdrawal line, and the status row
# behind it were removed outright (src/patches/boot.cpp carries the tombstone).
# The section below that held the INI prose and boot.cpp to the same claim is
# gone with them, and nothing here mentions the key any more. The mounts run
# synchronously on the boot thread, which is the original game behaviour, so the
# boot line's "N applied" no longer has to exclude work that was never going to
# happen. A future B1 starts from a note in boot.cpp, not from a key.
set -u
ROOT="D:/DESKTOP/wwe23-mf/wpatch"
SELFTEST="$ROOT/src/selftest.cpp"
KEYTABLE="$ROOT/src/patchkeys.h"
INI="$ROOT/WPatch.ini"

# ------------------------------------------------------------------ exemptions
# Keys deliberately ABSENT from the shipped WPatch.ini: "Key|one-line reason".
EXEMPT=(
)
# 2026-09-15 (wave-18): the list is EMPTY. SkipIntroMovies, IntroWindowSeconds
# and SkipMovieNames were exempt from 2026-09-14 while the feature shipped
# off (B6's NULL-skip was going to crash the game, which it then did on the
# 09:35 boot); wave-18 reverted the skip to the budget-force fast-forward
# (src/hooks.cpp header tells the story) and the three keys ship live again.
# The mechanism stays armed: a key whose feature breaks again goes back to
# EXEMPT-ABSENT in src/selftest.cpp's contract block AND here, in the same
# edit: the two-edit tripwire is the point.

fail=0

# True when the key is NOT present as a live key in the key=value list on stdin.
# Exemption assertion 3 is the one that fails silently if the match is loosened -
# an exemption that matches nothing looks exactly like an exemption being honoured
# - so the matcher is driven by a control below as well as by the real file.
absent_from_shipped() {
  ! grep -qE "^$1="
}

# ------------------------------------------------------- contract block, sources
block=$(sed -n '/BEGIN SHIPPED INI CONTRACT/,/END SHIPPED INI CONTRACT/p' "$SELFTEST" \
        | sed -E 's@^//[[:space:]]*@@' || true)

# Keys the block declares as shipped. A key named in prose does not match: the
# pattern needs the whole first token, so "The value=..." and "EXEMPT-ABSENT Key=1"
# are both left alone.
block_keys=$(printf '%s\n' "$block" | grep -E '^[A-Za-z][A-Za-z0-9]*=' | sort || true)

# Keys the block declares as deliberately absent: `EXEMPT-ABSENT Key=Value`.
block_exempt=$(printf '%s\n' "$block" \
               | sed -nE 's/^EXEMPT-ABSENT[[:space:]]+([A-Za-z][A-Za-z0-9]*)=.*$/\1/p' \
               | sort || true)

# ------------------------------------------------------- game-side key table
# One row per key, shape:  X(field, "IniKey", WP_PK_KIND, "shipped", installer)
table_keys=$(sed -nE 's/^[[:space:]]*X\([a-z0-9_]+,[[:space:]]*"([A-Za-z][A-Za-z0-9]*)",[[:space:]]*WP_PK_[A-Z]+,[[:space:]]*"([^"]*)",.*/\1=\2/p' \
             "$KEYTABLE" | sort || true)
table_rows=$(grep -cE '^[[:space:]]*X\(' "$KEYTABLE" || true)
table_parsed=$(printf '%s\n' "$table_keys" | grep -c . || true)

# ------------------------------------------------------------- shipped file
shipped=$(grep -E '^[[:space:]]*[A-Za-z][A-Za-z0-9]*=' "$INI" \
          | sed -E 's/^[[:space:]]+//; s/[[:space:]]+$//' \
          | sort || true)

# ------------------------------------------------------------ sanity of inputs
if [ -z "$block_keys" ] && [ -z "$table_keys" ]; then
  echo "FAIL: no contract found in src/selftest.cpp or src/patchkeys.h"
  exit 1
fi
if [ -z "$shipped" ]; then
  echo "FAIL: no key=value lines found in WPatch.ini"
  exit 1
fi
# A row this script cannot read would silently shrink the set it checks, so the
# count it read is compared against the count of rows actually in the table.
if [ "$table_rows" -ne "$table_parsed" ]; then
  echo "FAIL: src/patchkeys.h has $table_rows table row(s) but only $table_parsed could"
  echo "      be read. A row whose shape drifted is a key this check would stop"
  echo "      covering. Keep the shape:"
  echo "        X(field, \"IniKey\", WP_PK_KIND, \"shipped\", installer)"
  exit 1
fi
if [ "$table_parsed" -eq 0 ]; then
  echo "FAIL: the game-side key table in src/patchkeys.h parsed to zero keys"
  exit 1
fi

# ------------------------------------- the exemption matcher, and its control
# Proves the matcher can fail before anything relies on it: if it could not
# notice an exempted key sitting in the shipped file, assertion 3 below would pass
# for every input and the exemptions would be decoration.
if absent_from_shipped SkipIntroMovies <<< "Enabled=1
Diagnostics=0"; then
  :
else
  echo "FAIL: the exemption control is broken - the shipped-key matcher reports a"
  echo "      key as shipped when it is not there"
  exit 1
fi
if absent_from_shipped SkipIntroMovies <<< "Enabled=1
SkipIntroMovies=5"; then
  echo "FAIL: the exemption control is broken - the shipped-key matcher cannot see"
  echo "      an exempted key that IS in the shipped file, so no exemption is"
  echo "      actually being checked"
  exit 1
fi

# --------------------------------------------------- exemptions, both directions
for entry in "${EXEMPT[@]}"; do
  key=${entry%%|*}
  reason=${entry#*|}
  if [ -z "$reason" ]; then
    echo "FAIL: the exemption for '$key' carries no reason"
    fail=1
  fi
  if ! printf '%s\n' "$block_exempt" | grep -qx "$key"; then
    echo "FAIL: '$key' is exempted here but is not marked EXEMPT-ABSENT in the"
    echo "      contract block in src/selftest.cpp - mark it there, or drop the"
    echo "      exemption here"
    fail=1
  fi
  if ! absent_from_shipped "$key" <<< "$shipped"; then
    echo "FAIL: '$key' is exempted as absent from the shipped INI, but WPatch.ini"
    echo "      carries it as a live key: $(printf '%s\n' "$shipped" | grep -E "^$key=")"
    fail=1
  fi
  if printf '%s\n' "$block_keys" | grep -qE "^$key="; then
    echo "FAIL: '$key' is exempted here but the contract block also declares it as"
    echo "      shipped - one of the two is wrong"
    fail=1
  fi
done

# The other direction: a marker no one listed. Without this a key could be
# marked exempt in the block and checked by nothing, which is the silence the
# mechanism exists to prevent.
while IFS= read -r key; do
  [ -z "$key" ] && continue
  listed=0
  for entry in "${EXEMPT[@]}"; do
    [ "${entry%%|*}" = "$key" ] && listed=1
  done
  if [ "$listed" -eq 0 ]; then
    echo "FAIL: the contract block marks '$key' EXEMPT-ABSENT but the EXEMPT list in"
    echo "      this script does not name it - add it there with a reason, or remove"
    echo "      the marker"
    fail=1
  fi
done <<< "$block_exempt"

# ------------------------------------------------------------- the comparison
expected=$(printf '%s\n%s\n' "$block_keys" "$table_keys" | grep -v '^$' | sort || true)

if [ "$expected" = "$shipped" ] && [ "$fail" -eq 0 ]; then
  n=$(printf '%s\n' "$expected" | grep -c . || true)
  e=$(printf '%s\n' "$block_exempt" | grep -c . || true)
  echo "INI-CONTRACT-OK ($n keys agree between WPatch.ini and the contract the"
  echo "  sources declare - the block in src/selftest.cpp plus the game-side table"
  echo "  in src/patchkeys.h; $e key(s) declared intentionally absent)"
  exit 0
fi

echo "--- declared shipped, from the contract block in src/selftest.cpp ---"
printf '%s\n' "$block_keys"
echo "--- declared shipped, from the game-side key table in src/patchkeys.h ---"
printf '%s\n' "$table_keys"
echo "--- declared intentionally absent (exempt) ---"
printf '%s\n' "$block_exempt"
echo "--- shipped WPatch.ini ---"
printf '%s\n' "$shipped"
echo "--- differences (declared vs shipped) ---"
diff <(printf '%s\n' "$expected") <(printf '%s\n' "$shipped") || true
exit 1
