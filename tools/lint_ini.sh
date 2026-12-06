#!/usr/bin/env bash
# lint_ini.sh: the shipped WPatch.ini must satisfy the mod INI design rules.
#
# The rules exist because the shipped INI is the only documentation most users
# read: one primary section, PascalCase keys, a comment above every key, no inline
# comments, no implementation vocabulary, no empty values. Every one of them was
# earned by a support thread where a user could not tell what a key did.
#
# The linter lives in the mod-ini-design skill. If it is not installed this fails
# rather than skipping, because a gate that quietly passes when its checker is
# missing is not a gate.
#
# Prints INI-LINT-OK and exits 0, or relays the linter's findings and exits 1.
set -u

ROOT="D:/DESKTOP/wwe23-mf/wpatch"
INI="$ROOT/WPatch.ini"
PY="C:/Users/Admin/.workbuddy-ai/binaries/python/envs/default/Scripts/python.exe"
LINT="C:/Users/Admin/.workbuddy-ai/skills/mod-ini-design/scripts/lint_mod_ini.py"

if [ ! -f "$INI" ]; then
  echo "INI-LINT-FAILED: $INI does not exist"
  exit 1
fi

if [ ! -f "$LINT" ]; then
  echo "INI-LINT-FAILED: the mod-ini-design linter is not installed at $LINT"
  echo "INI-LINT-FAILED: install the mod-ini-design skill, or fix this path"
  exit 1
fi

out=$("$PY" "$LINT" "$INI" --primary WPatch 2>&1)
rc=$?
if [ "$rc" -ne 0 ]; then
  echo "$out"
  echo "INI-LINT-FAILED"
  exit 1
fi

echo "$out"
echo "INI-LINT-OK"
exit 0
