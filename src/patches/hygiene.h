// WPatch - hygiene module installers (F3 crash-upload neuter, GB retry
// fail-fast). See src/patches/hygiene.cpp for the site documentation; both
// patches are verified same-length data rewrites from VERIFIED_SITES.md.
#ifndef WPATCH_PATCHES_HYGIENE_H
#define WPATCH_PATCHES_HYGIENE_H
#include "../wpatch.h"
BOOL wp_patch_f3_install(const WpConfig* cfg);
BOOL wp_patch_gb_install(const WpConfig* cfg);
#endif // WPATCH_PATCHES_HYGIENE_H
