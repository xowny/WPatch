// WPatch - quality-of-life patches for WWE 2K23.
// Freestanding: no CRT, no SDK headers. KERNEL32 only.
#ifndef WPATCH_H
#define WPATCH_H

// The game-side INI key table. Included here because WpConfig's fields are
// declared by expanding it: this header is the one every translation unit
// already includes, so the table reaches all of them without a second include
// path. See src/patchkeys.h for the table itself and for what is generated
// from it.
#include "patchkeys.h"

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;
typedef signed   int       i32;
typedef signed   long long i64;
typedef unsigned long long usize;

typedef void*    HANDLE;
typedef void*    HMODULE;
typedef void*    LPVOID;
typedef const void* LPCVOID;
typedef unsigned long DWORD;
typedef int       BOOL;
typedef const char* LPCSTR;
typedef char*     LPSTR;
typedef unsigned int UINT;
typedef int       INT;

#define WP_NULL 0
#define WP_TRUE 1
#define WP_FALSE 0

// ---- KERNEL32, declared by hand -------------------------------------------
extern "C" {
HMODULE __stdcall GetModuleHandleA(LPCSTR name);
BOOL    __stdcall GetModuleHandleExA(DWORD flags, LPCSTR name, HMODULE* out);
DWORD   __stdcall GetModuleFileNameA(HMODULE mod, LPSTR buf, DWORD size);
void*   __stdcall GetProcAddress(HMODULE mod, LPCSTR name);
BOOL    __stdcall VirtualProtect(LPVOID addr, usize size, DWORD newprot, DWORD* oldprot);
// VirtualQuery is what replaced the D3D12 slot guard's hardcoded module list.
// SIZE_T is spelled `usize` here because this tree has no <windows.h>; the real
// signature is SIZE_T VirtualQuery(LPCVOID, PMEMORY_BASIC_INFORMATION, SIZE_T).
usize   __stdcall VirtualQuery(const void* addr, void* info, usize len);
HANDLE  __stdcall CreateThread(LPVOID sa, usize stack, u32 (__stdcall* start)(LPVOID),
                               LPVOID param, DWORD flags, DWORD* tid);
DWORD   __stdcall WaitForSingleObject(HANDLE h, DWORD ms);
BOOL    __stdcall CloseHandle(HANDLE h);
BOOL    __stdcall DisableThreadLibraryCalls(HMODULE mod);
HANDLE  __stdcall CreateFileA(LPCSTR name, DWORD access, DWORD share, LPVOID sa,
                              DWORD disp, DWORD flags, HANDLE tmpl);
BOOL    __stdcall ReadFile(HANDLE h, LPVOID buf, DWORD n, DWORD* got, LPVOID ov);
BOOL    __stdcall WriteFile(HANDLE h, LPCVOID buf, DWORD n, DWORD* wrote, LPVOID ov);
BOOL    __stdcall GetFileSizeEx(HANDLE h, i64* out);
DWORD   __stdcall GetTickCount(void);
u64     __stdcall GetTickCount64(void);
void    __stdcall Sleep(DWORD ms);
DWORD   __stdcall GetCurrentProcessId(void);
DWORD   __stdcall GetCurrentThreadId(void);
DWORD   __stdcall GetLastError(void);
// ExitProcess, so the exit code means something. This tree links FREESTANDING -
// testhost.exe imports KERNEL32.dll alone and is linked /ENTRY:main - and ending a
// freestanding entry point by calling ExitProcess is the defined way to do it.
//
// WHAT THIS IS NOT. An earlier version of this comment claimed the process was
// dying because `return` from main fell into the loader's return address, and
// cited STATUS_ACCESS_VIOLATION as the proof. BOTH CLAIMS ARE REFUTED. Adding
// ExitProcess changed nothing on its own; the fault was already in flight. The
// real cause was a wp_logf call in wp_gfx_census_dump carrying eight format
// specifiers and seven arguments (ledger W36-02), and bisecting the exit code
// with temporary ExitProcess probes put the fault inside that function, not in
// the exit path at all.
//
// ExitProcess stays because it is correct and because the exit code is now real:
// 0 is a clean run and build.sh FAILS the build on anything else. It was echoing
// that code and discarding it, which is how a crash on every single build went
// unnoticed.
void    __stdcall ExitProcess(DWORD code);
}

#define WP_GENERIC_READ   0x80000000u
#define WP_GENERIC_WRITE  0x40000000u
#define WP_FILE_SHARE_READ 1u
#define WP_OPEN_EXISTING  3
#define WP_CREATE_ALWAYS  2
#define WP_PAGE_READWRITE 0x04u
#define WP_INVALID_HANDLE ((HANDLE)(i64)-1)

// ---- project limits -------------------------------------------------------
#define WP_MAX_MOVIES      24   // concurrent Bink handles we track
#define WP_NAME_MAX       192
#define WP_INI_MAX      16384   // shipped INI is ~1.2 KB; 16 KB is 13x headroom
#define WP_LOG_MAX      32768
#define WP_LIST_MAX       384   // SkipMovieNames buffer

// ---- configuration --------------------------------------------------------
struct WpConfig {
    i32  config_version;
    i32  enabled;
    i32  skip_intro_movies;
    i32  intro_window_seconds;
    i32  diagnostics;
    // skip_splash_screen is GONE (wave-22, 2026-09-27). It was the SkipSplashScreen
    // INI key: a plugin-side hook, not a game-side byte patch, so it sat here and
    // not in WP_GAME_PATCH_KEYS below. The key gated a USER32!LoadImageA IAT hook
    // that answered NULL to a "splash.bmp" load; splash.bmp is not shipped in the
    // game directory, so the retail build already fails that load and already
    // returns NULL. The hook reproduced shipped behaviour at the cost of an IAT
    // detour and a probe that could only fail, so the field, the default, the
    // parse branch, the `cfg:` log field and the four `splash skip` status rows
    // are all gone. A shipped INI that still carries the key now reads it as an
    // UNKNOWN key: it is no longer recognised and installs nothing, which is the
    // honest outcome for a key that no longer means anything.
    char skip_movie_names[WP_LIST_MAX];
    // ---- GAME-SIDE PATCH KEYS ----
    // One i32 field per row of WP_GAME_PATCH_KEYS in src/patchkeys.h, which is
    // the single declaration of these keys: the field names below are that
    // table's first column, so a key's field, its INI name, its value grammar,
    // the value the shipped file carries, its installer and its documentation
    // are all one line in one file. The compiled default is 0 = off for every
    // one of them (see wp_config_defaults), so a missing INI ships nothing.
    // Do not add a field here by hand - add a row to the table.
#define WP_PK_DECL_FIELD(field, inikey, kind, shipped, installer) i32 field;
    WP_GAME_PATCH_KEYS(WP_PK_DECL_FIELD)
#undef WP_PK_DECL_FIELD
    // ---- END GAME-SIDE PATCH KEYS ----
};

// Parsed defaults. Discrimination: the shipped INI must differ from the compiled
// default for every key where it can, so a parser that ignores the file cannot
// pass the contract gate.
//
// The game-side patch keys are deliberately on the wrong side of that rule: the
// compiled default and the shipped value are both readable from the table, and
// today they differ (0 vs 1), but a future key could ship off and then default ==
// shipped would make a parser that ignored the file produce the right answer by
// luck. So they are pinned a second way that does not depend on the shipped
// value: contract_patch_keys_parser_live parses every one of them switched ON and
// asserts they come back ON, which a dead parser cannot do. See
// tools/ini_contract_check.sh for the build-time half.
void wp_config_defaults(WpConfig* c);

// ---- INI ------------------------------------------------------------------
struct WpIniStats {
    u32 bytes;             // set by the file reader; the parser preserves it
    u32 keys_parsed;
    u32 keys_dropped;      // keys that had NO EFFECT: unknown names, malformed
                           // values, or keys appearing outside a known section
    u32 comments_skipped;
    u32 inline_comments_stripped;
    u32 duplicate_keys;    // repeated key names; the FIRST occurrence wins
    i32 truncated;         // file exceeded the buffer; set by the reader, preserved
                           // by the parser
};

// Parses INI text in place (buffer is modified). Returns WP_FALSE only if text
// is null. Unknown keys are ignored; malformed values fall back to defaults.
// `bytes` and `truncated` must be filled in by the caller first and are passed
// through unchanged - see the note in ini.cpp for why that matters.
BOOL wp_ini_parse(char* text, WpConfig* out, WpIniStats* stats);

// Strict integer parse: the entire token must be decimal digits, or 0x-prefixed
// hex, optionally surrounded by spaces. Returns WP_FALSE on anything else.
BOOL wp_parse_int(const char* s, i32* out);

// ---- logging --------------------------------------------------------------
BOOL wp_log_open(const char* path);
void wp_log_close(void);
// NO COMPILE-TIME CHECK ON THESE, AND THAT IS MEASURED, NOT ASSUMED.
// clang cannot check them: wp_vformat is a custom formatter whose `%S`
// (quoted, escaped, null-safe) has no printf equivalent, so
// __attribute__((format(printf,...))) would reject correct call sites.
//
// MEASURED 2026-10-02 across all 245 wp_logf/wp_diagf call sites:
//   * 11 use the custom `%S`, spread over 4 files.
//   * 4 contain a comma nested INSIDE a single argument, so the usual
//     `#__VA_ARGS__` stringize argument COUNTER would split that argument
//     and mis-count. Verified by reading the call sites: hooks.cpp:1029
//     passes `wp_movie_budget(1, g_movie_cfg.intro_window_seconds)` and
//     d3d12.cpp:2279 passes `__atomic_load_n(&g_device,
//     __ATOMIC_RELAXED)` - ONE argument each, two commas each to the
//     preprocessor. Those are genuine, not format-string commas.
//
//   CORRECTION: an earlier version of this note said 29 of 245. That came
//   from a scanner that did not skip string literals, so it counted every
//   comma inside a FORMAT STRING as an argument separator. The real figure
//   is 4. The conclusion is unchanged but for a much smaller reason, and
//   the fix is correspondingly cheaper: 4 sites, each hoistable into a
//   local const. Recorded rather than quietly fixed, because a wrong
//   "measured" number is the same defect class as W29-04.
//
// THE SOUND ROOM, if this is ever worth closing: rename the `%S` spelling
// to a second named entry point (`wp_logq`) so the quoted form is
// expressed by the FUNCTION rather than by a specifier. Then wp_logf
// carries __attribute__((format(printf,1,2))) and clang checks all 245
// sites for arity AND per-argument type - strictly stronger than arity -
// for 11 call-site edits and one new function. That trade has not been
// taken: it touches a green build for coverage no current defect needs,
// and the goal this file serves is not logging.
//
// Until then build.sh's non-zero testhost exit is the only backstop, which
// is exactly the condition W36-02 was fixed under.
void wp_logf(const char* fmt, ...);
BOOL wp_log_is_open(void);
// Diagnostics-only lines. Suppressed unless Diagnostics=1.
void wp_diagf(const char* fmt, ...);
void wp_set_diagnostics(i32 on);

// The formatter behind wp_logf, exposed so the selftest can drive it directly
// instead of asserting on log text. Supports %s %S %d %i %u %x %X %p %llu %lld %%.
usize wp_format(char* out, usize cap, const char* fmt, ...);

// ---- string helpers (no CRT) ---------------------------------------------
usize wp_strlen(const char* s);
i32   wp_streq_ci(const char* a, const char* b);
i32   wp_contains_ci(const char* hay, const char* needle);
void  wp_strcpy_z(char* dst, usize cap, const char* src);
// Comma-separated list; each entry matched as a case-insensitive substring.
// Returns WP_TRUE when name matches any entry. An empty list never matches.
BOOL  wp_name_list_matches(const char* list, const char* name);
// How many names that same list holds, by the same walk the matcher uses: an
// unset, "None", empty or separator-only list is 0. The count, not the list, is
// what goes in the log, because what a reader needs to know is whether a list was
// active at all - that is what separates a length-driven match from a list-driven
// one - and 0 is the value that says the length rule was the one in force.
u32   wp_name_list_count(const char* list);
// Copies a movie name, replacing non-printable bytes with '.'.
//
// Returns WP_FALSE when the source was not a plain printable name, which happens
// when BinkOpen's first argument is a memory pointer rather than a filename (bit
// 26 of the flags word). What a log reader sees for that case is the `memory=`
// field on the `movie: open` line, which is derived from the flags rather than
// from the name; the return value is for callers that want to branch on it. The
// replacement is pinned by selftest strcpy_name_dots_non_printable, because a
// sanitiser that silently stopped sanitising would put binary in the log.
BOOL  wp_strcpy_name(char* dst, usize cap, const char* src);
// Copies up to cap-1 chars, stopping at the first ';' or '#'. Leading and
// trailing spaces and tabs are trimmed.
void  wp_strcpy_value(char* dst, usize cap, const char* src);

// ---- PE / IAT -------------------------------------------------------------
u8*  wp_host_base(void);
// Address range of a loaded module. Returns WP_FALSE if not loaded.
BOOL wp_module_range(const char* module, u8** base, usize* size);
// Finds `func` imported from `module` by the host and returns the address of its
// IAT slot. When expected_rva is non-zero the resolved slot must sit at exactly
// that RVA; a mismatch returns WP_NULL so a moved import table fails loudly
// instead of hooking an unrelated function.
void** wp_find_iat_slot(const char* module, const char* func, u32 expected_rva);
// Reads the pointer currently stored in a slot.
void*  wp_iat_read(void** slot);
// Overwrites a slot. Returns the previous value, or WP_NULL on failure.
void*  wp_iat_write(void** slot, void* replacement);
// Directory holding the host executable, without a trailing separator.
BOOL wp_host_dir(char* out, usize cap);
BOOL wp_join_path(char* out, usize cap, const char* dir, const char* leaf);
// Instant identity of the host executable, read from its PE headers.
BOOL wp_host_identity(u32* timestamp, u32* checksum, u32* image_size);
// The version the host executable declares in its own RT_VERSION resource, as
// "a.b.c.d" (dwFileVersionMS/LS out of VS_FIXEDFILEINFO). Returns WP_FALSE and
// leaves `out` empty when the resource is absent or malformed - a log that says
// "unknown" is better than one that names the wrong build. Bounded, and guarded
// by a barrier: see the note in pe.cpp for why the StringFileInfo tree, which is
// the only part that needs four nested structures walked, is not read.
BOOL wp_host_file_version(char* out, usize cap);
// The formatter behind it, exposed so the selftest can drive it directly instead
// of asserting on a log line.
void wp_format_version(u32 ms, u32 ls, char* out, usize cap);
// Identity of WPatch's own image. The links use /Brepro, which derives the PE
// timestamp from the file content rather than from the clock, so this doubles as
// a build id: two builds of the same sources report the same value, and a
// deployed artifact can be matched against a log line without hashing anything.
BOOL wp_self_identity(u32* timestamp, u32* checksum, u32* image_size);

// ---- movie fast-forward ---------------------------------------------------
struct WpMovieCfg {
    i32  skip_intro_movies;
    i32  intro_window_seconds;
    const char* name_list;
};

// Which films the fast-forward may touch is decided by LENGTH, not by a time
// window - see WP_MOVIE_MIN_SKIP_FRAMES in hooks.cpp for the measurement this
// rests on. The window key survives only to set the force BUDGET; it no longer
// selects anything, which is the change that stops it selecting everything.


// Per-handle state. Kept deliberately small and POD so it is trivially testable.
// BinkWait runs on every pump tick, so hot-path events are counted here and
// reported once at close rather than logged per call.
// WHY THE CATCH-UP LOOP IS BOUNDED PER PUMP TICK
//
// The game's frame pump (rva 0x1c91255) is one loop. For a movie it considers behind, it
// takes this branch - 0x1c912d1 is not taken, i.e. BinkShouldSkip != 0:
//
//   A: 0x1c912e0  BinkNextFrame
//      0x1c91334  BinkDoFrameAsyncMulti
//      0x1c91343  BinkDoFrameAsyncWait(bink, -1)
//      0x1c91378  BinkShouldSkip
//      0x1c91380  jne A                 ; the game's own catch-up loop
//
// and it leaves that loop ONLY on a zero from BinkShouldSkip (0x1c91386, the present path).
// Forcing 1 until a frame budget is spent therefore runs the WHOLE budget inside a single
// pump call, and nothing is presented for the whole of it. The on-screen update happens
// after the pump returns: the startup-sequence manager at 0x1c924b9 calls the pump and only
// then, at 0x1c924e3, calls each movie's own update. So a spent budget inside one call is a
// frozen picture for as long as the decode takes.
//
// Measured 2026-09-12 05:15: 3600 forced advances inside one call, 12266 ms, one static
// frame on screen, and the user pressing Enter to get past it.
//
// WP_SKIP_PER_TICK caps how many advances one pump call may force. The pump then reaches
// the present path every tick, so the picture advances while the movie is being rushed. It
// is a responsiveness bound, not a cost bound - the budget still bounds the decode - but the
// cost is paid in visible steps instead of one stall. Sized from the measured 1.65-3.4 ms
// per forced advance: 64 advances is 105-218 ms per tick, a picture update several times a
// second, which is the difference between "the intro is being rushed" and "the game hung".
#define WP_SKIP_PER_TICK      64u

// Consecutive advances in which the movie's own frame counter did not move. At the last
// frame BinkNextFrame has nowhere to go, so the counter stands still and every further
// advance re-decodes the final frame: pure cost, and the reason a constant budget spends
// most of its time on a movie that has already finished. Stopping here is what makes the
// budget's SIZE stop deciding how long the rush takes.
//
// This is a BACKSTOP, not the primary end test - see WP_SKIP_END_MARGIN. Whether
// BinkNextFrame saturates the counter at the last frame or wraps it is NOT established:
// the instruction that decides it is 0x73a8-0x73b3 in bink2w64.dll, and the wrap path
// there depends on `edi` surviving two calls in between, which was not verified. If it
// wraps, this counter never stalls and this bound never fires. That costs nothing, because
// the end test below is the bound that actually stops the rush, and the budget remains as
// the hard termination guarantee. The close line logs `frame`, `end` and `stall`, so one
// boot settles the question empirically instead of by more reading.
#define WP_SKIP_STALL_LIMIT    4u

// How close to the movie's own end the hook stops forcing. This is the LIBRARY's rule,
// not a heuristic: bink2w64.dll's own BinkShouldSkip (export 0x38b0) is
//
//     0x38d3  mov  eax, dword ptr [rcx + 0xc]     ; the current frame
//     0x38d6  add  eax, 2                          ; current + 2
//     0x38d9  cmp  eax, dword ptr [rcx + 8]        ; against the movie's end frame
//     0x38dc  jae  0x38f2                          ; at/after it -> return 0, do NOT skip
//
// so the game's catch-up loop leaves on a real zero once the movie is within two frames of
// its end, without the hook having to force anything. The old hook overrode that zero with
// a forced 1 until the budget was spent, which is why a 3600-advance budget could be spent
// on a movie whose own end was long past: every advance after the end re-decoded the last
// frame at full cost and bought nothing. Forcing now stops where the library says the film
// stops, so the loop exits on the library's own signal and the budget stops being the thing
// that decides when the movie is over.
#define WP_SKIP_END_MARGIN     2u

// Offsets into the Bink object, taken from bink2w64.dll's own code rather than guessed.
// Three independent readers agree on these two:
//   BinkGetRealtime (export 0x4020) clamps its `frames` argument against [bink+0x620] and
//     clamps [bink+0xc] the same way before writing the result out as a frame index;
//   BinkShouldSkip (export 0x38b0) compares [bink+0xc] + 2 against [bink+8];
//   BinkNextFrame (export 0x7240) compares [bink+0xc] against [bink+8] before advancing it.
// So +0xc is the CURRENT frame and +8 is the frame the movie ENDS at. The name is `end` and
// not `total` on purpose: +0x620 is the frame count, +8 is the frame the library treats as
// the end, and whether those differ by one was not established - so the log says what was
// read and does not claim to know which kind of number it is.
#define WP_BINK_FRAME_OFF     0x0cu
#define WP_BINK_END_OFF       0x08u

// Per-movie cap on the number of burst-timing lines written to the log.
//
// The instrument exists to answer one question the aggregate counters cannot: whether the
// cost of a fast-forward is spent INSIDE the game's catch-up loop (decoding) or BETWEEN
// its runs (the game not re-entering). The 06:15 boot measured 830 advances in 17531 ms for
// movie #1 and could not say which, because no field in the log carries a clock; the only
// timing datum in the session came from outside the plugin. See GATES.md R10.
//
// The count is bounded rather than guessed at. A run ends when wp_movie_should_force goes
// false, and in the ordinary case that is the per-tick quota, so a movie costs
// budget / WP_SKIP_PER_TICK + 1 lines - 57 for a 3600 budget, 95 for the 6000 an out-of-
// window movie gets. The cap is not for that case. It is for the pathological one: the
// frame-stall backstop can close a run and let the next tick open another, and a movie that
// stalls repeatedly can therefore produce one line per forced advance. At the hard
// WP_FORCE_MAX_MS wall cap that is thousands. 256 lines is far more than any real movie
// needs and still bounds the log, and the first suppressed run is announced rather than
// silently dropped - a session that quietly logged fewer runs than it ran is the defect
// class this project keeps paying for, in the writer this time instead of the reader.
#define WP_BURST_LOG_MAX      256u

struct WpMovieSlot {
    void* handle;
    char  name[WP_NAME_MAX];
    u32   waits;         // BinkWait calls seen
    u32   advances;      // BinkNextFrame calls observed for this handle
    u32   skips;         // BinkShouldSkip calls seen
    u32   forced;        // times we overrode a return value for this handle
    u32   force_polls;   // ShouldSkip returns we forced, counted apart from `forced`
                         // so the close line can distinguish frames from spinning
    u32   budget;        // hard cap on `forced`; guarantees termination
    u32   opened_ms;     // GetTickCount at open
    i32   in_window;     // movie began inside the startup window
    i32   matched;       // fast-forward applies to this movie
    i32   closed;
    // Advances forced during the CURRENT pump tick. Reset by hook_BinkWait, which the pump
    // calls once per tick per movie (0x1c9129e) before the catch-up loop can run, and read
    // by wp_movie_should_force. See WP_SKIP_PER_TICK.
    u32   skip_tick;
    // The movie's own frame counter and end frame, read out of the Bink object. `frame_end`
    // is read once per movie (and again at close, while the handle is still live),
    // `frame_num` on every advance while forcing. Both are logged, so a boot shows what the
    // movie really is instead of what our budget said it was - and `frame_end` is what the
    // end test in wp_movie_should_force is measured against. See WP_SKIP_END_MARGIN.
    u32   frame_num;
    u32   frame_end;
    // Consecutive advances with `frame_num` unchanged. See WP_SKIP_STALL_LIMIT.
    u32   frame_stall;
    i32   frame_seen;    // frame_num holds a value actually read from the Bink object
    // Set once the counter has been seen to MOVE. The stall rule stays silent until then, so a
    // field that never advances - because it is not the frame number, or because it only moves
    // on presentation - cannot stop the fast-forward. Silence is the safe direction: it costs
    // the extra decodes, not the feature.
    i32   frame_live;
    // Whether the name argument was NOT a plain printable string. This is the
    // independent half of the pair logged as `memory=` and `binary=` on the open
    // line: `memory=` is derived from the flags word, while this is derived from
    // the bytes the argument actually points at. Two signals from two sources is
    // what lets a boot log disagree with the code's reading of bit 26 - a single
    // derived field could only ever agree with itself.
    i32   binary_name;
    // ---- burst timing ------------------------------------------------------
    // A "burst" is one run of consecutive forced advances: the game's catch-up loop
    // entered, kept turning by hook_BinkShouldSkip returning 1, and left again when the
    // hook stopped forcing. Its length is what WP_SKIP_PER_TICK bounds, and the time
    // between two bursts is the time the plugin was NOT in the loop.
    //
    // These fields exist for one measurement and change no decision: nothing in
    // wp_movie_should_force, wp_movie_should_release or wp_movie_at_end reads them. That
    // is deliberate. The next boot is also a one-variable experiment on IntroWindowSeconds,
    // and an instrument that altered behaviour would confound it.
    //
    // What they buy is the split the 06:15 boot could not produce. If the time is inside
    // the bursts, the cost is the movie's decode rate and only a seek can avoid it; if it
    // is between them, the plugin is waiting for the game to come back and a larger
    // per-tick quota - not a seek - is the lever. Those are different fixes, so the
    // question is worth one instrument rather than one more inference. See GATES.md R10.
    u32   burst_open;        // a run is in progress
    u32   burst_frames;      // forced advances in the run so far
    u32   burst_start_ms;    // GetTickCount at the run's first forced advance
    u32   burst_polls;       // BinkWait calls in the interval that opened this run
    u32   burst_last_end;    // GetTickCount when the previous run ended (0 = none yet)
    u32   burst_index;       // runs timed for this movie, 1-based once one ends
    u32   burst_logged;      // runs written to the log, capped at WP_BURST_LOG_MAX
    u32   waits_since_burst; // BinkWait calls since the previous run ended
    // Which open this slot belongs to, i.e. the N of the `movie: open #N` line that created
    // it. Logged on every burst line because the NAME is not an identity: a movie can be
    // opened twice in one session - the plugin matches any movie opened inside
    // IntroWindowSeconds, so a menu background re-opened later gets a second open line under
    // the same name - and two opens under one name would otherwise be summed together by a
    // reader, which breaks the run-to-run chain the burst arithmetic depends on.
    u32   open_no;
};

// Wall-clock cap on fast-forwarding one movie. Together with the advance budget
// this is the hard termination guarantee: whatever the game's frame pump does, a
// single movie cannot stay in fast-forward for longer than this.
//
// Sized from a measurement, not from taste. The 2026-09-12 03:07 boot spent a
// 3600-advance budget in 5953 ms, i.e. ~605 forced advances/s, or 1.65 ms each.
// (That boot's close line reads `advances=3601`; 3601 is budget + 1 and not the
// movie's frame count - see wp_movie_budget in hooks.cpp for why those two are
// the same number by construction. An earlier version of this comment read it as
// "the movie is 3601 frames long" and sized the budget from it.) At 605/s the
// previous 8000 ms cap could not have covered more than ~4840 advances, so the
// cap was the binding constraint rather than a safety net. 30000 ms is 5x the
// measured cost of the current 3600-advance budget and still bounds the worst
// case, and the selftest asserts that ratio so a future budget raise cannot
// quietly make the clock the thing that decides where a movie is cut.
#define WP_FORCE_MAX_MS 30000u

// Pure decision function, separated so the selftest can drive it directly.
// Returns WP_TRUE when the caller should force "frame is ready / skip ahead".
BOOL wp_movie_should_force(const WpMovieSlot* s, u32 now_ms);

// Returns WP_TRUE when the movie has reached its own end, by the same rule bink2w64.dll's
// BinkShouldSkip uses: `frame_num + WP_SKIP_END_MARGIN >= frame_end`. When this is true the
// real BinkShouldSkip returns 0 by itself, so the caller must NOT force and must NOT release -
// letting the real value through is what makes the game's catch-up loop exit on the library's
// own signal. False while `frame_end` is unknown (0 or <= the margin), so a wrong offset
// degrades to the budget rather than to a feature that does nothing. See WP_SKIP_END_MARGIN.
BOOL wp_movie_at_end(const WpMovieSlot* s);

// There is deliberately NO "declare this movie finished" predicate here, and its
// absence is an interface decision rather than an oversight.
//
// Such a predicate existed through waves 18 and 19 (`wp_movie_should_declare_finished`,
// with a `total_skipped` field behind it) and hook_BinkWait answered the game's
// BinkWait with a forced 1 when it agreed - so the plugin, not the game, decided a
// film was over. The pump reads `if (BinkWait(bink) == 1) continue`, so a forced 1
// does not end a film: it removes the movie from the pump, and the last composited
// frame is held for the rest of the session. The wave-18 form fired on `frame_num > 0`
// - which the fast-forward's own first advance satisfies - and froze films 1.96% of
// the way in. The wave-19 form fired on `wp_movie_at_end` and froze them at 831 of 832,
// one or two frames before the library's own end, which the game was about to report
// by itself.
//
// A caller reaching for that capability again should read wp_movie_at_end first: it is
// the same question asked without the power to answer it, and it already bounds
// wp_movie_should_force. The only lever this plugin has over BinkWait is a forced 0,
// meaning "the frame is ready" - the fast-forward. It has none over the end of a film.

// Returns WP_TRUE when the movie is still being fast-forwarded but one of the two bounds
// that must not be waited out has been reached: this pump tick's quota, or the movie having
// arrived at its last frame. The caller must then return 0 from BinkShouldSkip rather than
// the real value, because the catch-up loop leaves ONLY on a zero and the real value is 1
// for as long as the decoder is behind - which is the state this feature creates. See
// WP_SKIP_PER_TICK. Note that the end case is deliberately NOT included: at the movie's own
// end the real value is already 0, and overriding it there is the bug this release exists to
// avoid - the old hook forced a 1 past the end until the budget ran out.
BOOL wp_movie_should_release(const WpMovieSlot* s, u32 now_ms);

// Starts a new pump tick for this movie: clears the per-tick quota. Called from hook_BinkWait,
// which the pump reaches exactly once per tick per movie, before the catch-up loop can run.
void wp_movie_note_tick(WpMovieSlot* s);

// Records the frame number observed on this advance and updates the stall count. Pure - the
// caller reads the value out of the Bink object - so the stall rule is testable without one.
void wp_movie_note_frame(WpMovieSlot* s, u32 frame_num);

// One completed burst, as handed to the caller that logs it.
struct WpBurst {
    u32 index;            // 1-based, per movie
    u32 frames;           // forced advances in the run
    u32 dur_ms;           // last forced call - first forced call
    u32 since_ms;         // first forced call - (previous run's end, or the movie's open)
    u32 polls;            // BinkWait calls in that interval
    u32 end_ms;           // GetTickCount at the run's end
    i32 log;              // 1 = write the line, 0 = past WP_BURST_LOG_MAX
    i32 first_suppressed; // 1 on the first suppressed run, so the cap gets announced once
};

// Feeds one BinkShouldSkip decision into the burst timer. Returns WP_TRUE when a run just
// ENDED, in which case `out` describes it and the caller logs it.
//
// Pure apart from the slot it is handed and the clock the caller supplies, which is what
// lets the selftest drive it with a fabricated slot and a fabricated clock instead of
// waiting for a game to boot. `forced` is whether this call is the one the hook answered
// with a 1; every other path through the hook ends the run, including the release that
// exists to let the catch-up loop leave.
BOOL wp_movie_burst_note(WpMovieSlot* s, u32 now_ms, i32 forced, WpBurst* out);

// Counts one pump tick that did NOT turn into a forced advance. Called from hook_BinkWait,
// which the pump reaches once per tick per movie, so the number of these between two bursts
// is how many times the game came back and the fast-forward did not run.
void wp_movie_note_poll(WpMovieSlot* s);

// Budget for a movie, given whether it was opened inside the startup window.
u32 wp_movie_budget(i32 in_window, i32 window_seconds);

// Should this movie be fast-forwarded? Pure, so the selftest can drive it.
// frame_end is the movie's own total frame count, read from the Bink header at
// open. It is passed in rather than fetched from a slot so the matcher stays pure
// and testable, and so the decision is made from a value that is in scope at the
// moment it is made.
BOOL wp_movie_matches(const WpMovieCfg* cfg, const char* name, u32 frame_end);

void wp_movie_reset(void);
WpMovieSlot* wp_movie_slot_for(void* handle, i32 create);
// `frame_end` is passed in rather than read here, because reading it means dereferencing the
// Bink handle - and the selftest drives this function with fabricated handles that point at
// nothing. Passing it keeps this function pure and keeps the one memory read in the hook,
// where the handle is one the library just returned. Reading a fake handle is not a
// hypothetical: it segfaulted the selftest host the first time this was written the other way.
WpMovieSlot* wp_movie_begin(void* handle, const char* name, u32 now_ms, u32 frame_end);
void wp_movie_end(void* handle);

// Session totals, separate from the slot table on purpose.
//
// A slot is reused the moment a movie closes, so summing the slot table answers
// "what is open right now", not "what did this run do". The 2026-09-12 boot made
// the difference visible: two movies each forced 3600 advances, and the summary
// line reported 3601 advances and 3600 forced, because the second movie had
// overwritten the first movie's slot. A reader - or an analyzer - would conclude
// the plugin had done half the work it did. These counters are the session's own
// answer and cannot be erased by reuse.
struct WpMovieTotals {
    u32 opens;      // BinkOpen calls that returned a handle
    u32 matched;    // of those, the ones the fast-forward applied to
    u32 advances;   // BinkNextFrame calls seen, across every movie
    u32 forced;     // times a return value was overridden, across every movie
};
void wp_movies_session_totals(WpMovieTotals* out);

// The hot path calls these rather than touching the counters, so the slot and the
// session totals cannot drift apart and the selftest can drive them directly.
void wp_movie_note_advance(WpMovieSlot* s);
void wp_movie_note_forced(WpMovieSlot* s);

// ---- patch status ---------------------------------------------------------
// Each patch records an explicit status so a log can distinguish "off" from
// "the install block was never reached". That distinction cost the retired
// project a full boot cycle more than once.
enum WpStatus {
    WP_ST_OFF        = 0,   // disabled by configuration
    WP_ST_INSTALLED  = 1,
    WP_ST_FAILED     = 2,   // attempted, could not install
    WP_ST_NOT_TRIED  = 3    // never reached; always a defect if logged at end
};
void wp_status_set(const char* what, WpStatus st, const char* detail);
void wp_status_dump(void);

// ---- exception barrier ----------------------------------------------------
// The plugin lives inside the game's process and runs on the game's threads, so
// a fault inside a hook body must be contained instead of becoming a host crash.
// Every hook body is wrapped in __try/__except.
//
// THE RULE THAT COSTS A CRASH IF YOU FORGET IT
// clang emits the SEH handler only when the __try body contains a CALL. A body
// of pure loads and stores compiles to no handler at all - no .pdata entry, no
// scope table - and nothing warns. The barrier then reads as protection while
// providing none, which is worse than having none, because it stops anyone
// looking for the real one. So: a WP_BARRIER body must contain at least one
// call, and tools/check_seh.py fails the build if a barrier in the sources did
// not become a handler in the objects. Keep one barrier per function; that is
// what makes the count in that check exact.
#define WP_EXCEPTION_EXECUTE_HANDLER 1
#define WP_BARRIER_BEGIN __try {
// __FILE__ is passed rather than assumed. The handler used to log a hardcoded
// "log.cpp:%d" while the line number came from whichever file holds the barrier,
// so a fault in a hook was reported against a file that does not contain it.
#define WP_BARRIER_END   } __except (WP_EXCEPTION_EXECUTE_HANDLER) { wp_hook_faulted(__FILE__, __LINE__); }

void wp_hook_faulted(const char* file, i32 line);
u32  wp_hook_fault_count(void);

// Resolves the language-specific handler the .xdata tables point at. Must run
// before any barrier can be entered; see src/seh.cpp for why the symbol is ours
// to define rather than something the linker can find.
void wp_seh_init(void);
BOOL wp_seh_ready(void);

// A deliberate fault raised by the selftest must not be counted or logged as a
// real hook fault - otherwise a healthy session ends with "1 fault" in the log
// and the one number that matters becomes unreadable. The exemption is scoped to
// the thread that armed it: the in-game selftest runs on the main thread while the
// game's own threads are still pumping frames through the hooks, so a global flag
// would silently absorb any real fault that landed inside the probe window.
void wp_fault_probe_begin(void);
void wp_fault_probe_end(void);
u32  wp_fault_probe_count(void);

// ---- movie hooks ----------------------------------------------------------
// The splash half of this group is gone (wave-22, 2026-09-27): the only hook here
// that was not a Bink hook was the LoadImageA splash suppressor, and with it
// every hook in this file is a Bink2W64 hook serving the movie fast-forward.
void wp_movies_configure(const WpConfig* c, u32 boot_ms);
// Installs every hook whose configuration is enabled. Returns the number of
// hooks installed; a hook that is off is not counted and is not a failure.
i32  wp_movies_install(void);
i32  wp_movies_installed(void);
// Diagnostics: dumps the slot table so a log shows what the game actually did.
void wp_movies_dump_slots(void);

// ---- selftest -------------------------------------------------------------
// Runs the in-binary checks. Returns the number of FAILED checks and writes the
// number of checks that ran to *ran. The summary line it logs must equal the
// count of PASS lines it logged; build.sh enforces that, because a stale total
// reads as a healthy suite while being a plausible lie.
i32 wp_selftest_run(i32* ran);

#endif // WPATCH_H
