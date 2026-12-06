// WPatch - AU1: chainsaw SFX event filter (src/patches/audio.cpp).
//
// The bug being fixed. Players report a chainsaw sound effect occasionally
// playing during matches with no chainsaw involved. The audio side is Wwise,
// and every event the game posts BY NAME goes through one wrapper (corpus
// FUN_1418f75d0, RVA 0x18f75d0):
//
//   bool post_by_name(char* name, uint category /*0..0x3a*/, void* opts) {
//       if (category < 0x3b) {
//           handler = (&DAT_1446c0880)[category];
//           if (handler && name) {
//               opts8 = opts ? opts : &local;
//               return handler->vt[1](handler, name, opts8) == 1;
//           }
//       }
//       return false;
//   }
//
// The chainsaw events are match-side bank content (game_mode_5/7.pck), and
// Play_sfx_chainsaw_idle is a LOOPING event with a dedicated Stop twin
// (Stop_sfx_chainsaw_idle): a scripted or cinematic chainsaw post that fires
// in the wrong context, or whose Stop never runs, leaves the loop bleeding
// into matches. The trigger path is scene-data driven - there are no static
// event-id immediates at the post sites, so a static byte patch cannot
// discriminate "chainsaw in an entrance" from "chainsaw in a match". This
// wrapper is the only place all by-name posts flow through with the NAME in
// hand, which is why the fix is a head detour here.
//
// Name discrimination is exact, not heuristic: Wwise hashes event names with
// FNV-1a-32 over the lowercased name, and the game's 5915-name enum table has
// PROVEN zero hash collisions, so a hash hit is a unique name hit. The six
// chainsaw events (hashes re-verified against the exe and a Python FNV
// implementation, 2026-09-14):
//
//   Play_sfx_chainsaw_idle           0x2fd989f5   (looping)
//   Stop_sfx_chainsaw_idle           0x1f42c8cb   (its Stop twin)
//   Play_sfx_chainsaw_rev            0x9bdfb378
//   Play_Chainsaw                    0x131e3032
//   Play_sfx_chainsaw_finn_balor_630 0xb9ba6531
//   Play_sfx_CS6255_chainsaw         0x86c40ae7
//
// Block set is FIVE of the six: the Stop twin is never blocked, because a
// Stop ENDS the leaked loop - blocking it would make a leak worse, and in
// log-only mode it is the one event that proves a leak is being cleaned up.
// Blocking is global by name (entrances and cutscenes lose their chainsaw
// too); that trade was accepted for v1 per the player report - the sound is
// wrong in matches far more often than it is wanted anywhere.
//
// The detour itself needed an engine extension: the target's prologue begins
// `mov rax,[rip+cookie]` (the /GS stack-cookie load, 48 8B 05 disp32), which
// the detour engine used to refuse as RIP-relative. patches.cpp now relocates
// exactly that one shape (movabs rax,<cell>; mov rax,[rax] - same rax dest,
// no flags) so /GS prologues are detourable at all; see wp_detour_at. The
// stolen window is the first 14 bytes (sub rsp,38 / cookie load / xor
// rax,rsp), the resume is the canary store at +14, and the 23-byte expected
// window below (through the first byte of `mov r10,r8`) is the drift assert -
// it pins the canary store and the argument-shuffle instructions the
// trampoline's resume depends on.
//
// Modes (INI ChainsawSfxFix): 1 = block the five, 2 = log-only, 0 = off.
// Both live modes log the FIRST occurrence of each of the six names (the log
// line IS the diagnosis), then a Diagnostics-gated count every 256th
// occurrence. No per-call logging anywhere: this wrapper is the hot path for
// every by-name audio post in the game.
//
// Byte expectations verified against WWE2K23_x64.exe 2026-09-14 (23/23 at
// rva 0x18f75d0, file offset 0x18f6bd0; cookie cell 0x14352f008).
#include "patches.h"
#include "audio.h"

// MSVC SEH: the file-level rule from patches.cpp applies here too.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

#define WP_AU1_RVA        0x18f75d0u   // FUN_1418f75d0, by-name Wwise post wrapper

// 23-byte expected window at the wrapper head (compare-only drift assert):
//   sub rsp,38 / mov rax,[rip+cookie] / xor rax,rsp / mov [rsp+28],rax
//   / mov r10,r8 / <REX.W prefix of mov r9,rcx>
static const u8 WP_AU1_PROLOGUE[23] = {
    0x48, 0x83, 0xEC, 0x38,
    0x48, 0x8B, 0x05, 0x2D, 0x7A, 0xC3, 0x01,
    0x48, 0x33, 0xC4,
    0x48, 0x89, 0x44, 0x24, 0x28,
    0x4D, 0x8B, 0xD0, 0x4C,
};

// FNV-1a-32 of the lowercased event names (Wwise's own scheme - the fold is
// part of the hash, so "Play_Chainsaw" and "play_chainsaw" are the same key).
static const u32 WP_AU1_HASHES[6] = {
    0x2fd989f5u, 0x1f42c8cbu, 0x9bdfb378u,
    0x131e3032u, 0xb9ba6531u, 0x86c40ae7u,
};

// Names only for the log lines - the hook never needs them on the hot path,
// and the game's memory is never dereferenced past the `name` string itself.
static const char* const WP_AU1_NAMES[6] = {
    "Play_sfx_chainsaw_idle",
    "Stop_sfx_chainsaw_idle",
    "Play_sfx_chainsaw_rev",
    "Play_Chainsaw",
    "Play_sfx_chainsaw_finn_balor_630",
    "Play_sfx_CS6255_chainsaw",
};

// Index of the Stop twin in the tables above. Never blocked in mode 1.
#define WP_AU1_STOP_TWIN 1

#define WP_AU1_FNV_SEED  0x811c9dc5u
#define WP_AU1_FNV_PRIME 0x01000193u

// FNV-1a-32 with A-Z folded to a-z. The seed of the empty/absent name
// (0x811c9dc5) matches none of the six hashes, so a null name can only fall
// through to the original - the same path the wrapper itself takes, since it
// requires name != NULL before calling the handler.
static u32 wp_au1_hash(const char* name) {
    u32 h = WP_AU1_FNV_SEED;
    if (!name) return h;
    for (const char* p = name; *p; ++p) {
        u32 c = (u32)(u8)*p;
        if (c >= (u32)'A' && c <= (u32)'Z') c += 32u;
        h = (h ^ c) * WP_AU1_FNV_PRIME;
    }
    return h;
}

static i32 s_au1_mode;              // 1=block, 2=log-only; set before arming
static u32 s_au1_seen[6];           // occurrence counts, one per event name
static u8  s_au1_logged[6];        // first-occurrence line already written

typedef u8 (__stdcall* WP_AU1_ORIG)(const char* name, u32 category, void* opts);
static WP_AU1_ORIG g_au1_orig;

static u8 __stdcall wp_au1_hook(const char* name, u32 category, void* opts) {
    // Transient guard (E1/C2 pattern): between arming the detour and the
    // installer's orig assignment there is a window where the hook is
    // reachable without a trampoline, and calling the detoured address would
    // recurse into this hook. There is then no way to run the real wrapper,
    // so the least-harm exit is "not posted" (false) - for a chainsaw event
    // in block mode that is exactly the intended answer, and for anything
    // else it drops at most one post from a window a handful of instructions
    // wide on the boot thread.
    if (!g_au1_orig) return 0;
    // Result-variable-after-barrier: nothing inside the __try returns.
    u8 r = 0;
    WP_BARRIER_BEGIN
        u32 h = wp_au1_hash(name);
        u32 hit = 0xffffffffu;
        for (u32 i = 0; i < 6; ++i) {
            if (WP_AU1_HASHES[i] == h) { hit = i; break; }
        }
        if (hit == 0xffffffffu) {
            // Not a chainsaw event: stock behavior, nothing touched.
            r = g_au1_orig(name, category, opts);
        } else {
            u32 seen = ++s_au1_seen[hit];
            if (hit == WP_AU1_STOP_TWIN) {
                // The Stop twin always runs - it is what ends a leaked
                // loop. Counted and (once) logged, never blocked.
                if (!s_au1_logged[hit]) {
                    s_au1_logged[hit] = 1;
                    wp_logf("au1: chainsaw event %s passed (Stop twin is "
                            "never blocked)", WP_AU1_NAMES[hit]);
                } else if ((seen & 0xFFu) == 0) {
                    wp_diagf("au1: %s occurrences now %u (passed)",
                             WP_AU1_NAMES[hit], seen);
                }
                r = g_au1_orig(name, category, opts);
            } else if (s_au1_mode == 2) {
                // Log-only: observe, do not intervene.
                if (!s_au1_logged[hit]) {
                    s_au1_logged[hit] = 1;
                    wp_logf("au1: chainsaw event %s logged (log-only mode)",
                            WP_AU1_NAMES[hit]);
                } else if ((seen & 0xFFu) == 0) {
                    wp_diagf("au1: %s occurrences now %u (logged)",
                             WP_AU1_NAMES[hit], seen);
                }
                r = g_au1_orig(name, category, opts);
            } else {
                // Block mode: answer "not posted". Both caller classes are
                // safe with false - the script-VM wrapper (FUN_14192e960)
                // ignores the return value, and the u8 it surfaces to script
                // (FUN_1418f7840) reads as "event did not post", the same
                // answer a missing bank or off category already produces.
                if (!s_au1_logged[hit]) {
                    s_au1_logged[hit] = 1;
                    wp_logf("au1: chainsaw event %s blocked", WP_AU1_NAMES[hit]);
                } else if ((seen & 0xFFu) == 0) {
                    wp_diagf("au1: %s occurrences now %u (blocked)",
                             WP_AU1_NAMES[hit], seen);
                }
                r = 0;
            }
        }
    WP_BARRIER_END
    return r;
}

BOOL wp_patch_au1_install(const WpConfig* cfg) {
    if (!cfg || !cfg->chainsaw_sfx_fix) {
        wp_status_set("AU1_chainsaw", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    // Drift assert on the full 23-byte window before touching anything: the
    // detour steals the first 14 bytes and its resume lands at +14, so the
    // canary store at +19 and the argument shuffle behind it must be exactly
    // what was analyzed. Identical expected/replacement = compare-only write
    // (the C2 pattern).
    if (!wp_patch_bytes(WP_AU1_RVA, WP_AU1_PROLOGUE, sizeof(WP_AU1_PROLOGUE),
                        WP_AU1_PROLOGUE, sizeof(WP_AU1_PROLOGUE))) {
        wp_status_set("AU1_chainsaw", WP_ST_FAILED,
                      "prologue drift at rva 0x18f75d0");
        return WP_FALSE;
    }
    // Init before arm: the mode cell is what the hook reads, and the detour
    // can fire the instant it is written. Garbage/negative values clamp to
    // block (1); the parser only produces 0/1/2 anyway.
    s_au1_mode = (cfg->chainsaw_sfx_fix == 2) ? 2 : 1;
    void* tramp = WP_NULL;
    if (!wp_patch_detour(WP_AU1_RVA, (void*)&wp_au1_hook, &tramp)) {
        wp_status_set("AU1_chainsaw", WP_ST_FAILED,
                      "post-wrapper head detour refused (rva 0x18f75d0)");
        return WP_FALSE;
    }
    // Arm-then-assign, same order as every head detour in this project: the
    // transient window between the two stores is handled by the hook's
    // entry guard above.
    g_au1_orig = (WP_AU1_ORIG)tramp;
    const char* detail = (s_au1_mode == 2)
        ? "log-only (6 chainsaw event names)"
        : "block 5 chainsaw event posts (Stop twin passes)";
    wp_status_set("AU1_chainsaw", WP_ST_INSTALLED, detail);
    wp_logf("patch: AU1_CHAINSAW installed - post-wrapper detour at rva "
            "0x18f75d0, %s", detail);
    return WP_TRUE;
}


// ------------------------------------------------------------------ W17-AU3
// Mute gates first in the cat-8 SFX wrapper (FUN_1418f7840). The original
// window at rva 0x18f7850..0x18f7871 resolves the Wwise event id (two calls
// that each take a critical section) BEFORE testing the two mute-gate bytes
// at 0x1436b9cd0/cd1, so every muted call pays the full lookup and throws it
// away. This 34-byte in-place reorder (same length, nothing at or after
// rva 0x18f7872 moves) runs the two byte-tests first and jumps to the
// existing muted tail at 0x18f788c on either hit - the identical tail the
// original je's reach. Unmuted path: same instructions, same order of
// side effects (the two cmps touch no registers, and both resolvers were
// proven pure of the gates, so hoisting them past the test is
// behavior-identical). Byte-planned source: w17-scout-S.md + GATES-impl-w17
// R5; all six relocated targets re-resolved identical by the coordinator.

static const u8 WP_AU3_EXPECTED[34] = {
    0xe8, 0xbb, 0xfa, 0xff, 0xff,              // call 0x1418f7310 (resolver 1)
    0x0f, 0xb7, 0xd3,                          // movzx edx, bx
    0x48, 0x8b, 0xc8,                          // mov rcx, rax
    0xe8, 0x80, 0xfc, 0xff, 0xff,              // call 0x1418f74e0 (resolver 2)
    0x80, 0x3d, 0x69, 0x24, 0xdc, 0x01, 0x01,  // cmp byte [0x1436b9cd0], 1
    0x74, 0x23,                                // je 0x1418f788c
    0x80, 0x3d, 0x61, 0x24, 0xdc, 0x01, 0x01,  // cmp byte [0x1436b9cd1], 1
    0x74, 0x1a                                 // je 0x1418f788c
};
static const u8 WP_AU3_GATES_FIRST[34] = {
    0x80, 0x3d, 0x79, 0x24, 0xdc, 0x01, 0x01,  // cmp byte [0x1436b9cd0], 1
    0x74, 0x33,                                // je 0x1418f788c
    0x80, 0x3d, 0x71, 0x24, 0xdc, 0x01, 0x01,  // cmp byte [0x1436b9cd1], 1
    0x74, 0x2a,                                // je 0x1418f788c
    0xe8, 0xa9, 0xfa, 0xff, 0xff,              // call 0x1418f7310
    0x0f, 0xb7, 0xd3,                          // movzx edx, bx
    0x48, 0x8b, 0xc8,                          // mov rcx, rax
    0xe8, 0x6e, 0xfc, 0xff, 0xff               // call 0x1418f74e0
};

#define WP_AU3_RVA_WINDOW 0x18f7850u

BOOL wp_patch_au3_install(const WpConfig* cfg) {
    if (!cfg || !cfg->mute_gates_first) {
        wp_status_set("W17-AU3_mutegates", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    if (!wp_patch_bytes(WP_AU3_RVA_WINDOW, WP_AU3_EXPECTED,
                        sizeof(WP_AU3_EXPECTED), WP_AU3_GATES_FIRST,
                        sizeof(WP_AU3_GATES_FIRST))) {
        wp_status_set("W17-AU3_mutegates", WP_ST_FAILED,
                      "bytes drifted at rva 0x18f7850");
        wp_logf("patch: MUTE_GATES_FIRST refused - the 34B window at rva "
                "0x18f7850 does not match FUN_1418f7840's resolver-first "
                "layout");
        return WP_FALSE;
    }
    wp_logf("patch: MUTE_GATES_FIRST installed - cat-8 SFX wrapper tests "
            "mute gates before event-id resolution (rva 0x18f7850, 34B "
            "reorder); muted calls skip both resolver lookups");
    wp_status_set("W17-AU3_mutegates", WP_ST_INSTALLED,
                  "mute gates hoisted above resolvers");
    return WP_TRUE;
}
