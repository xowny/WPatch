@echo off
rem ============================================================================
rem Validate the wave-18 boot. Double-click this from Explorer.
rem
rem WHY THIS FILE EXISTS
rem --------------------
rem The validator itself is tools/validate_w18_boot.py, but reaching it by hand
rem means assembling a pinned-interpreter Git-bash one-liner:
rem
rem   MSYS_NO_PATHCONV=1 "C:/Program Files/Git/bin/bash.exe" tools/py.sh tools/validate_w18_boot.py
rem
rem That is my own tooling detail leaking onto the person who has to run the
rem check, and it is a plausible reason a pending gate never gets run at all.
rem This wrapper is the whole user-facing contract: boot the game, then run this.
rem
rem WHAT IT DOES
rem -------------
rem 1. runs the validator, which ARCHIVES the live log into analysis/boots/
rem    BEFORE reading it, and refuses any log older than the deployed ASI so a
rem    stale log can never pass as a wave-18 result;
rem 2. spells out what the exit code means, because "exit 2" on its own tells
rem    the reader nothing;
rem 3. pauses, so the verdict is still on screen when a double-clicked window
rem    would otherwise vanish.
rem
rem EXIT CODES (from the validator, not invented here)
rem   0  all six V1 criteria passed. That is a LOG result: the log records
rem      frames forced, not whether the picture changed, so a visually broken
rem      fast-forward can pass it. The screen still needs a human witness.
rem   1  the boot was archived and judged, and at least one criterion FAILED -
rem      the failing criterion names itself above; do not iterate blind
rem   2  no wave-18 boot yet: the game has not been launched since the deploy
rem   3  the game is STILL RUNNING, so its log is still being written - close it
rem      and run this again. Judging a log mid-write would report a failure
rem      that is not one: the detach-time shutdown line has not been written yet.
rem ============================================================================
setlocal
cd /d "%~dp0.."

set "BASH=C:\Program Files\Git\bin\bash.exe"
if not exist "%BASH%" (
  echo Could not find Git bash at:
  echo   %BASH%
  echo The validator cannot run without it. Nothing has been changed.
  echo.
  pause
  exit /b 2
)

echo Validating the wave-18 boot - the log is archived before it is read.
echo.
"%BASH%" tools/py.sh tools/validate_w18_boot.py
set RC=%ERRORLEVEL%

echo.
if "%RC%"=="0" echo RESULT: all six V1 criteria passed. Those six are read from the log, and the log cannot see the screen - so still answer the questions the validator asked above before calling it a pass.
if "%RC%"=="1" echo RESULT: the boot was archived and judged, and at least one criterion failed. The failing one is named above - read it before changing anything.
if "%RC%"=="2" echo RESULT: no wave-18 boot yet. The gate is waiting on a launch - boot the game, then run this again.
if "%RC%"=="3" echo RESULT: the game is still running, so its log is still being written. Close the game, then run this again. Nothing was archived or read.
if "%RC%"=="" echo RESULT: the validator did not report an exit code; treat this run as unproven.
if not "%RC%"=="0" if not "%RC%"=="1" if not "%RC%"=="2" if not "%RC%"=="3" echo RESULT: unexpected exit code %RC% - the check itself may be broken; that is a tooling fault, not a verdict on the build.
echo.
echo Exit code %RC%.
pause
exit /b %RC%
