// WPatch - replay-ring patch (wave-17). One live site:
//
//   SA5 (WrapReplayCounter) - 6-byte in-place swap at rva 0x1984886 inside the
//     replay writer (FUN_141984570 cluster). The per-ring file counter at
//     ring+0x180 is incremented (`ff 80 80 01 00 00` = inc dword [rax+0x180])
//     on every successful save with NO wrap, so writes past 100 produce
//     replay100.dat-class names outside the %02d namespace. Two leak classes
//     both die at this one site (wave-17 scout R, byte-verified):
//       (a) the counter itself can exceed 99 (the wave-15 finding);
//       (b) the create-failure early exit (je 0x14198488e fired at rva
//           0x19847e1 AFTER the pre-delete decremented count) makes the NEXT
//           successful save take the count<cap path and name the file with the
//           RAW counter (10, 11, 12 ...), which is how replay100.dat actually
//           appeared on disk.
//     The fix stores edx - which is provably the just-stored writeIdx
//     (0x14198487f stores edx to [r8+0x44]; the only instruction between that
//     store and the inc is `mov rax,[rsi]` at 0x141984883, which does not
//     touch edx) - so the counter becomes permanently bounded to 0..cap(10)
//     and every file name comes from the same bounded seed space as the ring
//     table itself. Cap is hardcoded 10 by the manager ctor (written exactly
//     once; no reset path ever rewrites it), and the ring's delete/create
//     modulo sites reload cap+1 live from ring+0x38 at all three div sites,
//     so nothing else needs touching. Known accepted trade-off (scout R):
//     a rare transient duplicate name across two ring entries after a
//     failure-retry sequence - the dangling entry self-heals on the next ring
//     cycle, and the alternative (leaking 3-digit orphans forever) is worse.
//
// Byte-planned source: analysis/scratch/w17-scout-R.md + GATES-impl-w17.md R5.
// The installer asserts the exact 6 original bytes before writing and refuses
// on drift (that refusal is the runtime guard, per project convention).

#include "replay.h"

#include "../patches.h"
#include "../wpatch.h"

static const u8 WP_RP_SA5_EXPECTED[6] = {
    0xff, 0x80, 0x80, 0x01, 0x00, 0x00  // inc dword ptr [rax+0x180]
};
static const u8 WP_RP_SA5_WRAP[6] = {
    0x89, 0x90, 0x80, 0x01, 0x00, 0x00  // mov dword ptr [rax+0x180], edx
};

#define WP_RP_RVA_SA5_COUNTER 0x1984886u

BOOL wp_patch_sa5_install(const WpConfig* cfg) {
    if (!cfg || !cfg->wrap_replay_counter) {
        wp_status_set("SA5_replay", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    // Assert the exact inc instruction, then swap in the bounded counter
    // store. Same length, one window, no neighbors touched.
    if (!wp_patch_bytes(WP_RP_RVA_SA5_COUNTER, WP_RP_SA5_EXPECTED,
                        sizeof(WP_RP_SA5_EXPECTED), WP_RP_SA5_WRAP,
                        sizeof(WP_RP_SA5_WRAP))) {
        wp_status_set("SA5_replay", WP_ST_FAILED,
                      "bytes drifted at rva 0x1984886");
        wp_logf("patch: WRAP_REPLAY_COUNTER refused - the inc at rva 0x1984886 "
                "does not match the 6 expected bytes");
        return WP_FALSE;
    }
    wp_logf("patch: WRAP_REPLAY_COUNTER installed - replay file counter bound "
            "to writeIdx (rva 0x1984886, 6B: inc [rax+0x180] -> mov "
            "[rax+0x180],edx); counter can no longer escape the %02d name "
            "space or leak on create-failure retries");
    wp_status_set("SA5_replay", WP_ST_INSTALLED,
                  "replay counter bound to ring writeIdx");
    return WP_TRUE;
}
