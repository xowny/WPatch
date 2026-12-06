// WPatch - the developer-oversight installers (wave 15, patches 1 and 3, plus
// the W15-14 body-part clamp promoted out of the wave-16 reachability survey).
//
// The sites here are places where the shipped code does something the shipped
// code plainly did not intend: indexes into name tables that nothing clamps, and
// a 3xx status band that re-sends without a bound. None is a performance patch
// and none changes a subsystem - they are a few wrong instructions each. The
// module exists so they live together instead of being filed under whatever
// subsystem happens to surround them.
//
// ===========================================================================
// W15-01 - ClampErrorNameIndex: an unclamped index into the error-name table
// ===========================================================================
// THE FUNCTION, AS READ FROM THE LIVE EXE
// rva 0x1f785b0, 15 bytes and a 0xCC pad, then the next function at rva
// 0x1f785c0. Disassembled from WWE2K23_x64.exe (sha256 5f299830...5eb4):
//
//   0x141f785b0  48 63 c1              movsxd rax,ecx        ; SIGN-extends the caller's int
//   0x141f785b3  48 8d 0d 76 74 a2 00  lea    rcx,[rip+0xa27476] ; -> 0x14299fa30
//   0x141f785ba  48 8b 04 c1           mov    rax,[rcx+rax*8] ; table[index]
//   0x141f785bf  c3                    ret
//
// Ghidra's read agrees (`return (&PTR_DAT_14299fa30)[param_1];`) and the corpus
// lists 19 callers, all in the 0x141f6xxxx-0x141f8cxxx band. What the callers
// do with the result is the reason this matters: they hand it to a `%s`. In
// FUN_141f8c800 it is `FUN_141f6fad0(param_1, 2, "recoverFromWebRequestError -
// ErrorStatus: %s FsmState: %s Mode: %s", uVar5, ...)` where uVar5 is this
// function's return value and the index is `(int)param_1[0x7c]` - a saved WEB
// REQUEST error status, i.e. a number that arrives from a server response. In
// FUN_141073100 the index is `*(undefined4*)(DAT_1442c7090 + 0x30)`, another
// stored status.
//
// So: `movsxd` sign-extends, nothing bounds, and the result is printed as a
// string. A negative index reads BELOW the table and a large one reads past it;
// either way the pointer that comes back is arbitrary image bytes, and `%s` on
// a wild pointer is a read-until-NUL at best. This is a crash-or-garbage path
// driven by data the game does not control, and it is reachable in an offline
// session (the web-request error paths run for the offline-service failures the
// game hits on every launch).
//
// THE TABLE, MEASURED RATHER THAN ASSUMED
// The table is at 0x14299fa30 (rva 0x299fa30, .rdata). Reading forward as
// little-endian qwords and stopping at the first value that is not a pointer
// inside the host image gives EXACTLY 127 entries, indices 0..126:
//
//   [  0] 0x000000014299fe28 'Ok'
//   [  1] 0x000000014299fe30 'UnknownError'
//   [  2] 0x000000014299fe40 'CodingError_UnrecognizedEnumValue'
//   ...
//   [126] 0x00000001429a1090 'DnaProvider_InvalidContext'
//
// and entry [127] would be 0x0000000000006b4f - which is not a pointer at all
// but the bytes `4f 6b 00 00 ...`, i.e. the string pool "Ok\0..." starting
// immediately after the table. 127 entries * 8 = 0x3F8, and 0x299fa30 + 0x3F8 =
// 0x299fe28, which is exactly where entry [0] points. The layout confirms the
// count from both ends, and the installer RE-DERIVES it at runtime (see
// wp_errname_table_len) and refuses on any other number, so a table that grew
// or shrank in a future build cannot leave this clamp quietly cutting valid
// names off, nor quietly leaving the overrun open.
//
// THE PATCH
// A head detour of rva 0x1f785b0 that clamps the index into [0,126] before
// calling the trampoline. The original is preserved exactly for every in-range
// index - the hook only ever changes an index that was already out of range, so
// no legitimate lookup can observe it - and the out-of-range transforms are
// deliberately saturated rather than rejected: index -1 becomes "Ok" (0) and
// index 127+ becomes the last name, so a caller that logs a bad status still
// gets a real string instead of a wild pointer. The status of the guess is not
// hidden: the first clamp writes one line naming the index that arrived.
//
// WHY THIS NEEDED AN ENGINE EXTENSION
// The stolen window (14 bytes: movsxd + lea + mov) contains `48 8d 0d disp32`,
// and wp_detour_at refused every RIP-relative operand except the /GS cookie
// load, so this detour could not install at all. The engine now relocates this
// second shape as `movabs rcx,<absolute target>` - see the argument at the
// branch in src/patches.cpp for why writing rcx there is not a
// register-neutrality violation (the original instruction wrote rcx too) and
// for why the reg field is checked rather than the opcode alone. Every other
// RIP-relative shape still refuses, and selftest
// detour_rip_other_shape_refused pins that with a `lea rdx,[rip+disp32]`
// prologue that must be declined.
//
// ===========================================================================
// W15-07 - EnableDebugDirectorGate: GONE (wave-22, 2026-09-27)
// ===========================================================================
// WHAT IT WAS. The director condition system registers named conditions; the
// VC script VM evaluates them through the callback pointer on each record. The
// one here is registered as "DirectorCondition_GameType_IsDebug" at rva
// 0x194d290, and its whole body is four instructions:
//
//   0x14194d290  41 c6 40 01 01              mov byte ptr [r8+1],1  ; type 1 = bool
//   0x14194d295  b0 01                       mov al,1               ; success
//   0x14194d297  49 c7 40 08 00 00 00 00     mov qword ptr [r8+8],0 ; value = FALSE, always
//   0x14194d29f  c3                          ret
//
// Scanning .text for the family shape `mov byte ptr [r8+1], imm8` found 708
// such callbacks and the type-tag histogram was {1:124, 2:203, 3:26, 4:65,
// 6:25, 10:251, 13:12, 16:2}; 328 of the 708 zero the value slot and then store
// a computed value, which is what made the slot's meaning a measurement rather
// than an assumption. Of all 708, exactly TWO never read their context and store
// only a constant - this one, and rva 0x1961710. So the flip the patch performed
// was a real change to a real slot: it rewrote the whole 8-byte
// `mov qword ptr [r8+8], imm32` at rva 0x194d297, immediate 0 -> 1, same length,
// making the condition constantly TRUE.
//
// WHY IT IS GONE. Three things were established: those exact bytes, the meaning
// of the value slot, and that the flip changes what the callback stores from 0
// to 1. The consumer was NOT. The call site that invokes these callbacks was
// never isolated - `call qword ptr [reg+8]` preceded by `lea r8,[rsp+..]` has 152
// candidates in .text and no cheap discriminator - so "value != 0 is how a bool
// condition tests true" is an inference from the family's shape, not a traced
// read. What a constantly-true IsDebug gate enables downstream, which director
// branches, data and script paths, is entirely unverified, and debug director
// content in a shipped build can be unstable, verbose, or absent.
//
// Shipping it as 0 was the honest compromise, and wave-22 concludes the
// compromise was the wrong shape. A key that ships off is a key that is off in
// every real boot, so the feature does not exist in practice - and every boot
// pays for its table row, config field, parse branch, duplicate counter, log
// line and status row while the user gets nothing. The alternative to a stub is
// a removal, so the key, the X() row, the installer and its declaration are
// gone. The bytes are gone with them: the condition is the game's again,
// storing FALSE, exactly as shipped.
//
// If a future build needs this, re-derive it from the live image rather than
// from this note: find the callback by name in the condition registration table,
// confirm the 8-byte store at the offset above, and - the part never done here -
// trace one consumer before shipping the key on.

#include "patches.h"
#include "oversight.h"

// MSVC SEH: the file-level rule from hooks.cpp applies here too.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

// ------------------------------------------------------------------ W15-01 ---
// Addressing ASSERTIONS, not addressing: both are re-checked before any write -
// the function's own bytes are asserted (which includes the lea's disp32, so a
// moved table is caught by the same compare) and the table's length is
// re-derived from the live image.
#define RVA_ERRNAME_FN    0x1f785b0u
#define RVA_ERRNAME_TABLE 0x299fa30u

// Bound on the runtime length probe. The shipped table is 127 entries; a table
// that is somehow all pointers must not spin the installer, and hitting this
// bound fails the count check that follows it.
#define WP_ERRNAME_PROBE_MAX 512u

// The whole function, 15 bytes, exactly as read above.
static const u8 WP_OS_ERRNAME_EXPECTED[15] = {
    0x48, 0x63, 0xc1,                         // movsxd rax,ecx
    0x48, 0x8d, 0x0d, 0x76, 0x74, 0xa2, 0x00, // lea rcx,[rip+0xa27476]
    0x48, 0x8b, 0x04, 0xc1,                   // mov rax,[rcx+rax*8]
    0xc3,                                     // ret
};

typedef void* (__stdcall* WP_ERRNAME_ORIG)(i32 idx);

static WP_ERRNAME_ORIG g_errname_orig;
static volatile i32    g_errname_logged;
static volatile u32    g_errname_clamps;

// The safe value the hook returns during the one window where the engine has
// patched the function but has not yet published the trampoline pointer to us
// (wp_detour_at assigns *trampoline_out as its last act). Every caller of this
// function feeds the result to a `%s`, so returning NULL there would hand a
// null pointer to a format string on a game thread; an empty string is a real,
// printable answer. This is not a second implementation of the lookup - it says
// nothing about the error, it is just non-wild. The window is two adjacent
// instructions on the init thread.
static const char WP_ERRNAME_EMPTY[] = "";

i32 wp_errname_clamp(i32 idx) {
    if (idx < 0) return 0;
    if ((u32)idx >= WP_ERRNAME_TABLE_ENTRIES) return (i32)(WP_ERRNAME_TABLE_ENTRIES - 1u);
    return idx;
}

// Re-derives the table's length from the LIVE image rather than trusting the
// constant: count entries that are valid pointers into the host image and stop
// at the first that is not. The shipped table is followed immediately by its own
// string pool, whose leading qword is 0x6b4f ("Ok\0"), so the terminator is
// unambiguous. Bounded by WP_ERRNAME_PROBE_MAX and by the image size, and every
// address it reads is inside the host image.
static u32 wp_errname_table_len(void) {
    u8* base = wp_host_base();
    if (!base) return 0;
    u32 ts = 0, sum = 0, img = 0;
    if (!wp_host_identity(&ts, &sum, &img) || img == 0) return 0;
    u64 lo = (u64)(usize)base;
    u64 hi = lo + (u64)img;
    const u64* t = (const u64*)(base + RVA_ERRNAME_TABLE);
    u32 n = 0;
    while (n < WP_ERRNAME_PROBE_MAX) {
        u64 v = t[n];
        if (v < lo || v >= hi) break;
        ++n;
    }
    return n;
}

// One barrier, one handler; the call inside the __try body is what keeps the
// handler real. The index alone is changed, and only when it was already out of
// range - an in-range call reaches the original through the trampoline with the
// same argument it would have had.
static void* __stdcall wp_errname_hook(i32 idx) {
    // Volatile because it is assigned inside the __try and read after the
    // __except: the unwinder restores nonvolatile registers, so the fault path
    // would otherwise return whatever the register happened to hold.
    void* volatile r = WP_NULL;
    i32 c = wp_errname_clamp(idx);
    WP_BARRIER_BEGIN
        r = g_errname_orig ? g_errname_orig(c) : (void*)WP_ERRNAME_EMPTY;
        if (c != idx) {
            g_errname_clamps++;
            if (__atomic_exchange_n(&g_errname_logged, 1, __ATOMIC_ACQ_REL) == 0) {
                wp_logf("patch: CLAMP_ERROR_NAME first out-of-range error index: "
                        "%d -> %d (table holds %u entries at rva 0x%x; callers "
                        "print the result with %%s, so a wild pointer here is a "
                        "read past the image)",
                        idx, c, WP_ERRNAME_TABLE_ENTRIES, RVA_ERRNAME_FN);
            }
        }
    WP_BARRIER_END
    return r;
}

BOOL wp_patch_w15_01_install(const WpConfig* cfg) {
    if (!cfg || !cfg->clamp_error_name_index) {
        wp_status_set("W15-01_errname", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    // Assertion 1: the function's exact bytes. Identical expected/replacement
    // windows, so the compare IS the whole effect - a drift is refused here and
    // wp_patch_bytes logs the expected/found bytes.
    if (!wp_patch_bytes(RVA_ERRNAME_FN, WP_OS_ERRNAME_EXPECTED,
                        sizeof(WP_OS_ERRNAME_EXPECTED),
                        WP_OS_ERRNAME_EXPECTED, sizeof(WP_OS_ERRNAME_EXPECTED))) {
        wp_status_set("W15-01_errname", WP_ST_FAILED,
                      "bytes drifted at rva 0x1f785b0");
        wp_logf("patch: CLAMP_ERROR_NAME refused - FUN_141f785b0 does not match "
                "the 15 expected bytes at rva 0x1f785b0");
        return WP_FALSE;
    }
    // Assertion 2: the table is the length the clamp was sized against. This is
    // the one that matters for safety - clamping to 126 against a table that is
    // now 200 long would cut off valid names, and clamping to 126 against a
    // table that is now 40 long would leave the overrun open.
    u32 entries = wp_errname_table_len();
    if (entries != WP_ERRNAME_TABLE_ENTRIES) {
        wp_status_set("W15-01_errname", WP_ST_FAILED,
                      "table length re-derived from the live image is not 127");
        wp_logf("patch: CLAMP_ERROR_NAME refused - the pointer table at rva 0x%x "
                "measures %u entries in the live image, not the %u this clamp is "
                "sized against", RVA_ERRNAME_TABLE, entries,
                WP_ERRNAME_TABLE_ENTRIES);
        return WP_FALSE;
    }
    void* tramp = WP_NULL;
    if (!wp_patch_detour(RVA_ERRNAME_FN, (void*)&wp_errname_hook, &tramp)) {
        wp_status_set("W15-01_errname", WP_ST_FAILED,
                      "detour refused at rva 0x1f785b0");
        wp_logf("patch: CLAMP_ERROR_NAME refused - the detour engine declined the "
                "prologue at rva 0x1f785b0 (see the detour: line above)");
        return WP_FALSE;
    }
    g_errname_orig = (WP_ERRNAME_ORIG)tramp;
    wp_status_set("W15-01_errname", WP_ST_INSTALLED,
                  "index clamped to [0,126], table length re-derived at install");
    wp_logf("patch: CLAMP_ERROR_NAME installed - detour at FUN_141f785b0 "
            "(rva 0x1f785b0, tramp=%p): caller-supplied error index clamped into "
            "[0,%u], table at rva 0x%x re-measured at %u entries",
            tramp, WP_ERRNAME_TABLE_ENTRIES - 1u, RVA_ERRNAME_TABLE, entries);
    return WP_TRUE;
}

// ------------------------------------------------------------------ W15-07 ---
// GONE (wave-22, 2026-09-27). wp_patch_w15_07_install is not removed-but-off;
// it does not exist. With it go RVA_ISDEBUG_STORE (0x194d297),
// WP_OS_ISDEBUG_EXPECTED (`mov qword ptr [r8+8], 0`), WP_OS_ISDEBUG_REPLACEMENT
// (the same instruction with immediate 1), the W15-07_isdebug status rows, and
// the DEBUG_DIRECTOR_GATE install and refusal log lines. None of those three
// constants was read by any other installer in this file - W15-01 and W15-14 use
// RVA_ERRNAME_* and RVA_BODYPART_* respectively - which is why they are deleted
// rather than left orphaned, and why nothing here needs a replacement. The
// condition "DirectorCondition_GameType_IsDebug" stores FALSE again, as the game
// shipped it. The reasoning that got it here is the module note above; the
// callback is at rva 0x194d290 and the flipped store at rva 0x194d297.

// ------------------------------------------------------------------ W15-14 ---
// ===========================================================================
// W15-14 - ClampBodyPartIndex: an unclamped index into the body-part table
// ===========================================================================
// THE FUNCTION AND ITS ARGUMENT LIST, RE-READ FROM THE LIVE EXE
// rva 0x3051d0 .. 0x305fbb (3563 bytes, .pdata-bounded), called from six sites
// (0x2a838d, 0x2a8cd1, 0x2ac2f8, 0x2ad9ea, 0x2adb4d, 0x3cdbe3). It takes six
// arguments: rcx = an out object (the head writes 0xffffffffffffffff into eleven
// of its first twelve qwords, skipping +0x50, and the tail loads `mov rax, r13`
// with r13 = that pointer, so the function returns its own first argument),
// rdx = a name, r8d, r9d, and two dwords on the stack. The FIFTH argument is the
// body-part number and the callee reads it here:
//
//   0x3051fd  48 63 9d f0 02 00 00   movsxd rbx, dword ptr [rbp + 0x2f0]
//
// rbp is rsp - 0x288 with rsp already 64 bytes below entry (eight pushes), so
// [rbp+0x2f0] is the fifth argument's home slot at [entry_rsp + 0x28]: the
// instruction SIGN-EXTENDS that argument, and nothing compares it before it is
// used. The sixth argument is [rbp+0x2f8], read once at 0x305723.
//
// THE TABLE, RE-MEASURED RATHER THAN ASSUMED
// rbx is then used, unclamped, as an index into the 8-byte pointer table the
// wave-15 notes recorded at rva 0x2d83a70 (VA 0x142d83a70, .rdata), in exactly
// two places:
//
//   0x305482  4d 8b 8c db 70 3a d8 02  mov r9,  [r11 + rbx*8 + 0x2d83a70]
//   0x305507  49 8b 84 db 70 3a d8 02  mov rax, [r11 + rbx*8 + 0x2d83a70]
//
// r11 is the image base there: `lea r11, [rip - 0x30547e]` at 0x305477 resolves
// to rva 0x0, which is how this compiler materialises the base to reach an
// absolute address. Walking the table as little-endian qwords and stopping at
// the first entry that is not a pointer into the host image gives EXACTLY 20
// entries, indices 0..19 - the creation-suite body parts, in this order:
//
//   [ 0] rva 0x2d7e02c (the shared "common"/save-slot name pool)
//   [ 1] "_L"       [ 2] "_R"       [ 3] "Chest"    [ 4] "Stomach"
//   [ 5] "Shoulders"[ 6] "Biceps"   [ 7] "Forearms" [ 8] "Buttocks"
//   [ 9] "Neck"     [10] "Back"     [11] "Thighs"   [12] "Calves"
//   [13] "Nose"     [14] "Muzzle"   [15] "Cheeks"   [16] "Brows"
//   [17] "Lips"     [18] "Eyes"     [19] "Ears"
//
// Entry [20] would read the bytes `44 65 6c 65 74 65 00 00` - the string
// "Delete\0\0" that starts immediately after the table, which is not a pointer
// into the image at all. 20 * 8 = 0xA0 and 0x2d83a70 + 0xA0 = 0x2d83b10, exactly
// where that string begins, so the layout confirms the count from both ends. The
// installer RE-DERIVES the number at runtime (wp_bodypart_table_len) and refuses
// on any other value, so a table that grew or shrank in a future build cannot
// leave this clamp quietly cutting valid parts off or quietly leaving the
// overrun open.
//
// A CORRECTION TO THE WAVE-15 RECORD, BECAUSE IT NAMES THE WRONG INSTRUCTION
// docs/W15-FINDINGS.md (B3.1 and B3.3) records this site as `movsxd r15, r9d`
// and says the index is the fifth argument IN r9d. Both halves cannot hold, and
// the register half does not: there IS a `movsxd r15, r9d` in this function, at
// rva 0x30520e (not 0x3051f6, which is the /GS cookie store), and it is NOT
// this defect - r15 is checked against 0xb and against `lea eax,[r15-2]` /
// `[r15-0xc]` before it indexes a DIFFERENT table at rva 0x2bb7038, so it
// carries its own bounds checks. The index that reaches 0x2d83a70 is rbx,
// sign-extended from the fifth STACK argument at 0x3051fd, and nothing compares
// it anywhere in the function. Every address and every byte above was re-read
// from the live executable (sha256 5f299830...) rather than taken from that
// note, and the three windows this installer compares are the prologue, that
// movsxd, and the first table read - so a future build that changes any link in
// the chain "fifth argument -> sign-extended index -> table" is refused here
// instead of being silently clamped in the wrong place.
//
// THE PATCH
// A head detour of rva 0x3051d0 - the eight pushes are 13 bytes with no
// RIP-relative operand, so the existing engine installs it with no change - whose
// hook takes the same six arguments, clamps the fifth into [0,19], and forwards
// all six to the trampoline. The arity is load-bearing rather than tidy: the body
// reads BOTH stack arguments out of its own frame and the trampoline is reached
// through a call, so those reads land on the hook's outgoing argument slots. A
// hook that declared five arguments would hand the body whatever the stack
// happened to hold for the sixth. Nothing else about the call changes: the four
// argument registers, the return value and the out object all arrive and leave
// exactly as the game's own caller set them up. The status of the guess is not
// hidden - the first clamp writes one line naming the index that arrived - and
// the transform is saturated rather than rejected, so a caller that logs a bad
// part number still gets a real name (index < 0 reads "_L", index > 19 reads
// "Ears") instead of a wild pointer.
//
// WHY THIS IS A HARDENING PATCH AND NOT A FIX
// The DEFECT SHAPE is proven: the table holds 20 entries, the index is the
// caller's fifth argument, and no compare touches it. Reachability is NOT. Four
// of the six call sites take that fifth argument from somewhere that carries no
// bound into the call - 0x2a8cd1 passes `[rbp+0xd0]`, 0x2ac2f8 passes the eax
// returned by rva 0x2cf900, 0x2ad9ea passes r12d loaded from `[r13+0xc]`, and
// 0x2adb4d passes r12d loaded from `[r14+0x14]` - and the other two pass a
// register (esi at 0x2a838d, ebp at 0x3cdbe3) whose producer lies outside the
// window read here. That is a plausible path, not an observed one: an
// out-of-range index has never been seen in a boot log or in a crash dump. It
// ships as a clamp on an unconfirmed path and is described that way here and in
// WPatch.ini, exactly as W15-01's own notes do for its error-name index.

// The detour site (the function's head), the instruction that sign-extends the
// fifth argument, the two instructions that consume it as a table index, and the
// table itself. All four are ASSERTIONS, not addressing: each is re-checked
// against its exact expected bytes, or its measured length, before anything is
// written.
#define RVA_BODYPART_FN    0x3051d0u
#define RVA_BODYPART_INDEX 0x3051fdu
#define RVA_BODYPART_READ1 0x305482u
#define RVA_BODYPART_READ2 0x305507u
#define RVA_BODYPART_TABLE 0x2d83a70u

// Bound on the runtime length probe. The shipped table is 20 entries; a table
// that is somehow all pointers must not spin the installer, and hitting this
// bound fails the count check that follows it.
#define WP_BODYPART_PROBE_MAX 64u

// The function's whole prologue: eight pushes, 13 bytes, exactly as read above.
// This is also the whole stolen window - the engine takes >= 12 bytes and stops
// at the instruction boundary since there is no RIP-relative operand and no
// branch here.
static const u8 WP_OS_BODYPART_PROLOGUE[13] = {
    0x40, 0x55,                          // push rbp   (REX + push: 2 bytes)
    0x53,                                // push rbx
    0x56,                                // push rsi
    0x57,                                // push rdi
    0x41, 0x54,                          // push r12
    0x41, 0x55,                          // push r13
    0x41, 0x56,                          // push r14
    0x41, 0x57,                          // push r15
};

// `movsxd rbx, dword ptr [rbp + 0x2f0]` - the fifth argument, sign-extended, with
// no compare anywhere between it and the two table reads.
static const u8 WP_OS_BODYPART_INDEX[7] = {
    0x48, 0x63, 0x9d, 0xf0, 0x02, 0x00, 0x00,
};

// The first consumer: `mov r9, qword ptr [r11 + rbx*8 + 0x2d83a70]`. Asserting
// this one pins BOTH ends of the chain at once - the index register (rbx) and the
// table base (the disp32, which is RVA_BODYPART_TABLE) - because a build that
// moved the table would change those four bytes even though the function's head
// still looked right.
static const u8 WP_OS_BODYPART_READ1[8] = {
    0x4d, 0x8b, 0x8c, 0xdb, 0x70, 0x3a, 0xd8, 0x02,
};

// The second consumer of the same index: `mov rax, qword ptr [r11 + rbx*8 +
// 0x2d83a70]`. Asserted separately rather than assumed identical to the first:
// it is a different instruction and a future build could change one without the
// other.
static const u8 WP_OS_BODYPART_READ2[8] = {
    0x49, 0x8b, 0x84, 0xdb, 0x70, 0x3a, 0xd8, 0x02,
};

// The six-argument signature of the game's function, as read above: the out
// object it returns, a name, two register arguments, and the body-part index plus
// one more value on the stack.
typedef void* (__stdcall* WP_BODYPART_ORIG)(void* out, void* name, i32 a3, i32 a4,
                                           i32 idx, i32 a6);

static WP_BODYPART_ORIG g_bodypart_orig;
static volatile i32     g_bodypart_logged;
static volatile u32     g_bodypart_clamps;

i32 wp_bodypart_clamp(i32 idx) {
    if (idx < 0) return 0;
    if ((u32)idx >= WP_BODYPART_TABLE_ENTRIES) return (i32)(WP_BODYPART_TABLE_ENTRIES - 1u);
    return idx;
}

// Re-derives the table's length from the LIVE image rather than trusting the
// constant: count entries that are valid pointers into the host image and stop at
// the first that is not. The shipped table is followed immediately by its own
// string pool, whose leading qword is the ASCII "Delete\0\0", which is not an
// address inside the image, so the terminator is unambiguous. Bounded by
// WP_BODYPART_PROBE_MAX and by the image size, and every address it reads is
// inside the host image.
static u32 wp_bodypart_table_len(void) {
    u8* base = wp_host_base();
    if (!base) return 0;
    u32 ts = 0, sum = 0, img = 0;
    if (!wp_host_identity(&ts, &sum, &img) || img == 0) return 0;
    u64 lo = (u64)(usize)base;
    u64 hi = lo + (u64)img;
    const u64* t = (const u64*)(base + RVA_BODYPART_TABLE);
    u32 n = 0;
    while (n < WP_BODYPART_PROBE_MAX) {
        u64 v = t[n];
        if (v < lo || v >= hi) break;
        ++n;
    }
    return n;
}

// One barrier, one handler; the call inside the __try body is what keeps the
// handler real. Only the fifth argument is ever changed, and only when it was
// already outside the table, so no legitimate lookup can observe this hook. All
// six arguments are forwarded, and `out` is also the value returned - the
// original returns its own first argument (`mov rax, r13` with r13 = rcx), so a
// caller that uses the return value sees the same shape it would have seen.
static void* __stdcall wp_bodypart_hook(void* out, void* name, i32 a3, i32 a4,
                                       i32 idx, i32 a6) {
    // Volatile because it is assigned inside the __try and read after the
    // __except: the unwinder restores nonvolatile registers, so the fault path
    // would otherwise return whatever the register happened to hold.
    void* volatile r = out;
    i32 c = wp_bodypart_clamp(idx);
    WP_BARRIER_BEGIN
        // The fallback is for the window in which the engine has written the hook
        // at the function's head but has not yet published the trampoline pointer
        // to us (wp_detour_at assigns *trampoline_out as its last act). Nothing
        // can run the original body in that window, so the least-wild answer is
        // the one the original would have returned - its own first argument -
        // rather than NULL. The window is two adjacent instructions on the init
        // thread.
        r = g_bodypart_orig ? g_bodypart_orig(out, name, a3, a4, c, a6) : out;
        if (c != idx) {
            g_bodypart_clamps++;
            if (__atomic_exchange_n(&g_bodypart_logged, 1, __ATOMIC_ACQ_REL) == 0) {
                wp_logf("patch: CLAMP_BODY_PART first out-of-range body-part index: "
                        "%d -> %d (the table holds %u entries at rva 0x%x; the index "
                        "is the fifth argument, sign-extended at rva 0x%x and used "
                        "as a table index with nothing comparing it)",
                        idx, c, WP_BODYPART_TABLE_ENTRIES, RVA_BODYPART_TABLE,
                        RVA_BODYPART_INDEX);
            }
        }
    WP_BARRIER_END
    return r;
}

BOOL wp_patch_w15_14_install(const WpConfig* cfg) {
    if (!cfg || !cfg->clamp_body_part_index) {
        wp_status_set("W15-14_bodypart", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    // Assertion 1: the detour site, the function's own 13 prologue bytes.
    // Identical expected/replacement windows, so the compare IS the whole effect -
    // a drift is refused here and wp_patch_bytes logs the expected/found bytes.
    if (!wp_patch_bytes(RVA_BODYPART_FN, WP_OS_BODYPART_PROLOGUE,
                        sizeof(WP_OS_BODYPART_PROLOGUE),
                        WP_OS_BODYPART_PROLOGUE, sizeof(WP_OS_BODYPART_PROLOGUE))) {
        wp_status_set("W15-14_bodypart", WP_ST_FAILED,
                      "bytes drifted at rva 0x3051d0");
        wp_logf("patch: CLAMP_BODY_PART refused - FUN_1403051d0 does not open with "
                "the 13 expected bytes at rva 0x3051d0");
        return WP_FALSE;
    }
    // Assertion 2: the instruction that turns the fifth argument into the index.
    // This is what makes the clamp point at the right thing: if a future build
    // reads a different argument (or clamps-safe bounds the index somewhere
    // before here), the clamp would be aimed at a value nothing indexes with.
    if (!wp_patch_bytes(RVA_BODYPART_INDEX, WP_OS_BODYPART_INDEX,
                        sizeof(WP_OS_BODYPART_INDEX),
                        WP_OS_BODYPART_INDEX, sizeof(WP_OS_BODYPART_INDEX))) {
        wp_status_set("W15-14_bodypart", WP_ST_FAILED,
                      "index instruction drifted at rva 0x3051fd");
        wp_logf("patch: CLAMP_BODY_PART refused - rva 0x3051fd is not the expected "
                "`movsxd rbx, dword ptr [rbp + 0x2f0]`, so the fifth argument may no "
                "longer be the value that indexes the table at rva 0x%x",
                RVA_BODYPART_TABLE);
        return WP_FALSE;
    }
    // Assertion 3: the index is really consumed from that table, twice. Both
    // instructions carry the table's RVA in their disp32, so these two compares
    // pin the base as well as the index register.
    if (!wp_patch_bytes(RVA_BODYPART_READ1, WP_OS_BODYPART_READ1,
                        sizeof(WP_OS_BODYPART_READ1),
                        WP_OS_BODYPART_READ1, sizeof(WP_OS_BODYPART_READ1))) {
        wp_status_set("W15-14_bodypart", WP_ST_FAILED,
                      "table read drifted at rva 0x305482");
        wp_logf("patch: CLAMP_BODY_PART refused - the table read at rva 0x305482 is "
                "not the expected `mov r9, [r11 + rbx*8 + 0x%x]`, so either the "
                "index register or the table's address has moved", RVA_BODYPART_TABLE);
        return WP_FALSE;
    }
    if (!wp_patch_bytes(RVA_BODYPART_READ2, WP_OS_BODYPART_READ2,
                        sizeof(WP_OS_BODYPART_READ2),
                        WP_OS_BODYPART_READ2, sizeof(WP_OS_BODYPART_READ2))) {
        wp_status_set("W15-14_bodypart", WP_ST_FAILED,
                      "table read drifted at rva 0x305507");
        wp_logf("patch: CLAMP_BODY_PART refused - the second table read at rva "
                "0x305507 is not the expected `mov rax, [r11 + rbx*8 + 0x%x]`",
                RVA_BODYPART_TABLE);
        return WP_FALSE;
    }
    // Assertion 4: the table is the length the clamp was sized against. This is
    // the one that matters for safety - clamping to 19 against a table that is
    // now 40 long would cut off valid parts, and clamping to 19 against a table
    // that is now 8 long would leave the overrun open.
    u32 entries = wp_bodypart_table_len();
    if (entries != WP_BODYPART_TABLE_ENTRIES) {
        wp_status_set("W15-14_bodypart", WP_ST_FAILED,
                      "table length re-derived from the live image is not 20");
        wp_logf("patch: CLAMP_BODY_PART refused - the pointer table at rva 0x%x "
                "measures %u entries in the live image, not the %u this clamp is "
                "sized against", RVA_BODYPART_TABLE, entries,
                WP_BODYPART_TABLE_ENTRIES);
        return WP_FALSE;
    }
    void* tramp = WP_NULL;
    if (!wp_patch_detour(RVA_BODYPART_FN, (void*)&wp_bodypart_hook, &tramp)) {
        wp_status_set("W15-14_bodypart", WP_ST_FAILED,
                      "detour refused at rva 0x3051d0");
        wp_logf("patch: CLAMP_BODY_PART refused - the detour engine declined the "
                "prologue at rva 0x3051d0 (see the detour: line above)");
        return WP_FALSE;
    }
    g_bodypart_orig = (WP_BODYPART_ORIG)tramp;
    wp_status_set("W15-14_bodypart", WP_ST_INSTALLED,
                  "5th argument clamped to [0,19], table length re-derived at install");
    wp_logf("patch: CLAMP_BODY_PART installed - detour at FUN_1403051d0 "
            "(rva 0x3051d0, tramp=%p): the fifth argument, sign-extended at rva "
            "0x%x and indexed into the table at rva 0x%x, is clamped into [0,%u]; "
            "the table was re-measured at %u entries. Reachability of an "
            "out-of-range index is NOT proven - see the module comment",
            tramp, RVA_BODYPART_INDEX, RVA_BODYPART_TABLE,
            WP_BODYPART_TABLE_ENTRIES - 1u, entries);
    return WP_TRUE;
}

// ---------------------------------------------------------------- W16-REDIR ---
// ===========================================================================
// W16-REDIR - DisableRedirectFollow: the 3xx band that re-sends with no bound
// ===========================================================================
// From the pasted candidate list (item "G7"), verified against the live image
// before a single byte was written. The classifier in FUN_141f7dd00, read from
// WWE2K23_x64.exe (sha256 5f299830...5eb4):
//
//   0x141f7ddcf  81 ff 2b 01 00 00   cmp edi, 0x12b        ; 299
//   0x141f7ddd5  0f 86 f0 00 00 00   jbe 0x141f7decb       ; <= 299 -> success
//   0x141f7dddb  81 ff 90 01 00 00   cmp edi, 0x190        ; 400
//   0x141f7dde1  0f 83 94 04 00 00   jae 0x141f7e27b       ; >= 400 -> error
//   0x141f7dde7  48 8b 03            mov rax, qword ptr [rbx]  ; <- redirect path
//
// So a 300..399 status falls through the two compares and lands on the redirect
// path, which re-sends the request with the new Location. Nothing anywhere in the
// family counts how many times that has happened - the list's claim, confirmed
// here by reading the classifier and the code it hands off to.
//
// THE CHANGE
// Lower the error bound from 400 to 300:
//
//   81 ff 90 01 00 00   cmp edi, 0x190   ->   81 ff 2c 01 00 00   cmp edi, 0x12c
//
// which sends 300..399 down the existing error path at 0x141f7e27b. The
// fall-through band becomes empty, so the redirect path at 0x141f7dde7 is
// unreachable. No new state, no new code path, and no hop counter is needed
// because there is no longer a second send to count.
//
// WHAT THIS IS AND IS NOT
// It is NOT a hop cap. It removes redirect following rather than limiting it, and
// the INI prose says so plainly rather than implying something cleverer. That is
// acceptable because the trade is asymmetric: offline the transport never answers,
// so no redirect can occur and the change is inert; the failure mode it prevents
// - two cooperating endpoints, or a proxy, driving a permanent background re-send
// spin that rebuilds auth and headers every round trip - is worse than the feature
// It ships ON because there is no unverified data-side effect here: the only
// behaviour it changes is one that cannot be reached in the situation the mod is
// used in. That was the argument the removed director-gate key could NOT make -
// what a constantly-true IsDebug gate enables was never traced - and the
// difference between the two is why this one ships on and that one is gone rather
// than shipped at 0.
//
// Unlike the other two installers in this file this one does not need a table
// length re-derived at runtime, because it does not index anything - the thing it
// asserts is the instruction pair that defines the band, and the second compare
// (the `jae`) is asserted unchanged as context so that a build which reordered the
// band is refused rather than half-patched.

#define RVA_REDIRECT_CMP 0x1f7dddbu   // cmp edi, 0x190  - the instruction that moves
#define RVA_REDIRECT_JAE 0x1f7dde1u   // jae error       - context, asserted unchanged

static const u8 WP_OS_REDIRECT_CMP_EXPECTED[6] = {
    0x81, 0xff, 0x90, 0x01, 0x00, 0x00,  // cmp edi, 0x190
};
static const u8 WP_OS_REDIRECT_CMP_REPLACEMENT[6] = {
    0x81, 0xff, 0x2c, 0x01, 0x00, 0x00,  // cmp edi, 0x12c  (300)
};
static const u8 WP_OS_REDIRECT_JAE_EXPECTED[6] = {
    0x0f, 0x83, 0x94, 0x04, 0x00, 0x00,  // jae 0x141f7e27b
};

BOOL wp_patch_w16_redirect_install(const WpConfig* cfg) {
    if (!cfg || !cfg->disable_redirect_follow) {
        wp_status_set("W16-G7_redirect", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    // Assertion 1: the instruction that moves. Identical expected/replacement
    // lengths, and wp_patch_bytes refuses on drift and prints the expected and
    // found bytes.
    if (!wp_patch_bytes(RVA_REDIRECT_CMP, WP_OS_REDIRECT_CMP_EXPECTED,
                        sizeof(WP_OS_REDIRECT_CMP_EXPECTED),
                        WP_OS_REDIRECT_CMP_REPLACEMENT,
                        sizeof(WP_OS_REDIRECT_CMP_REPLACEMENT))) {
        wp_status_set("W16-G7_redirect", WP_ST_FAILED,
                      "bytes drifted at rva 0x1f7dddb");
        wp_logf("patch: DISABLE_REDIRECT refused - rva 0x1f7dddb is not the expected "
                "`cmp edi, 0x190`, so the status band this patch re-points has moved");
        return WP_FALSE;
    }
    // Assertion 2: the branch that follows it, unchanged. Asserting it pins the
    // pair that together define the band; if a future build swapped the compares
    // or the branch, the bound would be moved without moving the decision.
    if (!wp_patch_bytes(RVA_REDIRECT_JAE, WP_OS_REDIRECT_JAE_EXPECTED,
                        sizeof(WP_OS_REDIRECT_JAE_EXPECTED),
                        WP_OS_REDIRECT_JAE_EXPECTED,
                        sizeof(WP_OS_REDIRECT_JAE_EXPECTED))) {
        wp_status_set("W16-G7_redirect", WP_ST_FAILED,
                      "the following branch drifted at rva 0x1f7dde1");
        wp_logf("patch: DISABLE_REDIRECT refused - rva 0x1f7dde1 is not the expected "
                "`jae`, so the redirect band is not shaped the way this patch assumes");
        return WP_FALSE;
    }
    wp_status_set("W16-G7_redirect", WP_ST_INSTALLED,
                  "300..399 now takes the error path; redirect following removed");
    wp_logf("patch: DISABLE_REDIRECT installed - the error bound at rva 0x1f7dddb "
            "moved from 400 to 300 (6B same-length), so the 300..399 band takes the "
            "error path at 0x141f7e27b and the redirect re-send at rva 0x1f7dde7 is "
            "unreachable. This removes redirect following rather than capping the "
            "number of hops; offline it is inert");
    return WP_TRUE;
}


// THE RECOVER-FACTION-LOCKOUTS PATCH IS GONE, AND NOTHING REPLACED IT.
//
// This is where wp_patch_g1a3_install lived: an INI-gated rewrite of 13 bytes at
// rva 0x1f7240d, pattern 02 x13 -> 00 x13, in FUN_141f72310's ResetErrorStatus
// class table. Byte 0x02 in a slot means "this recorded error code is
// unrecoverable", which routes the code to the path that logs "This error is
// unrecoverable" and writes nothing; byte 0x00 routes it to the recover path at
// 0x141f7234b, which calls the family's twin reset, clears feature+0x3e0, and
// tail-jumps to FUN_141f71660 to re-record whatever the fresh evaluation says.
// The 13 slots are codes 0x61..0x6d, and 02 -> 00 is what stopped one rejected
// command from pinning every later command on that feature for the session.
//
// WHY GONE. The codes are the CantExecuteCommand_* precondition rejections, and
// the premise for keeping the patch was that MyFaction - the online feature the
// live-measured 0x6c NotInCompletedState wedge came from - no longer exists,
// because the game's servers are shut down and the feature is unreachable. The
// INI key RecoverFactionLockouts went with it.
//
// WHAT THE EVIDENCE ACTUALLY SUPPORTS, because the reason above is narrower
// than the patch was. Read from the game's own name table at rva 0x299fa30, the
// 13 codes are not one feature's rejections: 0x64 SsoMustBeLoggedIn, 0x65
// SsoAccountTypeMustBePlatform, 0x69 Sso_AlreadyLoggedIn, 0x6a
// SsoAccountIsAlreadyLinked and 0x6b SsoAccountIsNotLinked are account-linking
// codes and are certainly dead now. But 0x63 FeatureIsNotInReadyState, 0x67
// FeatureIsNotInCorrectFsmState, 0x68 InvalidArguments, 0x6c
// NotInCompletedState and 0x6d NotInValidMode are generic command-execution
// preconditions, and their producer FUN_141f6d920 is a bitmask validator with 37
// corpus callers across the feature-command FSM family (0x141f6c000-0x141f8f000,
// 15 vtables) rather than a MyFaction function. So this patch was a generic
// stickiness fix wearing a MyFaction name, and removing it can change offline
// behaviour: a local command issued in the wrong state, mode, or with the wrong
// arguments can trip one of those codes, and unpatched it will stick for the
// session where the patch cleared it on the next attempt. The user owns that
// call and made it; this note records what was given up, not a claim that the
// patch was provably dead code.
//
// Two honest bounds on that. No boot log under analysis/boots/ ever shows one of
// these codes being recorded, so the patch has no archived receipt of having
// changed anything in a shipped build; and the recover side is itself reached
// only virtually (ResetErrorStatus sits at vtable+0x98 and the corpus enumerates
// no static caller), so neither the wedge it fixed nor the path it widened was
// ever observed end to end. The bytes are gone, not archived: a future MyFaction
// or an equivalent offline stickiness report should re-derive the window from
// the live image rather than trust this note for it.
