# WPatch performance measurement sheet: wave 15

> **Wave-22 status, 2026-09-27: three of the keys this document discusses no longer exist.**
> `SkipSplashScreen` and `EnableDebugDirectorGate` were removed outright in wave 22, and
> `BackgroundCakMount` was removed with them, so nothing about any of the three remains in the
> plugin, not the key, not the patch, not the hook. Every row below is the wave-15 reading and is
> left exactly as it read then. `docs/CHANGELOG.md` and `docs/STATUS-MAP.md` carry the current state.

## Read this first

**No number on this page was measured.** The game was not launched in this wave, so there is no before/after
frame time, load time, stall count or memory figure for any patch: old or new. Every performance claim in this
project's history that was not measured has been labelled unverified, and this sheet follows that rule rather
than filling the table with plausible numbers.

What is real below: which instrument exists, what it records, and the exact scene and comparison a measurement
needs. Run the listed steps and the columns fill in.

## How to fill this sheet in: one command, not a stopwatch

`tools/measure_boot.ps1` is committed for this. It launches the game, times **process start -> the game's first
visible window**, reads `self: build id`, the plugin version, the game version and the applied-patch count out of
the fresh log, and appends one row to `analysis/scratch/wave15/boot_measurements.csv`. It leaves the game running
for you rather than starting and killing it repeatedly.

```
powershell -File tools\measure_boot.ps1 -Label "FastFailDeadServers=1"
powershell -File tools\measure_boot.ps1 -Label "FastFailDeadServers=0"
```

Two rows with one key changed between them are the A/B. Compare only rows whose `build_id` matches.

**What the number is, and is not.** It is process start -> first visible window. That is a real, comparable
figure for the boot-side patches (B2/B4/E2 all act before the window appears), and it is **not** frame time,
**not** time-to-main-menu, and **not** "ready to play". Rows are labelled with the metric name for that reason.

Verified so far: the parsing half of the tool. Run against the real session log it reports
`version 0.15.0`, `build id 0xc1c5c104`, `game version 1.0.0.0`, `applied 13`, `faults 0`, 14 keys on and
`Diagnostics=1`: all matching the log by hand. The launch half is **untested**, because this session does not
launch the game unilaterally; treat the first row it writes as the test of it.

A6/C1/C2/D1/M1/E1 need frame-time or memory instruments instead, and the sheet says so per row. This script does
not pretend to cover them.

## Instrument status

| instrument | state | what it gives |
|---|---|---|
| `WPatch.log` per-patch status rows | present | which patches installed, which refused and why |
| movie fast-forward counters (`waits`, `advances`, `forced`, burst timing) | present, bounded at 256 burst lines/movie | where a fast-forward's time goes: inside the game's catch-up loop or between its runs |
| `Diagnostics=1` snapshot | present, 1 line / 10 s for 3 min, then a final snapshot | coarse hook state over the first minutes |
| wall-clock bisection of boot (second-resolution timestamps around the pre-movie window) | **absent** | needs an external stopwatch or a process monitor; the plugin has no clock in its log lines |
| frame time / frame pacing | **absent** | needs an external frame-time capture (PresentMon or equivalent) |
| resident memory over a session | **absent** | needs an external sampler |
| autosave / replay write volume | **absent** | this is the un-park condition for W15-04 / W15-05 |

Note the pre-existing gap: the plugin's own log carries no clock, so the burst-timing instrument can say
"inside vs between" but not "how long in absolute terms" for anything the plugin did not itself time upstream.

## Measurement protocol (identical conditions required)

1. Same save, same build, same INI except the single key under test, same display mode, same scene.
2. Boot to main menu and stop the watch at a fixed landmark (first frame of the main menu, not "feel").
3. Repeat 3x with the key `0` and 3x with it `1`, alternating, and report the median, not the best run.
4. Record the artifact: `self: build id=` and `self: sha256` from each log, so a run can never be attributed to
   the wrong binary.

## Table to fill (all rows currently unverified)

| id | key | claim | metric | scene / landmark | method | off | on | status |
|---|---|---|---|---|---|---|---|---|
| B2 | `LazyBootRegistry` | skips 695 x 5608 B of boot-time construction | time to main menu | launch -> first main-menu frame | stopwatch, 3x alternating, median | - |: | **unverified** |
| B4 | `SkipBenchmarkProbe` | removes a `%PUBLIC%` disk probe | time to main menu | launch -> first main-menu frame | same | - |: | **unverified** |
| E2 | `FixMovesInit` | skips a redundant moves-DB ctor pass | time to main menu | launch -> first main-menu frame | same | - |: | **unverified** |
| C1 | `FixMessagePump` | removes up to 2 timer quanta per frame | frame time p50/p99 | a match with a fixed camera; 60 s capture | PresentMon, 3x median | - |: | **unverified** |
| C2 | `CacheMarkerNames` | removes ~90 char->wchar widen copies per frame | frame time p99 | same | same | - |: | **unverified** |
| D1 | `ParallelAssetDecompress` | removes a global serialization around Oodle decompress | stall count during a large load | load a large mode entry, 3x | frame-time capture, count frames > 100 ms | - |: | **unverified** |
| GB | `FastFailDeadServers` | dead-server retry 45 s -> 2 s | time to main menu offline | launch offline -> main menu | same | - |: | **unverified** |
| M1 | `SkipBinkSkipDecode` | fast-forward stops paying for discarded frames | forced advances / wall ms of a rushed movie | startup movie, `Diagnostics=1` | the plugin's own burst counters | - |: | **unverified** |
| E1 | `FixEventLeak` | stops an unbounded event-object leak | process resident memory over 30 min | idle in a menu, then a match | external sampler | - |: | **unverified** |
| W15-01 | `ClampErrorNameIndex` | not a performance patch | - |: | correctness only | - |: | n/a |
| W15-02 | `GuardRawInputFailure` | not a performance patch (it *adds* a zeroing write on failure only) | - |: | correctness only | - |: | n/a |
| W15-07 | `EnableDebugDirectorGate` | not a performance patch | - |: | content gate | - |: | n/a |

## Honest statement of what this wave improved

Wave 15's measurable contribution is to **release integrity**, not to frame rate. Concretely, and all of it
checkable today:

* the tree went from `BUILD-FAILED` to `BUILD-OK`;
* selftest coverage rose 176 -> 185 checks, all passing;
* the gate suite became runnable again and then fully green: 17 passed, 0 failed once the artifact was deployed (the last gate, deploy-verify, can only pass once the build is in the game folder);
  authorization to write into the game install);
* three new config-gated patches exist that did not exist before;
* the five hand-written copies of the key list became one.

None of those is a frame-time claim, and none is presented as one.
