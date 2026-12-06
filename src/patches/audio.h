// WPatch - AU1: chainsaw SFX event choke-point filter (src/patches/audio.cpp).
#ifndef WPATCH_PATCHES_AUDIO_H
#define WPATCH_PATCHES_AUDIO_H

#include "../wpatch.h"

// Installs the AU1 chainsaw-event filter when cfg->chainsaw_sfx_fix is 1
// (block) or 2 (log-only). Returns WP_TRUE when the detour armed.
BOOL wp_patch_au1_install(const WpConfig* cfg);

#endif // WPATCH_PATCHES_AUDIO_H

// W17-AU3 (MuteGatesFirst): reorder FUN_1418f7840's mute-gate tests above
// its event-id resolvers. Window rva 0x18f7850, 34B, behavior-identical.
BOOL wp_patch_au3_install(const WpConfig* cfg);
