@echo off
rem ============================================================================
rem Run a repo tool through the pinned Git-bash interpreter, from ANY shell.
rem
rem WHY THIS FILE EXISTS, AND WHY IT IS AT THE REPO ROOT
rem ------------------------------------------------------
rem Every CHECK in analysis/scratch/GATES-impl-w18.md was written as
rem
rem   MSYS_NO_PATHCONV=1 "C:/Program Files/Git/bin/bash.exe" tools/py.sh <tool>
rem
rem which is a Git-bash command: a leading environment assignment. gate-check
rem executes gates under cmd.exe, where a leading assignment is not a command, so
rem it could not run ANY check in that ledger. Every new gate came back
rem `exit=255; output=(no output)` on its first run, and because gate-check only
rem executes gates it holds no evidence for, the fifteen already-met gates were
rem never re-run, so the incompatibility stayed invisible until a brand-new gate
rem forced it into the open.
rem
rem The CHECK therefore has to name an interpreter explicitly, and the spelling of
rem that name is constrained from both sides:
rem
rem   * tools\py.cmd: a backslash is eaten by Git-bash before cmd.exe sees it,
rem                     because verify_ledger_checks.py runs each CHECK as
rem                     `subprocess.run([shell, "-lc", CHECK])`.
rem   * tools/py.cmd: cmd.exe does not accept a forward slash for command
rem                     lookup; it answers "not recognized as an internal or
rem                     external command". Measured, not assumed.
rem   * py.cmd: a bare name, resolved against the working directory, with
rem                     no separator for either shell to disagree about. This is
rem                     the only form that works from cmd.exe AND from bash -lc.
rem
rem Hence this file sits at the REPO ROOT rather than in tools/, so the CHECK can
rem be `cmd.exe /c py.cmd ...` and contain no path separator at all. Every CHECK
rem carries `CWD: ../..`, which is this directory.
rem
rem Precedent for the pattern: tools/validate_boot.cmd, which wraps the validator
rem for a human double-clicking it. This is the same idea for a gate runner.
rem
rem USAGE (from any shell)
rem   cmd.exe /c py.cmd tools/check_doc_artifacts.py
rem   cmd.exe /c py.cmd tools/py.sh -c "print(1)"        (inline python)
rem
rem Exit code is the tool's own, propagated unchanged. MSYS_NO_PATHCONV=1 is set
rem here rather than at the call site, which is the whole point: path mangling is
rem the interpreter's business, not every caller's.
rem ============================================================================
setlocal
rem This file IS the repo root, so cd to its own directory, not its parent.
cd /d "%~dp0"

set "BASH=C:\Program Files\Git\bin\bash.exe"
if not exist "%BASH%" (
  echo py.cmd: could not find Git bash at "%BASH%".
  echo The repo's tools are bash-driven and cannot run without it.
  exit /b 127
)

set "MSYS_NO_PATHCONV=1"
"%BASH%" tools/py.sh %*
exit /b %ERRORLEVEL%
