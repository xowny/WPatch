// WPatch - hygiene modules: F3 crash-upload neuter + WER handoff, GB retry
// fail-fast.
//
// Both patches here are found and byte-proven in VERIFIED_SITES.md sections
// F3 (OV-03, plus the 2026-09-13 F3-ext arming NOP) and GB (NET-05); every
// address, expected window and replacement below was re-read from the live
// exe with the analysis scratch byte reader before this file was written
// (see IMPL_LOG.md, "F3" and "GB" entries). Risk surface: F3 rewrites 105
// bytes of a .rdata URL string in place (same length, so nothing that points
// at the string moves) and NOPs one 5-byte direct rel32 CALL asserted under
// a 26-byte instruction-exact window - no detour, no prologue decoding, no
// IAT write; GB rewrites one 8-byte .data timeout cell. That is the whole
// risk surface.
//
// Freestanding C++17, no CRT. KERNEL32(+USER32) only, per wpatch.h.
#include "patches.h"
#include "hygiene.h"

// --------------------------------------------------------------------- F3 ---
// Crash-upload URL neuter + crash-handler disarm (VERIFIED_SITES F3,
// audit id OV-03, plus F3-ext 2026-09-13).
//
// The Backtrace minidump upload URL lives at VA 0x143000cf0 (RVA 0x3000cf0,
// .rdata), 105 bytes of URL text - not NUL-terminated within those bytes; the
// byte at +105 is NUL and stays NUL. FUN_140de1e10 loads its address
// (`LEA RDX,[0x143000cf0]` @0x140de22f3) together with an explicit length of
// 105 (`MOV R8D,0x69` @0x140de22ed) and copies it into the provider config
// (`CALL 0x14023b340` @0x140de22fe). The URL is data: the only RIP-relative
// references to it point at its START (the LEA and one string-table ref), so
// a same-length rewrite cannot move anything a code path depends on
// (VERIFIED_SITES F3 (f)).
//
// The rewrite: "http://127.0.0.1/" (17 bytes) + one NUL terminator + 87 zero
// pad bytes = exactly 105. The copy at boot therefore ships a loopback URL
// whose connection is refused instantly; the upload dies at connect. That
// was the entire feature until the 2026-09-13 extension below. The copy
// length stays 105 because the copy site passes the same imm 0x69; what
// changes is only where the first NUL sits, so the
// provider string-parses a terminator at +17 instead of +105.
//
// THE ARMING NOP - WER owns crash dumps (VERIFIED_SITES F3-ext, 2026-09-13).
// The 2026-09-12 23:24 boot crash left NO dump and NO WER event: the game's
// Backtrace/crashpad handler, armed in-process at boot, caught the exception
// and terminated before the OS dispatched it, so the system-wide WER
// LocalDumps (HKLM, DumpType=2 full, DumpFolder=analysis/crashdumps, proven
// end-to-end with a synthetic probe) never fired. key=1 therefore now also
// disarms the handler so unhandled exceptions fall through to WER: full
// dump + Application event 1000, the dump-on-crash behavior wanted.
//
// The arming chain is single-site and boot-thread-only (corpus callers
// arrays): FUN_140239950 -> FUN_140de2790 -> FUN_140de1e10 -> CALL
// FUN_14222d390 @0x140de23e7 -> FUN_14222d110, which is the real install -
// SetUnhandledExceptionFilter(FUN_14222f820) @0x14222d1ee via IAT
// 0x14297d458, signal(0x16) @0x14222d1fb, CreateThread for the
// crashpad_handler.exe child. A whole-.text IAT sweep (VERIFIED_SITES
// F3-ext) found six refs to the SUEF/UEF slots in the image: this install,
// two CRT /GS failure paths that CALL the current filter and punt
// (__raise_securityfailure @0x141f4d48b/494, FUN_141f4dd38
// @0x141f4de51/e5c), and a thunk. 0x14222d1ee is the ONLY persistent
// handler install, and it is reachable only through the CALL at
// 0x140de23e7 - NOP that one call and the subtree never runs. The gate
// upstream (CMP [0x1446a6fc8],RSI(0); JZ @0x140de1ed4 -> 0x140de21cf)
// only skips the breadcrumbs/URL/provider block: the spawn sits in the
// COMMON TAIL after the rejoin and runs in both gate paths, so the CALL,
// not the gate, is the unique choke point - and a branch is left unpatched
// on principle anyway.
//
// Why the site is inert once NOPed (full sweeps in VERIFIED_SITES F3-ext):
//  - No inbound branches target [0x140de23e7,0x140de2401): a pcode
//    CBRANCH/BRANCH/CALL scan of FUN_140de1e10 plus a raw exe sweep of
//    every E8/E9/0F 8x rel32 landing in the range found zero edges - the
//    site is reached only by fall-through.
//  - The dead subtree's state cells have no readers outside it:
//    corpus-wide, 0x1446a6fb0 (the 0x28B obj slot) is referenced by
//    FUN_140de1e10 alone; 0x1436842e8/-300/-308 and the 0x1435314b8/c0/c8
//    event triple only by FUN_14222d110/14222d9e0/14222f820.
//  - The return consumer degrades to a stock-tolerated state. TEST AL,AL
//    @0x140de23ec reads the leftover RAX: the 0x28B obj pointer from ctor
//    FUN_14222c7f0 (nothing between 0x140de23a0 and the call modifies
//    RAX), or 0 on the alloc-failure path (MOV RAX,RSI @0x140de239d; RSI
//    is 0 throughout). AL!=0 falls into FUN_14222f980 =
//    CrashpadClient::WaitForHandlerStart(obj->+0x20, INFINITE); the ctor
//    zeroed +0x20 (XOR EAX,EAX; MOV [RCX+0x20],RAX @0x14222c801), so it
//    is WaitForSingleObject(NULL, INFINITE) = WAIT_FAILED with
//    ERROR_INVALID_HANDLE - logged by the game's own logger, returned
//    false, no hang. AL==0 (forced on the alloc-failure path) takes the
//    JZ and skips the call. Both rejoin at 0x140de2401, which only
//    releases the provider object built earlier in the frame. Net state:
//    exactly what the stock game already tolerates when the crashpad
//    spawn fails.
//
// ORDERING: the NOP is written by WPatch's init thread (created at DllMain,
// process start); the game's boot chain reaches FUN_140de1e10 much later -
// the 2026-09-12 crash log shows every WPatch install complete before the
// boot thread enters FUN_140239950's stages at all. Stage order inside the
// installer matters too: URL first, NOP second, so the only mid-install
// state a crash could catch is "handler armed + loopbacked URL" - the old
// safe behaviour - never "handler dead + live upload URL".
//
// THE HONEST TRADE: crashpad's local minidumps (CrashReporter/Crashes,
// %LOCALAPPDATA%\WWE 2K23\CrashReporter) die with the handler - the
// spawned child is what wrote them. WER's DumpType=2 full dump +
// Application event 1000 replaces them and carries strictly more than the
// minidump did. If WPatch itself ever crashes the game, WER owns that
// dump too - that is the point. The pre-2026-09-13 text here defended the
// spawned handler as the local-dump creator; this contract supersedes it.
// The URL rewrite stays anyway: if the arming assert ever refuses on
// drift, the loopback URL still holds the no-upload line alone.
//
// ONE REMAINING NON-ACTION (VERIFIED_SITES F3 (g)): the 256MB VirtualAlloc
// is NOT touched. It runs in FUN_140de2790 (@0x140de2859, size imm
// 0x10000000, MEM_RESERVE|READWRITE) BEFORE the provider gate, and is the
// only writer/reader pair backing the backtrace state arena (DAT_1435d46f0,
// FUN_14028e870). It stays untouched as an out-of-scope, unwritten-to
// reservation: nothing in the disarmed subtree runs to care, and a 256MB
// MEM_RESERVE reclaim is its own risk discussion (page-protection churn in
// FUN_140de2790's error paths) that this patch does not need to open. The
// pre-2026-09-13 rationale ("local dump symbolication") died with the handler;
// see THE HONEST TRADE above.

// The 105 expected bytes: the URL text itself, spelled as characters so the
// assert window can only drift if the HOST drifted - which is exactly what
// the refusal is for. 8 rows of 13: 8*13 = 104, plus the final 'p' = 105.
static const u8 WP_HY_F3_EXPECTED[105] = {
    'h','t','t','p','s',':','/','/','s','u','b','m','i',
    't','.','b','a','c','k','t','r','a','c','e','.','i','o',
    '/','w','w','e','/','2','c','4','e','b','7','2','9',
    'd','d','9','e','2','0','5','7','a','2','a','c','8',
    'b','8','5','3','9','3','d','b','d','3','2','8','d',
    '7','1','0','a','2','8','e','8','e','0','7','5','5',
    '4','5','5','e','6','2','c','7','2','d','5','e','6',
    '1','4','f','9','/','m','i','n','i','d','u','m','p'
};
// Byte-for-byte identical length to the original, so the terminating NUL the
// provider reads still exists in the buffer - it just sits at +17 now.
// Expressed as explicit bytes rather than a string literal so the pad is
// visible in the source, and the declared [105] turns any miscount into a
// compile error rather than a silent length change.
static const u8 WP_HY_F3_REPLACEMENT[105] = {
    'h','t','t','p',':','/','/','1','2','7','.','0','.','0','.','1',
    '/',                                            // 17 bytes of URL text
    0x00,                                           // terminating NUL
    // 87 zero pad bytes: 105 - 17 - 1. Rows of 16, then 7: 5*16 + 7 = 87.
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,                // pad 16
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,                // pad 32
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,                // pad 48
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,                // pad 64
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,                // pad 80
    0,0,0,0,0,0,0,                                  // pad 87
};

// The arming CALL site: rva 0xde23e7 (VA 0x140de23e7), in FUN_140de1e10's
// common tail. The assert window is the whole straight-line block the call
// lives in - 26 bytes, six instructions, decode-verified against the live
// exe and ending exactly on the 0x140de2401 instruction boundary - because
// a bare 5-byte assert could pass on the same bytes shifted to a different
// instruction boundary (host drift making the site mid-instruction). The
// replacement NOPs only the CALL; the trailing 21 identity bytes are
// rewritten with their own values so the window doubles as the drift guard.
static const u8 WP_HY_F3_ARM_EXPECTED[26] = {
    0xe8, 0xa4, 0xaf, 0x44, 0x01,               // 0x140de23e7 CALL 0x14222d390
    0x84, 0xc0,                                 // 0x140de23ec TEST AL,AL
    0x74, 0x11,                                 // 0x140de23ee JZ 0x140de2401
    0xba, 0xff, 0xff, 0xff, 0xff,               // 0x140de23f0 MOV EDX,-1
    0x48, 0x8b, 0x0d, 0xb4, 0x4b, 0x8c, 0x03,   // 0x140de23f5 MOV RCX,[0x1446a6fb0]
    0xe8, 0x7f, 0xd5, 0x44, 0x01,               // 0x140de23fc CALL 0x14222f980
};
static const u8 WP_HY_F3_ARM_REPLACEMENT[26] = {
    0x90, 0x90, 0x90, 0x90, 0x90,               // the spawn never happens
    0x84, 0xc0, 0x74, 0x11,                     // identity: keep the assert
    0xba, 0xff, 0xff, 0xff, 0xff,               // anchored over the whole
    0x48, 0x8b, 0x0d, 0xb4, 0x4b, 0x8c, 0x03,   // decoded block
    0xe8, 0x7f, 0xd5, 0x44, 0x01,
};

BOOL wp_patch_f3_install(const WpConfig* cfg) {
    if (!cfg || !cfg->disable_crash_upload) {
        wp_status_set("F3_crash", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    // Stage 1 first so the only mid-install state is the old safe one
    // (handler armed + loopbacked URL); see the ORDERING note above.
    if (!wp_patch_bytes(0x3000cf0, WP_HY_F3_EXPECTED, sizeof(WP_HY_F3_EXPECTED),
                        WP_HY_F3_REPLACEMENT, sizeof(WP_HY_F3_REPLACEMENT))) {
        wp_status_set("F3_crash", WP_ST_FAILED,
                      "URL stage refused at rva 0x3000cf0 - host drifted");
        return WP_FALSE;
    }
    // Stage 2: disarm the crashpad handler so WER owns crash dumps.
    if (!wp_patch_bytes(0xde23e7, WP_HY_F3_ARM_EXPECTED,
                        sizeof(WP_HY_F3_ARM_EXPECTED), WP_HY_F3_ARM_REPLACEMENT,
                        sizeof(WP_HY_F3_ARM_REPLACEMENT))) {
        wp_status_set("F3_crash", WP_ST_FAILED,
                      "arming refused at rva 0xde23e7 - URL applied, handler armed");
        wp_logf("patch: F3_CRASH partial - upload URL rewired to "
                "http://127.0.0.1/ but arming NOP refused at rva 0xde23e7 "
                "(bytes drifted); crash handler stays armed, WER handoff "
                "not active");
        return WP_FALSE;
    }
    wp_status_set("F3_crash", WP_ST_INSTALLED,
                  "upload loopbacked + handler arming NOPed - WER owns dumps");
    wp_logf("patch: F3_CRASH installed - upload URL rewired to "
            "http://127.0.0.1/ (rva 0x3000cf0, 105B same-length) AND crash "
            "handler arming NOPed (rva 0xde23e7, 26B window, 5B NOP) - WER "
            "owns crash dumps");
    return WP_TRUE;
}

// --------------------------------------------------------------------- GB ---
// Retry-storm fail-fast (VERIFIED_SITES GB, audit id NET-05).
//
// The retry driver FUN_141799820 (dispatched via vtable @0x1430fda70)
// compares the elapsed ms of the in-flight operation against the timeout
// cell DAT_1435962c0 (VA 0x1435962c0, RVA 0x35962c0, .data):
//
//   0x141799a18  CMP RAX,[0x1435962c0]   ; elapsed vs cell
//   0x141799a1f  JB  +7                   ; not yet timed out
//   0x141799a21  MOV [RDI+0x50],ESI       ; timeout action: reset state...
//   0x141799a24  MOV [RDI+0x78],RSI       ; ...and re-arm
//
// The cell is a plain little-endian u64 milliseconds value, 45000 (45s) in
// the shipped image. We write 2000 (2s): offline, where the servers are dead
// and every retry re-dials a refused connection, the retry cycle fails fast
// in 2s instead of stalling 45s per round. The game's own timeout action -
// the state reset + re-arm at 0x141799a21/a24 - is untouched, so on timeout
// the object still re-initializes exactly as the game wrote it.
//
// THE WRITER, AND WHY WE LEAVE IT ALONE (VERIFIED_SITES GB (c)): FUN_14187b950
// (a socket message handler) writes the cell only when a server message with
// id 0x24 arrives, as `MOV [0x1435962c0],RCX` @0x14187c642 where RCX =
// seconds*1000. VERIFIED_SITES offers NOPing that 7-byte writer as optional
// online-case durability; the integrator decision is to SKIP it: offline the
// writer never executes (no server messages ever arrive), so the .data write
// is durable as-is, and keeping the writer intact preserves the option of
// composing this patch with an emulator that does send msg 0x24. The 7-byte
// writer NOP is therefore deliberately NOT applied here.
//
// NO RETRY-CAP COUNTER EXISTS. [obj+0x30] (obj = [DAT_1436b9348]) looks like
// a natural place to hang a "cap the retries" patch; it is not one. It is an
// in-flight DEPTH counter - INC @0x141799a38/a4d/881/b5b, DEC
// @0x1417998e4/a94/b9b, read @0x141799975 - counting how many operations are
// currently outstanding, not how many times one has been retried. Any future
// "cap the retry count" proposal must NOT build on this field; there is no
// retry-count cell to cap in this code path.

// Expected: c8 af 00 00 00 00 00 00 = u64 LE 45000 ms.
static const u8 WP_HY_GB_EXPECTED[8] = {
    0xc8, 0xaf, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};
// Replacement: d0 07 00 00 00 00 00 00 = u64 LE 2000 ms.
static const u8 WP_HY_GB_REPLACEMENT[8] = {
    0xd0, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

BOOL wp_patch_gb_install(const WpConfig* cfg) {
    if (!cfg || !cfg->fast_fail_dead_servers) {
        wp_status_set("GB_retry", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    if (wp_patch_bytes(0x35962c0, WP_HY_GB_EXPECTED, sizeof(WP_HY_GB_EXPECTED),
                       WP_HY_GB_REPLACEMENT, sizeof(WP_HY_GB_REPLACEMENT))) {
        wp_status_set("GB_retry", WP_ST_INSTALLED,
                      "dead-server retry timeout 45000ms -> 2000ms");
        wp_logf("patch: GB_RETRY installed - dead-server retry timeout "
                "45000ms -> 2000ms (rva 0x35962c0, 8B .data cell; writer "
                "@0x14187c642 left intact by decree)");
        return WP_TRUE;
    }
    wp_status_set("GB_retry", WP_ST_FAILED,
                  "expected bytes not found at rva 0x35962c0 - host drifted");
    return WP_FALSE;
}
