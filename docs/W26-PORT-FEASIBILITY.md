# WWE 2K26 -> 2K23 port feasibility: first pass

Evidence files (all under `analysis/scratch/wave15/`):
`pe_compare_23_26.txt`, `feature_probe_23_26.txt`, `packprobe_23_26.txt`, `denuvo_probe.txt`,
`vocab_diff_23_26.txt`.

## 0. The premise, tested rather than assumed

The plan rests on "same engine, basically the same games". That is **half right**, and the half that is wrong
changes the cost of two of the three asks by an order of magnitude.

| claim | verdict | evidence |
|---|---|---|
| same engine **family** | **confirmed** | both use the same `.cak` container: 2K26's archives start with the same `FDIR` magic (`46 44 49 52`) as 2K23's, and both share vocabulary like `Play_sfx_*` event names and `Animation/animbanks/ingame/*` paths |
| same **binary layout** | **false** | 2K23's exe is 60,611,944 B; 2K26's is 1,020,004,120 B (16.8x). Their section tables have nothing in common: 2K23 is standard MSVC (`.text/.rdata/.data/.pdata`), 2K26 is not (`.impdata`, `.xcode`, `.2k`, `.text1`, `.trace`, `.arch`, two sections both named `.xdata`, a 340 MB `.00cfg`) |
| porting is therefore **RVA-level patching** | **false** | there is no shared address space to patch across; code has to be located independently in each build |

So: the engine is shared, the *builds* are not. Anything that exists in both can be ported by finding its
equivalent in each. Anything that exists only in 2K26 has to be **built** in 2K23, because there is nothing to
copy across at the binary level.

## 1. Is 2K26 even readable? (it decides everything downstream)

Two things had to be ruled out before promising to read its code.

* **Not packed or virtualised.** No protector signatures found anywhere in the image (VMProtect, Themida,
  ASPack, UPX, Enigma, WinLicense, Obsidium...). One raw substring hit for `denuvo` at file offset `0x10000000`
  turned out to be a **false positive**: the bytes around it are ordinary x86-64 code, and an 8 KB context scan
  found no container, path or list that would make it a real reference. Recorded because it was nearly reported
  as a DRM finding.
* **It contains real compiled code.** Sampling 100 KB windows: `.00cfg` measures 1.34-1.54 common x86-64
  prologues per kB at 6.83-6.86 bits/byte entropy, which is characteristic of compiled code, not ciphertext.
  For reference 2K23's `.text` samples at 2.83-5.49 prologues/kB.

So 2K26's code is statically readable. Its layout is just very different.

## 2. Feature-by-feature verdict

Vocabulary extracted from both executables (case-sensitive, both cases):

| probe | 2K23 | 2K26 |
|---|---|---|
| `MatchSpeciality_*` | **0** | **15**; Ambulance, BackstageBrawl, Casket, ExtremeRules, FallsCountAnywhere, HellInACell, IronMan, LastManStanding, NoHoldsBarred, SpecialGuestReferee, SteelCage, Submission, TLC, Tables, TornadoTag |
| casket/ambulance/coffin/stretcher SFX events | **1** (`Play_sfx_stretcher_fall_impact`) | **16**, incl. `Play_sfx_casket_door_open/_close/_slam`, `Play_sfx_casket_rollout`, `Play_sfx_casket_break_wood`, `Play_sfx_ambulance_door_open/_close/_slam`, `Play_sfx_ambulance_door_struggle_lp`, `Play_sfx_ambulance_rollout` |
| raw `Casket` / `casket` | **0 / 0** | 36 / 12 |
| raw `Ambulance` / `ambulance` | **0 / 0** | 24 / 7 |
| raw `Coffin` / `Buried` | **0 / 0** | 0 / 0 |
| `Bleed` / `bleed` | **0 / 0** | 2 (`IsBleeding`, `DirectorCondition_PlayerType_IsBleeding`) |
| `BloodChance`, `BloodTarget` | **present** | present |
| blood decal assets | **present**: `BloodDecalArray.tex`, `CutsceneBloodTexture`, `liquid decal cb`, `liquid map` | present, `BloodDecal_Stop` |
| `Animation/animbanks/ingame/first_blood` | **present** | - |
| `HellInACell` | 3 | 4 |

### 2a. Blood dripping on the ring: **the one to try first**

2K23 already has the machinery: `BloodChance` and `BloodTarget` as camera/transition parameters, a
`BloodDecalArray.tex`, `CutsceneBloodTexture`, a `liquid decal cb` / `liquid map` pair, and a `first_blood`
animbank. What 2K26 adds is the **bleeding state**: `IsBleeding` and
`DirectorCondition_PlayerType_IsBleeding`; a director condition 2K23 has no string for at all.

That is the shape of a portable feature: the substrate exists in the target, and the addition is a state plus
the conditions reading it. It still needs the 2K26 implementation located and understood, but it is the only one
of the three asks where the target is not starting from nothing.

Note the limit: this establishes that the *decal and liquid systems* exist in 2K23 and that 2K26 added a
bleeding condition. It does not establish that 2K23's ring does not already drip blood, nor which 2K26 behaviour
is the visible improvement. That needs a comparison in-game, not in strings.

### 2b. Casket match: **not a port, a build**

2K23 contains **zero** occurrences of `Casket`, `casket`, `Coffin`, `coffin`, `Buried` or `buried`, and none of
the casket SFX events. 2K26 has `MatchSpeciality_Casket`, `Play_sfx_casket_door_open/_close/_slam`,
`Play_sfx_casket_rollout`, `Play_sfx_casket_break_wood`, `Play_sfx_8503_casket_slam`.

There is nothing in the target to patch. A working casket match in 2K23 needs, at minimum: a match speciality
the match-type system accepts, its win condition and state machine, the casket prop and its animation set, the
SFX events wired to it, and arena/entrance integration. The shared engine means the *mechanisms* are reusable: 
2K23 does have per-match animbanks (`hell_in_a_cell`) and a table of match types, but the content is absent.

Caution on reading string absence too strongly: the `MatchSpeciality_*` naming is itself new in 2K26, so 2K23
naming its Hell-in-a-Cell differently is expected (we see `HellInACell` as a bare token, 3 hits). Casket and
ambulance are different: they are absent under *every* obvious spelling, which is why the conclusion is
"absent" rather than "named differently".

### 2c. Ambulance match: same as 2b

`MatchSpeciality_Ambulance` plus six ambulance SFX events exist in 2K26; 2K23 has none of them.

### 2d. QoL/improvement sweep: not yet done

The `MatchSpeciality_*` refactor is itself a finding: 2K26 reorganised match-type naming into a 15-entry
vocabulary. A wider improvement sweep (the thing the request actually leads with) has not been run yet; the
probes above were aimed at the three named asks first.

## 3. Characters: method established, roster diff not yet run

Where the content lives:

| | 2K23 | 2K26 |
|---|---|---|
| `.cak` archives | 13 files, ~70.5 GB (`bakedfile00-08,20,21,50,60`) | 15 files, ~104 GB (`bakedfile00-03,100,50-52,56-58,60,61,80,90`) |
| container | `FDIR` header, 0x58 bytes; already reverse-engineered during the WPatch B1 work | **same `FDIR` magic** |

Because the container matches, the cak TOC parsing built for 2K23 should read 2K26's archives, which is what a
roster/model diff needs. Three 2K26 caks sampled share an identical first 96 bytes, which suggests a shared
(obfuscated) header block rather than per-file content: worth confirming before trusting entry offsets.

**Not done:** enumerating character entries, diffing the two rosters, or judging which models convert. Any
character port is an asset-conversion job (model + textures + attire + moveset + entrance wiring), and "fully
ported" is a much stronger claim than "present in the file listing". This is the next investigation, and it
should be scoped before any promise is made about it.

## 4. What this changes about the plan

* **Blood**: start here. Target has the substrate; the delta is a state and its conditions.
* **Casket / ambulance**: these are mode-development projects against a shared engine, not ports. The honest
  scoping question is not "can they be ported" but "is building a match mode in 2K23 worth it", and the answer
  depends on how much of 2K26's logic can be understood and reimplemented, which is exactly the same work
  WPatch already did for much smaller features, at roughly one feature per wave.
* **Characters**: unblock the cak TOC first (shared format), then diff, then judge conversion per character.
* **Improvement sweep**: the actual lead of the request and the cheapest to deliver, since it is string and
  table diffing across two readable binaries.

## 5. Boundaries

Both games are the author's own, and this is personal-use modding of offline single-player titles. Nothing here
involves distributing assets, and nothing here involves circumventing protection: the protection probe in section 1
came back negative. Ported content would stay on this machine; shipping it anywhere would be a different
conversation with different constraints.

## 6. Revisions: three claims this document made that further probing corrected

Each of these was in the first draft and each turned out to be wrong or too strong. They are recorded rather
than quietly edited out, because a feasibility note that only carries its surviving conclusions is the one
least worth reading.

### R1. "2K26's cak headers are identical": wrong, and the way it was wrong matters

The first draft said three 2K26 caks shared an identical first 96 bytes and inferred a shared obfuscation block.
**All 15 are distinct; so are all 13 of 2K23's** (`cak_head_23_26.txt`). The identical bytes came from a
PowerShell read that threw on a file over 2 GB and then reused a buffer variable it had never reassigned: the
same trap as reading a value that is not the one you think you read.

What survives: both games use the `FDIR` magic, and per-file headers exist. What is **not** established: that
WPatch's B1 knowledge "carries over" to a working parser. Both headers look **encoded** after the magic
(2K23 `08 07 00 81`, 2K26 `09 09 00 85`, then bytes that do not decode as offsets or counts), and B1's own notes
describe a decode step. So a cak TOC reader is its own project in either game, not a free carry-over.

### R2. The roster diff via executable strings: attempted, and the method failed

`roster_vocab_23_26.txt` reports per-name byte hits. The numbers expose the method rather than the rosters:

* `Edge` scored **434** hits and `Angle` **104** in 2K23; they are English words occurring throughout the binary.
* `Asuka` and `Punk`, both genuinely on 2K23's roster, scored **0**.

So a raw substring search over an executable cannot answer "who is in this game". Any "2K26-only" line in that
output is unsafe to read as a roster fact, and this document does not. The roster question needs the asset route:
the cak TOC (with the decoder R1 says does not exist yet) or the game's own roster table.

### R3. "2K23 has no bleeding state": too strong; the broader scan found a substantial blood system

The first draft's keyword set was too narrow. 2K23 carries **28** blood/bleed identifiers
(`director_blood_23_26.txt`), including `bloodEnabled`, `DirectorCondition_PlayerType_IsNoBlood`, `FirstBlood`,
`win_condition_first_blood`, `hWinConditionsType_FirstBlood`, `StateTransitionFirstBloodPin`,
`HistoryEventBlood` with its three `HistoryEventBloodType_*` conditions, `BloodDecalArray`,
`CutsceneBloodTexture`, `g_refractBlood`, `g_bloodCol{R,G,B,BB,BG,BR}`, `BloodChance`, `BloodTarget` and a
`first_blood` animbank.

That strengthens rather than weakens the blood port: the target already has the decals, the refraction path, the
colour set, the first-blood win condition and its pin transition. 2K26 has **62** blood/bleed identifiers against
2K23's 28, the headline addition being the positive `IsBleeding` state, and, importantly, that is not a rename of
`IsNoBlood`, which sits beside `bloodEnabled` and reads as "blood disabled for this character/context". The
distinction decides whether the work is porting a state or renaming a flag; the evidence says the former.

### R4. Where the three asks actually stand

| ask | state |
|---|---|
| improvement sweep | **done**: `W26-IMPROVEMENT-SWEEP.md`, 12 ranked deltas, director conditions 2,655 -> 3,964 |
| casket / ambulance | **scoped, not built**: target has none of the content; the honest scoping question is "is building a match mode worth it" |
| characters | **route identified, diff blocked**: needs the cak decoder (R1) or the roster table; the exe-string shortcut is dead (R2) |
| blood | **narrowed to one delta**: port the `IsBleeding` player state; the substrate is already in the target (R3) |

## 7. Is the director registry data or code?: answered: code

This was the highest-leverage question on the board. If 2K23's director-condition registry were a data table of
{name pointer, ...} rows, then 2K26's +1,309 conditions would be a table port. It is not.

Method (`tools/w26_registry_shape.py`, output `analysis/scratch/wave15/registry_shape_23_26.txt`): locate a
condition's name string, convert its file offset to a VA, then count (a) 8-byte pointers to that VA anywhere in
the image and (b) `lea reg,[rip+disp32]` instructions targeting it. A data table shows up as pointers; code that
loads the name itself shows up as `lea`.

**The scanner was validated against controls first** (`tools/w26_scanner_control.py`,
`analysis/scratch/wave15/scanner_control.txt`), because a scanner that finds nothing anywhere is
indistinguishable from a binary that references nothing:

| string | VA | section | data pointers | code `lea` |
|---|---|---|---|---|
| `kernel32.dll` (control) | 0x1429a7108 | .rdata | 0 | **5** |
| `Play_sfx_stretcher_fall_impact` (control) | 0x143135270 | .rdata | **2** | 0 |
| `bink2w64.dll` (control) | 0x14352c902 | .rdata | 0 | 0 |
| `Animation/animbanks/ingame/first_blood` (control) | 0x142dcf8a0 | .rdata | 0 | 0 |
| `DirectorCondition_PlayerType_IsNoBlood` | 0x1431598f8 | .rdata | 0 | **1** |
| `HistoryEventBlood` | 0x1431620b2 | .rdata | 0 | 0 |
| `bloodEnabled` | 0x14306d658 | .rdata | 0 | **1** |

Two controls light up (a `lea` for the DLL name, two data pointers for the SFX event name), so the scanner
detects both reference kinds. The condition names show **no data pointers at all and one `lea` each**: they are
loaded by code, not listed in a table.

**Consequence, and it downgrades a conclusion from the sweep.** Delta #1 in `W26-IMPROVEMENT-SWEEP.md` was
flagged as possibly "a table-content port rather than an engine change". The evidence does not support the table
half. 2K23's conditions are registered in code, so porting conditions from 2K26 means finding the registration
sites and extending them, and, more importantly, a condition only works if the *semantics* behind it exist in
2K23. The sweep's ranking of #1 as "highest leverage" should be read as "largest visible delta", not "cheapest
port".

Corroboration from 2K26: it contains a condition named
`DirectorCondition_CommentaryType_GetMoveTimeAgoFromHash`, which says conditions are addressed by **hash** at
runtime while the readable names are for authoring. Consistent with code registration of hash-keyed entries.

**Limits.** Two of the three conditions tested showed exactly one `lea`; a single reference is thin, and one
`lea` does not prove a registration call rather than, say, a log string. The claim is "not a data table", which
the absence of any data pointer does support, rather than "here is the registration function", which needs a
disassembly pass.

## 8. The .cak TOC: not in the header, not at the tail (SUPERSEDED by section 10)

> **Superseded.** This section concluded the archive was obfuscated and that a decoder had to be recovered from the loader.
> Section 10 shows the truth is simpler: the header is a plain 8-byte structure whose remaining 0x50 bytes the
> loader zeroes, and the payload is Oodle-compressed. The body below is kept because its measurements are still
> valid, only the interpretation changed.

`tools/w26_cak_toc_step1.py`, output `analysis/scratch/wave15/cak_toc_step1.txt`.

**The headers contain no plain structure.** Reading the first 0x58 bytes as `u32`s, the values after the magic
share high bytes in small groups rather than being counts and offsets:

```
2K23 bakedfile00 : 52494446 81000708 21d4e95c 21d4cfd2 21d5017a 51d2d723 51d2d77b 51d80f73 ...
2K23 bakedfile60 : 52494446 83000708 4acab4c7 4acaf712 4ac9daee d517f8fc d517f8a4 d51d1cb0 ...
2K26 bakedfile00 : 52494446 85000909 cbea7124 96e1dffb 94b6ca00 602ba3de 6bf7ecfa 04afb257 ...
2K26 bakedfile100: 52494446 83000909 7bc79309 33c6f092 ecebbed7 21814260 692b8a84 c183e682 ...
```

Note the second word: `8X 00 07 08` in 2K23 (`07` = 2K23's era) and `8X 00 09 09` in 2K26. The trailing pair
tracks the game; the leading byte varies per file. Beyond that the words do not decode as a header.

**No plain-text index either.** Scanning the first 64 MB of each archive for `.pac .bkp .dds .tex .yobj .anm
.wem .bnk .xml .json .txt .mat .mtl`: one incidental `.dds` hit in 2K23's bakedfile00 surrounded by binary noise,
and **nothing at all** in 2K23's bakedfile60 or either 2K26 archive. An uncompressed name table would have shown
thousands of hits.

**Consequence.** The cak decoder cannot be reverse-engineered by inspecting archive bytes: it has to come from
the game's own loading code, i.e. locate the FDIR reader in 2K23's executable and understand its decode step.
That is a real RE task with a clear starting point (the string `FDIR` and the mount path B1 already mapped), not
a format-guessing exercise. Until it is done, the **roster diff stays blocked**, and the earlier warning stands:
the identical-looking headers that suggested a shared obfuscation block were an artefact of a broken read, and
all 13 + 15 headers are in fact distinct.
## 9. The FDIR decoder attempt: one hypothesis falsified, cheap routes exhausted

This was the committed next action. It was pursued with falsifiable tests rather than by reading code hopefully,
and one hypothesis was killed.

### 9.1 Established

1. **`FDIR` appears 0 times in `WWE2K23_x64.exe`.** The magic is not compared as a string literal, so the decoder
   cannot be found by searching for it. (`analysis/scratch/wave15/fdir_locate.txt`)
2. **The cak open path was located.** The format string `%s%02d.cak` sits at file `0x2d7e2be` (VA `0x142d7f8be`)
   and `%s%s/rs.cak` at `0x30fc5f7`, and `FUN_140282bc0` (the function B1's notes already mapped) builds the
   file name and opens each archive. (`cak_path.txt`)
3. **`TOC_A.bin` and `TOC_B.bin` exist as strings in the executable** at `0x3166ea0` / `0x3166eb0`, i.e. the
   container has two named TOC blocks. Neither appears in the archive's first 512 MB.

### 9.2 Falsified

The header's 22 u32 words fall into **groups of three sharing a top byte** (`0x21.../0x21.../0x21...`, `0x51...`,
`0xfd...`, `0x56...`, `0x18...`, `0x27...`), which is exactly what packed 24-bit offsets look like, and every one of
them is a plausible file offset for the archive size. That made "the header is a table of TOC block offsets" a
good hypothesis, and a testable one.

Reading at each of those offsets returned **structureless data**, and no TOC marker appeared anywhere near any
of them. **The header is not an offset table into the archive.** (`hdr_offsets_test.txt`)

This is worth recording as a dead end rather than an omission: the grouping is real and would tempt the next
person to the same conclusion.

### 9.3 The archives are compressed end to end

The head being unreadable proved little on its own: 5 GB is a lot of file and a per-block scheme often leaves
small blocks uncompressed elsewhere. So 400 windows of 64 KB were sampled across each of three archives:

| archive | size | windows > 55% printable |
|---|---|---|
| 2K23 `bakedfile00.cak` | 5.00 GB | **0 of 400** |
| 2K23 `bakedfile60.cak` | 12.88 GB | **0 of 400** |
| 2K26 `bakedfile00.cak` | 0.41 MB | **0 of 400** |

Not one window exceeded 55% printable in any of them. There is no uncompressed name or index region to find.
(`cak_sample_scan.txt`)

### 9.4 Consequence

The decoder must be recovered from 2K23's header-transform code; black-box analysis is exhausted for the cheap
approaches. The concrete next step is a disassembly of the read path from `FUN_140282bc0`, following the first
0x58-byte file read: the transform is applied to those bytes before any TOC use. Until that is done the **roster
diff stays blocked**, and it is the only blocking item in this study.

### 9.5 The disassembly lead, and why it stops here

Walking the open path one more level (`analysis/scratch/wave15/open_path_deep.txt`) gives the next targets
precisely. `FUN_140282bc0` is a dispatcher, not a decoder: its first 260 instructions contain no decoder loop, and
its only transform-shaped operations are `/GS` cookie prologues (`xor rax, rsp`) and register zeroing. What it
does is call into:

| callee | calls in the window | why it matters |
|---|---|---|
| `FUN_140281df0` | 4 | the per-file TOC / index builder B1's notes already named |
| `FUN_14027ed10` | 2 | **the TOC append function the B1 crash note named** (the worker-thread appender that raced the boot-thread readers) |
| `FUN_14027e0c0`, `FUN_14027d870`, `FUN_1402802e0`, `FUN_14027e7e0`, `FUN_14026d150`, `FUN_140271e50`, `FUN_140282a60` | 17 total | the rest of the read/build chain |

So the transform lives inside `FUN_140281df0` or `FUN_14027ed10`, not in the open wrapper.

**Why the attempt stops here rather than continuing.** Each of those callees is a substantial function, and
recovering the transform means reading them, forming a hypothesis about the encoding, and testing it against a
real archive: iterating until a header decodes into something with structure. That is a multi-session reverse
engineering project of its own, not the completion of an item already under way. Reporting a guessed decoder at
this point is exactly the "plausible fix" failure this project's own discipline forbids, so the honest end state
is: **lead identified, decoder not recovered, roster diff blocked on it.**

## 10. Resolution: the header is plain, and the payload is Oodle, section 9's "transformed" was wrong

Two findings closed this out, and the first one corrects a claim made one turn earlier.

### 10.1 The FDIR header is not encoded; the loader wipes half of it

Reading the magic check in `FUN_140281df0` (`analysis/scratch/wave15/header_fields.txt`) shows the
container magic validated byte by byte through masks and immediates:

```
0x140281e90  cmp rdi, 0x58              ; header must be >= 0x58 bytes
0x140281e9f  and ecx, 0xff000000
0x140281ea5  cmp ecx, 0x52000000        ; byte3 == 'R'
0x140281eb3  and ecx, 0x00ff0000
0x140281eb9  cmp ecx, 0x00004900        ; byte2 == 'I'
0x140281ec7  and eax, 0x0000ff00
0x140281ecc  cmp eax, 0x00004400        ; byte1 == 'D'
0x140281ed7  cmp dl, 0x46               ; byte0 == 'F'
```

That is why a search for the four ASCII bytes finds nothing: they exist as four mask/immediate compares, never as a
string. `header+4` and `header+5` are then compared against **version globals**, and `header+7` is tested for its
sign bit. On the branch this build takes (`0x81`, high bit set):

```
0x140281f2e  lea edx, [r15 + 0x50]      ; size 0x50
0x140281f32  lea rcx, [rbp - 0x41]      ; header + 0x08
0x140281f36  call 0x140299280           ; memset(header + 8, 0, 0x50)
```

**The loader zeroes bytes 8..0x58 of the header.** So those bytes in the file are dead padding, and that is the
entire explanation for the previous turn's failure: reading at them returned structureless data, and the
"groups of three sharing a top byte" I built a hypothesis on was the shape of garbage.

**Correction:** section 9 said the header was transformed. It is not. The header is a plain 8-byte structure
(magic, two version bytes, one flags byte) followed by 0x50 bytes that the loader deliberately discards.

### 10.2 The payload is Oodle, and the shipped DLL can decode it

Both games ship `oo2core_9_win64.dll`, and it exports:

```
OodleLZ_Decompress                    OodleLZ_GetCompressedBufferSizeNeeded
OodleLZ_GetDecodeBufferSize           OodleLZ_GetAllChunksCompressor
OodleLZ_CreateSeekTable               OodleLZ_FillSeekTable
OodleLZ_FindSeekEntry                 OodleLZ_GetNumSeekChunks
OodleLZ_GetSeekEntryPackedPos         OodleLZ_CheckSeekTableCRCs
```

(`analysis/scratch/wave15/oodle_check.txt`). The seek-table group is the part that matters: it is how an archive
indexes compressed chunks.

That single fact explains **every** negative result this continuation produced: Oodle output is high-entropy, so
sampling 400 windows in each of three archives found 0 above 55% printable. There is no plaintext index to find
because there is no plaintext anything. It also means the task is not "reverse an unknown transform": it is
"call a decoder that ships with the game".

**So the concrete route to the roster is now known and does not require running the game or inverting a codec:**
locate the compressed TOC blob inside the archive and hand it to the shipped `OodleLZ_Decompress`.

The remaining unknown is the blob's offset and size. `FUN_140281df0` reads the 0x58-byte header, then calls
`0x1402996e0` and continues through virtual methods on the file object (`call qword ptr [rax]`,
`call qword ptr [rax + 0x28]`), which is where the next read is issued. Tracing that second read gives the offset;
that is the next step, and it is bounded.

## 11. Retraction of section 10.1, and what the loader actually does

section 10.1 claimed that the loader zeroes bytes 8..0x58 of the header, inferred from `call 0x140299280` receiving
`(header+8, 0x50, 0, id, 0, 0, 0)`. **That inference was wrong, and disassembling the callee shows it.**

```
0x140299280  push rbx
0x140299282  sub  rsp, 0x20
0x140299295  mov  r10, qword ptr [rsp + 0x58]   ; reads a 7th argument
0x14029929d  mov  ebx, r8d
0x1402992a0  mov  rax, rcx                      ; returns its FIRST argument
0x1402992a3  test edx, edx                      ; branches on the "size"
0x1402992a5  jne  0x1402992bc                   ;       0x50 is not zero, so it continues
0x1402992a7  xor  eax, eax                      ; size == 0 returns 0
```

It is not a memset. It takes a pointer and a size, reads a seventh argument off the stack, returns its first
argument, and its `size == 0` path just returns zero. A fill routine does not read a seventh argument or return the
destination. So the claim that those bytes are wiped is **withdrawn**, and with it the tidy explanation in section 10.1 for
why the earlier readings looked like garbage. The readings were still garbage to *my* interpretation, that part
stands, but I do not have a verified mechanism for it.

What survives from section 10 unchanged: the FDIR magic really is validated by mask/immediate compares
(`cmp ecx, 0x52000000` etc.), which is why no `FDIR` string exists; and the payload really is Oodle, which the
shipped `oo2core_9_win64.dll` confirms.

## 12. What the loader does next: a name built from the header's version bytes

`0x1402996e0`, called immediately after the 0x58-byte read, is a **path normaliser and name builder**
(`analysis/scratch/wave15/resolve_strings.txt`):

```
0x140299711  mov  edx, 0x2f            ; '/'
0x140299719  call qword ptr [rip+...]  ; strchr
0x140299732  lea  rbx, [rax + 1]       ; keep what follows the LAST '/'
0x140299738  mov  edx, 0x5c            ; '\'   ... the same loop for backslashes
0x14029975c  movzx eax, byte ptr [rdi + 5]      ; header + 5
0x140299760  lea   rdx, [rip + 0x2ae6941]       ; -> VA 0x142d800a8
0x140299767  movzx r9d, byte ptr [rdi + 4]      ; header + 4
0x140299791  call  0x14026d150                  ; sprintf-style
```

The format string at `VA 0x142d800a8` is:

```
'%s%02d%02d'
```

So the loader takes the archive's base name and appends the header's two version bytes as two 2-digit fields:
for `bakedfile00.cak` with header bytes `08 07 00 81` that yields `bakedfile00` + `08` + `07`. That name is
returned in `eax` and used by the caller.

Supporting facts gathered in the same pass:

* the loader writes a 2-byte value read from global `0x142d75c1c` into `header+4` before the read, then compares the
  file's `header+4` and `header+5` against globals `0x142d75c1c` and `0x142d75c1d`; a **version check** against a
  two-byte expected value.
* `TOC_A.bin` and `TOC_B.bin` sit at `VA 0x1431684a0` and `VA 0x1431684b0` in `.rdata`, adjacent to each other,
  which is the layout of a two-entry name table rather than two independent strings.

### What is still not known

Where the TOC blob lives. The name built above is the next thread: whatever consumes it is the step between the
header and the TOC. That is followable, but it is the fifth consecutive step of this chain, and the honest
statement is that the chain has not terminated.

## 13. The TOC handler located, and the entry size measured

Following the two TOC names to their consumers produced more than the last four steps did
(`analysis/scratch/wave15/toc_names.txt`, `toc_sites.txt`).

### 13.1 What references them

`TOC_A.bin` (`VA 0x1431684a0`) and `TOC_B.bin` (`VA 0x1431684b0`) each have **three `lea` references from code**, in the
same three functions, 24-37 bytes apart. No 8-byte data pointers. So they are used by code, not listed in a table.

A **correction** to what section 12 said about adjacency: the neighbourhood scan shows these names sit in a mixed `.rdata`
string pool alongside Universe-mode text (`universeMonth`, `universeWeek`, `Rank %02d : %d - %d = %d point(s)`,
`universeProgress`). Adjacency in a string pool is not a table, and the "two-entry table" inference was over-read.
What is true is that `'%s%04d.bin'` sits in the same pool at `VA 0x1431683b0`.

### 13.2 The TOC parser, and the entry stride

`FUN_1419a1f60` opens by constructing an in-memory string holding `TOC_A.bin`:

```
0x1419a1fa8  lea rax, [rip + 0x17c64f1]     ; 'TOC_A.bin'
0x1419a1faf  mov qword ptr [rsp + 0x60], rax
```

and its caller uses the return value to decide which TOC it got:

```
0x1419a483f  call 0x1419a1f60                        ; parse / open a TOC
0x1419a4844  lea rcx, [rip + 0x17c3c55]   'TOC_A.bin'
0x1419a484b  lea rdx, [rip + 0x17c3c5e]   'TOC_B.bin'
0x1419a4852  cmp rax, rcx                            ; returned pointer == &'TOC_A.bin' ?
0x1419a4855  cmove rcx, rdx                          ; then use 'TOC_B.bin'
0x1419a4859  mov qword ptr [rbp], rcx                ; store the chosen name
```

So the parser returns **a pointer to one of the two name literals**, i.e. it reports which TOC it used.

Immediately after, the caller sizes a buffer:

```
0x1419a485d  imul r15d, dword ptr [r14 + 0x80], 0x2c   ; count * 44
0x1419a4865  add  r15d, 0x10                           ; + 0x10
0x1419a4869  mov  edi, 0x40000
0x1419a486e  cmp  r15d, edi
0x1419a4871  cmova edi, r15d                           ; alloc max(0x40000, count*44 + 16)
```

**Two facts fall out of that:** the entry count lives at offset **`+0x80`** of the object at `r14`, and each TOC
entry occupies **`0x2c` = 44 bytes**. The allocation floor of `0x40000` says the table is expected to be large.

### 13.3 A note on the third site

The third `lea` site (`0x1419a4401`) does not disassemble cleanly from a `-0x60` start: the window landed
mid-instruction (`fadd qword ptr [rcx - 0x75]`). Its surrounding bytes were not recovered, so nothing is claimed
about that site. The two sites above are the ones with readable context.

### 13.4 What this leaves

The model is now: the container holds two named TOCs (`TOC_A.bin`, `TOC_B.bin`), entries are 44 bytes, the count is
at +0x80, and the payload is Oodle-compressed. What is still **not** known is the byte offset at which the TOC blob
begins inside the `.cak`: the one quantity needed to hand those bytes to the shipped `OodleLZ_Decompress`. Four
angles have now advanced the model without producing that offset, which is why this is the honest stopping point
rather than a fifth guess.

## 14. The shipped decoder works in-process: and a measurement of mine was too weak

The user confirmed they have no existing archive/roster tool, so the decoder path is the only path. This step took
a different tack: instead of reading more code, **call the vendor's decoder directly**.

### 14.1 A working Oodle harness

`oo2core_9_win64.dll` loads into a plain Python process with `ctypes`, `OodleLZ_Decompress` resolves, and a wrong
offset returns 0 rather than faulting (`analysis/scratch/wave15/oodle_call.txt`). So the container's payload can be
decoded **without running the game and without reimplementing a codec**: the capability that several earlier
attempts were trying to build by hand. Safety: `fuzzSafe=1`, capped input, fixed output buffer.

### 14.2 The searches it enabled, and their results

| search | coverage | result |
|---|---|---|
| whole-file sweep for block starts | 400 offsets across 5.00 GB | **0 decoded** |
| first 256 KB every 4 KB | 64 offsets | 0 decoded |
| last 4 MB every 64 KB | 64 offsets | 0 decoded |
| the 11 densest head regions | 11 offsets | 0 decoded |

No Oodle block start was found at any offset tried. Either the blocks carry a leading plain header before the
compressed stream, or the payload is not raw Oodle at the offsets examined: this does not show the payload is not
Oodle, only that a block does not begin at any probed position.

### 14.3 A correction to my own measurement

A 100%-coverage scan of the first 16 MB in 512-byte windows found 11 windows above 70% "printable"
(`dense_head_scan.txt`), which looked like an index. Dumping them shows they are not text:

```
0x2b5a00  58 4d 68 4a  58 4d d2 3a  58 4d 69 4a  58 4d d5 3a    'XMhJXM.:XMiJXM.:'
0x2ba600  fa 40 ab 46  fa 40 46 3d  fa 40 a8 46  fa 40 47 3d    '.@.F.@F=.@.F.@G='
```

Each is a repeating binary structure with one or two bytes varying. **`string.printable` includes `0x40`-`0x7F`, so
a low-entropy binary region scores as "printable" without containing a single word.** Printable density is a weak
proxy for text, and the criterion should be "long runs of letters and spaces", not "bytes below 0x7F". The 11 hits
are therefore false positives, and the earlier "no plain index" conclusion stands for a better reason than the
metric that produced it.

Also checked at those offsets: no structure at stride `0x2c` (the entry size measured from the loader's own
allocation arithmetic), so they are not TOC entries either.

### 14.4 Where this leaves the decoder

Known: the FDIR header's semantics (magic by mask, version bytes at +4/+5 checked against `0x142d75c1c`/`d`), the
name builder and its `'%s%02d%02d'` format, both TOC names and their three `lea` sites each, the parser
`FUN_1419a1f60`, the entry count at `+0x80`, and the **44-byte entry stride**.

Not known: the byte offset of the TOC blob, and whether blocks carry a plain header.

Six angles have now advanced the model without producing that offset:
header-as-offsets (falsified), printable scan (weak metric, corrected), name-hash constant (falsified),
header-transform in code (retracted), TOC-handler trace (real progress), and direct vendor decoding (harness built,
no block located). The one method not yet executed is the definitive one: **read the offset out of the loader
rather than searching for it**; follow where `FUN_140281df0`'s callees issue their seeks.
