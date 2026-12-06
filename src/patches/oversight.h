// WPatch - the developer-oversight installers (W15-01 error-name index clamp,
// W15-14 body-part index clamp, W16-REDIR 3xx re-send band). Each site is
// byte-proven against the live executable in src/patches/oversight.cpp; this
// header only declares them.
//
// W15-07 (EnableDebugDirectorGate) is GONE (wave-22, 2026-09-27): the director
// condition flip at rva 0x194d297 shipped 0 because nothing downstream of it was
// ever verified, and an unverified switch that can break a scene is not worth
// keeping as an experiment. The declaration is not renamed, it is not present.
#ifndef WPATCH_PATCHES_OVERSIGHT_H
#define WPATCH_PATCHES_OVERSIGHT_H
#include "../wpatch.h"

BOOL wp_patch_w15_01_install(const WpConfig* cfg);
BOOL wp_patch_w15_14_install(const WpConfig* cfg);
// W16-REDIR: the 3xx status band that re-sends with no hop counter (pasted-list
// item G7, verified against the live image before shipping).
BOOL wp_patch_w16_redirect_install(const WpConfig* cfg);

// The upper bound of the error-name pointer table, measured from the live image
// (see oversight.cpp). Exposed so the selftest can pin the clamp against the
// same number the installer asserts at runtime rather than against a literal.
#define WP_ERRNAME_TABLE_ENTRIES 127u

// Index clamp, pure, so the selftest can drive every boundary without a game.
i32 wp_errname_clamp(i32 idx);

// The upper bound of the body-part pointer table at rva 0x2d83a70, measured from
// the live image the same way (20 entries: "_L", "_R", "Chest", ... "Ears", then
// the "Delete" string that terminates the walk). The installer re-derives this at
// runtime and refuses on any other value; the selftest pins the clamp against
// this same number rather than against a literal.
#define WP_BODYPART_TABLE_ENTRIES 20u

// Index clamp, pure, so the selftest can drive every boundary without a game.
i32 wp_bodypart_clamp(i32 idx);

#endif // WPATCH_PATCHES_OVERSIGHT_H
