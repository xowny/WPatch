# WWE 2K26 improvement sweep: what the newer build adds

Method: extract every identifier-shaped token (`[A-Za-z][A-Za-z0-9]{2,24}(_[A-Za-z0-9]{2,40}){1,4}`) from both
executables and diff the sets. Raw output: `analysis/scratch/wave15/roster_vocab_23_26.txt`;
director/blood detail in `analysis/scratch/wave15/director_blood_23_26.txt`.
Tool: `tools/w26_vocab_diff.py` (match vocabulary) and the sweep scan recorded in `tools/w26_feature_probe.py`.

```
identifier tokens:  2K23 = 12,385    2K26 = 27,551     shared = 8,477
distinct DirectorCondition_* names:  2K23 = 2,655    2K26 = 3,964   (+49%)
```

## Ranked deltas, with a portability verdict each

| # | what 2K26 adds | size | portability verdict |
|---|---|---|---|
| 1 | **Director-condition vocabulary**: +1,309 named conditions, incl. whole new families: `CommentaryType_*` (18+), `CrowdChantsType_*`, `DirectorVariableType_*`, and the `History{Next,Last,Prev,EventUnion}Type_*` family growing 25 -> **131** per family | large | **Investigate first.** These are *named, data-driven* conditions, not code. If 2K23's director reads its registry as data, this is a table-content port rather than an engine change: the single highest-leverage target in the sweep |
| 2 | **Bleeding player state**: `DirectorCondition_PlayerType_IsBleeding`, `IsBleeding` (2K26 `@file 0x42672d0`/`0x42672f8`) | small | **Best code-port candidate.** 2K23 owns almost everything else already (see the blood section below); the delta is one player-state producer plus the condition reading it |
| 3 | **`SettingItem_AI_Global_*`**: `Block_Rate`, `Combo_Rate`, `ComboBreaker_Rate`, ... (13) | small | Good QoL candidate: these are *settings items*, so the UI may host them if the slots exist |
| 4 | **`BODY_MORPH_*`**: `ARMS`, `ARMS_LOWER`, `ARMS_UPPER`, `BACK`, ... (13) | medium | Creation-suite morphing. Needs the creation UI to expose the slots |
| 5 | **`INFERNO_MATCH_*`**: `CHARACTERS_ENTER_RING`, `CHARACTER_SET_ON`, ... (13) | medium | Another match type, same class of work as casket/ambulance |
| 6 | **`MYFACTION_CHEMISTRY_TRAIT_*`**: Charisma, Conflict, Determination (10) | medium | MyFaction; the mode is server-fed, so low offline value |
| 7 | **Ability set rework**: `enPB_Ablt_*`: 2K23 has `Lv01_Buff`, `Lv01_InstantRecovery`, `Lv01_ReversalStock`; 2K26 has `Lv02_AdrenalineRush`, `BloodlineRunIn`, `Bully`, `DirtyBreaker` | medium | Balanced content, not a feature |
| 8 | **`base_s11n_*`**: `readBuffer`, `tagfile_read`, `indexedBundle` (10) | small | The serialization/asset-IO layer, now named. Useful for save/asset format work |
| 9 | **`mbedtls_ssl_*` (20)** and **`SteamAPI_ISteam{Matchmaking,Friends,RemoteStorage}_*` (52)** | medium | Networking/Steam stack. No offline value |
| 10 | **`Achievement_WWE26_*`** (58) replacing `Achievement_WWE23_*` (54) | - | Cosmetic |
| 11 | **Content, not code**: `Play_MYR26_*` (3,426) replacing `Play_MYR_*` (1,311); `Play_ORION26_*` (2,767); `Play_SCN_*` (107) | very large | MyRISE/audio/scene assets. Not portable as code, and shipping anything derived from them is a different conversation |
| 12 | **`enARENA_NXT_*` (11)**, `NEUTRAL_KICKOFF_*`, `NEUTRAL_REBOOK_*`, `LOCA_NEUTRAL_*`, `FACE_ACCEPT_*` | medium | Arena/animation content |

### Dropped in 2K26 (2K23-only)

`Play_MYR_*` -> `Play_MYR26_*`; `Achievement_WWE23_*` -> `Achievement_WWE26_*`; `k17_load_*`, `K18_selectwindow_*`,
`K18_1on1*`, `enMATCH_CAREER_*`, `WEAPON_TYPE_*` (ballgun/gravitygun/grenadegun: leftovers from another title),
`enRenderContextSub_PreDraw_*`. Mostly renames and dead weight rather than removed features.

## The refinement that matters: 2K23's blood system is more complete than first reported

A narrow keyword probe last turn concluded 2K23 had "no bleeding state". A wider blood-scoped scan
(`director_blood_23_26.txt`) shows 2K23 has **28 blood/bleed identifiers**, including:

* `bloodEnabled`, and `DirectorCondition_PlayerType_IsNoBlood`: a *negative* state condition
* `FirstBlood`, `win_condition_first_blood`, `hWinConditionsType_FirstBlood`, `StateTransitionFirstBloodPin`
* `HistoryEventBlood` with `HistoryEventBloodType_Character` / `_Time` / `_TimeAgo`
* `HistoryEventUnionType_Blood`, `History{Last,Next,Prev}Type_Blood`
* `BloodChance`, `BloodTarget`, `BloodDecalArray`, `CutsceneBloodTexture`
* `g_refractBlood`, `g_bloodColR/G/B/BB/BG/BR`, `Animation/animbanks/ingame/first_blood`
* `Play_sfx_ENT1839_BloodLine`

So 2K23 owns the decal array, the liquid/refraction path, the colour set, the first-blood **win condition**, the
first-blood pin state transition, blood history events and their director conditions, and an `IsNoBlood`
condition. 2K26 adds 62 blood/bleed identifiers to 2K23's 28, the headline one being the **positive
currently-bleeding state** (`IsBleeding`) that 2K23 does not name.

Note the distinction that must not be blurred: `IsNoBlood` is most likely "blood is disabled for this
character/context" (it sits beside `bloodEnabled`), not "is currently bleeding". So `IsBleeding` is genuinely new
state, not a rename of `IsNoBlood`. That is the difference between "port a state" and "rename a flag", and the
evidence points to the former.

What was *not* established: whether 2K23's ring already receives blood decals at runtime, and which 2K26 behaviour
is the visible "dripping" improvement. Both need the game in front of a person, not more strings.

## What the sweep does not tell you

* Whether a named thing is *used*: presence is not behaviour.
* Whether a condition can be added without the engine that evaluates it. That is the open question under #1, and
  it is answerable: find where 2K23's director reads its condition list, and see whether it is data or code.
* Anything about the roster, which needs the cak/asset route (see the feasibility note).
