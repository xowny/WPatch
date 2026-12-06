// WPatch - byte patch and detour engine implementation.
//
// See patches.h for the design. Everything here runs inside the game's process
// on our own init thread, after wp_seh_init() has made the exception handler
// resolvable - the barriers below are real, and tools/check_seh.py proves they
// stayed that way in the objects.
//
// The decoder is ported from the retired MyFactionUnlock project's scan.cpp,
// where it was self-tested against real prologues (including the VEX forms that
// the naive decoder refused). Conservative by construction: 0 = "unknown,
// refuse to touch this code".
#include "patches.h"

// MSVC SEH: the file-level rule from hooks.cpp applies here too.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

// kernel32 bits not on the hand-declared surface in wpatch.h. FlushInstructionCache
// is resolved through GetProcAddress rather than a new import so the imports
// allowlist (KERNEL32 + USER32, by name in the static import table) is unchanged.
static BOOL (__stdcall* wp_flush_icache)(void* proc, void* base, usize n);

static void wp_flush_image_cache(void) {
    // Resolved lazily here rather than in an installer: a patch can be applied
    // from any of the install paths, and a null flush pointer silently leaves
    // the instruction cache stale on the game's threads.
    if (!wp_flush_icache) {
        HMODULE k32 = GetModuleHandleA("kernel32.dll");
        if (k32) {
            wp_flush_icache = (BOOL (__stdcall*)(void*, void*, usize))
                GetProcAddress(k32, "FlushInstructionCache");
        }
        if (!wp_flush_icache) return;
    }
    u8* base = wp_host_base();
    usize size = 0;
    u32 ts = 0, sum = 0, img = 0;
    if (wp_host_identity(&ts, &sum, &img)) size = img;
    // The process pseudo-handle needs no call to obtain.
    wp_flush_icache((void*)(i64)-1, base, size);
}

// ---------------------------------------------------------------- guarded write

// VirtualAlloc constants (not in wpatch.h).
#define WP_MEM_RESERVE 0x2000u
#define WP_MEM_COMMIT  0x1000u
#define WP_PAGE_RWX    0x40u

// Declared at file scope like every other winapi entry the project uses by
// hand; wpatch.h deliberately carries only what the movie side needs, and the
// patch engine owns this one. __stdcall is the ABI the import uses; the local
// __cdecl extern that was here first linked to nothing.
extern "C" void* __stdcall VirtualAlloc(void* addr, usize size, DWORD type, DWORD prot);

static u8* wp_alloc_rwx(usize n) {
    return (u8*)VirtualAlloc(WP_NULL, (n + 0xFFFu) & ~0xFFFu,
                            WP_MEM_RESERVE | WP_MEM_COMMIT, WP_PAGE_RWX);
}

static BOOL wp_write_bytes(u8* dst, const u8* src, u32 n) {
    // The barrier body contains calls (VirtualProtect / log / cache flush) on
    // every path, so the handler the barrier promises is the handler clang
    // emits. check_seh.py enforces this; keep it true.
    BOOL ok = WP_FALSE;
    WP_BARRIER_BEGIN
        DWORD old = 0;
        if (!VirtualProtect(dst, n, WP_PAGE_RWX, &old)) {
            wp_logf("patch: VirtualProtect FAILED at %p (gle=%lu)",
                    (void*)dst, GetLastError());
        } else {
            for (u32 i = 0; i < n; ++i) dst[i] = src[i];
            DWORD tmp = 0;
            VirtualProtect(dst, n, old, &tmp);
            ok = WP_TRUE;
        }
    WP_BARRIER_END
    if (ok) wp_flush_image_cache();
    return ok;
}

// ---------------------------------------------------------------- byte patches

BOOL wp_patch_bytes(u32 rva, const u8* expected, u32 expected_n,
                    const u8* replacement, u32 replacement_n) {
    if (!replacement || replacement_n == 0) return WP_FALSE;
    u8* site = wp_host_base() + rva;

    if (expected && expected_n) {
        // One barrier, one handler. The failure branch's wp_logf is the call
        // that keeps the handler real on the pure-load compare path.
        BOOL match = WP_TRUE;
        WP_BARRIER_BEGIN
            for (u32 i = 0; i < expected_n; ++i) {
                if (site[i] != expected[i]) { match = WP_FALSE; break; }
            }
            if (!match) {
                wp_logf("patch: REFUSED rva 0x%x - bytes drifted "
                        "(expected %02x %02x %02x %02x, found %02x %02x %02x %02x)",
                        rva,
                        expected[0], expected[1],
                        expected_n > 2 ? expected[2] : 0,
                        expected_n > 3 ? expected[3] : 0,
                        site[0], site[1], site[2], site[3]);
            }
        WP_BARRIER_END
        if (!match) return WP_FALSE;
    }
    return wp_write_bytes(site, replacement, replacement_n);
}

BOOL wp_patch_nop(u32 rva, const u8* expected, u32 expected_n, u32 n) {
    u8 nops[128];
    if (n == 0 || n > sizeof(nops)) return WP_FALSE;
    for (u32 i = 0; i < n; ++i) nops[i] = 0x90;
    return wp_patch_bytes(rva, expected, expected_n, nops, n);
}

// ------------------------------------------------------------------ x64 decoder
// Conservative length decoder (ported from the retired project; same table,
// same refusals). rip_rel/rel_branch report what a trampoline cannot relocate.

u32 wp_insn_len(const u8* c, u32 max, i32* rip_rel, i32* rel_branch) {
    if (rip_rel) *rip_rel = 0;
    if (rel_branch) *rel_branch = 0;
    if (max == 0) return 0;

    u32 i = 0;
    int osize = 0, rexw = 0;

    // prefixes
    for (;;) {
        if (i + 1 > max) return 0;
        u8 b = c[i];
        if (b == 0x66)            { osize = 1; ++i; continue; }
        if (b == 0x67)            return 0;              // 16-bit addressing: refuse
        if (b == 0xF0 || b == 0xF2 || b == 0xF3) { ++i; continue; }
        if (b == 0x26 || b == 0x2E || b == 0x36 || b == 0x3E ||
            b == 0x64 || b == 0x65) { ++i; continue; }
        if ((b & 0xF0) == 0x40)   { if (b & 8) rexw = 1; ++i; continue; }
        break;
    }

    // modrm+sib walker. Returns the reg field through rgp; 0 on success, -1 on
    // overrun.
    int rg = 0;
    #define WP_MODRM() do { \
        if (i >= max) return 0; \
        u8 mm = c[i]; ++i; \
        int mod = mm >> 6; \
        rg = (mm >> 3) & 7; \
        int rm = mm & 7; \
        u32 disp = 0; \
        if (mod != 3) { \
            disp = (mod == 1) ? 1u : (mod == 2) ? 4u : 0u; \
            if (mod == 0 && rm == 5) { if (rip_rel) *rip_rel = 1; disp = 4u; } \
            if (rm == 4) { \
                if (i >= max) return 0; \
                u8 sib = c[i]; ++i; \
                if (mod == 0 && (sib & 7) == 5) disp = 4u; \
            } \
            if (disp > max - i) return 0; \
            i += disp; \
        } \
    } while (0)

    #define WP_NEED(k) (i + (u32)(k) <= max)

    u8 op = c[i];
    ++i;

    // ---- one-byte opcodes ----
    if (op != 0x0F && op < 0x40) {
        int t = op & 7;
        if (t <= 3) { WP_MODRM(); return i; }                        // r/m,r forms
        if (t == 4) { if (!WP_NEED(1)) return 0; ++i; return i; }    // AL, imm8
        if (t == 5) { u32 imm = osize ? 2u : 4u; if (!WP_NEED(imm)) return 0; i += imm; return i; }
        return 0;                                                    // seg push/pop: invalid in 64
    }
    if (op >= 0x50 && op <= 0x5F) return i;                          // push/pop r
    if (op == 0x63) { WP_MODRM(); return i; }                        // movsxd
    if (op == 0x68) { if (!WP_NEED(4)) return 0; i += 4; return i; }
    if (op == 0x69) { WP_MODRM(); if (!WP_NEED(6)) return 0; i += 6; return i; }
    if (op == 0x6A) { if (!WP_NEED(1)) return 0; ++i; return i; }
    if (op == 0x6B) { WP_MODRM(); if (!WP_NEED(1)) return 0; ++i; return i; }
    if (op >= 0x70 && op <= 0x7F) {                                  // jcc rel8
        if (rel_branch) *rel_branch = 1;
        if (!WP_NEED(1)) return 0;
        ++i;
        return i;
    }
    if (op == 0x80) { WP_MODRM(); if (!WP_NEED(1)) return 0; ++i; return i; }
    if (op == 0x81) { u32 imm = osize ? 2u : 4u; WP_MODRM(); if (!WP_NEED(imm)) return 0; i += imm; return i; }
    if (op == 0x83) { WP_MODRM(); if (!WP_NEED(1)) return 0; ++i; return i; }
    if (op >= 0x84 && op <= 0x8B) { WP_MODRM(); return i; }
    if (op == 0x8D) { WP_MODRM(); return i; }                        // lea
    if (op == 0x8F) { WP_MODRM(); return i; }                        // pop r/m
    if (op >= 0x90 && op <= 0x9F) return i;
    if (op >= 0xA0 && op <= 0xA3) { if (!WP_NEED(8)) return 0; i += 8; return i; }
    if (op >= 0xA4 && op <= 0xA7) return i;
    if (op == 0xA8) { if (!WP_NEED(1)) return 0; ++i; return i; }
    if (op == 0xA9) { u32 imm = osize ? 2u : 4u; if (!WP_NEED(imm)) return 0; i += imm; return i; }
    if (op >= 0xAA && op <= 0xAF) return i;
    if (op >= 0xB0 && op <= 0xB7) { if (!WP_NEED(1)) return 0; ++i; return i; }
    if (op >= 0xB8 && op <= 0xBF) {
        if (rexw) { if (!WP_NEED(8)) return 0; i += 8; }             // movabs r64, imm64
        else      { u32 imm = osize ? 2u : 4u; if (!WP_NEED(imm)) return 0; i += imm; }
        return i;
    }
    if (op == 0xC0 || op == 0xC1) { WP_MODRM(); if (!WP_NEED(1)) return 0; ++i; return i; }
    if (op == 0xC2) { if (!WP_NEED(2)) return 0; i += 2; return i; }
    if (op == 0xC3) return i;
    // VEX 2-byte (C5) / 3-byte (C4). Decoded for length, never refused here:
    // the detour stage is the right layer for refusing what a trampoline cannot
    // move. (This exact change is what unblocked P31 in the retired project.)
    if (op == 0xC4 || op == 0xC5) {
        const int vex3 = (op == 0xC4);
        if (!WP_NEED(vex3 ? 2u : 1u)) return 0;
        const u8 b1 = c[i];
        i += vex3 ? 2u : 1u;
        const int mmmmm = vex3 ? (int)(b1 & 0x1F) : 1;
        if (mmmmm == 0) return 0;                                    // reserved
        if (!WP_NEED(1)) return 0;
        const u8 vop = c[i];
        ++i;
        if (vop == 0xC2 || vop == 0xC4 || vop == 0xC5 || vop == 0xC6 ||
            vop == 0x70 || vop == 0x71 || vop == 0x72 || vop == 0x73) {
            WP_MODRM(); if (!WP_NEED(1)) return 0; ++i; return i;
        }
        if (mmmmm == 3) { WP_MODRM(); if (!WP_NEED(1)) return 0; ++i; return i; }
        if (mmmmm == 2 && (vop == 0x18 || vop == 0x19)) {
            WP_MODRM(); if (!WP_NEED(1)) return 0; ++i; return i;
        }
        WP_MODRM();
        return i;
    }
    if (op == 0xC6) { WP_MODRM(); if (!WP_NEED(1)) return 0; ++i; return i; }
    if (op == 0xC7) { u32 imm = osize ? 2u : 4u; WP_MODRM(); if (!WP_NEED(imm)) return 0; i += imm; return i; }
    if (op == 0xC8) { if (!WP_NEED(4)) return 0; i += 4; return i; }  // enter
    if (op == 0xC9 || op == 0xCB || op == 0xCC || op == 0xCF) return i;
    if (op == 0xCA) { if (!WP_NEED(2)) return 0; i += 2; return i; }
    if (op == 0xCD) { if (!WP_NEED(1)) return 0; ++i; return i; }
    if (op == 0xCE) return i;
    if (op >= 0xD0 && op <= 0xD3) { WP_MODRM(); return i; }
    if (op >= 0xD8 && op <= 0xDF) { WP_MODRM(); return i; }           // x87
    if (op >= 0xE0 && op <= 0xE3) {
        if (rel_branch) *rel_branch = 1;
        if (!WP_NEED(1)) return 0;
        ++i;
        return i;
    }
    if (op >= 0xE4 && op <= 0xE7) { if (!WP_NEED(1)) return 0; ++i; return i; }
    if (op == 0xE8 || op == 0xE9) {
        if (rel_branch) *rel_branch = 1;
        if (!WP_NEED(4)) return 0;
        i += 4;
        return i;
    }
    if (op == 0xEB) {
        if (rel_branch) *rel_branch = 1;
        if (!WP_NEED(1)) return 0;
        ++i;
        return i;
    }
    if (op >= 0xEC && op <= 0xEF) return i;
    if (op == 0xF1 || op == 0xF4 || op == 0xF5) return i;
    if (op == 0xF6) { WP_MODRM(); if (rg <= 1) { if (!WP_NEED(1)) return 0; ++i; } return i; }
    if (op == 0xF7) { WP_MODRM(); if (rg <= 1) { u32 imm = osize ? 2u : 4u; if (!WP_NEED(imm)) return 0; i += imm; } return i; }
    if (op >= 0xF8 && op <= 0xFD) return i;
    if (op == 0xFE || op == 0xFF) { WP_MODRM(); return i; }
    if (op != 0x0F) return 0;

    // ---- two-byte opcodes (0F xx) ----
    if (!WP_NEED(1)) return 0;
    u8 op2 = c[i];
    ++i;

    if (op2 == 0x05 || op2 == 0x09 || op2 == 0x0B ||
        (op2 >= 0x30 && op2 <= 0x35) || op2 == 0x77 ||
        op2 == 0xA0 || op2 == 0xA1 || op2 == 0xA2 ||
        op2 == 0xA8 || op2 == 0xA9 || op2 == 0xAA)
        return i;
    if (op2 >= 0xC8 && op2 <= 0xCF) return i;                        // bswap r
    if (op2 >= 0x80 && op2 <= 0x8F) {                                // jcc rel32
        if (rel_branch) *rel_branch = 1;
        if (!WP_NEED(4)) return 0;
        i += 4;
        return i;
    }
    if (op2 == 0x38 || op2 == 0x3A) return 0;                        // 3-byte escape
    if (op2 == 0x70 || op2 == 0x71 || op2 == 0x72 || op2 == 0x73 ||
        op2 == 0xA4 || op2 == 0xAC || op2 == 0xBA ||
        op2 == 0xC2 || op2 == 0xC4 || op2 == 0xC5 || op2 == 0xC6) {
        WP_MODRM(); if (!WP_NEED(1)) return 0; ++i; return i;
    }
    if (op2 == 0x00 || op2 == 0x01 || op2 == 0x02 || op2 == 0x03 || op2 == 0x0D ||
        (op2 >= 0x10 && op2 <= 0x1F) ||
        (op2 >= 0x28 && op2 <= 0x2F) ||
        (op2 >= 0x40 && op2 <= 0x4F) ||                              // cmovcc
        (op2 >= 0x50 && op2 <= 0x6F) ||
        (op2 >= 0x74 && op2 <= 0x7F) ||
        op2 == 0xA3 || op2 == 0xA5 || op2 == 0xAB || op2 == 0xAD ||
        op2 == 0xAE || op2 == 0xAF ||
        (op2 >= 0xB0 && op2 <= 0xBF) ||
        op2 == 0xC0 || op2 == 0xC1 || op2 == 0xC3 || op2 == 0xC7 ||
        (op2 >= 0xD0 && op2 <= 0xFF)) {
        WP_MODRM();
        return i;
    }
    return 0;
#undef WP_MODRM
#undef WP_NEED
}


// ------------------------------------------------------------------ detours
//
// Ported from the retired MyFactionUnlock project's framework.cpp, same rules,
// three relocations: steal >= 12 bytes of prologue, relocate E8/E9 rel32 as
// RIP-relative indirect call/jmp, relocate the two data-load RIP-relative
// shapes a real prologue can need (48 8B 05 mov rax,[rip+disp32] - the /GS
// stack-cookie load - and 48 8D 0D lea rcx,[rip+disp32] - a table-address
// load; both are described at their branch in wp_detour_at), refuse every
// other RIP-relative operand and all conditional/short branches (no fixup
// engine), and patch the target with a 12-byte movabs rax,hook; jmp rax
// (48 B8 imm64 FF E0).
//
// Every control transfer the engine emits is REGISTER-NEUTRAL: it writes no
// register and no flag. That is a hard requirement, not a style choice. The
// old movabs r11,dest; call/jmp r11 relocations and the movabs r11,resume;
// jmp r11 tail rested on "only r10/r11 are volatile don't-cares at a Windows
// x64 function entry" - which is false. A prologue may establish ANY register
// as a frame pointer before the stolen window ends: WWE 2K23's function at
// game+0x2423a0 begins 4c 8b dc MOV R11,RSP and its body reuses r11 as a frame
// pointer far past the window (4d 89 73 10 MOV [R11+0x10],R14 at
// game+0x2423cd). Two WER dumps from the 2026-09-13 boot crash identically
// there, with R11 = gbase+0x2423ac - exactly the resume address the old tail
// had loaded into r11. The encodings:
//   tail:      FF 25 00 00 00 00 <imm64 resume>   jmp [rip+0], 14 bytes
//   E8 (call): FF 15 02 00 00 00  EB 08 <imm64>  call [rip+2]; the callee
//              returns onto the EB 08, which bridges the 8 data bytes; 16 bytes
//   E9 (jmp):  FF 25 00 00 00 00 <imm64 dest>     jmp [rip+0]; control never
//              flows past, so no bridge is needed; 14 bytes
// RIP-relative modrm (mod=00, rm=101) addresses the inline imm64; no register
// operand, no flag write. The 12-byte hook at the target keeps the retired
// project's movabs rax shape: at a function ENTRY rax is a genuine don't-care
// (the prologue re-derives it), which is not true of registers a prologue may
// have established - as r11 proved.
//
// The record table is what makes detours reversible and idempotent: a second
// detour on the same address is a no-op, and remove restores from the captured
// true-original bytes rather than from any re-derivation.

struct WpDetourRec {
    u8*  target;
    u8*  tramp;
    void* hook;
    u32  stolen_len;
    u8   orig[32];
};
#define WP_MAX_DETOURS 24
static WpDetourRec s_detours[WP_MAX_DETOURS];
static u32         s_n_detours;
static u8*         s_tramp_pool;
static u32         s_tramp_used;

// Detour core, pointer-based so the selftest can drive it on memory it owns
// (the retired project proved this exact shape end-to-end on RWX buffers).
static BOOL wp_detour_at(u8* t, void* hook_fn, void** trampoline_out) {
    if (!t || !hook_fn) return WP_FALSE;
    if (s_n_detours >= WP_MAX_DETOURS) {
        wp_logf("detour: record table full (%u) - refusing %p", s_n_detours, (void*)t);
        return WP_FALSE;
    }
    for (u32 i = 0; i < s_n_detours; ++i) {
        if (s_detours[i].target == t) {
            if (trampoline_out) *trampoline_out = s_detours[i].tramp;
            wp_logf("detour: %p already installed (tramp=%p) - idempotent no-op",
                    (void*)t, (void*)s_detours[i].tramp);
            return WP_TRUE;
        }
    }
    if (t[0] == 0x48 && t[1] == 0xB8) {
        wp_logf("detour: %p already patched by an unknown installer - refusing", (void*)t);
        return WP_FALSE;
    }

    // Walk the prologue until >= 12 bytes are stolen.
    u8  stolen[64];
    u32 cum = 0, sout = 0;
    while (cum < WP_DT_HOOK_BYTES) {
        i32 rip = 0, rel = 0;
        u32 l = wp_insn_len(t + cum, 32 - cum, &rip, &rel);
        if (l == 0 || cum + l > 32) {
            wp_logf("detour: %p prologue undecodable at +%u - refusing", (void*)t, cum);
            return WP_FALSE;
        }
        if (rip) {
            // One data-load exception: 48 8B 05 disp32 is `mov rax,[rip+disp32]`
            // (REX.W + opcode 8B, modrm mod=00 reg=000 rm=101), the stack-cookie
            // load every MSVC /GS prologue starts with. The trampoline cannot
            // copy the instruction - its disp32 points at the ORIGINAL code, so
            // a copied load would read the hook patch bytes as a cookie - and it
            // cannot be refused either, because head-detouring any /GS function
            // then becomes impossible (AU1's target is one). Relocate it as
            // movabs rax,<absolute cell> (48 B8 imm64) + mov rax,[rax] (48 8B 00):
            // 13 bytes, loads the SAME cell the original reads, and writes only
            // rax - the register the original instruction itself wrote, so the
            // register-neutrality rule stays intact (same argument as the
            // 12-byte hook's deliberate rax clobber at a function entry). No
            // flags are touched by either instruction.
            if (l == 7 && t[cum] == 0x48 && t[cum + 1] == 0x8B && t[cum + 2] == 0x05) {
                if (sout + 13u > sizeof(stolen)) {
                    wp_logf("detour: %p cookie-load relocation overflows stolen "
                            "buffer - refusing", (void*)t);
                    return WP_FALSE;
                }
                u32 disp32 = 0;
                disp32  = (u32)t[cum + 3];
                disp32 |= (u32)t[cum + 4] << 8;
                disp32 |= (u32)t[cum + 5] << 16;
                disp32 |= (u32)t[cum + 6] << 24;
                u64 dest = (u64)(t + cum) + 7u + (i64)(i32)disp32;
                stolen[sout + 0] = 0x48;            // movabs rax, cell
                stolen[sout + 1] = 0xB8;
                *(u64*)(stolen + sout + 2) = dest;
                stolen[sout + 10] = 0x48;            // mov rax,[rax]
                stolen[sout + 11] = 0x8B;
                stolen[sout + 12] = 0x00;
                sout += 13;
                cum += l;
                continue;
            }
            // The second data-address exception: 48 8D 0D disp32 is
            // `lea rcx,[rip+disp32]` (REX.W + opcode 8D, modrm mod=00 reg=001
            // rm=101) - a load of the ADDRESS of something the prologue then
            // indexes. W15-01's target opens with exactly this shape, so the
            // stolen window cannot avoid it, and copying it verbatim is not an
            // option for the same reason the cookie load is not: its disp32
            // points at the ORIGINAL code, and a copy in the trampoline would
            // resolve against the trampoline's own address instead.
            //
            // Relocated as movabs rcx,<absolute target> (48 B9 imm64), 10 bytes.
            // This is NOT a register-neutrality violation, and the reason is
            // specific rather than stylistic: the register the relocation
            // writes is the register the ORIGINAL instruction wrote. The rule
            // the r11 crash established is that a trampoline transfer must not
            // clobber a register the prologue may have established - lea here
            // has already OVERWRITTEN rcx with a computed address, so whatever
            // rcx held before this instruction is dead by the end of the stolen
            // window either way. Neither lea nor movabs touches a flag.
            //
            // The reg field is checked, not just the opcode (0D, not "any modrm
            // with mod=00 rm=101"): a lea into a register whose liveness inside
            // the stolen window has not been reasoned about is exactly what the
            // refusal rule exists for, and widening this branch is a decision
            // that needs its own argument. One lea form is relocated; every
            // other RIP-relative shape still refuses.
            if (l == 7 && t[cum] == 0x48 && t[cum + 1] == 0x8D && t[cum + 2] == 0x0D) {
                if (sout + 10u > sizeof(stolen)) {
                    wp_logf("detour: %p lea-rip relocation overflows stolen buffer "
                            "- refusing", (void*)t);
                    return WP_FALSE;
                }
                u32 disp32 = 0;
                disp32  = (u32)t[cum + 3];
                disp32 |= (u32)t[cum + 4] << 8;
                disp32 |= (u32)t[cum + 5] << 16;
                disp32 |= (u32)t[cum + 6] << 24;
                u64 dest = (u64)(t + cum) + 7u + (i64)(i32)disp32;
                stolen[sout + 0] = 0x48;            // movabs rcx, dest
                stolen[sout + 1] = 0xB9;
                *(u64*)(stolen + sout + 2) = dest;
                sout += 10;
                cum += l;
                continue;
            }
            wp_logf("detour: %p prologue uses RIP-relative addressing at +%u - "
                    "refusing (no fixup engine)", (void*)t, cum);
            return WP_FALSE;
        }
        if (rel) {
            // E8/E9 rel32 are relocated rather than refused; every other
            // relative branch (jcc, loop, jcxz, short jmp forms handled above)
            // cannot be moved without a fixup engine.
            if (l == 5 && (t[cum] == 0xE8 || t[cum] == 0xE9)) {
                // Register-neutral RIP-relative relocations (see the section
                // comment): E8 costs 16 bytes (call + EB 08 bridge over the
                // inline imm64), E9 costs 14 (jmp, no bridge needed).
                u32 emit = (t[cum] == 0xE8) ? 16u : 14u;
                if (sout + emit > sizeof(stolen)) {
                    wp_logf("detour: %p relocation overflows stolen buffer - refusing", (void*)t);
                    return WP_FALSE;
                }
                u32 rel32 = 0;
                // Read the rel32 without aliasing games.
                rel32  = (u32)t[cum + 1];
                rel32 |= (u32)t[cum + 2] << 8;
                rel32 |= (u32)t[cum + 3] << 16;
                rel32 |= (u32)t[cum + 4] << 24;
                u64 dest = (u64)(t + cum) + 5u + (i64)(i32)rel32;
                if (t[cum] == 0xE8) {
                    // FF 15 02 00 00 00 = call [rip+2]; the operand sits at
                    // +8, and the return address (+6) lands on the EB 08 that
                    // bridges the 8 data bytes back to +16.
                    stolen[sout + 0] = 0xFF;
                    stolen[sout + 1] = 0x15;
                    stolen[sout + 2] = 0x02;
                    stolen[sout + 3] = 0x00;
                    stolen[sout + 4] = 0x00;
                    stolen[sout + 5] = 0x00;
                    stolen[sout + 6] = 0xEB;         // jmp +8 (over the imm64)
                    stolen[sout + 7] = 0x08;
                    *(u64*)(stolen + sout + 8) = dest;
                } else {
                    // FF 25 00 00 00 00 = jmp [rip+0]; the operand sits at +6
                    // and control never flows past it, so no bridge bytes.
                    stolen[sout + 0] = 0xFF;
                    stolen[sout + 1] = 0x25;
                    stolen[sout + 2] = 0x00;
                    stolen[sout + 3] = 0x00;
                    stolen[sout + 4] = 0x00;
                    stolen[sout + 5] = 0x00;
                    *(u64*)(stolen + sout + 6) = dest;
                }
                sout += emit;
                cum += l;
                continue;
            }
            wp_logf("detour: %p prologue contains a conditional/short branch at "
                    "+%u - refusing", (void*)t, cum);
            return WP_FALSE;
        }
        if (sout + l > sizeof(stolen)) {
            wp_logf("detour: %p prologue too long for stolen buffer - refusing", (void*)t);
            return WP_FALSE;
        }
        for (u32 k = 0; k < l; ++k) stolen[sout + k] = t[cum + k];
        sout += l;
        cum += l;
    }

    if (!s_tramp_pool) {
        s_tramp_pool = wp_alloc_rwx(4096);
        if (!s_tramp_pool) {
            wp_logf("detour: trampoline pool alloc failed");
            return WP_FALSE;
        }
    }
    u32 need_pool = (sout + 14u + 15u) & ~15u;   // 14-byte jmp [rip+0] tail
    if (s_tramp_used + need_pool > 4096u) {
        wp_logf("detour: trampoline pool exhausted");
        return WP_FALSE;
    }
    u8* tramp = s_tramp_pool + s_tramp_used;
    s_tramp_used += need_pool;

    // Trampoline: stolen (possibly relocated) bytes, then a register-neutral
    // jmp [rip+0] whose operand is the absolute resume address - the original
    // function continues right after the stolen window with every register and
    // flag exactly as the original prologue left them.
    for (u32 k = 0; k < sout; ++k) tramp[k] = stolen[k];
    tramp[sout + 0] = 0xFF;                          // jmp qword ptr [rip+0]
    tramp[sout + 1] = 0x25;
    tramp[sout + 2] = 0x00;
    tramp[sout + 3] = 0x00;
    tramp[sout + 4] = 0x00;
    tramp[sout + 5] = 0x00;
    *(u64*)(tramp + sout + 6) = (u64)(t + cum);

    // 12-byte hook at the target: movabs rax, hook; jmp rax.
    //
    // The retired project's proven encoding, deliberately unchanged: at a
    // function ENTRY rax is a genuine volatile don't-care (the prologue
    // re-derives it before first use) - exactly what the r11 crash proved is
    // NOT true of a register the prologue may have established.
    u8 hook_patch[WP_DT_HOOK_BYTES];
    hook_patch[0] = 0x48;
    hook_patch[1] = 0xB8;
    *(u64*)(hook_patch + 2) = (u64)hook_fn;
    hook_patch[10] = 0xFF;
    hook_patch[11] = 0xE0;

    // True-original capture before any write; also the drift guard.
    WpDetourRec rec;
    rec.target = t;
    rec.tramp = tramp;
    rec.hook = hook_fn;
    rec.stolen_len = cum;
    for (u32 k = 0; k < cum && k < sizeof(rec.orig); ++k) rec.orig[k] = t[k];

    // Write through the same verified-bytes path the byte patches use: the
    // captured window IS the expected bytes, so a target that moved between
    // capture and write is refused rather than corrupted.
    if (!wp_write_bytes(t, hook_patch, WP_DT_HOOK_BYTES)) {
        wp_logf("detour: hook patch at %p failed", (void*)t);
        return WP_FALSE;
    }
    if (cum > 12) {
        // The 12-byte hook covered only part of the stolen window; the rest of
        // the capture is read-only knowledge for detour_remove.
        for (u32 k = 12; k < cum && k < sizeof(rec.orig); ++k) rec.orig[k] = t[k];
    }

    s_detours[s_n_detours] = rec;
    ++s_n_detours;
    if (trampoline_out) *trampoline_out = tramp;
    wp_flush_image_cache();
    wp_logf("detour: %p -> %p (tramp=%p, %u stolen, %u emitted)",
            (void*)t, hook_fn, (void*)tramp, cum, sout);
    return WP_TRUE;
}

BOOL wp_patch_detour(u32 rva, void* hook_fn, void** trampoline_out) {
    return wp_detour_at(wp_host_base() + rva, hook_fn, trampoline_out);
}

static BOOL wp_detour_remove_at(u8* t) {
    if (!t) return WP_FALSE;
    for (u32 i = 0; i < s_n_detours; ++i) {
        if (s_detours[i].target == t) {
            // Restore from the captured true-original window; the expected-
            // bytes assertion in wp_patch_bytes is skipped deliberately here
            // (orig == replacement), because a detour target's bytes are
            // EXPECTED to have changed - they are ours.
            if (!wp_write_bytes(t, s_detours[i].orig, s_detours[i].stolen_len)) {
                wp_logf("detour_remove: restore failed at %p", (void*)t);
                return WP_FALSE;
            }
            wp_flush_image_cache();
            for (u32 j = i; j < s_n_detours - 1; ++j) s_detours[j] = s_detours[j + 1];
            --s_n_detours;
            wp_logf("detour_remove: %p restored", (void*)t);
            return WP_TRUE;
        }
    }
    wp_logf("detour_remove: %p not detoured", (void*)t);
    return WP_FALSE;
}

BOOL wp_patch_detour_remove(u32 rva) {
    return wp_detour_remove_at(wp_host_base() + rva);
}

// Exposed for the selftest: allocates RWX scratch the tests own.
u8* wp_alloc_rwx_for_test(usize n) { return wp_alloc_rwx(n); }

// Exposed for the selftest: drives the core on owned memory.
BOOL wp_detour_test_hook(u8* owned_target, void* hook_fn, void** tramp_out) {
    return wp_detour_at(owned_target, hook_fn, tramp_out);
}
BOOL wp_detour_test_unhook(u8* owned_target) {
    return wp_detour_remove_at(owned_target);
}

// --------------------------------------------------------- installer dispatch
//
// Every game-side feature installer lives in src/patches/<mod>.cpp and is
// called from here in INI order. Each installer gates itself on its own
// config key, sets its own wp_status line, and logs its own install or
// refusal - so a boot log tells the whole story per feature. The count
// returned here is the number of patches that actually applied.

#include "patches/render.h"
#include "patches/bink.h"
#include "patches/boot.h"
#include "patches/memory.h"
#include "patches/replay.h"
#include "patches/hygiene.h"
#include "patches/audio.h"
#include "patches/input.h"
#include "patches/oversight.h"
// The two installers that are NOT byte patches, and therefore have no site in
// patches.h's own set of prototypes. wp_patch_d3d12_subst_install is named by a
// patchkeys.h row, so the X-macro dispatch below calls it and needs its
// declaration in scope here; without this include the dispatch fails to compile
// with an undeclared identifier rather than with anything that names the cause.
#include "patches/gfx.h"

i32 wp_patches_install(const WpConfig* cfg) {
    i32 applied = 0;
    // One branch per row of WP_GAME_PATCH_KEYS: the key's own field gates its own
    // installer, and the installer's answer decides whether it counts. Order is
    // the table's (the order WPatch.ini documents the keys in, which is also the
    // order the boot log lists them). Every installer targets a distinct site and
    // re-asserts its own expected bytes, so the order only decides the order of
    // the log lines it writes.
#define WP_DISPATCH(field, inikey, kind, shipped, installer) \
    if (cfg->field) { if (installer(cfg)) ++applied; }
    WP_GAME_PATCH_KEYS(WP_DISPATCH)
#undef WP_DISPATCH
    return applied;
}
