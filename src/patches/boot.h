// WPatch - boot-side patches: B4 (benchmark probe NOP) and B2 (family-2
// registry slot zeroing).
//
// Gate markers (ledger greps src/patches/*.cpp): B4_BENCH, B2_REGISTRY. Keys:
// skip_benchmark_probe, lazy_boot_registry.
//
// Site facts are byte-verified against the live exe in
// analysis/scratch/VERIFIED_SITES.md (B4, B2 sections); the engine's
// expected-window asserts are the runtime re-check of the same bytes.
//
// B1 (BackgroundCakMount) is GONE (wave-22, 2026-09-27), declaration and all:
// withdrawn 2026-09-13 after its worker deferral crashed the 2026-09-12 boot,
// and the inert key is removed outright now. Marker B1_CAKMOUNT and key
// background_cak_mount are not renamed, they are not present; the whole story
// is in the tombstone at the foot of src/patches/boot.cpp.
#ifndef WPATCH_PATCHES_BOOT_H
#define WPATCH_PATCHES_BOOT_H

#include "../wpatch.h"

BOOL wp_patch_b4_install(const WpConfig* cfg);
BOOL wp_patch_b2_install(const WpConfig* cfg);

#endif // WPATCH_PATCHES_BOOT_H
