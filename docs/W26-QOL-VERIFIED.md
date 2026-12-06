# W26-QOL-VERIFIED: Portability verdicts for the 12 improvement-sweep deltas (evidence phase)

Board task T001(d), gate W6. Companion docs: `W26-IMPROVEMENT-SWEEP.md` (ranked deltas),
`W26-PORT-FEASIBILITY.md` section 7 (conditions are code-registered). Delta 2 (bleeding) is owned
by a separate wave and is excluded here.

Method: reference-shape analysis; for every family member we count (i) **data-pointer
slots** (qword in a string-pointer run -> data-table row) and (ii) **RIP-relative `lea`
code sites** (-> code-referenced). Negative controls passed in both exes before any count
was trusted (`kernel32.dll` lea=5 both; `Play_sfx_stretcher_fall_impact` ptr=1 both;
`bink2w64.dll` 0/0 both). Load-bearing claims were then disassembled (Capstone x64).
Scratch evidence: `analysis/scratch/w26/qol/` (`shape_2k23.txt/.json`, `shape_2k26.txt/.json`,
`q3_followups.txt`, `histnext_only26.txt`, `drct2_table_23.txt`, `drct2_table_26.txt`).

Executables: 2K23 `WWE2K23_x64.exe` (ImageBase 0x140000000, 60,611,944 B, 9 MSVC
sections; `.text` VA 0x140001000 sz 0x297b400, `.rdata` VA 0x14297d000) and 2K26
`WWE2K26_x64.exe` (ImageBase 0x140000000, 1,020,004,120 B, 22 non-MSVC sections; code
in `.impdata` VA 0x140001000 sz 0x37e2000 and `.00cfg` VA 0x1452a5000; most strings in
`.xdata` #1 VA 0x1437e3000; sections must be keyed by flags, not names).

---

## 1. The settings-registry shape answer (delta 3's core question)

**How does 2K23 host "settings"?** As contiguous qword string-pointer runs in `.rdata`:
pure data, no per-row code. Census: 160 runs of >=8 slots in 2K23 `.rdata`. The game's own
name tables (all ptr=1/lea=0 per row):

| Table | VA | n |
|---|---|---|
| Wwise event names | 0x142c17640..0x142c22f18 | 5915 |
| directordb event names (SNAKE_CASE) | 0x142c23340..0x142c23b30 | 254 |
| CAW part categories (long names) | 0x142bb79e0..0x142bb7cd8 | 95 |
| CAW part categories (short codes) | 0x142bb7ce0..0x142bb7fd8 | 95 |
| face-morph names `CMB_*` | 0x142bb8550..0x142bb8868 | 99 |
| body-region paths `/02_Chest`... | 0x142bb7110..0x142bb7178 | 13 |
| match enums `enMATCH_SINGLE_*` | 0x142dc9630..0x142dc9cd8 | 213 |
| payback abilities `enPB_Ablt_*` | 0x142dc9cf0..0x142dc9de0 | 30 |
| attributes + AI tendencies | 0x142dc9df0..0x142dc9f88 | 51 |
| win conditions `NON/FALL/KO`... | 0x142dc8530..0x142dc85d8 | 21 |

**No consumer leas anchor these tables.** lea scans over the entire 2K23 `.text`:
0 sites into `0x142dc9cf0..0x142dc9de0` (enPB_Ablt), 0 sites into
`0x142dc9df0..0x142dc9f88` (attributes). What the sweep first misread as "table
consumers" are **adjacent inline string literals**:
- The 8 sites `0x14057729a`, `0x140577934`, `0x1415335f4`, `0x1416c7266`, `0x1416c7d1e`,
  `0x14170f639`, `0x1420b8970`, `0x1420b9192` all lea `0x142dc9f88`, which is the
  literal `"Max"` that terminates the 51-slot run (disasm at `0x1416c7266`: sibling leas
  `"Heel"` 0x142dc47c4, `"Baby"` 0x142dc739c; a face/heel alignment cluster; the "Max"
  qword following it is a string, not a slot).
- `0x141ef3a4e` leas `0x142dc9de0` = inline `"Stamina"` (byte-copy loop into
  `[rbp+0x330]`), not the enPB_Ablt end.
Conclusion: these tables are read through generated/reflective accessors (e.g. the 235
`lea rax,[rip+...]; add rsp,0x28; ret` string-accessor thunks at `0x140577000`-`0x140578000`),
never by direct table lea, i.e. **adding a row is a data patch; finding a consumer for
it is the hard part.**

**There is no `SettingItem_*` registry in 2K23.** Zero `SettingItem_` strings; zero hits
for the semantics behind them (`GrabBreaker`, `ComboBreaker`, `TradingBlows`,
`AI_TradingBlowsTendency`, `AI_GrabBreaker` = 0 hits each in 2K23).

**What the 13 2K26 `AI_SettingItem_*` strings actually are** (corrects the sweep):
serializer **field names**, not registry rows and not crc32-hashed design variables.
All 13 (`AI_SettingItem_AI_Global_{GrabBreaker,Combo,ComboBreaker,Dive,Submission,Grapple,
Springboard,LimbTargeting,Strike,Block,RunningAttack,Dodge}_Rate` +
`AI_SettingItem_AI_Trading_Blows_Rate`, file 0x403ebe3-0x403ef83 in `.xdata`) have exactly
**1 lea site each**, all inside ONE serializer function spanning `0x1417732e4`-`0x141773e42`
in `.impdata` (sites `0x141773bd2, 0x141773c06, 0x141773c3a, 0x141773c6e, 0x141773ca2,
0x141773cd6, 0x141773d0a, 0x141773d3e, 0x141773d72, 0x141773da6, 0x141773dda, 0x141773e0e,
0x141773e42`). Disasm shape per field:
```
movzx eax, byte ptr [rbx+0x30]        ; read byte field N of the AI settings struct
mov  dword [rbp-0x10], eax             ; pack {value}
mov  dword [rbp-8], 1                  ; pack {type=1}
vmovups/vmovdqa ...
test rdx, rdx / je ...                   ; if global sink != NULL
lea  rdx, [rbp-0x10]                   ;   &packed record
lea  rcx, [rip+0x28cc5ef]              ;   field name "AI_SettingItem_AI_..."
call 0x142076c40                       ; conditional settings dump writer
```
`0x142076c40` is a guarded writer (checks `[rip+0x29d0ac4]` flag, a sink pointer at
`[rip+0x2cb564a]`, type tag 0xc on the record); a telemetry/debug-dump path keyed by
**struct byte offsets**, which do not exist in 2K23.

**Portability of delta 3 (SettingItem rows): PARK.** The rows are byte-offset serializer
field names for an AI-tuning struct 2K23 does not have. 2K23's closest real analog is the
51-slot attribute/AI-tendency table (`Arm_Power`...`AI_PinComboTendency`, 26 `AI_*Tendency`
rows): pure data, structurally patchable, but with **no consumer/UI for rate-style
tuning** in 2K23. Cheapest of the four parks, but still needs the struct + sink + UI.

---

## 2. Verdict table

| # | Delta (2K26-only content) | Verdict | Evidence (addresses) |
|---|---|---|---|
| 1 | DirectorCondition HistoryNext families grow 247->353 members | **PARK** (confirms section 7) | section 3 below |
| 2 | Blood/bleeding (BLOOD_DEFAULT, director blood conditions) | EXCLUDED: separate wave | - |
| 3 | 13 `AI_SettingItem_*_Rate` names | **PARK** | section 1 above |
| 4 | 13 `BODY_MORPH_*` CAW enum members | **PARK** | 2K26: each member ptr=1/lea=0, slots `0x14416c350-0x14416c3b0` (data enum inside the CAW part/category table family; the 2K23 counterparts are the 95+95-slot category runs at `0x142bb79e0`/`0x142bb7ce0`). 2K23: **zero** `BODY_MORPH` strings; nearest anchors are the 99-slot `CMB_*` face-morph table `0x142bb8550..0x142bb8868` and the 13 body-region paths `0x142bb7110` (`/02_Chest`, `/03_Stomach`, `/04_Shoulders`...). Raw probes for Morph/blendShape/ShapeKey hit only Havok internals (`hkxBlendShapeCollectionChannel`, `hknpShapeKeyMask`), no body-deformer engine in 2K23. Data row is cheap; morph deformers + UI slider slots are engine+asset surgery. |
| 5 | 13 `INFERNO_MATCH_*` strings | **PARK** (cross-ref; modes wave owns detail) | 2K23: zero Inferno match content (1 legacy sfx `Play_8500_SVR11_pyro_Inferno_Winning`). 2K26: 127 Inferno hits (StateTransition_CarryInfernoMiniGame, InfernoFinisher, InfernoCornerPushOut, InfernoRopePushOut, match-type list "...AgesOfHellLadderInfernoIQuitDumpster"). Each of the 13 strings has **115 lea sites, all `.impdata`**, dominant inter-site spacing 31392 (0x7AC0): templated per-context registration. Site disasm `0x140022c1f` and `0x140035dff`: inlined crc32 loop (`not edx`), `lea r8,[rip+str]`, `mov dword [rip+global],edx`; identical to the director-condition class. Same mode-build cost family as casket/ambulance. |
| 6 | MyFaction server-fed additions | **REJECT** (carried from sweep) | Server-fed progression; no offline value in a 2K23 port. |
| 7 | `enPB_Ablt_*` enum churn (14 new payback names in, 16 Lv01/Lv02 names out) | **REJECT** as a port | Registration shape = **pure data both sides** (each member ptr=1/lea=0). 2K23: 30 slots `0x142dc9cf0..0x142dc9de0` (`enPB_Ablt_NULL`...`enPB_Ablt_Max`), zero lea consumers (the single apparent one, `0x141ef3a4e`, copies the adjacent inline `"Stamina"` literal; disasm-verified). 2K26: 28 slots inside a 286-qword combined enum-name table from ~`0x14415bb60`. The enumeration is trivially data-patchable, but the 14 new behaviors (AdrenalineRush, BloodlineRunIn, Bully, DirtyBreaker, Fireball, Freeze, IronJaw, Paparazzi, Powder, Rage, RefBump, SecondWind, SoulSiphon, SpiritBreaker) are code absent from 2K23; the 16 dropped names are Lv01/Lv02 badge variants. Renames only -> no user value. |
| 8 | 12 `base_s11n_*` strings | **REJECT** | Each lea=1/ptr=0, sites `0x1404aec24-0x1404b37f4` (`.impdata`): assert/trace function-name strings inside serialization code. Tooling value only, zero user QoL. |
| 9 | Server/online-gated deltas | **REJECT** (carried) | No offline value. |
| 10 | Cosmetic string renames | **REJECT** (carried) | Cosmetic rename, not a feature port. |
| 11 | Asset-content deltas | **REJECT** (carried) | Content lives in data packages, not code; out of ASI scope. |
| 12 | Arena-content deltas | **PARK** (carried, successor's honest one-liner) | Needs the asset pipeline (arena definitions, props), not just binary edits. |

In-scope tally: **adopt 0 / park 4 (1, 3, 4, 5) / reject 2 (7, 8)**; deltas 6, 9, 10, 11
carry their sweep verdicts with the one-line evidence above, delta 12 carries park.

---

## 3. Delta 1: director-condition registration density (the bounded check)

Counts (both exes, family census in `shape_2k23.json` / `shape_2k26.json`):
`DirectorCondition_HistoryNextType` **247 (2K23) -> 353 (2K26)**; 131 2K26-only members
extracted to `histnext_only26.txt`. (The sweep's "25->131" was the vocab-diff view; the
true family sizes are 247/353.)

**Registration mechanism (disasm, 2K23):** each condition name is crc32-hashed at runtime
and stored to its own global slot. Shared helper at `0x14051f290` (args rcx=&dest global,
rdx=name): table-driven crc32 loop, `not eax`, store `[rcx]`. 2K26 inlines the same loop
per site (e.g. `0x140022c1f`: crc32 loop -> `lea r8,[rip+str]` -> `mov dword [rip+global],edx`).

**Density:** each of the 131 2K26-only conditions has exactly **1 lea site, ptr=0**,
clustered `0x140473000-0x140475000` in `.impdata` (e.g. `0x140473ab9`, `0x140473b2e`
(+0x75), `0x140473ba3`). So a condition costs: 1 code site (lea + inlined crc32) + 1
global slot. x4 History families ~ **+524 mechanical sites** for a full port.

**New evidence: the authoring-side twin table:** 2K23 `.rdata` hosts a 254-slot
SNAKE_CASE event-name run at `0x142c23340..0x142c23b30` (begins `DRCT2`, `directordb`,
`HISTORY_NULL_EVENT_TYPE`, then `START_OF_MATCH`, `END_OF_MATCH`, `ATTACK_START`...). 248
event names map 1:1 (camelCase->SNAKE) onto the 247 code-registered conditions: 245/248
bijective, the residue being table-only `D2OBJ`/`STUNFINISH` vs condition-only
`EVENT`/`STUN_FINISH` naming quirks. 2K26 grows the same table to **357 slots**
(`0x143ba33e0..0x143ba3f08`), +131 rows, and the 131 additions are exactly the SNAKE
twins of the 131 new conditions (`ARGUE_BAIT`, `ARGUE_START`, `ARGUE_FINISH`,
`BADGE_ACTIVATE`, `BLOODLINE_ENTRY_START/FINISH`, `BOSS_PHASE_CHANGED`, `CART_ESCAPE`,
`CART_HIT_CHARACTER/ENVIRONMENT`, `CHAIN_WRESTLING_HOLD_{PIN,START,STRIKE,SWITCH,WHIP,WRENCH}`,
`CHEER_START/FINISH`, `CRAWL_START`, `CUTSCENE_*`, ...); 126/131 verified present (the 5
absent are the `I_QUIT_MINI_GAME_*`/`REFEREE_PROMPT_I_QUIT` group). So each new condition
also needs **1 directordb row** in the data table.

**Producers are the real cost.** In 2K23, event *emission* sites crc32-hash the event
name inline, e.g. `START_OF_MATCH` has 43 lea sites in `.text` (first `0x14001b8a1`:
crc32 loop, `not r8d`, `lea r9,[rip+...]`, `mov dword [rip+0x36c8101],r8d`). The 131 new
2K26 conditions name events 2K23 gameplay never emits (ArgueBait, CartEscape,
BloodlineEntryStart, ChainWrestlingHold*, BossPhaseChanged...). Porting a condition without
its producer yields a condition that can never fire.

**Verdict: PARK.** Full port = 524 mechanical registration sites + 131 data rows +
131 producer hook chains (real gameplay code). Selective port (conditions whose events
2K23 already emits) is mechanically cheap per section 7's shape.

---

## 4. Corrections to the improvement sweep

- (a) `SettingItem_*` are not settings-registry rows: 2K26 has zero `SettingItem_`-prefix
  tokens; the 13 full `AI_SettingItem_AI_Global_*_Rate` strings are byte-offset serializer
  field names in one function (`0x1417732e4-0x141773e42`), each lea'd once and passed to
  the guarded writer `0x142076c40` with a packed {value,type=1} record (section 1).
- (b) `CrowdChantsType_*` is **not new**: 2 members in both exes (`LineExists`,
  `RemainingSequenceTimeWith...`, lea=1 each; 2K23 sites `0x14012e9c6`, `0x14012ea41`).
- (c) `CommentaryType_*` grew 10->16 (+6: IsBusy, IsTalentInAnySlot, LineExistsForTalentType,
  MostRecentTalentType, SBSLineExists, SBSLineExistsForBelt), not "18+".
- (d) HistoryNextType "25->131" was the vocab-diff view; true family size 247->353; and the
  directordb SNAKE twin table grew in lockstep 254->357 slots (+131) (section 3).
- (e) The 8 sites lea-ing `0x142dc9f88` are consumers of the inline `"Max"` string literal
  (face/heel cluster with `"Heel"`/`"Baby"`), and `0x141ef3a4e` copies the inline
  `"Stamina"` literal: neither the 51-slot attribute table nor the enPB_Ablt table has
  any direct lea consumer. These enum tables are read through generated accessor thunks
  (`0x140577000`+ region), so row counts are safe from code-reference breakage, but UI
  consumers are still absent.
- (f) 2K23's 51-slot attribute/AI-tendency table survives as data in 2K26
  (file 0x41484c0-0x4148930, ptr=1/lea=0 per row, same members); the *new* 2K26 AI_
  design-var pool (file 0x403eb70-0x403f1b0) is the code-referenced one.

## 5. Cheap-first order for the parked work

No adoptable deltas: everything worth doing is a park. Ordering by marginal cost:

1. **Delta 3** (cheapest): 13 data rows are nearly free; the cost is the missing AI-tuning
   struct consumers/UI. A stub sink (like 2K26's guarded writer) could surface the names
   for tooling, but user-visible settings still need 2K23 UI work.
2. **Delta 4**: data enum row is cheap; body-morph deformers + CAW UI slider slots are
   engine+asset work (no 2K23 morph evidence beyond face-morph `CMB_*`).
3. **Delta 1 selective**: per-condition registration is mechanical (1 site + 1 global +
   1 directordb row); only conditions whose events 2K23 already emits are candidates;
   the rest need producer chains.
4. **Delta 5**: full Inferno mode build (115 templated sites x 13 strings, plus mode
   content); modes-wave territory; cross-ref only.

VERIFIED-VERDICTS
