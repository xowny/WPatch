# WPatch wave-15 findings inventory

> **Wave-22 status, 2026-09-27: three of the keys this document discusses no longer exist.**
> `SkipSplashScreen` and `EnableDebugDirectorGate` were removed outright in wave 22, and
> `BackgroundCakMount` was removed with them, so nothing about any of the three remains in the
> plugin, not the key, not the patch, not the hook. Every row below is the wave-15 reading and is
> left exactly as it read then. `docs/CHANGELOG.md` and `docs/STATUS-MAP.md` carry the current state.

Workspace: `D:\DESKTOP\wwe23-mf\wpatch`
Target: `D:\DESKTOP\wwe23-mf\WWE2K23_x64.exe`
sha256 `5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4`, 60,611,944 bytes, image base `0x140000000`.
PE mapping used for every byte read below: `.text` rva `0x1000` raw `0x600`; `.rdata` rva `0x297d000` raw `0x297ba00`; `.data` rva `0x352f000` raw `0x352d000`.

Evidence states are used strictly: **observed** = directly present in bytes/disassembly/corpus; **candidate** = mechanism plausible, not reproduced; **reproduced**; **confirmed** = reproduced plus a counterfactual check. Nothing below is upgraded past what was actually done.

## A. Triage table

| id | subsystem | site | evidence | verdict | severity | effort | shipped in this wave |
|---|---|---|---|---|---|---|---|
| W15-01 | error/status reporting (web-request FSM) | `FUN_141f785b0` rva `0x1f785b0` | observed + independently re-verified | bug (OOB read) | correctness | S | **yes**: `ClampErrorNameIndex` |
| W15-02 | input (raw mouse) | call site rva `0x1c741b5`, IAT slot rva `0x297d878` | observed (site) / candidate (trigger) | bug (correctness) | correctness | S | **yes**: `GuardRawInputFailure` |
| W15-07 | director / gameplay scripting | `0x14194d290`, immediate at `0x14194d29b` | observed + independently re-verified | developer oversight | cosmetic/quality | XS | **yes, opt-in, ships 0**: `EnableDebugDirectorGate` |
| W15-03 | HTTP/discovery FSM | `FUN_141f7dd00` -> resend `FUN_141f7cc50` | observed | quality (hardening) | maintainability | M | no: backlog (server-only) |
| W15-04 | save/autosave | `FUN_140dc22d0` | observed | **park** | - | M | no |
| W15-05 | replay persistence | `FUN_141984570`, `FUN_1419848e0` | observed | **park** | - | M | no |
| W15-06 | allocator entry | rva `0x271e50` | observed (xref census) | lead, not a defect | - | L | no |
| W15-08 | build/INI contract system | `WPatch.ini` vs `src/selftest.cpp` | observed + **fixed and re-verified** | bug (build-blocking) | correctness | S | **yes** |
| W15-09 | plugin architecture | five hand-written copies of the key list | observed + **fixed and re-verified** | spaghetti | maintainability | M | **yes** |
| W15-10 | plugin build | `wp_selftest_run` frame `0x1018` > 4096 | observed + **fixed and re-verified** | bug (build-blocking, freestanding) | correctness | S | **yes** |
| W15-11 | version surface | `WPATCH_VERSION` | observed + **fixed and re-verified** | oversight | cosmetic | XS | **yes**: now `0.15.0` |

W15-11: **CORRECTION.** An earlier draft of this file claimed `WPATCH_VERSION` was still `0.1.0` and that the item had not landed. That was wrong, and it was wrong in the direction that matters: the claim was written without re-reading the define. `src/main.cpp` reads `#define WPATCH_VERSION "0.15.0"`, with a comment recording the scheme (the middle number is the audit wave) and noting that nothing parses the string as a contract: `tools/analyze_boot.py` asserts only that *some* banner is present, and `tools/check_log_contract.py` renders its own synthetic banner value rather than this one. The archived logs in `analysis/boots/` still carry the versions they shipped with and are records, not fixtures. Confirmed present in the built artifact (the string `0.15.0` occurs in `build/WPatch.asi`).

## B. Byte evidence for each entry

### W15-01: unclamped index into the error-name table (`ClampErrorNameIndex`, shipped)

```
0x141f785b0  48 63 c1               movsxd rax, ecx         ; sign-extends a caller-supplied int
0x141f785b3  48 8d 0d 76 74 a2 00   lea    rcx, [rip+0xa27476]  ; -> 0x14299fa30
0x141f785ba  48 8b 04 c1            mov    rax, [rcx+rax*8]    ; table[index]
0x141f785bf  c3                     ret
0x141f785c0  ...                    ; next function
```

The corpus decompilation agrees: `return (&PTR_DAT_14299fa30)[param_1];`. Nothing bounds `param_1`, and the result is handed to a `%s` by callers in the `0x141f6xxxx`-`0x141f8cxxx` band, e.g. `FUN_141f8c800` passes it to `FUN_141f6fad0(param_1, 2, "recoverFromWebRequestError - ErrorStatus: %s ...")`. A negative index reads *below* the table, a large one reads past it; either way a wild pointer reaches `%s`.

Table measured by me, both ends:

* 127 entries, indices 0..126; `entry[0] -> 0x14299fe28`, `entry[126] -> 0x1429a1090`
* `0x299fa30 + 127*8 = 0x299fe28`; exactly where `entry[0]` points, so the count closes from both directions
* `entry[127]` reads `4f 6b 00 00 ...` = the string pool `"Ok\0"`, not a pointer
* `entry[0]` = `"Ok"`, `entry[1]` = `"UnknownError"`

Re-derive: `python analysis/scratch/wave15/probe_leads_out.txt` source, or any pefile read of `0x14299fa30`.

### W15-02: `GetRawInputData` return never tested (`GuardRawInputFailure`, shipped)

```
0x141c74193  lea   r9,[rsp+0x30]              ; pcbSize
0x141c74198  mov   dword ptr [rsp+0x30],0x50  ; caller's capacity = 80 bytes
0x141c741a0  lea   r8,[rsp+0x40]              ; pData
0x141c741a5  mov   dword ptr [rsp+0x20],0x18  ; cbSizeHeader
0x141c741ad  mov   edx,0x10000003             ; RID_INPUT
0x141c741b5  call  qword ptr [rip+0xd096bd]   ; -> VA 0x14297d878
0x141c741bb  cmp   dword ptr [rsp+0x40],0    ; tests dwType ONLY
0x141c741c0  jne   0x141c742ff
0x141c741c6  mov   rax,[rsp+0x5c]             ; RAWMOUSE button flags
```

I verified `0x141c741b5 + 6 + 0xd096bd = 0x14297d878`, which the import table resolves to `USER32.dll!GetRawInputData` (IAT rva `0x297d878`). `eax` is never tested. `GetRawInputData` returns `(UINT)-1` on failure; the caller goes straight to the buffer, and the buffer is the **same stack slot the previous call filled**. If the previous contents still say "mouse", the stale button flags and deltas are consumed as live movement.

Status: the **site** is observed; whether the API ever fails in a real session is **candidate**; it needs a boot with the new log line. `GuardRawInputFailure` logs the first intercepted failure, so one session answers it.

### W15-07: a debug gate that cannot be true (`EnableDebugDirectorGate`, shipped but OFF)

```
0x14194d290  41 c6 40 01 01         mov byte ptr [r8+1], 1   ; result type = bool
0x14194d295  b0 01                  mov al, 1                ; success
0x14194d297  49 c7 40 08 00 00 00 00  mov qword ptr [r8+8], 0  ; value = FALSE, always
0x14194d29f  c3                     ret
```

The immediate at `0x14194d29b` (the low byte of the `mov qword [r8+8], imm32`) is `00`. I re-read it: byte `0x00`. Flipping it to `01` makes the condition return TRUE. `FALSE` is not derived from game type: the callback never reads it.

This ships as an **opt-in** key shipped as `0`, because what the debug director branches do to a match is unknown. It is a developer oversight worth exposing, not a fix to turn on blindly.

### W15-03: unbounded redirect chain (backlog, not shipped)

`FUN_141f7dd00` contains `else if (uVar7 < 400)` -> `FUN_141f6fad0(param_1,2,"Redirect code found, attempting redirect to: %s",pcVar10)` -> `FUN_141f7cc50(param_1)` resend, with no hop counter anywhere in the 232-line body. Offline the transport never answers, so a redirect chain cannot form: **zero offline value**. Filed for completeness, not queued.

### W15-04 / W15-05: save and replay (parked)

* `FUN_140dc22d0`: autosave scheduler. State at `+0x68`, countdown ints at `+0x58` and `+0x5c`, tick at `+0x60`, save posted via `FUN_14155d2f0(param_1+0xe,"common","2K18_autosave",...)`.
* `FUN_141984570` / `FUN_1419848e0`: replay ring writers, limit at `+0x3c`.

Both are **parked**, not dismissed. Park reason: any change here can alter persisted player data, and "save data stays intact" is an acceptance criterion this session cannot test (no game run was permitted). Un-park condition: a boot that records autosave call counts and bytes written (`Diagnostics=1` plus a file-size trace), so a change can be judged against a baseline.

### W15-06: allocator entry with 10,718 call sites (lead)

`analysis/scratch/wave15/phys_callers_alloc.txt` records target rva `0x271e50` with 10,718 direct call/jmp sites. That is a fact about the call graph, not a defect. It is the natural first target of a future perf wave, and a warning that a naive change there has an enormous blast radius.

## B2. Round-2 corpus sweep (95174 functions): new candidates

The sweep read every decompiled function in the corpus and looked for shapes that are wrong on their own,
rather than guessing where to look. It is `analysis/scratch/wave15/sweep2_out.txt`; the byte triage of the
table-index hits is `analysis/scratch/wave15/p1_triage_out.txt`.

| pattern | hits | triaged outcome |
|---|---|---|
| P1 unchecked table index `(&PTR_DAT_x)[param_N]` | 11 | **2 genuine**, 3 false positives, 6 untriaged |
| P2 `Sleep(` inside a loop | 93 | not triaged: most are legitimate waits (the shipped C1 fix is one instance of the class) |
| P3 two `memset` of the same base pointer | 101 | not triaged: usually two different regions of one allocation, not redundancy |
| P4 runtime divide inside a loop | 92 | not triaged: modulo in a loop is frequently correct |

The P2/P3/P4 counts are reported so the numbers are on the record, but they are **not findings**: a pattern
match is a hypothesis, and none of those three was verified. Presenting them as defects would be the
"only code matching a keyword" error this project has already paid for once.

### W15-13: unchecked index, 240 callers (`FUN_141418550`)

```
0x141418550  48 89 74 24 10      mov  qword ptr [rsp+0x10], rsi
0x141418555  57                  push rdi
0x141418556  48 81 ec 30 08 00 00  sub rsp, 0x830
0x14141855d  48 63 c2            movsxd rax, edx          ; the caller's int, sign-extended
0x141418560  48 8d 3d 19 75 7b 01  lea  rdi, [rip+0x17b7519]  ; -> 0x142bcfa80
0x141418567  33 d2               xor  edx, edx
0x14141857d  48 8b 3c c7         mov  rdi, [rdi+rax*8]    ; table[index], no bound between
0x141418585  48 85 ff            test rdi, rdi
0x141418588  0f 84 81 00 00 00   je   0x14141860f
0x14141858e  38 17               cmp  byte ptr [rdi], dl  ; dereferences whatever came back
```

The six guard-shaped instructions in the first 40 are all **after** the load (a null test, then a bounded
string scan into a `0x30`-offset stack buffer capped at `0x7ff`). Nothing bounds `edx` first.

Table measured: **60 entries** at `0x142bcfa80`, indices 0..59; `entry[0] -> 0x1430e31a0`, and the string
there is `"Star"`; `entry[60]` reads `e9 99 95 f1 66 0f da 3b`, not a pointer. Corpus reports 240 callers.

**Verdict: candidate, NOT shipped.** The defect shape is proven; **reachability is not**. Establishing that a
caller can pass an out-of-range id means reading what those 240 callers pass, which was not done. Shipping a
clamp on a function that may never see a bad index would be a speculative patch in a project whose entire
method is to refuse those. Next step is a caller-value survey, then the clamp reuses the detour engine
extension already added for W15-01: the site is detourable (13-byte prologue, no RIP-relative operand).

### W15-14: unchecked index, 6 callers (`FUN_1403051d0`)

`(&PTR_DAT_142d83a70)[param_5]` with **zero** guard-shaped instructions in the first 40. Lower caller count
than W15-13 and the same unestablished reachability. Filed as a candidate; not shipped.

### Closed by triage (false positives, recorded so they are not re-found)

* `FUN_1405b9cd0`: **bounded**: `cmp edx, 0x1a; jae` before the table load (26 entries).
* `FUN_1413c8150`, `FUN_1413c82d0`: the matched construct is a pointer-range comparison in a list walk
  (`cmp rax, r9`), not a table index. Not the P1 class.

## C. What this wave deliberately did NOT claim

* No in-game measurement of anything. Frame time, load time, stalls and memory are **unverified** (see `W15-PERF-SHEET.md`).
* No save/state integrity test. **Unverified.**
* No end-to-end playthrough of any mode. **Unverified** (see `W15-REGRESSION-MATRIX.md`).
* W15-02's trigger is **candidate**, not confirmed: the failure path has never been observed firing.
* W15-04/W15-05 are **parked**, which is not a clean bill of health.

## B3. Wave-16 reachability verdicts: W15-13 closed, W15-14 promoted

This is the caller survey that was named as the missing step for both findings. It needed two corrections to
itself before it produced anything usable, and both are recorded because both mattered.

### B3.1 Two errors in the first attempt

1. **Wrong address set.** The corpus `callers` list names the *calling function*, not the call instruction. The
   first pass therefore read "the last write to the index register in the first 0x120 bytes of some function",
   which is not the argument. Fixed by scanning `.text` for `E8 rel32` targeting the callee, which yields real
   call sites: **224** for W15-13 (the corpus listed 240 calling functions; the gap is unexplained but small).
2. **Wrong register for W15-14.** Its pattern is `(&PTR_DAT_142d83a70)[param_5]`, so the index is the **fifth**
   argument (`r9d`), not `edx`. The first pass measured `edx` and was void. A second pass also counted
   `cmp`/`test` as writes; compares do not write.

### B3.2 W15-13: `FUN_141418550`, 224 call sites: **not reachable. Do not ship.**

Table measured at **60 entries** at `0x142bcfa80`. Every index that could be attributed to a call site is a small
constant, all inside `[0, 59)`:

```
xor edx, edx   x143        mov edx, 1  x18        mov edx, 6  x6        mov edx, 9  x5
literal immediates: 17, 34, 38, 39, 40, 42, 43, 48, 55
```

172 "loaded/computed" attributions resolve to those four constant forms, and 26 literal immediates add up to 198 of
the 224 sites; the remaining 26 have no write to `edx` in a 0x60-byte window and are not claimed either way. **No
caller passes a computed or memory-sourced index.**

Verdict: hardening-only, exactly like W15-01. **And unlike W15-01 it should not be shipped**, because the cost is
asymmetric: W15-01's function sits in an error path, while this one has 224 call sites and would take a detour on
every one of them to guard an index that is never wrong. A patch that adds hot-path overhead for an unreachable
defect is a worse trade than the defect.

### B3.3 W15-14: `FUN_1403051d0`, 6 call sites: **promoted to a real candidate**

Table measured at **20 entries** at `0x142d83a70`. Four of the six call sites pass a value that is not provably
bounded, and there is **no compare involving `r9`** anywhere in the window before any call, no inlined guard:

| call site | last write to `r9d` | bounded? |
|---|---|---|
| `0x1402a838d` | `mov r9d, r15d` | no: from another register |
| `0x1402a8cd1` | none in 128 bytes | unknown: set further back |
| `0x1402ac2f8` | `mov r9d, dword ptr [r13 + 0xc]` | **no: loaded from memory** |
| `0x1402ad9ea` | `mov r9d, dword ptr [r13 + 0xc]` | **no: loaded from memory** |
| `0x1402adb4d` | `mov r9d, dword ptr [r14 + 0x14]` | **no: loaded from memory** |
| `0x1403cdbe3` | `xor r9d, r9d` | yes (0) |

The two memory-sourced forms (`[r13+0xc]`, `[r14+0x14]`) are dwords read from structures, so the call site carries
no evidence that they stay under 20. That is the difference between this and W15-13: there, every index was a
literal; here the property is not visible at the call site. The callee itself has no guard either (measured in the
earlier sweep: 0 guard-shaped instructions in its first 40).

**Verdict: reachability unresolved, not disproven: and that makes it the shippable candidate.** The missing piece
is now specific: trace the producer of the field at `[r13+0xc]` (and `[r14+0x14]`) and see whether anything bounds
it. If not, `FUN_1403051d0` gets the same clamp treatment as W15-01, and the engine support for it already exists.

### B3.4 What this changes about the backlog

| finding | before | after |
|---|---|---|
| W15-13 | candidate, reachability unknown | **closed**, not reachable; explicitly not to be shipped |
| W15-14 | candidate, 6 callers, no guard | **promoted**: 4 of 6 sites unbounded, producer trace is the last step |

## B4. Wave 16: W15-14 landed, and two defects in my own work

### B4.1 Correction: B3.3 named the wrong instruction

The brief I wrote for the implementation said the defect was `movsxd r15, r9d` at rva `0x3051f6`. **That is not
what is at that address**, and the byte re-assertion the work order required caught it before anything was written:

| rva | bytes | what it actually is |
|---|---|---|
| `0x3051f6` | `48 89 85 70 02 00 00` | `mov qword ptr [rbp+0x270], rax`; the **/GS cookie store** |
| `0x3051fd` | `48 63 9d f0 02 00 00` | `movsxd rbx, dword ptr [rbp+0x2f0]`; **the real index** |
| `0x30520e` | `4d 63 f9` | `movsxd r15, r9d`; a *different* index, and this one **is** guarded |
| `0x305482` | `4d 8b 8c db 70 3a d8 02` | `mov r9, [r11+rbx*8+0x2d83a70]`; table read |
| `0x305507` | `49 8b 84 db 70 3a d8 02` | `mov rax, [r11+rbx*8+0x2d83a70]`; table read |

So the fifth argument reaches the body-part table through `rbx`, with **no comparison on `rbx` anywhere**, while the
argument the brief pointed at is already bounds-checked before it indexes a different table at rva `0x2bb7038`.
Clamping the value the brief named would have guarded an already-guarded value and left the overrun open.

**This is the second time in this stretch that a claim of mine survived only until it was checked against bytes.**
The rule that caught it (assert the exact expected bytes before writing) is the reason it cost a work order and
not a shipped defect.

### B4.2 W15-14 shipped as `ClampBodyPartIndex`

| | |
|---|---|
| key | `ClampBodyPartIndex`, shipped `1` in `WPatch.ini` |
| site | head detour at rva `0x3051d0`; stolen window **13 bytes** (eight pushes), no RIP-relative operand, so the existing engine handles it with no new relocation |
| behaviour | clamps the fifth argument into `[0, 19]`; re-derives the table length at install time and **refuses unless it reads 20**; refuses on byte drift; own status row and log line |
| status | **hardening, reachability unproven**: stated in the code comments and in the INI prose, exactly as for `ClampErrorNameIndex` |

Because the table's contents are creation-suite body-part names (`Chest`, `Stomach`, `Biceps`, `Nose`, `Muzzle`,
`Eyes`...), the index domain is user-facing appearance data: the same class of input that arrives from imported or
modded creations. That raises the plausibility of an out-of-range index without demonstrating one.

**Not verified:** the hook has never run, no game launch. The engine's acceptance of this exact 13-byte window was
proven separately on the real bytes (`detour: 13 stolen, 13 emitted`, tail `ff 25 00 00 00 00`, unhook restored),
but live behaviour is unverified.

### B4.3 New defect found in WPatch itself: the refusal line said nothing

`wp_vformat` handled `%s %S %d %i %u %x %X %p %llu %%` and parsed only `l` modifiers. **It had no field width.**
So `%02x` fell through to `default:` and emitted the literal characters `%`, `0`, `2`, `x`.

The consequence was not cosmetic. `patches.cpp` builds its byte-drift refusal message from `%02x`:

```
"patch: REFUSED rva 0x%x - bytes drifted (expected %02x %02x %02x %02x, found %02x %02x %02x %02x)"
```

That is the one line that tells you **which bytes moved** when a game update breaks a patch. Every refusal ever
logged printed `expected %02x %02x ...` with no bytes in it.

Fixed: width is now honoured for `%x %X %u` (zero-padded when written with a leading `0`, space-padded otherwise),
and the header comment records that width is deliberately **not** applied to `%s %S %d %i %p`, rather than quietly
differing from printf. Five selftest checks pin it, including the refusal line's exact shape:
`"(expected 08 0b, found 0d 0e)"`.

This one came out of the implementation work as an incidental observation and is worth more than the patch it was
found alongside: it was silently degrading every future diagnosis.

### B4.4 Build state after wave 16

| | wave 15 | wave 16 |
|---|---|---|
| selftest | 186 passed | **192 passed, 0 failed** |
| contract keys | 19 | **20** |
| SEH barriers | 18 | 19 |
| ASI | 86,528 B ,  `e2666a8db1ed967c` | **91,136 B ,  `5b4c3cff9d7b49fd`** |
| build id | `0xc1c5c104` | **`0x4c4c2aaa`** |
| gates | 16 passed, 1 failed | **16 passed, 1 failed**: G6 only |

G6 remains the documented, correct failure: the deployed ASI is the older `e2666a8d` build and the deployed INI is
the author's `Diagnostics=1` copy (`1acbabb7`). Nothing was deployed; the game folder is untouched.
