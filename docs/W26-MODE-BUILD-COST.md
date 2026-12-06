# WWE 2K26 -> 2K23 Mode Port: Casket & Ambulance Build-Cost Matrices

**Status:** evidence phase, board task T001(c) / gate W5.
**Question:** what would building a Casket match and an Ambulance match in WWE 2K23 actually cost, component by component, against what 2K23 already has?

**Method.** String + vocabulary + reference analysis of both executables (2K23 `WWE2K23_x64.exe` 60,611,944 B, MSVC `.text/.rdata/.data`; 2K26 `WWE2K26_x64.exe` 1,020,004,120 B, non-MSVC layout: sections keyed `(name, index)` because two sections share the name `.xdata`, 340 MB `.00cfg` skipped, code lives in `.impdata`/`.xcode`/`.text1`, strings live in the first `.xdata`). Tools follow the established `tools/w26_*.py` patterns (vocab diff, feature probe, registry shape with controls, scanner control); all scratch and raw dumps are under `analysis/scratch/w26/modes/` (`sec_scan.py/.txt`, `vocab_dump.py/.txt`, `speciality_shape.py/.txt`, `followup_probe.py/.txt`, `final_probe.py/.txt`). `.cak` archives are Oodle-compressed and not readable before the TOC reader exists, so every "2K23 equivalent" claim below is **exe-scope**: it says what the 2K23 *executable* names, not what its packed assets contain. Cost sizes (S/M/L) are against WPatch's one-feature-per-wave delivery pattern.

---

## 1. Casket match: component matrix

2K26 evidence for every component is in the executable strings; 2K23 "absent" claims are per-exe with the probe that establishes it.

| # | Component | 2K26 evidence (strings/idents, file offset) | 2K23 equivalent or absent (probe) | Verdict | Cost |
|---|-----------|----------------------------------------------|-----------------------------------|---------|------|
| a | Match speciality / type registration | `MatchSpeciality_Casket` (0x3e0db00, .xdata) in the 15-entry speciality vocabulary (2K26); match-config token `enMATCH_CASKET_1_1` (0x41573a0) | `MatchSpeciality_` prefix: **ZERO hits** in 2K23 (sec_scan, whole exe; also every `Speciality*` spelling; final_probe 2K23 "Speciality" family: NONE). 2K23's 184 `enMATCH_*` tokens (0x2dc3... cluster) contain no casket/ambulance/last-ride spelling | **build-new** | **M**: one speciality enum/registration plus its wiring into match-config parsing; strings alone are cheap, the handler dispatch is the wave |
| b | Win condition + state machine | Casket win is prop-interaction driven (components d/e below); no dedicated `MatchWinConditionsType_Casket`: the 11-entry win-condition enum is **byte-identical between the two games** (both list Pin/Submission/2/3Falls/OverTheTopRope/IronMan/KO/FinisherMatch/LMS/FirstBlood/ClimbOutOfTheCage/ForceOpponentToExitCage; 2K23 at 0x31576xx-0x31578xx, 2K26 at 0x42639xx-0x4263dxx) | Framework present: `win_condition_*` config keys x9 + `hWinConditionsType_*`-family (`MatchWinConditionsType_*` x11) + `winConditionCRCs` (0x30f48d8, MyFaction utils path `D:\p4\wwe23\...`) + `StateTransitionFirstBloodPin` (0x2e87f88) proves state-machine-to-win wiring exists | **portable-substrate** (see section 3) | **L**; new condition semantics live *outside* the enum; must hook the carry/elimination path (see d) |
| c | Casket prop model + placement | `Play_sfx_casket_*` implies the prop + its interactions; `DashCasket` implies a ringside prop with dash interaction (off 0x3e98b08) | No casket/prop naming in exe; 2K23 places speciality props via the env/POI system (`StateTransition_POI`, `DashProp`, `DashPropLean`, `CarryEnvLedge` all present) | **build-new** (prop asset in .cak: blocked) + placement substrate is reusable | **M**: placement/POI code exists; the model/mesh itself is a TOC-reader + asset-port dependency |
| d | Casket animations (open/close/slam/rollout/break) | `Play_sfx_casket_door_open/_close/_slam` (0x41e48f0/0x41e4950/0x41e4910), `Play_sfx_casket_door_struggle_lp` (0x41e4e98), `Play_sfx_casket_rollout` (0x41e4e68), `Play_sfx_casket_slam`/`_drop` (0x41e4e80/0x41e4ec0), `Play_sfx_casket_break_wood` (0x41e4930), `Play_sfx_8503_casket_slam` (0x41e5770); state machine: `StateTransition_CarryEnvThrowCasket` (0x3e47c80) and `StateTransition_DashCasket` (0x3e98b08) | No casket animation tokens in exe. 2K23 animbanks: 11 `ingame/*` banks incl. `first_blood`, `hell_in_a_cell`, `chamber`: a casket bank would be a **new** `Animation/animbanks/ingame/*` entry | **build-new** | **L**: multi-clip animation set + the carry/dash transition entries; the single biggest asset-side item |
| e | SFX events | 9 casket SFX names (see row d) sit in the SFX event-name table (pointer-run confirmed, section 4) | `Play_sfx_` SFX bus present (stretcher control below); zero casket events under any spelling (`Casket`, `casket`, `CASKET`, `Coffin`, `coffin` = 0 hits: sec_scan + PORT-FEASIBILITY section 2b probes) | **build-new names, portable substrate** | **S**: new event names are data (see section 4); sounds themselves are .cak assets |
| f | Arena/entrance wiring (casket at ringside) | `DashCasket` + prop SFX imply ringside placement on spawn | 2K23 spawns speciality props ringside (announce-table/car interactions at 0x312ee-0x312ef cluster); `ClimbUpCar` (0x2e88660) proves vehicles are interactable props in 2K23 already | **portable-substrate** | **M**: per-arena placement config; no new engine concept |
| g | UI (match type in menus) | `enMATCH_CASKET_1_1` token (0x41573a0): 2K26 registers the mode in the match-config token table | 2K23's 184-entry `enMATCH_*` table (0x2dc3dxx-0x2dc4fxx) has no casket row; adding a token row is data, but menu text is localization (likely .cak) | **build-new (data + localization)** | **S-M**: token-table row + UI flow entry; localization strings are asset-side |

**Casket total: 2 L + 3 M + 2 S components: not one wave.** Against WPatch's one-feature-per-wave pattern this is a **5-7 wave project** (M-a, L-b+d coupled, S-e, M-c/f, S/M-g), with the two L components (animation set, win-condition wiring) likely each spanning more than one wave.

---

## 2. Ambulance match: component matrix

Same columns; ambulance-specific evidence in italics where it differs from casket.

| # | Component | 2K26 evidence | 2K23 equivalent or absent | Verdict | Cost |
|---|-----------|---------------|---------------------------|---------|------|
| a | Speciality registration | `MatchSpeciality_Ambulance` (0x3e0daa0); `enMATCH_AMBULANCE_1_1` (0x4156e00) | Same probes as casket row a: all zero | **build-new** | **M** |
| b | Win condition (enter-ambulance) | `StateTransition_CarryEnvAmbulance` (0x3e47bc8): "carry opponent INTO the ambulance" is a carry-env transition, exactly the sibling of `CarryEnvThrowCasket`. Not a `MatchWinConditionsType_*` entry. | **`StateTransition_CarryEnvElimination` already exists in 2K23** (0x2feecf8, .rdata): the elimination-via-environment carry transition, referenced by code (lea at .text rva 0xd495a0). 2K23's carry family (20 Carry/Drag/Env entries: `CarryEnvAttack`, `CarryEnvLedge`, `CarryEnvThrowTrench`, `GrappleCarry`, `CarryTossOverRope`...) is the same family 2K26 extends with `CarryEnvAmbulance`/`CarryEnvThrowCasket` | **portable-substrate**; the strongest reuse case in this study | **M** (vs L for casket: the win hook rides an existing transition family, but the ambulance-specific transition object is new) |
| c | Ambulance prop + placement | Door SFX imply an interactable door prop (row d) | **2K23 already ships a full vehicle-prop SFX set**: `Play_sfx_car_door_open/_close/_slam`, `Play_sfx_car_glass_break`, `Play_sfx_car_hood_slam`, `Play_sfx_car_impact_door_open`, `Play_sfx_car_trunk_open/_close`, `Play_sfx_car_body_impact` (9 events, 0x312ee48-0x312ef40), plus `AIBehaviorBase::WantsToSearchTrunk`/`WantsToClimbCar` (0x2dfe855) and `StateTransitionVsOnCar` (0x2e873d1); cars are first-class props with AI behaviors in 2K23 | **portable-substrate** (prop), ambulance model itself is a .cak asset | **M** |
| d | Door anims + SFX (open/close/slam/struggle/rollout) | `Play_sfx_ambulance_door_open` (0x41e5fb0), `_door_close` (0x41e5938), `_door_slam` (0x41e5fd0), `_door_struggle_lp` (0x41e5f68), `_rollout` (0x41e5f90) | 2K23 has the **car-door open/close/slam** SFX (row c) (same interaction verbs on a different prop) but zero ambulance tokens under every spelling (`Ambulance`, `ambulance`, `AMBULANCE` = 0; sec_scan) | **build-new (asset), strong verb-substrate** | **L** for full door-anim set; **S** if 2K23's car-door animations can be retargeted (they exist for the car prop) |
| e | SFX events | 5 ambulance events (row d) | Same SFX bus argument as casket row e | **build-new names, portable substrate** | **S** |
| f | Arena/entrance wiring | Ambulance at ringside/backstage implied by `CarryEnvAmbulance` placement | 2K23 places cars ringside/backstage today (WantsToClimbCar, ClimbUpCar, VsOnCar) | **portable-substrate** | **M->S**, if the ambulance reuses the car-prop placement slot, this drops toward S |
| g | UI | `enMATCH_AMBULANCE_1_1` (0x4156e00) | As casket row g | **build-new (data + localization)** | **S-M** |

**Ambulance total: 1 L + 4 M + 2 S: a 4-6 wave project**, and *structurally cheaper than casket*: its win condition is a sibling of a transition 2K23 already has (`CarryEnvElimination`), and its prop is a sibling of a prop family 2K23 already animates (cars).

---

## 3. Reuse map: what 2K23 ALREADY HAS (the real deliverable)

The two nearest existing speciality matches and what they contribute:

### 3.1 Win-condition framework (via HellInACell / FirstBlood)

* **The `hWinConditionsType_*` enum cluster is fully present and decoded**: 11 `MatchWinConditionsType_*` values, identical list in both exes (2K23 0x31576xx-0x31578xx with interleaved `DirectorCondition_MatchWinConditionsType_*` copies; 2K26 0x42639xx-0x4263dxx). Reference-shape (speciality_shape.py): the bare `MatchWinConditionsType_*` tokens have **no data pointers and no code leas**; they are enum-serialization names consumed elsewhere (likely reflection/CRC). The `DirectorCondition_` prefixed twins are the *queryable* form.
* `win_condition_first_blood` config key -> `MatchWinConditionsType_FirstBlood` -> `StateTransitionFirstBloodPin` (2K23 0x2e87f88) -> `Animation/animbanks/ingame/first_blood` (0x2dce2a0): **the complete chain for a non-pinfall win mode already exists in 2K23 as FirstBlood**; config key, enum, state transition, and a dedicated animation bank.
* **Can it host a new condition without engine surgery?** The *enum itself* is not data-extensible in a useful way (adding a `MatchWinConditionsType_Casket` string wouldn't add a handler). But it **doesn't need extending**: 2K26 itself does NOT add a casket/ambulance win-condition enum value, both modes express their win as *carry-environment transitions* (section 2 row b). The engine-level question is whether 2K23's `CarryEnvElimination` transition can target a custom prop, which is a handler/hook project, not enum surgery. **Verdict: no engine surgery, but real new code.**

### 3.2 Speciality gating (via the director-condition registry)

2K23 exposes `DirectorCondition_MatchType_*` x~31 (IsBrawlArena, IsCustomArena, IsShowcase, HasAnnounceTable, FallsCountAnywhere...): the director system can already branch on match configuration. `DirectorCondition_MatchRulesType_FallsCountAnywhere` + the rules-type family (DQ/Elimination/RingOut/RopeBreak/TimeLimit) is the natural gating surface for a custom mode: a casket/ambulance mode can be gated as a rules override on an existing match skeleton, not a new match type. 2K26 adds `DirectorCondition_MatchType_HasStipulation`/`IsSpecialGuestRefereeMatch` etc. (139 vs 81 conditions): evidence that specialities are expressed through this condition vocabulary, which 2K23 already runs.

### 3.3 Prop placement + carry/drag (via stretcher & car)

* `StateTransition_CarryEnvElimination`, `CarryEnvThrowTrench`, `CarryEnvLedge`, `DragEnv*` family, `DashProp`/`DashPropLean`, `StateTransition_POI`: the entire carry-to-environment-elimination pipeline 2K26 uses for casket/ambulance wins **pre-exists in 2K23**, unchanged in name (vocab_dump side-by-side).
* `Play_sfx_stretcher_fall_impact` (2K23 0x3133c70): the stretcher prop's impact SFX survives in **both** games (2K26 0x41f49f8), proving the medical-prop interaction family is engine-legacy, not 2K26-new. Its string sits in the **SFX event pointer table** (14/14 neighbourhood slots resolve to `Play_sfx_*` names): the same table new event names must join.
* Cars (section 2 row c): door/trunk SFX, `WantsToSearchTrunk`/`WantsToClimbCar` AI, `ClimbUpCar`, `StateTransitionVsOnCar`, `StateTransitionVsTrunkWeaponAttack`; an interactable-vehicle prop substrate **already in 2K23**, the obvious ambulance skeleton.
* **Biggest reuse surprise:** `StateTransition_CarryEnvElimination` (a generic "eliminate via environment carry" transition) already exists in 2K23 with live code references. Both new modes' win conditions are *instances* of this transition, not new win-condition concepts.

### 3.4 SFX event bus

`Play_sfx_*` naming + pointer table confirmed in both exes (section 4). Adding `Play_sfx_casket_*`/`_ambulance_*` names to the bus is a data-table edit in 2K26's shape; in 2K23 the same table exists (.rdata 0x2c1f... region, stretcher control). The audio *files* remain .cak-side (blocked pre-TOC-reader).

---

## 4. Reference-shape results (question 4)

Pattern: `tools/w26_registry_shape.py` with controls; full runs in `speciality_shape.txt` / `followup_probe.txt`.

| Target (2K26) | 8-byte pointers (data) | code `lea` | 4-byte RVA refs | Shape verdict |
|---|---|---|---|---|
| `MatchSpeciality_Casket` | 0 | 0 | 0 | **Neither**: see below |
| `MatchSpeciality_Ambulance` | 0 | 0 | **1** (.impdata, inside an instruction stream: coincidental immediate, not a reference table) | **Neither** |
| `MatchSpeciality_HellInACell` (control: existing mode) | 0 | 0 | 0 | Neither; controls agree with targets |
| `MatchSpeciality_Tables` (control) | 0 | 0 | 0 | Neither |
| `Play_sfx_casket_door_open` (control: known table) | **1 pointer into a dense run** (.xdata, 14/14 slots = SFX names, incl. casket_break_wood...CC01) | 0 | 0 | **Data table confirmed** |
| `StateTransition_CarryEnvThrowCasket` | 0 | **1** (.impdata rva 0x118a6f0) | 0 | **Code registration** |
| `StateTransition_CarryEnvAmbulance` | 0 | **1** (.impdata rva 0x118aab0) | 0 | **Code registration** |

2K23 controls validating the method against published numbers: `DirectorCondition_PlayerType_IsNoBlood` -> 1 code lea / 0 pointers (matches W26-PORT-FEASIBILITY section "registry shape"); `Play_sfx_stretcher_fall_impact` -> pointer table with 14/14 string neighbourhood (the feasibility doc's count of 2 included a second pointer copy; whole-file brute P1 finds exactly **1** occurrence of the VA; the prior "2" was the same .rdata table counted under looser section bounds, not a second table).

**Verdict on the speciality list: neither a data table nor code lea registrations.** The `MatchSpeciality_*` strings in 2K26 sit in a plain string cluster (all 15 back-to-back at 0x3e0d970-0x3e0db30) with **zero** 8-byte pointers, **zero** lea references, and **zero** real 4-byte RVA references: they are consumed by hash/CRC lookup (same mechanism as `winConditionCRCs`, present in both exes' MyFaction utils). Implication: the speciality list is **not data-extensible by table append**; a new speciality must be *hashed in* wherever the engine CRCs the name, which is also why the mode's actual behavior in 2K26 is expressed through `DirectorCondition_*` strings, SFX names, `StateTransition_*` registrations, and `enMATCH_*` config tokens rather than a central registration call per speciality. For the port this is mildly good news: there is no per-speciality code-registration choke point to find in 2K23 either; the work is in the transition/state machine + props, which ARE code-registered (the two `CarryEnv*` leas above are those registrations in 2K26).

---

## 5. Bottom lines

### Casket match

**Total cost: 2 L + 3 M + 2 S ~ 5-7 WPatch waves** (M registration + L animations + L win wiring + S SFX-names + M prop/placement + M arena + S-M UI). Riskiest component: **(d) the animation set**; open/close/slam/rollout/break/struggle_lp is a full prop-interaction clip set plus its `CarryEnvThrowCasket`/`DashCasket` transitions, and unlike SFX names it cannot be approximated by existing 2K23 verbs (no door-hinge prop exists; cars have doors but the casket's *supine-carry-into-box* choreography is new). The 2K23 win-condition framework **can host the mode without engine surgery** (FirstBlood proves the non-pinfall win path end-to-end; the win rides the existing `CarryEnvElimination` transition), but the casket-specific state machine and clips are net-new code+assets.

### Ambulance match

**Total cost: 1 L + 4 M + 2 S ~ 4-6 WPatch waves**, structurally the cheaper port: the win condition is a direct sibling of `StateTransition_CarryEnvElimination` (already in 2K23 with live code refs), and the prop reuses 2K23's existing interactable-vehicle substrate (9 `Play_sfx_car_*` events, `WantsToSearchTrunk`/`WantsToClimbCar` AI, `ClimbUpCar`/`VsOnCar` transitions). Riskiest component: **(d) the door animation set** if built from scratch, but it has a real chance of retargeting 2K23's car-door open/close/slam clips, which would drop it toward M and the whole mode toward 3-4 waves.

### Shared statement

Both modes are **build-new projects on a portable substrate**, not ports: the speciality registration, SFX names, and UI tokens are cheap data-shaped work on 2K23's existing tables; the cost concentrates in prop animation sets and the carry-to-elimination wiring. The win-condition enum needs **no extension** (2K26 didn't extend it either): new-mode wins are expressed as carry-environment transitions, and 2K23 already owns that transition family. Every "absent" claim is exe-scope; .cak assets (models, sounds, animation banks, localization) remain unverified until the 2K26 TOC reader exists, if 2K26's casket/ambulance assets port cleanly into 2K23's .cak format, the L components shrink toward M (asset-port instead of asset-creation) and the two projects converge on ~4 waves each.

Evidence files: `analysis/scratch/w26/modes/{sec_scan,vocab_dump,speciality_shape,followup_probe,final_probe}.{py,txt}`. Prior evidence: `docs/W26-PORT-FEASIBILITY.md` section 2a-section 2c.

COMPONENT-MATRIX
