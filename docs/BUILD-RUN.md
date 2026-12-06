# WPatch: build, test and run

Everything here was executed as written. Where a step has a precondition, the precondition is stated with the
value it was verified against.

## 1. What this is

> **Wave 22 (2026-09-27) values.** The blocks further down that quote a build id,
> an artifact hash, a selftest count and a key count are an earlier checkpoint
> unless they quote the values below. A wave-22 build prints the values below, so
> treat a block that quotes different ones as that build's record rather than as
> what your build will emit. Current:
>
> | | |
> |---|---|
> | artifact | **113664 bytes**, sha256[:16] `3ff520b54f0983b9`, build id **`0x6fa9e5a3`** |
> | selftest | **243 passed, 0 failed** |
> | INI contract | `INI-CONTRACT-OK (25 keys agree ...; 0 key(s) declared intentionally absent)`: the three movie keys ship again, so nothing is exempt |
> | deployed INI | 25 active key lines (counted in the game folder's `WPatch.ini`; 0 commented out) |
> | `self: build id=` in the log | **`0x6fa9e5a3`**, not `0x1658af61` (the build this one replaced) |
>
> Section 3, section 4 and the section 6 sample are now **rewritten** to those
> values rather than left in place behind this note: they were live instructions
> headed "current checkpoint", and section 4 additionally carried a false
> diagnosis of the current install. The wave-16 blocks that remain in this file
> are the boot-log example and the deploy notes, which are advice rather than
> measured claims.
>
> `tools/check_doc_artifacts.py` now gates the current-facts sections of this
> file, `docs/PREBOOT-CHECKLIST.md`, `docs/HANDOFF.md` and `docs/STATUS-MAP.md`
> against the receipt every build writes, so a number in one of those sections
> cannot drift again without a gate failing.

`WPatch` is a freestanding x64 ASI plugin (no CRT, no STL, no RTTI, no exceptions) loaded by the Ultimate ASI
Loader (`dinput8.dll`) already present in the game directory. It applies byte patches and inline detours to
`WWE2K23_x64.exe`, plus IAT hooks for a few library calls.

| | |
|---|---|
| Repository | `D:\DESKTOP\wwe23-mf\wpatch` |
| Game install | `C:\Program Files (x86)\Steam\steamapps\common\WWE 2K23` |
| Target image | `WWE2K23_x64.exe`, 60,99,840 bytes, sha256 `5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4` |

The build asserts that exact size and sha256. A different game build will be refused by name, not silently
patched.

## 2. Toolchain, with the versions verified in this session

| tool | path | version |
|---|---|---|
| clang++ | `C:\Program Files\LLVM\bin\clang++.exe` | 22.1.8 |
| lld-link | `C:\Program Files\LLVM\bin\lld-link.exe` | bundled with the same LLVM |
| llvm-readobj / objdump / nm | `C:\Program Files\LLVM\bin\` | same |
| Windows SDK libs | `C:\Program Files (x86)\Windows Kits\10\Lib\10.0.26100.0\um\x64` | 10.0.26100.0 |
| shell | `C:\Program Files\Git\bin\bash.exe` | Git for Windows |
| Python (pinned) | `C:\Users\Admin\.workbuddy-ai\binaries\python\envs\default\Scripts\python.exe` | 3.13, with `pefile` and `capstone` |
| game DLL used for the archive work | `oo2core_9_win64.dll` in the game folder | Oodle, exports `OodleLZ_Decompress` |

**Do not build from PowerShell.** Under `$ErrorActionPreference='Stop'`, PowerShell 5.1 turns a native command's
stderr into a terminating error, so the exit code after clang is never examined and every build dies with a
misleading message. `build.sh` itself exports `MSYS_NO_PATHCONV=1` because Git Bash would otherwise rewrite
`/nologo`, `/DLL`, `/Brepro`, `/DEBUG` and `/OUT:` into paths.

## 3. Build

```
bash /d/DESKTOP/wwe23-mf/wpatch/build.sh
```

Success prints `BUILD-OK` and, in order, the checks below. Each one exists because its failure mode is silent:

| check | what it prevents |
|---|---|
| compile + link with `/Brepro` | - |
| `selftest` in `testhost.exe` | behaviour regressions |
| selftest accounting (summary == logged PASS lines) | a suite that stops running some checks |
| `SEH-OK`; every barrier in the sources became a handler in the objects | a `__try` body with no CALL compiles to no handler, and nothing warns |
| `FRAMES-OK` + `FRAMES-CONTROL-OK` | a frame over 4096 bytes needs `__chkstk`, which this image does not have |
| `INI-CONTRACT-OK` | the shipped INI drifting from the contract the sources declare |
| `REPRODUCIBLE-OK` | a relink that is not byte-identical |
| `LOADABLE-OK` | missing relocations or exception table |
| import allowlist | only KERNEL32 and USER32 may be imported |

Expected output at the current checkpoint (wave 37: bind-time census restored):

```
385024 bytes
== asi sha256[:16] ==
c23a3c782e8338b5
== asi build id (PE timestamp) ==
0x49ee3777
selftest: 1155 passed, 0 failed
selftest accounting: summary == logged PASS lines (1155)
FRAMES-OK: no function needs the stack probe
REPRODUCIBLE-OK: relink of the same objects is byte-identical
INI-CONTRACT-OK (26 keys agree; 0 key(s) declared intentionally absent)
BUILD-OK
```
The values that stood here until this build; 112640 bytes,
`43d4d54f1a614453`, `0x1658af61`, 243 selftests; are that build's record in
`docs/CHANGELOG.md`. They are not what a current build emits.
`tools/check_doc_artifacts.py` fails this file if one of them reappears in this
section.

*(Re-pinned 2026-10-01 to the 190,464-byte `5b2ddb01724ca728` / `0xcd9e7d95`
build, whose 396 selftests include the creation-time descriptor map that
bypasses the `ID3D12Resource::GetDesc` refusal. The 186,880-byte / `0xe7b77349`
values are that build's record and now live in `docs/CHANGELOG.md`.)*

## 4. Gates
**one leg only**. The ASI leg is green:

```
deploy: WPatch.asi matches the build (3ff520b54f0983b9)
--> G6  deploy matches build FAILED
```

The INI leg is red, on purpose:

```
DEPLOY-FAILED: WPatch.ini differs from the build
```

The game folder's `WPatch.ini` carries `Diagnostics=1`, which the author set and
the repo template does not. (`ClampBodyPartIndex` was a second divergence at `0`;
the author has since set it to `1`, which is what the template ships, so it is no
longer one.) G6 asks "is what the game will load what was built"; for the INI the
honest answer is no, and that is the steady state.

**Do not "fix" this by running `tools/deploy.sh`.** It overwrites the game
folder's `WPatch.ini`, which would silently drop `Diagnostics=1`. The correct fix
is to teach G6 to compare only the keys the template owns: a change to the
gate, not to the install.

*(This section previously showed the deployed ASI as `87396e6dc73d6c25`, printed
`WPatch.asi differs from the build`, and concluded the game folder held an older
ASI, with `deploy.sh` offered as the remedy. Both were wrong: the deployed ASI
is the current build, byte-identical. The wave-16 text is kept in
`docs/CHANGELOG.md`.)*

## 5. Deploy (only when you want it live)

```
bash /d/DESKTOP/wwe23-mf/wpatch/tools/deploy.sh
```

Copies `build/WPatch.asi` and `WPatch.ini` into the game folder, backs up whatever it replaces as
`WPatch.asi.bak` / `WPatch.ini.bak`, then re-hashes both against the build and prints `DEPLOY-MATCHES-BUILD`.

**This overwrites the game folder's `WPatch.ini`.** If you have set `Diagnostics=1` there, copy it aside first or
restore it from the `.bak` afterwards.

## 6. Run

Launch the game normally from Steam. The plugin writes `WPatch.log` beside the executable. There is no command to
run: the loader picks the ASI up at process start.

What to look for in the first lines:

```
WPatch 0.15.0
self: build id=0x6fa9e5a3 ...
host: game version=1.0.0.0 (from the host's RT_VERSION resource)
ini: .... bytes, 25 keys applied, 0 keys ignored, 0 duplicates
```

The build id must be **`0x6fa9e5a3`**. A different one means the game folder is
not running the build you think it is: check that before concluding anything
else. The `init:` / `status totals:` lines that follow are shown in the example
in `docs/PREBOOT-CHECKLIST.md`; their patch accounting was not measured at wave
18, so read them from your own boot rather than expecting these values.

`NOT-TRIED` and `failed` must both be 0. A `refused` line names the rva whose bytes drifted, and, since wave
16, it actually prints the expected and found bytes.

## 7. Reproducing the analysis side

The analysis tools are read-only and take absolute paths hard-coded at the top of each file:

```
python tools\w26_vocab_diff.py        # match-speciality / SFX vocabulary diff between builds
python tools\w26_scanner_control.py   # validates the pointer/lea reference scanner
python tools\w16_caller_survey3.py    # call-site survey for the unchecked-index findings
python tools\w16_w15_14_survey.py     # the same, with the corrected register
python tools\w15_check_frames.py      # (in build) stack-probe gate
python tools\w26_oodle_call.py        # drives the shipped OodleLZ_Decompress in-process
```

`analysis/scratch/wave15/` holds the raw output of every one of them; each document names the file its claims
came from.
