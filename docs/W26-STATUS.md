# W26 port study: status note

**Date:** 2026-09-14 ,  **Author:** AutoCoder ,  **Scope:** WWE 2K26 -> 2K23 port investigation and the
WPatch wave-15 work that preceded it.

This is the status reconstruction required before continuing. It separates what is finished from what is partial
and what is untouched, and names the one inference that had to be made.

## 0. The inference this note rests on

The instruction was "go on". The work in progress at that point was the 2K26->2K23 port study, and within it the
committed next action was **"recover the FDIR decoder from 2K23's loader so the roster diff can run"**, that
phrase is in the previous turn's own recommendation list, so it is the item this continuation pursued. No other
part of the earlier work was reinterpreted.

## 1. Finished

| item | artifact | how it was verified |
|---|---|---|
| WPatch wave-15: red tree fixed, key table consolidated, 3 new patches, 2 new gates | `D:\DESKTOP\wwe23-mf\wpatch\src\*`, `tools\*` | `bash build.sh` -> BUILD-OK; selftest 186/0; `run_gates.sh` 16/17 |
| wave-15 in-game validation | `analysis\boots\2026-09-14-1100-boot-wave15-validated.log` | log names its own build id `0xc1c5c104` = the deployed artifact; 13 applied / 2 skipped / 0 failed; 0 hook faults |
| 2K26 engine comparison | `docs\W26-PORT-FEASIBILITY.md` section 1 | exe sizes 60,611,944 vs 1,020,004,120; no shared section names; shared `FDIR` cak magic |
| 2K26 not protected | `analysis\scratch\wave15\packprobe_23_26.txt` | no protector signatures; `.00cfg` 1.34-1.54 x86 prologues/kB at 6.86 bits/byte |
| Improvement sweep | `docs\W26-IMPROVEMENT-SWEEP.md` | 12 ranked deltas; tokens 12,385 -> 27,551; `DirectorCondition_*` 2,655 -> 3,964 |
| Director registry is **code**, not a data table | `docs\W26-PORT-FEASIBILITY.md` section 7 | 0 data pointers, 1 `lea` per condition, with validated controls (`kernel32.dll` lea=5, stretcher SFX ptr=2) |
| Blood port narrowed | section 2a and section 6 R3 | 2K23 has 28 blood identifiers incl. `win_condition_first_blood`; 2K26 adds the positive `IsBleeding` state |
| Casket / ambulance assessed | section 2b, section 2c | 2K23 has zero casket/coffin/buried strings under any spelling; it is a mode build, not a port |

## 2. Partial

| item | state | what is missing |
|---|---|---|
| FDIR decoder | **format now understood; reader not written** | the header is a plain 8-byte structure and the payload is Oodle (`oo2core_9_win64.dll` ships with both games and exports `OodleLZ_Decompress` plus the seek-table API). What remains is locating the compressed TOC blob and calling that DLL |
| Roster diff | **blocked by the above** | no route currently exists; the exe-string route is dead (`Edge` 434 hits, `Asuka` 0) and the archive route needs the decoder |
| Care-quality performance numbers | open from the earlier goal | needs an A/B run on the user's machine via `tools\measure_boot.ps1` |

## 3. What the decoder attempt established, including a dead end

Worked, in order:

1. **`FDIR` appears 0 times in `WWE2K23_x64.exe`**, so the container magic is not compared as a string, and the
   decoder cannot be found by its magic.
2. **The cak open path was located**: the format string `%s%02d.cak` at file `0x2d7e2be` (VA `0x142d7f8be`)
   and `%s%s/rs.cak` at `0x30fc5f7`, with `FUN_140282bc0` building the name and opening each archive.
3. **`TOC_A.bin` / `TOC_B.bin` exist as strings in the executable** (`0x3166ea0`, `0x3166eb0`): the two TOC
   block names. They do **not** appear anywhere in the archive's first 512 MB.
4. **Hypothesis tested and falsified:** the header's 22 u32 words fall into groups of three sharing a top byte,
   which is what packed offsets look like, and every value is a plausible file offset. Reading at each of them
   returned structureless data, and no TOC marker appeared. **So the header is not an offset table into the
   archive**: it is transformed.
5. **Whole-archive sampling:** 400 windows of 64 KB across each of 2K23 `bakedfile00` (5.00 GB), 2K23
   `bakedfile60` (12.88 GB) and 2K26 `bakedfile00`. **Not one window exceeded 55% printable**: the content is
   compressed or encrypted end to end, not merely at the head.

Conclusion: the decoder has to be recovered from 2K23's own header-transform code. Black-box analysis is
exhausted for the cheap approaches; what remains is a focused disassembly of the read path around
`FUN_140282bc0`.

## 4. Untouched

* Casket match and ambulance match implementation in 2K23 (assessed as a mode build; no code written).
* The blood port implementation (delta identified; no code written).
* Character/model conversion for any roster gap (nothing to convert until the roster is known).
* The wider 2K26 QoL surface beyond the token diff (UI, settings screens, camera behaviour).

## 5. Handover

**What changed this session:** WPatch wave 15 (see section 1); the 2K26 port study documents; nine probe tools under
`tools\w26_*.py`; raw evidence under `analysis\scratch\wave15\`.

**How to run the result:**
```
python tools\w26_vocab_diff.py        # spec print + basic block layout print
python tools\w26_roster_vocab.py      # roster probe + identifier vocabulary diff
python tools\w26_director_blood.py    # director-condition and blood vocabulary
python tools\w26_registry_shape.py    # pointer/lea reference counts per string
python tools\w26_cak_toc_step1.py     # cak header + plain-text scan
python tools\w26_cak_sample_scan.py   # whole-archive printable-density sampling
```
All read only. They take the two executable paths hard-coded at the top of each file.

**What was verified and how:** every claim in section 1 has a command and an output file named beside it. The single
most load-bearing negative (that the archives are compressed end to end) is backed by
`cak_sample_scan.txt`, and the falsified hypothesis by `hdr_offsets_test.txt`.

**Single recommended next action:** trace the second read in `FUN_140281df0`: after the 0x58-byte header read it calls `0x1402996e0` and then issues reads through the file object's vtable. That gives the compressed TOC blob's offset and size; feed those bytes to the `OodleLZ_Decompress` export in the game's own `oo2core_9_win64.dll` and the entry list follows, which unblocks the roster diff without the game running.

## 6. Open questions for the user

1. **Is the casket/ambulance build wanted at that cost?** It is a mode build in 2K23 (speciality, win condition,
   prop, animations, SFX, arena wiring), not a port. A yes/no is needed before any work starts.
2. **Blood first?** It is the smallest real feature on the board and 2K23 already owns the substrate. Confirm the
   order if you would rather have a different one.
3. **Roster source:** if you already have a tool that lists 2K26's roster (or 2K23's), that would answer the
   character question immediately and skip the decoder project entirely. Do you have one?


## 7. Status update 2026-09-30: archive complete, one boot outstanding

The recommended next action in section 5 is **done and paid off**: the compressed
TOC blob was located, the `OodleLZ_Decompress` export in the game's own
`oo2core_9_win64.dll` was exercised directly, and the container turned out to be
fully tractable offline. What that work produced:

* the FDIR container spec (13/13), the position-dependent row decrypt, the
  directory-table and file-table insert paths, and the name/FNV index;
* a staged `bakedfile60.cak` carrying 53 new rows for
  `Characters/125_The_Big_Show_2019` plus the two TypeA portraits, 59,479 ->
  59,532 rows, with **59,479 / 59,479 pre-existing rows byte-identical**;
* section-46 collapse to a single character root, matching how 2K23 actually
  names its roster (one root, one id, no name spanning two year suffixes).

**What is left, precisely.** The rows are valid, encrypted correctly, indexed,
and reachable by path, and nothing in the game assembles the name
`125_The_Big_Show_2019`. So the archive is correct and the port is unreachable.
This is not a container problem and no amount of further container work changes
it. The single remaining input is **one boot** of WWE 2K23 with the deployed
build `0xad42acb3` and `DumpDecodedOodle=1` armed, which captures the real roster
record through the game's own wrapper and answers three questions at once:
whether the roster comes through that call site, its true `dst_len` (the
375,224 figure is inherited from an old note and is now suspect), and what the
plaintext looks like.

**The offline Oodle question is closed as narrowly as the evidence allows.** Three
real shipped `.mdl` bodies are refused by the DLL out-of-process at sizes where
the same call shape round-trips the DLL's own output 5/5. That is the whole
claim. It is *not* evidence that the build lacks the decoder: D24 closed the IAT
chain and the game decodes through this same DLL every boot, so an
uninitialised host explains it completely. Full history, including four
successive retractions of the same claim, is in
`analysis/scratch/w26/d15/FINDINGS.md` sections 59 through 62.
