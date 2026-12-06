// WPatch - render-path module installers (C1 message-pump Sleep removal,
// C2 marker-name widen-cache). See src/patches/render.cpp for the site
// documentation; sites are byte-proven in VERIFIED_SITES.md C1 (PERF-01)
// and C2 (PERF-04).
#ifndef WPATCH_PATCHES_RENDER_H
#define WPATCH_PATCHES_RENDER_H
#include "../wpatch.h"
BOOL wp_patch_c1_install(const WpConfig* cfg);
BOOL wp_patch_c2_install(const WpConfig* cfg);
#endif // WPATCH_PATCHES_RENDER_H
