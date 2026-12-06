// WPatch - the graphics installer. See gfx.h for why this is Diagnostics-gated
// rather than a patchkeys.h row, and for exactly what is on (the census) versus
// built-but-unfired (the compute pass).
#include "patches.h"
#include "gfx.h"
// The engine-side name half of the census. Separate from the D3D12 half and
// separate from this file's status row: it reads no D3D12 object at all, and a
// refusal there must not report the D3D12 census as failed when the D3D12 census
// is running perfectly well.
#include "nameres.h"
#include "../d3d12/d3d12.h"
// The guarded substitution module. Included here for ONE function, and the
// include is here rather than in d3d12.h so the arming surface stays visible as
// the one place a key turns this on.
#include "../d3d12/pso_substitute.h"

// MSVC SEH: the file-level rule from hooks.cpp and net.cpp applies here too. The
// file itself carries no barrier - the barriers live in d3d12.cpp, where the
// guarded driver calls are - so this pragma is for consistency rather than
// necessity, and check_seh.py's counts come from the barriers' own file.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

#define WP_GFX_STATUS "gfx-census"

const char* wp_patch_gfx_status_name(void) {
    return WP_GFX_STATUS;
}

BOOL wp_patch_gfx_install(const WpConfig* cfg) {
    // The gate. Diagnostics, not a game-side key: this module has no byte site,
    // so it cannot be a patchkeys.h row, and a key that turned on nothing would
    // be a claim the boot log could not support. The reasoning is in full in
    // gfx.h; what matters here is that "off" and "on but refused" are different
    // states and produce different status words.
    if (!cfg || !cfg->diagnostics) {
        wp_status_set(WP_GFX_STATUS, WP_ST_OFF, "Diagnostics=0");
        return WP_FALSE;
    }

    // One line stating what this is, before anything is attempted, so a boot log
    // that reaches the refusal lines still says what was being attempted.
    wp_logf("gfx: D3D12 interposition requested (Diagnostics=1). What this "
            "installs: the D3D12CreateDevice IAT hook, the view/queue/command-list "
            "hooks, and a render-target census. What it does NOT do: dispatch a "
            "compute pass. The DXGI formats of this game's G-buffer targets are "
            "not statically recoverable from a name pool - but the ENGINE'S OWN "
            "binding build does name them, and rva 0x1b43fc0 now reads those names "
            "off the call (see src/patches/nameres.h). What remains unmeasured is "
            "the resource POINTER each name resolves to at runtime, which is why "
            "wp_gfx_dispatch is still deliberately unfired.");

    if (!wp_d3d12_install()) {
        // wp_d3d12_install has already logged which part refused and why (no
        // .text range, no ordinal slot, unwritable slot). Naming the cause again
        // here would be a second, vaguer version of the same sentence; what this
        // line adds is the STATUS, which is what distinguishes "off" from
        // "attempted and refused" at the end of the boot.
        wp_status_set(WP_GFX_STATUS, WP_ST_FAILED,
                      "D3D12CreateDevice ordinal slot not hooked (see gfx: lines)");
        return WP_FALSE;
    }

    wp_status_set(WP_GFX_STATUS, WP_ST_INSTALLED,
                  "D3D12 device/queue/view hooks armed; census live, dispatch unfired");
    wp_logf("gfx: census armed. Every distinct render target the engine binds will "
            "be described once, with its width, height, DXGI_FORMAT (numeric and "
            "named), sample count and resource flags. Reach a match before "
            "quitting - the census only has something to say once the renderer is "
            "running. A boot with no 'gfx: rtv' lines means the device was "
            "never captured, which is a FAILURE, not an absence of targets.");
    // The name hook, and it does NOT share this status row.
    //
    // It is a SECOND, INDEPENDENT measurement, not a continuation of this one: it
    // detours a function in the game image rather than a COM vtable slot, so it
    // can be refused (a drifted prologue, an undecodable one) on a boot where the
    // D3D12 census is working perfectly. Reporting that as "gfx-census FAILED"
    // would be a false claim in the one line a reader reads at the end of a boot,
    // and it would also throw away the census that DID run. So it installs after
    // this status is written, sets its own ("gfx-namebind"), and its answer is
    // only ever in its own row - where "off", "refused" and "installed" are three
    // different facts a reader can act on separately.
    wp_nameres_install(cfg);

    return WP_TRUE;
}

// ---------------------------------------------------------------------------
// D3D12PsoSubstitute - THE OPT-IN, AND THE ONLY THING THIS FUNCTION DOES.
//
// It arms and it reports. It does NOT substitute anything, because substitution
// is decided per pipeline inside gfx_hook_create_compute_pso and this function
// runs long before any pipeline exists. Arming here means the D3D12 hooks, which
// install independently through gfx_patch_gfx_install and the D3D12CreateDevice
// IAT hook, stop answering not-opted-in from the next pipeline onward.
//
// WHY THIS IS A KEY AT ALL RATHER THAN A HARDWARE FLAG. Substitution replaces the
// bytecode the driver compiles and runs. Getting it wrong renders the wrong image,
// and on this engine that means in a shipping product rather than in a test, so it
// is off unless a user turns it on - the same rule the whole patchkeys table
// follows, and the same reason every default there is 0.
//
// WHY IT SHIPS 0 EVEN THOUGH THE MACHINERY IS COMPLETE. The replacement shader
// does not exist yet: it has to be compiled against a root signature that a boot
// measured, and no boot has measured this engine's. Turning the key on today
// refuses with replacement-missing on every pipeline and changes nothing else,
// which is safe but is not a feature - and a shipped-1 key that can only refuse
// is a key whose log line would be a lie about what is running.
//
// THE RETURN VALUE is the dispatch ladder's `applied` counter, so returning
// WP_FALSE here would print an "N applied, M skipped" line claiming this patch did
// not install when it did. It installs when reached.
// ---------------------------------------------------------------------------
BOOL wp_patch_d3d12_subst_install(const WpConfig* cfg) {
    // The ladder only calls this when cfg->d3d12_pso_substitute is non-zero, so
    // reaching the function IS the opt-in. The value is still passed through rather
    // than assumed, so this reads correctly on its own and cannot be wired to a
    // value it was not given.
    wp_pso_substitute_set_enabled((cfg && cfg->d3d12_pso_substitute) ? WP_TRUE
                                                                   : WP_FALSE);
    wp_logf("gfx: D3D12PsoSubstitute=1 - engine-level DXIL blob substitution is "
            "ARMED. What this does NOT do yet: substitute anything. No replacement "
            "shader has been built against a root signature this engine has "
            "measured, so every pipeline will be refused with 'replacement-missing' "
            "and forwarded with the engine's own bytecode, untouched. The census "
            "summary's substitution rows print what is being refused and why; look "
            "for 'pso-substitute refusal row: not-opted-in 0' to confirm the opt-in "
            "reached this module.");
    return WP_TRUE;
}