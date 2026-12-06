// WPatch - Bink movie-path module installer (M1 Bink skip-loop decode
// drop). See src/patches/bink.cpp for the site documentation; the sites are
// byte-proven against the live exe (VERIFIED_SITES.md BINK-01, entry
// append-pending).
#ifndef WPATCH_PATCHES_BINK_H
#define WPATCH_PATCHES_BINK_H
#include "../wpatch.h"
BOOL wp_patch_m1_install(const WpConfig* cfg);
#endif // WPATCH_PATCHES_BINK_H

// W17-MNEST (SkipDeadMovieCs): skip the net-zero CS block in FUN_141c90700.
// Window rva 0x1c90750, 1B jz->jmp. Counter has zero readers; no nested CS.
BOOL wp_patch_mnest_install(const WpConfig* cfg);
