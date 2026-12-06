// WPatch - Bink movie-path patch module (M1).
//
// Both sites in this file are byte-proven (BINK-01, VERIFIED_SITES.md entry
// append-pending) and both were re-verified against the live exe
// (WWE2K23_x64.exe, sha 5f299830...) immediately before this code was written:
// each 6-byte call site matched 6/6 at its rva, and the wider window
// 0x141c91320-0x141c913a0 (including the mov edx,-1 between the two calls)
// was confirmed intact. Function semantics below come from the Ghidra corpus
// export of FUN_141c911d0.
#include "patches.h"
#include "bink.h"

// ------------------------------------------------------------------ M1 ------
// Bink skip-loop decode drop (gate marker M1_BINKSKIP; VERIFIED_SITES.md
// BINK-01, PATCH-SAFE).
//
// FUN_141c911d0 is the game's Bink frame-advance function. Its catch-up/skip
// loop (entry test @rva 0x1c912d1, loop body 0x1c912e0-0x1c91380, loop-back
// edge @rva 0x1c91380) runs while BinkShouldSkip(bink)==1: every iteration
// calls BinkNextFrame, swaps surfaces, then does a FULL async decode and an
// INFINITE blocking wait - for a frame the very next NextFrame discards.
//
// Site 1: VA 0x141c91334 (rva 0x1c91334), expected ff 15 f6 ce ce 00 =
// `call qword ptr [rip+0x00cecef6]` -> BinkDoFrameAsyncMulti IAT slot
// 0x14297e230 (bink2w64.dll).
// Site 2: VA 0x141c91343 (rva 0x1c91343), expected ff 15 df ce ce 00 =
// `call qword ptr [rip+0x00cecedf]` -> BinkDoFrameAsyncWait IAT slot
// 0x14297e228, entered with edx=0xffffffff (`mov edx,-1` sits between the
// two calls) - wait until complete, no timeout.
//
// Both windows are RIP-relative FF 15 disp32 whose disp dies cleanly with
// the 90s (C1 precedent): no neighbor instruction reaches into either
// window, and the IAT slots themselves are cited by other callers which are
// not touched - only these two call sites inside the skip loop.
//
// The post-loop real path (0x141c9138a onward: NextFrame, swap, [rbx+0x1c]=0,
// FUN_141c90700, done-latch) is untouched. Loop-exit semantics are unchanged:
// the loop still calls NextFrame and swaps per iteration, ShouldSkip is
// re-polled every pass (call at 0x141c91378, back-edge at 0x141c91380), and
// ShouldSkip returns 0 near film end regardless of decode - so the loop
// still advances and still exits.
// Only the decode-and-wait of to-be-discarded frames is gone. The counter
// update at 0x141c91349-0x141c9136e (advance [rbx+0xf8] by one, modulo the
// [rbx+0x30] -> [0x230] rate) sits after site 2 and outside both NOP
// windows, so that per-iteration bookkeeping keeps running exactly as
// before.
//
// Interaction with WPatch movie fast-forward (src/hooks.cpp): the plugin's
// fast-forward drives exactly this game loop (its comments cite
// 0x1c912d1/0x1c91380), forcing ShouldSkip=1 while within budget - so plugin
// fast-forward currently pays the full decode+wait per skipped frame too.
// M1 makes plugin fast-forward cheaper as well.
//
// RESIDUAL RISK, deliberately accepted: RAD's ShouldSkip API is designed to
// be paired with skipping decode, and audio for skipped frames is dropped
// by design via NextFrame. If any movie relied on decode-while-skip for its
// audio timeline, audio during fast-forward could drop - but the plugin's
// own fast-forward already forces ShouldSkip through this same loop, so
// nothing new is asked of the engine. BinkClose and frame-advance accounting
// are untouched. skip_bink_skip_decode=0 reverts on next boot.
//
// Sites are independent; no atomicity requirement. The write itself is
// idempotent (90 over 90), but the engine's expected-window guard means a
// second install attempt against already-NOPed sites refuses with a drift
// line - harmless, because installs run once per process. If one site
// refuses (bytes drifted - game update), the engine's REFUSED log line
// carries the expected/found bytes, the other site's result is kept, and
// the status names the refusing site.

static const u8 WP_BK_M1_S1_EXPECTED[6] = {0xff, 0x15, 0xf6, 0xce, 0xce, 0x00};
static const u8 WP_BK_M1_S2_EXPECTED[6] = {0xff, 0x15, 0xdf, 0xce, 0xce, 0x00};

BOOL wp_patch_m1_install(const WpConfig* cfg) {
    if (!cfg || !cfg->skip_bink_skip_decode) {
        wp_status_set("M1_binkskip", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    BOOL s1 = wp_patch_nop(0x1c91334, WP_BK_M1_S1_EXPECTED, 6, 6);
    BOOL s2 = wp_patch_nop(0x1c91343, WP_BK_M1_S2_EXPECTED, 6, 6);
    if (s1 && s2) {
        wp_status_set("M1_binkskip", WP_ST_INSTALLED,
                      "2 skip-loop decode/wait call sites NOPed");
        wp_logf("patch: M1_BINKSKIP installed - Bink skip-loop decode+wait "
                "removed (rva 0x1c91334, 0x1c91343)");
        return WP_TRUE;
    }
    // Refusal: the engine already logged its REFUSED line with the bytes that
    // were actually found. Name the site(s), keep whatever the other site did.
    if (!s1 && !s2) {
        wp_status_set("M1_binkskip", WP_ST_FAILED,
                      "both sites refused (rva 0x1c91334, 0x1c91343)");
        wp_logf("patch: M1_BINKSKIP refused - both call sites drifted");
    } else if (!s1) {
        wp_status_set("M1_binkskip", WP_ST_FAILED, "site 1 refused (rva 0x1c91334)");
        wp_logf("patch: M1_BINKSKIP refused - site 1 (rva 0x1c91334) drifted");
    } else {
        wp_status_set("M1_binkskip", WP_ST_FAILED, "site 2 refused (rva 0x1c91343)");
        wp_logf("patch: M1_BINKSKIP refused - site 2 (rva 0x1c91343) drifted");
    }
    return WP_FALSE;
}


// ------------------------------------------------------------------ W17-MNEST
// Skip the net-zero critical-section block in the movie worker
// (FUN_141c90700). On the [movie+0x33c]!=0 path the original code enters
// CS-A (the heap-embedded lock at movie+0x10), bumps the nesting-depth
// counter at movie+0x38, restores it, then leaves CS-A - two kernel32
// transitions per movie frame wrapping a provably dead counter swing
// (movie+0x38 has zero corpus readers; only writers are this block and its
// twin in FUN_141c90140). No caller holds CS-A at any of the three call
// sites (nested-entry hypothesis checked and DISCONFIRMED by wave-17 scout
// S), so skipping the whole block is safe. The one-byte lever: JZ->JMP at
// rva 0x1c90750 (74 -> eb), same target 0x141c90796, jumping over the
// 68-byte dead block. Flags and register state at the jump are dead at both
// sites. Byte-planned source: w17-scout-S.md + GATES-impl-w17 R5.

// Assert the full 2-byte pair (opcode + disp) so a drifted displacement
// refuses instead of jumping somewhere unintended; only the opcode flips.
static const u8 WP_MNEST_EXPECTED[2] = { 0x74, 0x44 };  // jz 0x141c90796
static const u8 WP_MNEST_JMP[2]     = { 0xeb, 0x44 };   // jmp 0x141c90796

#define WP_MNEST_RVA_JZ 0x1c90750u

BOOL wp_patch_mnest_install(const WpConfig* cfg) {
    if (!cfg || !cfg->skip_dead_movie_cs) {
        wp_status_set("W17-MNEST_moviecs", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    if (!wp_patch_bytes(WP_MNEST_RVA_JZ, WP_MNEST_EXPECTED,
                        sizeof(WP_MNEST_EXPECTED), WP_MNEST_JMP,
                        sizeof(WP_MNEST_JMP))) {  // asserts 74 44; writes eb 44
        wp_status_set("W17-MNEST_moviecs", WP_ST_FAILED,
                      "bytes drifted at rva 0x1c90750");
        wp_logf("patch: SKIP_DEAD_MOVIE_CS refused - rva 0x1c90750 is not "
                "the expected jz over the CS-A block in FUN_141c90700");
        return WP_FALSE;
    }
    wp_logf("patch: SKIP_DEAD_MOVIE_CS installed - net-zero CS block skipped "
            "per movie frame (rva 0x1c90750, opcode jz->jmp, disp 0x44 and "
            "target 0x141c90796 unchanged); removes two kernel32 calls per "
            "frame");
    wp_status_set("W17-MNEST_moviecs", WP_ST_INSTALLED,
                  "dead per-frame CS block skipped");
    return WP_TRUE;
}
