// WPatch - replay-ring patch declarations (wave-17). See replay.cpp for the
// byte-proven site notes; this header only declares the installer.
#ifndef WPATCH_PATCHES_REPLAY_H
#define WPATCH_PATCHES_REPLAY_H
#include "../wpatch.h"

// SA5 (WrapReplayCounter): bind the replay file counter to the ring writeIdx
// so names stay inside the %02d namespace. Byte window rva 0x1984886, 6B.
BOOL wp_patch_sa5_install(const WpConfig* cfg);

#endif // WPATCH_PATCHES_REPLAY_H
