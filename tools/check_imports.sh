#!/usr/bin/env bash
# check_imports.sh: the linked ASI must import KERNEL32 and USER32 only.
#
# Why this is a gate and not a note: a new DLL dependency is a decision. It
# decides whether the plugin loads at all on a machine without some
# redistributable, and it decides whether the plugin can fail in a way the user
# cannot diagnose. Adding one should require someone to say so out loud, which is
# what failing the build here accomplishes. build.sh enforces the same rule; this
# exists so the rule can be checked against an already-built artifact.
#
# Prints IMPORTS-OK and exits 0, or names the offender and exits 1.
set -u

ROOT="D:/DESKTOP/wwe23-mf/wpatch"
ASI="$ROOT/build/WPatch.asi"
READOBJ="C:/Program Files/LLVM/bin/llvm-readobj.exe"
ALLOWED="kernel32.dll user32.dll"

if [ ! -f "$ASI" ]; then
  echo "IMPORTS-FAILED: $ASI does not exist - run build.sh first"
  exit 1
fi

# `Name:` appears once per imported module; symbols use `Symbol:`, so this does
# not pick up individual functions.
mods=$("$READOBJ" --coff-imports "$ASI" 2>/dev/null \
       | sed -nE 's/^[[:space:]]*Name:[[:space:]]*//p' \
       | tr 'A-Z' 'a-z' | sort -u)

if [ -z "$mods" ]; then
  echo "IMPORTS-FAILED: no imports found in $ASI - the parse or the link is wrong"
  exit 1
fi

bad=0
while IFS= read -r mod; do
  [ -z "$mod" ] && continue
  allowed=0
  for ok in $ALLOWED; do
    [ "$mod" = "$ok" ] && allowed=1
  done
  if [ "$allowed" -eq 0 ]; then
    echo "IMPORTS-FAILED: unexpected dependency '$mod'"
    bad=1
  fi
done <<< "$mods"

if [ "$bad" -ne 0 ]; then
  echo "IMPORTS-FAILED: allowed set is: $ALLOWED"
  exit 1
fi

n=$(printf '%s\n' "$mods" | grep -c .)
syms=$("$READOBJ" --coff-imports "$ASI" 2>/dev/null | grep -c 'Symbol:' || true)
echo "IMPORTS-OK: $n module(s) [$ALLOWED], $syms imported symbol(s)"
printf '%s\n' "$mods" | sed 's/^/  /'
exit 0
