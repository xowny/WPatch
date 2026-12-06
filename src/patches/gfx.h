// WPatch - the graphics (D3D12 interposition) installer.
//
// WHY THIS IS A PLUGIN-SIDE FEATURE AND NOT A GAME-SIDE PATCH KEY
// ==============================================================
//
// Every row in src/patchkeys.h is a byte patch in the game image, addressed by
// an RVA that static analysis established, and each installer re-asserts its
// expected bytes before writing. This module is none of those things: it hooks an
// IAT slot, wraps four COM vtable slots and observes what the renderer binds. It
// has no byte site, so it has no RVA to assert and no drift check to perform -
// putting it in that table would mean a row whose "expected bytes" are a fiction.
//
// So it is gated on Diagnostics, exactly as src/patches/net.cpp is, and for the
// same stated reason: a permanent INI key would add a patchkeys.h row, a shipped
// value column, a WPatch.ini contract edit and a contract fixture, all of which
// exist to be deleted when the real suppression patch lands with its own key.
// Diagnostics already means "collect data", and the census IS data collection.
// What that means for the render features is stated plainly below, because
// conflating the two would be the expensive mistake.
//
// WHAT IS ON, AND WHAT IS NOT
// ===========================
//
// ON, under Diagnostics: the D3D12CreateDevice IAT hook, the device/queue/
// command-list view hooks, and the render-target census. That is task T1 in
// docs/W27-RENDER-PLAN.md, it is read-only with respect to the game, and it is
// the thing that answers the one question static analysis cannot: what DXGI
// format each G-buffer target actually is.
//
// OFF, always, in this wave: the compute pass. wp_gfx_dispatch is built, guarded
// and complete, and nothing calls it, because the RESOURCE POINTERS it would bind
// are only known at runtime and no static reading produces them.
//
// WHAT CHANGED ON 2026-10-05, because this paragraph used to give a second reason
// and that reason was WRONG. It said the engine "interleaves depth with normals and
// deinterleaves them in its own pass - so no render-target slot maps 1:1 onto a
// normal target". That was an unmeasured assumption wearing a measurement's
// clothes. `analysis/re/NR-CALLSITES.md` disassembled all four call sites of the
// engine's binding build and resolved their string arguments: the AO graph node
// (0x1adca2f) binds `GBufferNormals` (0x316f568) and `LinearDepthTextureArray`
// (0x316f578) as TWO SEPARATE RESOURCES. There is no packed scene texel, so the
// interleaving objection does not apply and the shaders were re-bound to the
// measured two-SRV contract (gate G42).
//
// So the ONLY thing still standing between here and a fired pass is the runtime
// resource pointer, and that is what the next boot is for. A refused pass loses one
// feature; a wrong one loses the frame.
//
// The alternative - a RenderPasses INI key shipping as 1 - is refused on purpose:
// a key that turns on nothing, in a table whose whole discipline is "a key that
// stops shipping a feature must be deleted", is a lie the boot log would repeat.
#ifndef WPATCH_PATCHES_GFX_H
#define WPATCH_PATCHES_GFX_H

#include "../wpatch.h"

// Installs the D3D12 interposition layer when cfg->diagnostics is on.
//
// WP_TRUE when the IAT hook went in, WP_FALSE on any refusal - each of which has
// already logged the reason and the slot or pointer involved. Never creates a
// D3D12 object, and never called from a DllMain path.
BOOL wp_patch_gfx_install(const WpConfig* cfg);

// D3D12PsoSubstitute - arms the guarded substitution module. The ONLY patchkeys
// row whose installer lives in this file, and the only one whose feature is not a
// byte site: it changes no game bytes and writes nothing outside this plugin.
//
// It arms and it reports. Substitution itself is decided per pipeline inside
// gfx_hook_create_compute_pso, which runs long after this function and on the
// render thread. Reached only when the key is non-zero, so reaching it IS the
// opt-in.
//
// ALWAYS WP_TRUE when reached, and that is deliberate rather than optimistic:
// the dispatch ladder counts this into the boot line's "N applied", and returning
// WP_FALSE would make a boot claim this patch did not install when it did.
BOOL wp_patch_d3d12_subst_install(const WpConfig* cfg);

// The status name this installer writes under wp_status_set, exposed so the
// selftest can assert the string it expects to find in a boot log rather than
// retyping it. "gfx-census".
const char* wp_patch_gfx_status_name(void);

#endif // WPATCH_PATCHES_GFX_H