#!/usr/bin/env bash
# Run a Python tool with the interpreter the gates are verified against.
#
# WHY THIS EXISTS
# ---------------
# Two of these tools need `pefile`, which is installed ONLY in this venv:
#   tools/verify_sites.py   (G3)
#   tools/check_loadable.py (G12)
# The other interpreters on this machine cannot import it. Measured 2026-09-12:
#   <venv>/Scripts/python.exe            -> pefile 2024.8.26
#   python (managed 3.13.14, first on PATH) -> ModuleNotFoundError: No module named 'pefile'
#   C:/Python314/python.exe                 -> ModuleNotFoundError: No module named 'pefile'
#
# So a CHECK written as `python tools/verify_sites.py` does not fail because the
# artifact is wrong: it fails because the wrong interpreter was picked up. The
# diagnostic names a missing module, which reads as an environment problem, and
# the gate goes red on a build that is fine. That is a false failure, and a false
# failure costs a boot spent chasing a defect that is not there.
#
# Naming the interpreter in ONE place also means it cannot drift: eight CHECKs
# each spelling an absolute path are eight chances to diverge, and the divergence
# would be invisible until the day one of them ran.
#
# The path is absolute and machine-specific on purpose. unlazy's approval identity
# already includes the resolved PATH and shell, and build.sh already pins ROOT,
# CLANG and LLD the same way: a portable-but-ambiguous `python` is the thing that
# caused this.
#
# usage: bash tools/py.sh tools/verify_sites.py [args...]
set -u

PY="C:/Users/Admin/.workbuddy-ai/binaries/python/envs/default/Scripts/python.exe"

if [ ! -x "$PY" ]; then
  echo "py.sh: the pinned interpreter is missing: $PY" >&2
  echo "py.sh: the gates cannot be run against an unknown interpreter; fix the path" >&2
  exit 127
fi

if [ "$#" -eq 0 ]; then
  echo "py.sh: no script given" >&2
  exit 2
fi

exec "$PY" "$@"
