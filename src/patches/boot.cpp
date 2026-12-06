// WPatch - boot-side patches. This module owns the two live sites below,
// from analysis/scratch/VERIFIED_SITES.md:
//
//   B4  (SkipBenchmarkProbe)  - PATCH-SAFE 5B NOP at rva 0x2340e9. Marker
//                                B4_BENCH. The benchmark.dat probe call in
//                                FUN_140233970 is boot-only; the file's
//                                writers elsewhere are untouched and may
//                                still re-create it - harmless.
//   B2  (LazyBootRegistry)    - family-2 initterm slot zeroing, 8B .data cell
//                                at rva 0x298c018 (695 records x 5608B of
//                                construction skipped; zero corpus readers).
//                                The family-1 neighbour cell at rva 0x298c010
//                                (15 accessors) is NEVER written: RVA-wise
//                                verified readback (the live cells hold
//                                ASLR-relocated pointers, see the B2
//                                section), and a drift there refuses the
//                                patch before any write happens. Marker
//                                B2_REGISTRY.
//
// The third entry this module used to list is GONE (wave-22, 2026-09-27):
//
//   B1  (BackgroundCakMount)  - WITHDRAWN 2026-09-13, and REMOVED 2026-09-27.
//                                The worker-thread deferral of the serial
//                                bakedfile%02d.cak TOC-mount loop (detour
//                                on FUN_140282bc0) raced the boot thread's
//                                own TOC readers and crashed the 2026-09-12
//                                23:24 boot. The queue, worker, detour and
//                                prologue assert were already gone; what
//                                survived was a key that shipped as 1, an
//                                installer that logged a withdrawal line and
//                                returned FALSE, a B1_cakmount status row,
//                                and a selftest pinning the FALSE. None of it
//                                changed a byte of the game. The whole block
//                                is gone, marker B1_CAKMOUNT included, and
//                                the X(background_cak_mount, ...) row is gone
//                                from src/patchkeys.h with it. The mounts run
//                                synchronously on the boot thread, which is
//                                the original game behaviour. A future B1
//                                starts from a note here, not from this key.
//
// Same as the sibling patch modules: __try/__except is an MSVC extension the
// clang target accepts; this pragma keeps -Wpedantic quiet about the barrier.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

#include "boot.h"
#include "patches.h"

// ------------------------------------------------------------------- B4
// VERIFIED_SITES B4 (a)-(g). The probe call in FUN_140233970:
//   1402340e9  e8 a2 56 81 01   CALL FUN_141a49790 (benchmark probe)
// becomes five NOPs. Boot-only site; benchmark.dat writers elsewhere are
// untouched and the file may reappear - the boot-time read is what we remove.
static const u8 WP_BT_B4_EXPECTED[5] = { 0xe8, 0xa2, 0x56, 0x81, 0x01 };

BOOL wp_patch_b4_install(const WpConfig* cfg) {
    if (!cfg || !cfg->skip_benchmark_probe) {
        wp_status_set("B4_bench", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    if (!wp_patch_nop(0x2340e9, WP_BT_B4_EXPECTED, 5, 5)) {
        wp_status_set("B4_bench", WP_ST_FAILED,
                      "byte assert refused at rva 0x2340e9");
        return WP_FALSE;
    }
    wp_logf("patch: B4_BENCH installed - boot benchmark probe call NOPed "
            "(rva 0x2340e9, 5B)");
    wp_status_set("B4_bench", WP_ST_INSTALLED, "boot benchmark probe call NOPed");
    return WP_TRUE;
}

// ------------------------------------------------------------------- B2
// VERIFIED_SITES B2. The initterm table's slot cells hold RELOCATED pointers
// at runtime: the file ships preferred-base images (0x140096300 at rva
// 0x298c010, 0x140096340 at rva 0x298c018), but ASLR moves the whole image
// at load, so the live cells hold host_base+0x96300 / host_base+0x96340. The
// 2026-09-12 crash log line 189 is the bug this shape fixes: the old guard
// byte-compared the live neighbour against the preferred-base constant and
// refused a healthy table on every ASLR boot. Both checks are RVA-wise now -
// the neighbour must satisfy (slot - wp_host_base()) == 0x96300, and
// family-2's expected window is built at runtime from the live base. Refusal
// semantics unchanged: any mismatch refuses before a single byte is written.
// Family-1 (15 corpus accessors) is never written; family-2 (695 records x
// 5608B, zero readers) is the boot cost we skip.
static const u8 WP_BT_B2_ZEROS[8] = { 0 };

BOOL wp_patch_b2_install(const WpConfig* cfg) {
    if (!cfg || !cfg->lazy_boot_registry) {
        wp_status_set("B2_registry", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    // Pre-flight the family-1 neighbour (read-only, no patch): its live value
    // must be the shipped RVA 0x96300 (FUN_140096300) above the host base, or
    // we do not trust this table. The read itself can fault, so it keeps the
    // barrier; the wp_host_base() call inside the body is also what makes the
    // handler survive (a barrier with no call compiles away - see wpatch.h).
    volatile u64 neighbour = 0;
    volatile BOOL neighbour_ok = WP_FALSE;
    WP_BARRIER_BEGIN
        neighbour = *(volatile u64*)(wp_host_base() + 0x298c010);
        neighbour_ok = WP_TRUE;
    WP_BARRIER_END
    if (!neighbour_ok) {
        wp_status_set("B2_registry", WP_ST_FAILED,
                      "family-1 neighbour read faulted at rva 0x298c010");
        wp_logf("patch: B2_REGISTRY refused - neighbour read faulted "
                "(rva 0x298c010); family-2 left untouched");
        return WP_FALSE;
    }
    u64 base = (u64)(usize)wp_host_base();
    if ((u64)neighbour - base != 0x96300ull) {
        wp_status_set("B2_registry", WP_ST_FAILED,
                      "family-1 drift at rva 0x298c010 - table untrusted");
        wp_logf("patch: B2_REGISTRY refused - family-1 slot rva 0x298c010 is "
                "not the shipped RVA 0x96300 (slot %p over host base %p); "
                "family-2 NOT zeroed",
                (void*)(usize)neighbour, (void*)(usize)base);
        return WP_FALSE;
    }
    // Family-2's expected window is the LIVE image of the shipped pointer,
    // host_base + 0x96340 (FUN_140096340), little-endian - built at runtime
    // because a preferred-base byte image can never match under ASLR.
    u64 live_f2 = base + 0x96340ull;
    u8 f2_expected[8];
    for (u32 i = 0; i < 8; ++i) f2_expected[i] = (u8)(live_f2 >> (8u * i));
    if (!wp_patch_bytes(0x298c018, f2_expected, 8, WP_BT_B2_ZEROS, 8)) {
        wp_status_set("B2_registry", WP_ST_FAILED,
                      "family-2 slot assert refused at rva 0x298c018");
        return WP_FALSE;
    }
    wp_logf("patch: B2_REGISTRY installed - family-2 initterm slot zeroed "
            "(rva 0x298c018, 695 x 5608B of boot construction skipped); "
            "family-1 slot rva 0x298c010 holds the shipped RVA 0x96300 "
            "(readback %p over host base %p)",
            (void*)(usize)neighbour, (void*)(usize)base);
    wp_status_set("B2_registry", WP_ST_INSTALLED,
                  "family-2 initterm slot zeroed (695 x 5608B skipped)");
    return WP_TRUE;
}

// B1 (BackgroundCakMount) IS GONE ENTIRELY, AND NOTHING REPLACED IT.
//
// What was here: the withdrawn-key installer and the long note above it. The
// patch it belonged to was a detour on FUN_140282bc0 (rva 0x282bc0, the serial
// bakedfile%02d.cak TOC-mount loop) which deferred its four boot-thread call
// sites to an in-order worker queue. The 2026-09-12 23:24 boot died inside
// that design's accepted race window - the worker's mounts append to the
// shared TOC vector (FUN_14027ed10 -> DAT_14434d670, no locks, and every
// append can REALLOC the backing buffer) while the boot thread, carrying no
// barrier, is already reading it (FUN_140239470 / FUN_140238fe0). The log
// ended at "B1_CAKMOUNT worker start" and the process died ~2.3s later with
// no FAULT line and no WER event.
//
// WHAT WAS LEFT, AND WHY IT IS NOW GONE TOO (wave-22, 2026-09-27). The
// deferral, the queue, the worker and the prologue assert were already removed
// on 2026-09-13. What remained bought nothing and cost three things: a key
// that shipped as 1, so every boot parsed a setting for a feature that had
// none; an installer that wrote a withdrawal log line and returned WP_FALSE;
// and a status row whose only content was that withdrawal. WP_FALSE is what
// kept the boot line's "N applied, M skipped" honest, but it is a poor way to
// say "there is nothing here": it spends a table row, a config field, a
// duplicate counter, a parse branch, a log line and a status row to describe
// an absence. With the row removed there is no key to be off, so the "M
// skipped" column finally has nothing to report on a normal boot.
//
// The TOC mounts run synchronously on the boot thread. That is the original
// game behaviour and it is what the game shipped with, so the removal is a
// return to the untouched state rather than a change to it. The key
// BackgroundCakMount, the field background_cak_mount and the marker
// B1_CAKMOUNT are all gone from src/ as of this edit; WPatch.ini's copy of the
// key is the ini side, which is not this file's to change.
