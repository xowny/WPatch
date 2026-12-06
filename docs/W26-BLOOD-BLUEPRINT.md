# WWE 2K26 -> 2K23 Blood Port Blueprint

**Feature:** `DirectorCondition_PlayerType_IsBleeding` (2K26) -> WWE 2K23 via the WPatch ASI.
**Method:** disassembly-first. Every address claim below quotes the raw instruction bytes it rests on (source scratch: `analysis/scratch/w26/blood/`, steps 01-38). A claim without bytes is labeled `[INFERENCE]`.
**Parents:** builds on `W26-PORT-FEASIBILITY.md` section 2a/R3 and `W26-IMPROVEMENT-SWEEP.md` delta #2.

Exes: 2K26 `WWE2K26_x64.exe` (1.02 GB, code in `.impdata`, strings in `.xdata`, obfuscation in `.00cfg`/`.bind`), base `0x140000000`; 2K23 `WWE2K23_x64.exe` (60.6 MB, `.text`/`.rdata`/`.data` + BSS tail, obfuscation in `.bind`), same base.

---

## 1. The 2K26 feature, decoded

### 1.1 Registration (name -> pool block)

`DirectorCondition_PlayerType_IsBleeding` is registered by a 6-step inline sequence inside the 2K26 registration mega-function (cluster `0x140484548..0x14048476e`), identical in shape for every condition:

```
0x1404845bf  488d150a43de03    lea rdx,[rip+0x3de430a]  ; 'DirectorCondition_PlayerType_IsBleeding'
0x1404845c6  488d0de3d98e04    lea rcx,[rip+0x48ed9e3]  ; block 0x144d71f80 +0x00
0x1404845cd  e8be956200        call 0x140aadb90         ; name-hash writer
0x1404845d2  488d0577490e02    lea rax,[rip+0x20e4977]  ; -> 0x142568f50 (evaluator)
0x1404845d9  488905d8d98e04    mov [rip+0x48ed9d8],rax  ; block +0x08 handler slot
0x1404845e0  c605d9d98e0401    mov byte [rip+0x48ed9d9],1 ; block +0x10 enabled
```
short-name `IsBleeding` hash: `488d150343de03` @ `0x1404845ee`; owner `Player` hash registered after (`488d152a23cd03` family, @ `0x1404846eb`).
Block base derived from the two rip displacements: **`IsBleeding` block = 0x144d71f80**, directly after `IsNoBlood` (block 0x144d71f50, same stride 0x30). The pool lives in 2K26's `.reloc` **section range, file-unbacked (pure BSS)**: `VA 0x144d71fb0 -> section .reloc, file-backed: False` (05_evaluators.txt).

### 1.2 The IsBleeding evaluator: 0x142568f50

```
0x142568f50  8b4208            mov eax,[rdx+8]          ; player id from params
0x142568f53  85c0              test eax,eax
0x142568f55  784a              js  fail
0x142568f57  3b05fbef5402      cmp eax,[rip+0x254effb] ; -> 0x144ab7f58 (player count)
            ...                js/jge fail
            lea rdx,[image base]
            mov ecx,[rdx+rax*8+0x4ab775c]   ; id -> index
            mov rcx,[rdx+rcx*8+0x4a3bdf0]   ; index -> player object
            cmp byte [rcx+0x1738],0
            setne al                        ; >>> IsBleeding = (player+0x1738) != 0
            mov byte [r8+1],1
            mov dword [r8+8],eax            ; result slot
            ret
```
**ABI (both games):** `rdx` = params (`[rdx+8]` = player id), `r8` = result object -> dword `[r8+8]` = result, byte `[r8+1]` = 1, `al` = 1 on success.

### 1.3 The bleed state: player +0x1738 is a LEVEL byte, not a bool

- Writer: `0x140f0e09a  44889038170000  mov byte [rax+0x1738],r10b` (in accessor cluster fn 0x140f0d95d; the same cluster writes head/body FX parameters around it).
- Level evidence: `0x140f0e65f  4180bf3817000003  cmp byte [r15+0x1738],3`; a consumer branches on the **value** being 3 (max bleed), so the byte is a 0-3 escalation level.
- Dword readers also exist (`0x14101ea6d  83ba3817000001  cmp dword [rdx+0x1738],1`; `0x14101ea87  c7833817000001000000  mov dword [rdx+0x1738],1`), and a movzx copy `0x141292f52  0fb68738170000`. Reset writer at `0x14233fdb2`.
- 2K26 `IsNoBlood` evaluator (0x142568eb0) is semantically distinct (age gate: player+0xA0 >= 8 combined with global `[0x144a4a798]` + player+0x284); proving `IsBleeding` is **new per-player state**, not a re-labeled `IsNoBlood`.

### 1.4 2K26 consumers: string-keyed FX-event binder

The decal/drip side of the feature is driven by a string-keyed FX-event system:
- `BloodDecal_Start` registered via binder factory **0x1417005b0** at `0x1416dcf27`; `BloodDecal_Stop` via **0x1416f7b70** at `0x1416dcf3d`; parameter helper **0x1416cfed0** (`09_fx_binder.txt`).
- The Start binder allocates a 0x224-byte object, stamps vtable stub 0x1404bc070, publishes via 0x141703840/0x1414acef0, and embeds the event name: `0x141700604  488d0595c09302  lea rax,[rip+0x293c095] ; 'BloodDecal_Start'`.
- Same registry vocabulary covers `GreenMist_Start/Stop`, `Mist_Color_R`, `WorldPositionX`, `GroupID`, `HeadBloodLevel`/`BodyBloodLevel` params (`HeadBloodLevel`/`BodyBloodLevel` binders in the same cluster, 08_producer_fns.txt step B).

---

## 2. The 2K23 substrate

### 2.1 Condition registration mega-function and the descriptor pool

One mega-function `0x14017861c..0x14017d55a` registers ALL 2K23 Director conditions (17_pool_walker: 1441 rip refs, 1032 distinct targets inside it):

```
0x14017861c  488d0ce1296e04    lea rcx,[rip+0x46e29e1]  ; -> 0x14485b004 (pool root hash)
0x140178623  e8686c3a00        call 0x14051f290
0x140178628  488d1579b4f402    lea rdx,[rip+0x2f4b479]  ; 'Match'
0x14017862f  488d0dd2296e04    lea rcx,[rip+0x46e29d2]  ; -> 0x14485b008 ('Match' parent hash)
```
Tail: last block zero-init via `call 0x140221e70` at `0x14017d509`/`0x14017d53d`, then `lea rax,[0x14485d038]; mov rdi,rax; xor eax,eax; mov ecx,0x28; rep stosb` @ `0x14017d542..0x14017d553` (`f3aa`), `add rsp,0x20; pop rdi; ret` @ `0x14017d55a` (30_megafn_end.txt).

Example registration (IsNoBlood, the closest 2K23 relative of the 2K26 feature):
```
0x14017b83e  488d15b3e0fd02    lea rdx,[rip+0x2fde0b3]  ; 'DirectorCondition_PlayerType_IsNoBlood'
0x14017b845  488d0d440c6e04    lea rcx,[rip+0x46e0c44]  ; -> 0x14485c490 (block base)
0x14017b84c  e83f3a3a00        call 0x14051f290         ; name hash -> block+0x00
0x14017b851  488d0508847e01    lea rax,[rip+0x17e8408]  ; -> 0x141963c60 (evaluator)
0x14017b858  488905390c6e04    mov [rip+0x46e0c39],rax  ; -> 0x14485c498 (block+0x08)
0x14017b85f  c6053a0c6e0401    mov byte [rip+0x46e0c3a],1 ; -> 0x14485c4a0 (block+0x10)
0x14017b866  c605340c6e0400    mov byte [rip+0x46e0c34],0 ; -> 0x14485c4a1 (block+0x11)
```

**Descriptor block layout (stride 0x30, both games):** `{+0x00 name-hash, +0x08 handler ptr, +0x10 enabled byte, +0x11 byte, +0x14 short-name hash, +0x18 owner hash ('Player'), +0x1c dword, +0x20 qword, +0x28 qword}`; Object-family tail blocks (idx 167-170) additionally populate +0x20/+0x28.

**Hash function 0x14051f290 = CRC-variant (NOT FNV):** `b8ffffffff` init `eax=-1`; table via `lea rdi,[rip+0x2703c7f]` @ 0x14051f2ba -> table 0x142c22f40; loop `movzx r8d,al; xor r8,rdx; shr eax,8; xor eax,[rdi+r8*4]`; final `not eax; mov [rcx],eax` @ 0x14051f303-5 (20_dispatch.txt). Distinct from the inline FNV-1a hasher 0x1406407e0 (`movabs 0xcbf29ce484222325; imul 0x100000001b3`) used for gameplay-event *parameters*. An ASI needing a condition name-hash must **call 0x14051f290**, not re-implement it.

### 2.2 Full 2K23 condition vocabulary: 171 blocks, no IsBleeding

`37_block_table.txt` (full table; generated by walking the mega-fn's name-lea -> block-lea -> hash-call triples): pool `0x14485b020..0x14485d000`, **171 blocks**, stride 0x30. Representative rows:

| idx | block | condition |
|----|--------|-----------|
| 0 | 0x14485b020 | MatchType_Holiday |
| 21 | 0x14485b410 | MatchAverageHealthType_Value |
| 46 | 0x14485b8c0 | MatchRulesType_FallsCountAnywhere |
| **66** | **0x14485bc80** | **MatchWinConditionsType_FirstBlood** |
| 79 | 0x14485bef0 | PlayerType_VitalityShield |
| 84 | 0x14485bfe0 | PlayerType_Dizzy |
| **109** | **0x14485c490** | **PlayerType_IsNoBlood** |
| 112 | 0x14485c520 | PlayerType_InjurySeverity |
| 129 | 0x14485c868->blk 0x14485c850 | PlayerType_HasMomentum |
| 133 | 0x14485c910 | PlayerType_NumAlliesInPlace |
| 142 | 0x14485cac0 | PlayerHealthType_Color |
| **163** | **0x14485ceb0** | **TestTypeType_TestPropertyNoParams** (dormant dev-test) |
| 164-166 | 0x14485cee0..0x14485cf40 | TestProperty 1/2/4-param (dormant dev-test) |
| 167-170 | 0x14485cf70..0x14485d000 | History/Player/PlayerByName/PlayerByPersona objects |

**There is no bleeding-named condition anywhere in 2K23's Director vocabulary** (grep over all 171 names: zero `Blood`-family except win-condition `FirstBlood` and `IsNoBlood`). The PlayerType family spans idx 79-133: the natural home where 2K26 inserted `IsBleeding` (2K26: IsNoBlood block 0x144d71f50, IsBleeding block 0x144d71f80, adjacent).

### 2.3 IsNoBlood evaluator 0x141963c60: the ABI template for any ported condition

```
0x141963c60  8b4208            mov eax,[rdx+8]          ; player id
0x141963c67  3b053b2d9402      cmp eax,[rip+0x2942d3b] ; -> 0x1442a69a8 (player count)
0x141963c6f  488d158ac369fe    lea rdx,[rip-0x1963c76] ; -> image base 0x140000000
0x141963c76  8b8cc2ac612a04    mov ecx,[rdx+rax*8+0x42a61ac] ; id -> index
0x141963c7d  83f940            cmp ecx,0x40            ; index cap
0x141963c82  488b8cca20bf6a03  mov rcx,[rdx+rcx*8+0x36abf20] ; player object
0x141963c8f  486381b0000000    movsxd rax,[rcx+0xb0]   ; character id
0x141963c98  388c102c1b8903    cmp byte [rax+rdx+0x3891b2c],cl ; IsNoBlood per-character bitfield
0x141963ca6  0f95c1            setne cl
0x141963ca9  49c7400800000000  mov qword [r8+8],0
0x141963cb1  41894808          mov dword [r8+8],ecx
```
**2K23 global layout (the port's lookup table):** player count `[0x1442a69a8]`; id->index `[base+0x42a61ac + id*8]` (cap 0x40); object table `[base+0x36abf20 + idx*8]`; char id `[obj+0xb0]`; **IsNoBlood bitfield `[base+0x3891b2c + charid]`**: byte-per-character. 2K26 equivalents: count `[0x144ab7f58]`, map `[base+0x4ab775c+id*8]`, objects `[base+0x4a3bdf0+idx*8]`, bleed level `[obj+0x1738]`.

### 2.4 The 'Blood' gameplay-event chain: 2K23's native producer (HOOK A)

2K23 already has a blood *spawn* pipeline, driven by a registered gameplay event with string parameters:

```
'OriginPart'  lea @ 0x1406236fd ; 'BloodChance' lea @ 0x1406236ec
'BloodTarget' lea @ 0x1406236cb ; 'Blood'       lea @ 0x14062370b
0x140623712   498bcc            mov rcx,r12
0x140623715   e8c6d0100         call 0x1406407e0  ; inline FNV-1a parameter binder
```
Handler `OnBlood` **0x140629d50** (`48895c2408` prologue): extracts target + part, then
`0x140629d7b  e8f0eaf6ff  call 0x140598870`.

Worker **0x140598870** (`4053` push rbx prologue):
```
0x140598885  488b9110020000    mov rdx,[rcx+0x210]   ; match struct
0x1405988a6..0x1405988cf        target resolution via [rdx+0x3d0]/[r10+0x1c50]
0x1405988cf  4183f801           cmp r8d,1            ; part: 0 head / 1 body
0x1405988e7  ba54416159         mov edx,0x59614154   ; 'TaT' magic
0x1405988ec  e8dfaa6d01         call 0x141c733d0     ; lookup
0x140598917  807a1804           cmp byte [rdx+0x18],4 ; gate
0x14059891f  c644242038         mov byte [rsp+0x20],0x38
0x140598929  885c2421           mov byte [rsp+0x21],bl ; bl = chance byte
0x140598930  ff90c0000000       call [rax+0xc0]       ; >>> blood spawn, vtable slot 0xc0
```
**Every blood spawn funnels through the `[rax+0xc0]` dispatch at 0x140598930** with args `(0x38, bl)` = (event id 0x38, chance). This is the port's producer hook point.

FX worker **0x140598950** (separate fn, 0xd9 bytes after worker): reads params `AttackOn`/`AttackOff` via 0x1414e2f90, spawns FX via `call 0x140602210` @ 0x140598bc6 and `call 0x1406022e0` @ 0x140598c6f (magic 0x53334d57). (15_23_worker_tail.txt)

### 2.5 Decal/texture path

- `'liquid decal cb'` callback registered: `0x140798619  488d05b89a6402  lea rax,[...]`; `call 0x141aa9cf0` @ 0x14079865f.
- `BloodDecalArray.tex`: `0x140e0f919  488d15a027fd01  lea rdx,[...]`.
- `CutsceneBloodTexture` lea @ 0x14079820f; `bloodEnabled` (a config/global gate) lea @ `0x141118425  488d152c52f501`; `first_blood` animation-bank lea @ `0x1405d0db0  4c8d15e9ea7f02`.

### 2.6 Instance pool and decay

- `Director2_InitGame` **0x14191bbb0** (path string `Director2.cpp`; `'Director2_InitGame'` lea @ 0x14191bc02): memsets the **instance pool 0x14485d060..0x14485d268 (0x208 bytes)**; `lea rcx,[0x14485d060]` sites 0x14191bc2c/0x14191bf39. Same in `Director2_InitModule` 0x141933b20 (sites 0x141933cac/0x141934028).
- Decay loop: `0x14191c2ee  4c8d350b3d6efe  lea r14,[image base]`; float array read `0x14191c3a7  c4c17a1084c668d08504  vmovss xmm0,[r14+rax*8+0x485d068]` (instance pool +8); bounds `0x14191c38d  44393dcc0ef402  cmp [0x14485d260],r15d` + `0x14191c3bf  3b0d9b0ef402  cmp ecx,[0x14485d260]`.

### 2.7 Dispatch: the definitive negative proof

**Plain code never reads the descriptor pool.** The authoritative linear capstone sweep (25_full_sweep, resync-capable, `.text`+`.bind`) found **1554 pool-targeting instructions; 1548 inside the registration mega-fn; only 6 outside**, and all 6 touch only the *instance-pool tail* (the two InitGame/InitModule memsets x2 sites each + the decay-bound compares listed in 2.6). The u32 image-base-rel scan's 7 apparent "hits" (31) were **all misaligned decodes** inside `c785...` stack-store immediates, re-verified in 32/33 (e.g. the "real stream" at 0x1411a4739 is `c7850002000020813ee4`), none are pool accesses. Additionally: `.reloc` has **714,231 fixups, 0 in the pool range** (36_dispatch_locate); `call/jmp [rip+X]` targeting pool: **0**; raw `.data` qword pointers into pool: **0**; direct call/jmp to evaluator 0x141963c60: **0**.

**The dispatcher is obfuscated.** 2K23's `.bind` section (VA 0x144d02000, vsz/raw 0x32718, exec+read, non-writable) decodes as garbage from `.text`-style alignment (no CC pads, scrambled stream) yet receives **22 direct `call` sites from `.text`** (38_bind_refs, e.g. `0x140599e84 -> 0x144d070e0`, `0x140d0b0ed -> 0x144d0b10a`, `0x14188b4b0 -> 0x144d0b4c2`). One decodable island, `0x144d15251  b880b38504  mov eax,0x485b380`, is an image-base-relative immediate of descriptor block idx 18 (`DirectorCondition_MatchType_RivalryIntensity`, 0x14485b380), i.e. the obfuscated dispatcher **locates descriptor blocks by image-base-rel offset/name-hash, with lookup scope fixed to the contiguous registered pool**. The same architecture shows in 2K26: `.00cfg` stubs hold 17 single pool references (24_26_readers.txt; virtualized stubs at slots like 0x144d71cfa, 0x144d7270d), while all 753 plain refs sit inside the registration mega-fn region.

**Pool occupancy is FULL:** descriptor pool `0x14485b020..0x14485d038` (171 blocks), instance pool `0x14485d060..0x14485d268`, then immediately other subsystems' globals. The 3 "slack" blocks at `0x14485d268..0x14485d2f8` are **referenced 12 times** by UserManagement code (`0x14485d268`: sites 0x1402323b3/0x1402323b4/0x140234635/0x140234640/0x140234636/0x140234641/0x14023465e/0x14023465f/0x140234674/0x140234675; `0x14485d270`: 0x1419483fb/0x14196e333); 0 u32 refs, 0 pointers (35_slack_check). **Zero free blocks exist inside the contiguous Director region.**

---

## 3. Port design (WPatch ASI)

> One-liner: **Hook 2K23's native 'Blood' spawn (vtable dispatch @ 0x140598930) to accumulate an ASI-owned per-player bleed LEVEL 0-3 (gated by the IsNoBlood bitfield), surface it to Director scripts only via a risky dormant-condition handler-slot hijack, and drive drips/decals through 2K23's own liquid-decal path; because appending a new condition block to the pool is provably impossible.**

### 3.1 HOOK A (core, low risk): producer -> ASI bleed level

- Detour the **call site `0x140598930` (`ff90c0000000`, `call [rax+0xc0]`)** (or the worker entry 0x140598870) in a trampoline that first lets the original call run, then:
  1. Resolves the target player through the same globals as the worker (match struct `[ctx+0x210]`, target chain `[x+0x3d0]`/`[x+0x1c50]`), or more cheaply, captures the resolved `rcx` at the call site.
  2. Maps player -> char id (`[obj+0xb0]`, tables from 2.3) and checks the **IsNoBlood bitfield `[base+0x3891b2c+charid]`**: if the character is flagged no-blood, keep level 0 (mirrors 2K26, where the FX and IsBleeding state respect no-blood characters).
  3. On each spawn event, increments an ASI-owned `u8 level[0x40]` array (part 0 head = +2 to mirror 2K26's head-first escalation, part 1 body = +1, clamped 0-3: calibrated against 2K26's `cmp [r15+0x1738],3` ceiling), with a decay tick mirroring 2K23's instance-pool decay cadence (the `0x14485d260`-bounded loop in Director2) so blood dries/fades as in 2K26.
- This reproduces the 2K26 **state** (`player+0x1738` level) without touching any game structure: state lives in the ASI, keyed by the game's own char id; robust across the 0x40-indexed player table.

### 3.2 Director integration: NOT PORTABLE by registration; optional risky hijack

**Appending a `DirectorCondition_PlayerType_IsBleeding` block is impossible in 2K23** (evidence, 2.7):
1. No free pool space: 171/171 blocks contiguous, tail owned by instance pool; the only 3-block gap (0x14485d268..0x14485d2f8) is referenced 12x by UserManagement code.
2. The dispatcher that resolves condition names to blocks lives in the obfuscated `.bind` section (2K26: `.00cfg`), reads blocks by image-base-rel offset/name-hash, and its lookup scope is fixed to the contiguous registered pool; a block appended anywhere else would never be found.
3. No static reader, no reloc, no pointer table exists to interpose: 0 direct calls, 0 `call [rip]`, 0 relocs, 0 raw pointers into the pool.

The blueprint therefore **does not** port condition registration. Optional high-risk alternative for script-level visibility (only if a concrete 2K23 shipped script is later proven to reference a dev-test condition):
- **Hijack the handler slot of a dormant dev-test condition**, e.g. `DirectorCondition_TestTypeType_TestPropertyNoParams`, block 0x14485ceb0, handler slot `[0x14485ceb8]`. Overwrite that slot at ASI init with an ASI evaluator replicating the 0x141963c60 ABI (section 2.3: `rdx`=params, player id `[rdx+8]`, result dword -> `[r8+8]`, `[r8+1]=1`, `al=1`) that returns the ASI bleed level for the player. Scripts would then query `TestPropertyNoParams` as a pseudo-IsBleeding.
- **Risk flag:** whether any shipped 2K23 script/sequence actually evaluates the TestProperty conditions cannot be verified statically (evaluation happens through the obfuscated dispatcher at runtime); if none does, the hijack is inert. Treat as optional, verify in-game with a script debugger/log before relying on it.

### 3.3 HOOK C: level-driven FX through 2K23's own decal path

2K26's string-keyed FX-event binder (`BloodDecal_Start/Stop`, `HeadBloodLevel`/`BodyBloodLevel` params) has **zero substrate in 2K23** (section 4). Instead:
- Drive periodic drip/decal spawns from the ASI bleed level by invoking 2K23's **own** liquid-decal machinery: the `0x141aa9cf0`-registered 'liquid decal cb' (registration site 0x14079865f) with `BloodDecalArray.tex` (0x140e0f919), gated by the `bloodEnabled` global (0x141118425) so user settings still apply.
- Frequency/intensity thresholds keyed to the ASI level array (e.g. level >=2 starts drip timer, level 3 adds floor decals), mirroring 2K26's escalation semantics.
- Do **not** attempt to call FX by event-name strings, that registry does not exist in 2K23.

### 3.4 FirstBlood: the native integration surface

2K23 already ships `DirectorCondition_MatchWinConditionsType_FirstBlood` (idx 66, block 0x14485bc80) and a `first_blood` animation bank (lea 0x1405d0db0) plus `StateTransitionFirstBloodPin` (rdata string). First-blood win semantics should ride these natives untouched; the ASI's bleed level can additionally be used (read-only) by any future WPatch feature that wants "first wrestler to reach level >=1", but the game's own FirstBlood condition remains the authoritative match-logic source.

### 3.5 Init/unload discipline

- All hooks installed after `Director2_InitGame` (0x14191bbb0) has run (pool initialized), e.g. by hooking a post-init point; the ASI must re-check the pool's `IsNoBlood` name-hash slot (read `[0x14485c490]`, verify it equals the CRC of `'DirectorCondition_PlayerType_IsNoBlood'` computed by calling 0x14051f290 on a scratch buffer) as a build-sanity gate before installing anything, if the hash mismatches, the exe build moved and every RVA must be re-derived.
- State array cleared on match teardown (hook the same lifecycle point Director2 uses for the instance-pool memset).

---

## 4. Not portable: with proofs

| 2K26 element | 2K23 evidence | Verdict |
|---|---|---|
| FX-event binder vocabulary (`BloodDecal_Start/Stop`, `GreenMist_*`, `Mist_Color_R`, `WorldPositionX`, `GroupID`, `PostProcess_Stop`, `ColorFilter_Start`, `BloomControl_Start`, `VideoOverlay_Start`, `TableParticleEmitter_Start`) | **0 occurrences of every string** in 2K23 (09_fx_binder presence table, 2K26=1 / 2K23=0 for each) | Not portable, no registry to receive them |
| `HeadBloodLevel`/`BodyBloodLevel`/`SimpleBloodDecal`/`BloodOrigin` param names | **0 occurrences** in 2K23 (16_presence/09) | Not portable |
| `IsBleeding` condition name & pool block (0x144d71f80) | 0 occurrences of `IsBleeding`; pool full 171/171, no free block, slack owned by UserManagement (section 2.7) | Not portable by registration |
| Condition-pool block append / new registration | dispatcher obfuscated in `.bind` (2K23) / `.00cfg` (2K26), 0 static readers, 0 relocs in pool (714,231 total), 0 pointer tables, lookup scope = contiguous pool | Not portable |
| `player+0x1738` bleed-level byte itself | no byte-slot readers/writers of 0x1738 exist in 2K23 (06_writers/12 scans; 2K23 uses the per-character IsNoBlood **bitfield** base+0x3891b2c instead) | Not portable as a struct field: replaced by ASI-owned level array |
| 2K26 pool static patching | 2K26 pool is file-unbacked (.reloc-range BSS: `0x144d71fb0 file-backed: False`); 2K23 pool likewise BSS (.data virtual tail beyond raw 0x3657000) | Static exe patch impossible in both; runtime ASI detours required |

## 5. Controls (scanner validity)

- 2K26: `bink2w64.dll` 0 ptr/0 lea, `oo2core_9_win64` 0/0 (negatives); `kernel32.dll` 5 leas (positive).
- 2K23: `bink2w64.dll` 0/0 (negative); `kernel32.dll` 5 leas + `first_blood` animbank lea 0x1405d0db0 (positives).
- Scanner not blind: positives found where expected, negatives confirmed absent.

## 6. Verification ladder for implementation (T001 follow-up)

1. Static: re-derive every RVA via the byte sequences quoted here on the target exe build; abort on mismatch.
2. Boot: ASI loads, logs pool sanity gate (IsNoBlood hash check via 0x14051f290).
3. In-match: land >=3 strikes on a bleeding-enabled character (e.g. Mankind) -> ASI level array increments 0->3, logged per event at hook site.
4. IsNoBlood-gated character (e.g. a no-blood CAS) -> level stays 0.
5. Level >=2 -> drip FX fires through the 0x141aa9cf0 decal path with BloodDecalArray.tex visible; level resets on match teardown.
6. FirstBlood match type still resolves first blood via the game's own condition (idx 66).

BYTE-VERIFIED-RVAS
