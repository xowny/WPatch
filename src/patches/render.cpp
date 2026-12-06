// WPatch - render-path patch modules (C1, C2).
//
// Both sites in this file are byte-proven in analysis/scratch/VERIFIED_SITES.md
// - C1 (PERF-01) and C2 (PERF-04) - and both were re-verified against the live
// exe (WWE2K23_x64.exe) immediately before this code was written: C1's two
// 6-byte Sleep call sites matched 6/6 at their rvas, C2's 19-byte prologue
// matched 19/19. Function semantics below come from the Ghidra corpus exports.
#include "patches.h"
#include "render.h"

// MSVC SEH: the file-level rule from hooks.cpp applies here too.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

// ------------------------------------------------------------------ C1 ------
// Message-pump dual-Sleep removal (gate marker C1_MSGPUMP; VERIFIED_SITES.md
// C1 (PERF-01), PATCH-SAFE).
//
// FUN_141a4abd0 is the app's main message pump. Its PM_NOREMOVE drain loop
// calls Sleep(1) twice per pass - once while the queue still has messages,
// once after it empties - so every idle frame pays two 1 ms sleeps that the
// render loop then has to make up. NOPing both call sites removes the floor.
//
// Site 1: VA 0x141a4acd5 (rva 0x1a4acd5), expected ff 15 0d 25 f3 00 =
// `call qword ptr [rip+0x00f3250d]` -> Sleep IAT slot 0x14297d1e8.
// Site 2: VA 0x141a4acfe (rva 0x1a4acfe), expected ff 15 e4 24 f3 00 =
// the second indirect call to the same slot.
//
// Both windows are RIP-relative FF 15 disp32, but each disp targets its own
// destroyed instruction: once the 6 bytes are 90s the reference disappears
// cleanly, and the +-8B linear disassembly shows no neighbor disp reaching
// into either window. The Sleep IAT slot itself is cited by 103 functions -
// patching the slot would break all of them; only these two call sites are
// touched.
//
// BUSY-SPIN risk (VERIFIED_SITES C1 (g)), deliberately accepted: PeekMessageW
// with PM_NOREMOVE is non-blocking, so with both Sleeps gone the pump can spin
// on up to one core while it runs. The drain loop itself still ends (the queue
// empties) - the spin is in the pump's own idle gap, and the fix_message_pump
// INI key is the user's regulator: key=0 restores stock behavior on next boot.
//
// Sites are independent; no atomicity requirement. If one refuses (bytes
// drifted - game update), the engine's REFUSED log line carries the
// expected/found bytes, the other site's result is kept, and the status names
// the refusing site.

static const u8 WP_RN_C1_S1_EXPECTED[6] = {0xff, 0x15, 0x0d, 0x25, 0xf3, 0x00};
static const u8 WP_RN_C1_S2_EXPECTED[6] = {0xff, 0x15, 0xe4, 0x24, 0xf3, 0x00};

BOOL wp_patch_c1_install(const WpConfig* cfg) {
    if (!cfg || !cfg->fix_message_pump) {
        wp_status_set("C1_msgpump", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    BOOL s1 = wp_patch_nop(0x1a4acd5, WP_RN_C1_S1_EXPECTED, 6, 6);
    BOOL s2 = wp_patch_nop(0x1a4acfe, WP_RN_C1_S2_EXPECTED, 6, 6);
    if (s1 && s2) {
        wp_status_set("C1_msgpump", WP_ST_INSTALLED, "2 Sleep(1) call sites NOPed");
        wp_logf("patch: C1_MSGPUMP installed - msgpump Sleep(1) x2 removed (rva 0x1a4acd5, 0x1a4acfe)");
        return WP_TRUE;
    }
    // Refusal: the engine already logged its REFUSED line with the bytes that
    // were actually found. Name the site(s), keep whatever the other site did.
    if (!s1 && !s2) {
        wp_status_set("C1_msgpump", WP_ST_FAILED,
                      "both sites refused (rva 0x1a4acd5, 0x1a4acfe)");
        wp_logf("patch: C1_MSGPUMP refused - both call sites drifted");
    } else if (!s1) {
        wp_status_set("C1_msgpump", WP_ST_FAILED, "site 1 refused (rva 0x1a4acd5)");
        wp_logf("patch: C1_MSGPUMP refused - site 1 (rva 0x1a4acd5) drifted");
    } else {
        wp_status_set("C1_msgpump", WP_ST_FAILED, "site 2 refused (rva 0x1a4acfe)");
        wp_logf("patch: C1_MSGPUMP refused - site 2 (rva 0x1a4acfe) drifted");
    }
    return WP_FALSE;
}

// ------------------------------------------------------------------ C2 ------
// Marker-name widen-cache (gate marker C2_MARKER; VERIFIED_SITES.md C2
// (PERF-04), DETOUR-REQUIRED). Head detour of FUN_1402423a0 (rva 0x2423a0).
//
// What the function does, proven in the Ghidra corpus for FUN_1402423a0:
//   (a) RCX is a marker name (narrow char*): `MOV RDI,RCX` @0x1402423d1 and
//       the widen loop reads [RDI] @0x1402424b0.
//   (b) The return value is the popped marker object: `MOV RAX,RSI`
//       @0x1402424ef, with RSI loaded by the pop @0x140242492.
//   (c) The pop reads depth before decrementing and writes it back after:
//       entry read @0x1402423c5 ([0x144349d34]), pop block @0x140242489-96
//       (stack <- [0x144349d20], --depth, marker <- stack[depth],
//       [0x144349d34] <- depth).
//   (d) The vcall takes (obj = [marker+0x10], wide = [RSP+0x50]) and calls
//       vtable slot 6 (`CALL [RAX+0x30]` @0x1402424ec).
// It runs 46 times per frame: CRender::BeginRender @0x141a2dc28 plus the
// 45-marker loop @0x141a30da5 in FUN_141a30d00. The widen loop (<=128
// wchar stores) is the whole per-call cost; everything else is a handful
// of loads. This hook caches the widened names keyed by the char* pointer.
//
// Detour mechanics: the stolen 12-byte prologue (MOV R11,RSP; MOV [R11+0x18],
// RBP; MOV [R11+0x20],RSI; PUSH RDI) homes RBP/RSI into the caller-provided
// shadow space, which the epilogue restores - so a hook->trampoline CALL
// reproduces the original ABI exactly, and the trampoline resumes at
// 0x1402423ac (`SUB RSP,0x160`) with full fidelity.
//
// Cache: 64 entries, keyed by the name pointer, round-robin replacement
// (slot = s_c2_next++ & 63), linear first-match probe, no allocation. A hit
// copies all 128 wchars wholesale; garbage past the NUL is harmless because
// the vtable target reads only up to its own NUL (the original's stack
// buffer tail is the same kind of garbage). On a miss we replicate the widen
// loop exactly and store the result.
//
// Widen semantics, replicated byte-for-byte from the corpus:
//   - index seeds at 0: XOR EBP,EBP @0x1402423cb zeroes EBP before the
//     depth branch, and `MOV R8D,EBP` @0x1402424a9 picks it up on BOTH the
//     pop path and the depth==0 refill path.
//   - the NUL terminator IS stored (TEST DX,DX happens after the store).
//   - budget 0x80: a name of >=128 non-NUL chars exhausts the budget
//     mid-string and the buffer is passed UNTERMINATED - preserved as-is.
//   - the original's extra `MOV [R9],BP` @0x1402424dc is a provable no-op
//     and is NOT replicated: `LEA R9,[RSP+0x50]` @0x1402424b3 reloads
//     &wide[0] on every iteration, and `LEA R9,[R9+RCX*2]` @0x1402424c6 then
//     lands on the slot that was JUST stored (which holds 0), so the extra
//     store re-writes 0 over 0.
//
// The vcall ALWAYS runs - on cache hits too. VERIFIED_SITES C2 (d) says a
// hit skips "the widen loop and the vcall", but pooled markers are recycled
// (the push side FUN_141a4a960 is untouched by this patch), and callers
// dereference the returned marker; a marker that landed on a recycled slot
// must be re-labeled with the name it was popped for. Skipping the vcall
// would mislabel recycled markers. The cache saves only the widen loop.
//
// Name sources (correction to VERIFIED_SITES C2 (d), which claims ".rdata
// pointers at both callers"): BeginRender passes .rdata
// ("CRender::BeginRender" @0x1431694c0, LEA @0x141a2dc19), but the
// 45-marker loop in FUN_141a30d00 passes HEAP-INLINE slots ([R13+0x17a40]
// +0x2670 + i*0x2750, base re-read each iteration). That struct array is
// stable for the session, so pointer-keying stays sound: 46 distinct stable
// keys per frame, a 64-entry cache holds them all after one warm frame, and
// the worst case (a cold key) is exactly the original widen cost.
//
// Depth guard: the hook's fast path only pops when depth is in [1, 0x10000]
// and the pool stack is non-NULL. At depth==0 the original runs a pool
// REFILL (0x1402423e3-0x140242487: CALL FUN_140271e50 plus vtable calls)
// before the widen - the hook declines and calls the trampoline so the
// refill runs. depth>0x10000 or a NULL stack is defensive: decline, let the
// original do whatever the original does.
//
// Fault containment (one barrier, in the hook only; the vcall CALL inside
// the __try body is what keeps the SEH handler real for check_seh.py):
// the probe/widen/cache-fill run INSIDE the barrier BEFORE the pop, so a
// fault there leaves the pool untouched and the trampoline re-runs the
// original cleanly. Once the pop commits (depth writeback), a fault in the
// vcall must NOT reach the trampoline - that would double-pop and corrupt
// the pool - so the popped marker is returned instead (its name may be
// stale, but the pool stays consistent and the caller gets a real object).
// pop_done/ok/marker are volatile because they are assigned inside the
// __try and observed after the __except: the unwinder restores nonvolatile
// registers to their entry state, so any register-cached copy would be
// lost on the fault path - this is the same class of trap as the
// "rule that costs a crash" in wpatch.h.
//
// Single-threaded use assumed: installers run on the init thread before the
// render loop starts; the hook runs only on the render thread. The cells
// are initialized before the detour goes live, so the hook never sees them
// NULL; g_c2_orig is the one value written after the detour (engine order:
// hook first, then *trampoline_out), and the hook guards it for that
// microscopic window anyway.
//
// No logging in this hook: 46 calls per frame. Install-time logging only.

typedef void  (__stdcall* WP_C2_SETNAME)(void* obj, const u16* wide);
typedef void* (__stdcall* WP_C2_ORIG)(const char* name);

typedef struct WpC2CacheEntry {
    const char* key;      // NULL = empty slot
    u16         wide[128];
} WpC2CacheEntry;

static WpC2CacheEntry s_c2_cache[64];   // BSS, zero-initialized = all empty
static u32            s_c2_next;        // round-robin cursor
static WP_C2_ORIG     g_c2_orig;        // trampoline; NULL until installed
static volatile u32*  s_c2_depth_cell;  // game pool depth  (host_base + 0x4349d34)
static void***        s_c2_stack_cell;  // cell holding the pool's marker-array
                                       // base (host_base + 0x4349d20; the
                                       // array itself is the void** the pop
                                       // indexes - corpus 0x140242489/92)

static const u8 WP_RN_C2_PROLOGUE[19] = {
    0x4c, 0x8b, 0xdc,                         // MOV R11,RSP
    0x49, 0x89, 0x6b, 0x18,                   // MOV [R11+0x18],RBP
    0x49, 0x89, 0x73, 0x20,                   // MOV [R11+0x20],RSI
    0x57,                                     // PUSH RDI
    0x48, 0x81, 0xec, 0x60, 0x01, 0x00, 0x00, // SUB RSP,0x160
};

static void* __stdcall wp_c2_hook(const char* name) {
    // Volatile: assigned inside __try, observed after __except (see the
    // fault-containment note above). marker is `void* volatile` for the
    // same reason - the post-pop fault path returns it.
    void* volatile marker = WP_NULL;
    volatile u32    ok       = 0;
    volatile u32    pop_done = 0;
    WP_BARRIER_BEGIN
        u16 wide[128];
        u32 hit = 0xffffffffu;
        if (name != WP_NULL) {
            for (u32 s = 0; s < 64; ++s) {
                if (s_c2_cache[s].key == name) { hit = s; break; }
            }
        }
        if (hit != 0xffffffffu) {
            for (u32 i = 0; i < 128; ++i) wide[i] = s_c2_cache[hit].wide[i];
        } else {
            // Widen replica - see the semantics block above: NUL stored,
            // budget counts every stored char, exhaust leaves unterminated.
            u32 i = 0;
            u32 budget = 128;
            while (budget != 0) {
                u16 c = (u16)(i32)*(const signed char*)(name + i);
                wide[i] = c;
                --budget;
                if (c == 0) break;
                ++i;
            }
            if (name != WP_NULL) {
                u32 slot = s_c2_next & 63u;
                s_c2_next = s_c2_next + 1u;
                s_c2_cache[slot].key = name;
                for (u32 j = 0; j < 128; ++j) {
                    s_c2_cache[slot].wide[j] = wide[j];
                }
            }
        }
        // Pop. Decline (fall through, flags stay 0) when the fast path
        // cannot reproduce the original: depth==0 means the pool is empty
        // and the original's refill must run; depth>0x10000 or a NULL
        // stack is not a state the original can be trusted to reach here.
        u32 depth = *s_c2_depth_cell;
        if (depth != 0 && depth <= 0x10000u && s_c2_stack_cell != WP_NULL) {
            void** stack = *s_c2_stack_cell;
            if (stack != WP_NULL) {
                marker = stack[depth - 1];
                *s_c2_depth_cell = depth - 1;
                pop_done = 1;
                // vcall: set the popped marker's name to the widened copy.
                void* obj = *(void**)((u8*)marker + 0x10);
                void** vt = *(void***)obj;
                WP_C2_SETNAME fn = (WP_C2_SETNAME)vt[6];
                fn(obj, wide);
                ok = 1;
            }
        }
    WP_BARRIER_END
    if (ok || pop_done) return marker;      // pop committed - never re-pop
    if (g_c2_orig) return g_c2_orig(name);   // decline: run the original
    return WP_NULL;                          // pre-install fault window
}

BOOL wp_patch_c2_install(const WpConfig* cfg) {
    if (!cfg || !cfg->cache_marker_names) {
        wp_status_set("C2_marker", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    // Prologue drift assert: identical expected/replacement windows, so the
    // expected-bytes compare IS the whole effect - wp_patch_bytes logs its
    // own REFUSED line with expected/found bytes if the 19 bytes moved.
    if (!wp_patch_bytes(0x2423a0, WP_RN_C2_PROLOGUE, 19,
                        WP_RN_C2_PROLOGUE, 19)) {
        wp_status_set("C2_marker", WP_ST_FAILED,
                      "prologue drift at rva 0x2423a0");
        wp_logf("patch: C2_MARKER refused - prologue drift at FUN_1402423a0 "
                "(rva 0x2423a0)");
        return WP_FALSE;
    }
    // Cells first: once the detour is live the hook may read them at any
    // moment, and they are plain BSS writes with no risk of their own.
    s_c2_depth_cell = (volatile u32*)(wp_host_base() + 0x4349d34);
    s_c2_stack_cell = (void***)(wp_host_base() + 0x4349d20);
    void* tramp = 0;
    if (!wp_patch_detour(0x2423a0, (void*)&wp_c2_hook, &tramp)) {
        wp_status_set("C2_marker", WP_ST_FAILED,
                      "detour refused at rva 0x2423a0");
        wp_logf("patch: C2_MARKER refused - detour at FUN_1402423a0 "
                "(rva 0x2423a0)");
        return WP_FALSE;
    }
    g_c2_orig = (WP_C2_ORIG)tramp;
    wp_status_set("C2_marker", WP_ST_INSTALLED,
                  "C2_MARKER widen-cache live (64-entry, ptr-keyed)");
    wp_logf("patch: C2_MARKER installed - marker widen-cache at "
            "FUN_1402423a0 (rva 0x2423a0, 64-entry ptr-keyed cache, "
            "trampoline fallback)");
    return WP_TRUE;
}
