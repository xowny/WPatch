// WPatch - W15-02, the raw-input failure guard (wave 15, patch 1 of 3).
//
// THE SITE, AS READ FROM THE LIVE EXE (not from a corpus)
// -------------------------------------------------------
// rva 0x1c741b5 is the ONE call to USER32!GetRawInputData that the shipped
// executable makes. The whole caller window, disassembled from
// WWE2K23_x64.exe (sha256 5f299830...5eb4, image base 0x140000000):
//
//   0x141c74193  lea  r9,[rsp+0x30]                 ; pcbSize
//   0x141c74198  mov  dword ptr [rsp+0x30],0x50     ; the caller's capacity: 80 bytes
//   0x141c741a0  lea  r8,[rsp+0x40]                 ; pData - a 0x50-byte stack buffer
//   0x141c741a5  mov  dword ptr [rsp+0x20],0x18     ; cbSizeHeader = sizeof(RAWINPUTHEADER)
//   0x141c741ad  mov  edx,0x10000003                ; uiCommand = RID_INPUT
//   0x141c741b2  mov  rcx,rdi                       ; hRawInput
//   0x141c741b5  call qword ptr [rip+0xd096bd]      ; <- the hook, slot rva 0x297d878
//   0x141c741bb  cmp  dword ptr [rsp+0x40],0        ; tests RAWINPUT.dwType only
//   0x141c741c0  jne  0x141c742ff                   ; nonzero -> not a mouse event
//   0x141c741c6  mov  rax,qword ptr [rsp+0x5c]      ; buffer+0x1c: RAWMOUSE button flags
//   0x141c741cf  vcvtsi2ss xmm0,xmm0,[rsp+0x64]     ; buffer+0x24: lLastX
//   0x141c741e3  vcvtsi2ss xmm0,xmm0,[rsp+0x68]     ; buffer+0x28: lLastY
//
// The return value in eax is NEVER TESTED. GetRawInputData returns (UINT)-1 on
// failure and the caller goes straight from the call to the buffer: it reads
// dwType, and if that still says "mouse" - which it does whenever the PREVIOUS
// call's data is still sitting in the stack buffer, because nothing clears it -
// it consumes the button flags and the two movement deltas. A failed call is
// therefore replayed as phantom camera/aim movement, from stale bytes, at the
// exact moment the input subsystem is already misbehaving. The `pcbSize` cell
// is not consulted either.
//
// THE HOOK, AND WHY IT IS AN IAT SLOT
// -----------------------------------
// The slot is the one the exe already calls through, so this is exact
// addressing rather than code scanning: the hook cannot miss a path, and it
// cannot catch a path that was not there. Measured from the live import table,
// USER32.dll is descriptor 3 of 42, its thunk array starts at rva 0x297d868, and
// slot index 2 of it is rva 0x297d878 - import name "GetRawInputData", hint
// 436, whose ILT entry (rva 0x352a720) points at the hint/name pair. The
// neighbours at index 1 and 3 are GetCursorPos and RegisterRawInputDevices,
// which is the independent confirmation that this is USER32's input block and
// not a same-named entry in another module's table. wp_find_iat_slot re-walks
// that table at install time and REFUSES the slot unless it lands on exactly
// rva 0x297d878, so a game update that reorders imports fails loudly instead of
// hooking an unrelated function.
//
// BLAST RADIUS, MEASURED RATHER THAN ARGUED: scanning every `ff 15 disp32` in
// .text for one whose target is rva 0x297d878 finds exactly ONE call site,
// rva 0x1c741b5 - the one above. There is no other reader of the slot (no
// `48 8b .. rip-relative` load of it anywhere in the image), so the wrapper is
// on the game's only raw-input path and on nothing else.
//
// WHAT THE WRAPPER DOES
// ---------------------
// Calls the original and returns its value unchanged - a caller that does test
// for (UINT)-1 still sees (UINT)-1, so no semantics change anywhere. The one
// addition is on the failure path: the caller's output buffer is zeroed, so the
// downstream reads see a zeroed RWM_MOUSE-shaped buffer (dwType 0 = the mouse
// event the caller's own `cmp dword ptr [rsp+0x40],0` accepts, all buttons and
// both deltas 0) instead of the previous call's data. Zero movement is what the
// caller's arithmetic already handles; stale movement is not.
//
// WHY THE SPAN COMES FROM THE PRE-CALL VALUE, NOT FROM *pcbSize
// -------------------------------------------------------------
// The brief for this patch said "the size reported in *pcbSize". That is the
// wrong number to write with, and the reason is a stack-corruption hazard
// rather than a preference. *pcbSize is an in/out parameter: the caller puts its
// BUFFER CAPACITY there, and the API may REPLACE it with the size the call
// actually required - on a partial success that is a number larger than the
// buffer. A wrapper that zeroed that many bytes would run off the end of the
// caller's buffer; in the one caller in this image the buffer is 80 bytes at
// [rsp+0x40] and the /GS cookie slot sits 0x50 bytes further up the same frame,
// so the write would land in the caller's frame. The declared capacity, read
// BEFORE the call, is the caller's own statement of how large its buffer is -
// the only number available to a wrapper that does not know the caller - and it
// is what bounds the write. The post-call value is still read, but only as a
// NARROWING bound (take the smaller when it is non-zero), never as a widening
// one. WP_GRI_MAX_ZERO is a second, absolute cap so that a caller which declares
// something absurd cannot make this plugin write a large span. The rule itself
// is the pure function wp_gri_zero_span below, which is where the selftest
// drives it from.

#include "patches.h"
#include "input.h"

// MSVC SEH: the file-level rule from hooks.cpp applies here too.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

// The IAT slot this hook owns, established by walking the host's import table
// from the pinned executable (see the header comment for the walk and for the
// two independent confirmations). It is an ASSERTION, not addressing: the slot
// is located by NAME at install time and the resolved address must equal this
// value, or the hook is refused.
#define RVA_GRI_SLOT 0x297d878u

// The call site the hook exists for, cited in the log so a reviewer can go
// straight to it. Not used for addressing - the slot is.
#define RVA_GRI_CALLSITE 0x1c741b5u

// Absolute cap on the zeroed span, independent of what any caller declares.
// sizeof(RAWINPUT) for a mouse is 0x30 and the observed caller declares 0x50; a
// HID report can be larger. 4096 is far above any real RAWINPUT and far below
// anything that could be reached by a bad declaration.
#define WP_GRI_MAX_ZERO 4096u

// UINT GetRawInputData(HRAWINPUT, UINT, LPVOID, PUINT, UINT) - the documented
// signature, with HRAWINPUT as void* and PUINT as u32*.
typedef u32 (__stdcall* WP_GRI_FN)(void* hRawInput, u32 uiCommand, void* pData,
                                   u32* pcbSize, u32 cbSizeHeader);

static WP_GRI_FN      g_gri_real;
static volatile i32   g_gri_logged;
static volatile u32   g_gri_failures;
static volatile u32   g_gri_bytes;

// The whole decision, pure: how many bytes of the caller's buffer to clear.
//
//   declared - the caller's capacity, read BEFORE the call
//   after    - what the API left in *pcbSize, or 0 when the caller passed none
//
// Never widens past `declared`, never widens at all (a smaller non-zero `after`
// narrows), and never exceeds the absolute cap. A caller that declared 0 gets
// nothing written, which is the honest answer: a zero capacity is a request for
// the required size, not a buffer.
u32 wp_gri_zero_span(u32 declared, u32 after) {
    u32 n = declared;
    if (after != 0 && after < n) n = after;
    if (n > WP_GRI_MAX_ZERO) n = WP_GRI_MAX_ZERO;
    return n;
}

// The wrapper. One barrier, one handler, and the __try body contains the call -
// which is what makes clang emit the handler at all (wpatch.h: "the rule that
// costs a crash if you forget it").
static u32 __stdcall wp_gri_hook(void* hRawInput, u32 uiCommand, void* pData,
                                 u32* pcbSize, u32 cbSizeHeader) {
    // Volatile because they are assigned inside the __try and observed after the
    // __except: the unwinder restores nonvolatile registers to their entry
    // state, so a value cached in one would be lost on the fault path - and on
    // that path `r` is the value returned to the game.
    volatile u32 r        = (u32)-1;
    volatile u32 declared = 0;
    volatile u32 after    = 0;
    volatile u32 span     = 0;
    WP_BARRIER_BEGIN
        if (pcbSize) declared = *pcbSize;
        r = g_gri_real ? g_gri_real(hRawInput, uiCommand, pData, pcbSize, cbSizeHeader)
                       : (u32)-1;
        if (r == (u32)-1) {
            if (pcbSize) after = *pcbSize;
            span = wp_gri_zero_span(declared, after);
            if (pData && span) {
                // Byte stores through a volatile pointer: the compiler may not
                // turn this into a vector store or elide it, and the buffer is
                // the caller's live stack memory.
                volatile u8* d = (volatile u8*)pData;
                for (u32 i = 0; i < span; ++i) d[i] = 0;
            }
            g_gri_failures++;
            g_gri_bytes += span;
            // ONE line, the first time a failure is actually intercepted. The
            // value of this line is as much in its absence as its presence: a
            // boot log that never carries it says the API never failed in that
            // session, which is a fact no counter in the status dump can state.
            if (__atomic_exchange_n(&g_gri_logged, 1, __ATOMIC_ACQ_REL) == 0) {
                wp_logf("patch: GUARD_RAW_INPUT first GetRawInputData failure "
                        "intercepted (call site rva 0x%x, slot rva 0x%x) - zeroed "
                        "%u of the %u bytes declared, API reported %u, so the "
                        "caller reads zeroed mouse data instead of the previous "
                        "call's bytes",
                        RVA_GRI_CALLSITE, RVA_GRI_SLOT, span, declared, after);
            }
        }
    WP_BARRIER_END
    return r;
}

BOOL wp_patch_w15_02_install(const WpConfig* cfg) {
    if (!cfg || !cfg->guard_raw_input_failure) {
        wp_status_set("W15-02_rawinput", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    void** slot = wp_find_iat_slot("USER32.dll", "GetRawInputData", RVA_GRI_SLOT);
    if (!slot) {
        // Two different failures with one message, deliberately: the caller
        // cannot tell them apart from here and neither can act differently, but
        // the rva in the line says which assertion failed to hold.
        wp_status_set("W15-02_rawinput", WP_ST_FAILED,
                      "USER32!GetRawInputData slot refused at rva 0x297d878");
        wp_logf("patch: GUARD_RAW_INPUT refused - USER32!GetRawInputData is not "
                "resolvable at rva 0x297d878 (module not loaded, or the import "
                "table moved; refusing to hook an unrelated function)");
        return WP_FALSE;
    }
    void* prev = wp_iat_read(slot);
    if (!prev) {
        wp_status_set("W15-02_rawinput", WP_ST_FAILED, "slot is null");
        wp_logf("patch: GUARD_RAW_INPUT refused - slot rva 0x%x is null",
                RVA_GRI_SLOT);
        return WP_FALSE;
    }
    // The real pointer is published BEFORE the slot is rewritten, which is the
    // opposite of the movie hooks' order and deliberate: the instant the slot
    // holds our address the wrapper can run on a game thread, and a wrapper
    // whose g_gri_real is still null reports failure for a call that succeeded
    // and clears a buffer of live input. Assigning first makes that window
    // empty; the movie hooks can afford the other order because their hooks
    // only read a value that is null-safe.
    g_gri_real = (WP_GRI_FN)prev;
    if (wp_iat_write(slot, (void*)&wp_gri_hook) == WP_NULL) {
        g_gri_real = WP_NULL;
        wp_status_set("W15-02_rawinput", WP_ST_FAILED,
                      "slot write failed at rva 0x297d878");
        wp_logf("patch: GUARD_RAW_INPUT refused - could not write slot rva 0x%x",
                RVA_GRI_SLOT);
        return WP_FALSE;
    }
    wp_status_set("W15-02_rawinput", WP_ST_INSTALLED,
                  "IAT hook on USER32!GetRawInputData (slot rva 0x297d878)");
    wp_logf("patch: GUARD_RAW_INPUT installed - IAT hook on "
            "USER32!GetRawInputData at slot rva 0x%x (real=%p -> %p), one call "
            "site rva 0x%x; a failed call's output buffer is zeroed so stale "
            "mouse bytes cannot replay as movement",
            RVA_GRI_SLOT, prev, (void*)&wp_gri_hook, RVA_GRI_CALLSITE);
    return WP_TRUE;
}
