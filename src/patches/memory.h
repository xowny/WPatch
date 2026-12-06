// WPatch - memory module installers (E2 moves-DB ctor-loop drop, E1 Tspe
// event-object leak fix, D1 Oodle decompress lock narrowing). See
// src/patches/memory.cpp for the site documentation; all sites are verified
// against VERIFIED_SITES.md sections E2/E1/D1.
#ifndef WPATCH_PATCHES_MEMORY_H
#define WPATCH_PATCHES_MEMORY_H
#include "../wpatch.h"
BOOL wp_patch_e2_install(const WpConfig* cfg);
BOOL wp_patch_e1_install(const WpConfig* cfg);
BOOL wp_patch_d1_install(const WpConfig* cfg);
#endif // WPATCH_PATCHES_MEMORY_H
