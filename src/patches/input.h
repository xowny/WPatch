// WPatch - input-path installers (W15-02, the raw-input failure guard).
// See src/patches/input.cpp for the site documentation; the IAT slot, the
// wrapper's failure handling and the byte span it zeroes are all established
// there against live bytes of the pinned executable.
#ifndef WPATCH_PATCHES_INPUT_H
#define WPATCH_PATCHES_INPUT_H
#include "../wpatch.h"

BOOL wp_patch_w15_02_install(const WpConfig* cfg);

// The number of bytes the wrapper zeroes when the API reports failure, as a pure
// function so the selftest can drive it without a game. `declared` is the
// caller's capacity read BEFORE the call and `after` is what the API left in
// *pcbSize (0 when the caller passed no size pointer). See input.cpp for why
// the two are not interchangeable.
u32 wp_gri_zero_span(u32 declared, u32 after);

#endif // WPATCH_PATCHES_INPUT_H
