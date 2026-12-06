// WPatch - byte patch and detour engine for the game-side patches.
//
// The movie hooks in hooks.cpp are IAT hooks: exact, because every Bink call in
// the host goes through one import slot. The offline patches in src/patches/
// target the host's OWN code, so they need three more primitives:
//
//   wp_patch_bytes  - a guarded, verified byte write at an exact VA. The bytes
//                     currently there must equal a caller-supplied
//                     `expected` window, or the write is refused; that is the
//                     same ASSERTIONS-not-addressing rule as the RVA_ slots in
//                     hooks.cpp. A site that drifted fails loudly rather than
//                     corrupting whatever now lives there.
//   wp_patch_nop    - the common case above: replace N bytes with NOPs.
//   wp_patch_detour - an inline hook for the sites where a behaviour change
//                     cannot be expressed as a static byte edit (C2's cache,
//                     E1's allocation skip). Steals >= 12 bytes of prologue
//                     into a trampoline and writes a movabs-jmp at the target.
//
// The detour machinery is ported from the retired MyFactionUnlock project,
// where it was self-tested end-to-end (install, relocated rel32 call, remove,
// restore) and survived real boots. Its rules travel with it:
//   * E8/E9 rel32 in the stolen window are RELOCATED, not refused - since the
//     2026-09-13 r11-frame-pointer crash, as register-neutral RIP-relative
//     indirect call/jmp with the destination inline (no register operand).
//   * Every transfer the engine emits is register-neutral and flag-neutral: a
//     prologue may establish ANY register (r11-as-frame-pointer at
//     game+0x2423a0) before the stolen window ends, so no transfer may write a
//     register. The one deliberate exception is the 12-byte hook at the
//     target, which clobbers rax - a genuine don't-care at a function entry.
//   * RIP-relative operands and conditional/short branches in the stolen window
//     are refused - no fixup engine - with two exceptions, both relocated as a
//     movabs of the SAME absolute address the original computed:
//       - the /GS cookie load (48 8B 05, mov rax,[rip+disp32]), relocated as
//         movabs rax,<cell> + mov rax,[rax], so /GS prologues stay detourable;
//       - the table-address load (48 8D 0D, lea rcx,[rip+disp32]), relocated as
//         movabs rcx,<target>, which W15-01's target opens with.
//     Both write only the register the original instruction itself wrote, so
//     the register-neutrality rule is intact - see the note in patches.cpp.
//     Every other RIP-relative shape is refused; guessing is how you corrupt a
//     prologue silently.
//   * detour_remove restores the true original from the pre-patch capture.
//
// Every patch module calls the primitives above from its own install
// function, registered in patches.cpp's installer table; each sets its own
// wp_status_set line so a boot log distinguishes "off by config" from
// "refused" from "installed".
#ifndef WPATCH_PATCHES_H
#define WPATCH_PATCHES_H

#include "wpatch.h"

// Number of bytes the detour hook writes at the target (movabs rax, hook;
// jmp rax - the retired project's proven 12-byte absolute jump shape).
#define WP_DT_HOOK_BYTES 12

// Verified byte write at host_base + rva. Returns WP_TRUE when the window
// matched `expected` and the write succeeded. On any mismatch or failure the
// patch is refused and the mismatch is logged - never a partial write.
BOOL wp_patch_bytes(u32 rva, const u8* expected, u32 expected_n,
                    const u8* replacement, u32 replacement_n);

// NOP `n` bytes at host_base + rva, after verifying `expected` there.
BOOL wp_patch_nop(u32 rva, const u8* expected, u32 expected_n, u32 n);

// Inline hook. Returns WP_TRUE on success; `trampoline_out` (optional) receives
// the stolen-prologue thunk to call the original from the hook body. Refuses
// undecodable, RIP-relative or branchy prologues - see the file comment.
BOOL wp_patch_detour(u32 rva, void* hook_fn, void** trampoline_out);

// Reverses a detour installed at host_base + rva. WP_TRUE when restored.
BOOL wp_patch_detour_remove(u32 rva);

// Conservative x64 instruction length decoder ported from the retired project.
// Returns the instruction length, or 0 for anything not fully understood
// (callers treat 0 as "refuse"). rip_rel/rel_branch out-flags report operands a
// trampoline cannot relocate; pass WP_NULL to ignore them.
u32  wp_insn_len(const u8* code, u32 max, i32* rip_rel, i32* rel_branch);

// Selftest-only: RWX scratch for the engine tests (never used on the host).
u8*  wp_alloc_rwx_for_test(usize n);

// Selftest-only: drive the detour core on memory the test owns.
BOOL wp_detour_test_hook(u8* owned_target, void* hook_fn, void** tramp_out);
BOOL wp_detour_test_unhook(u8* owned_target);

// Installs every game-side patch whose configuration key is on. Returns the
// number of patches applied. Each patch logs its own install/refusal and sets
// its own status line; nothing here patches the host when WpConfig.Enabled is
// off (main.cpp checks that before calling).
i32  wp_patches_install(const WpConfig* cfg);

#endif // WPATCH_PATCHES_H
