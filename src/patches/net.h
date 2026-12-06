// WPatch - network observation (wave-24, scaffolding, NOT a feature).
//
// WHAT THIS IS FOR
// ----------------
// The game's 2K backends are gone: hostnames no longer resolve, login never
// completes, and the user reports a notice after pressing Start. This module
// does not suppress anything. It watches the WinHTTP boundary and writes down
// what the game asked for and what came back, so ONE boot can say which request
// precedes the notice instead of that being inferred from a disassembly.
//
// It is gated on Diagnostics, not on its own INI key, on purpose. Diagnostics
// already means "collect data for a support request" in the shipped file, the
// movie instrumentation already piggybacks on it, and a permanent key would add
// a patchkeys.h row, a shipped-value column, a WPatch.ini contract edit and a
// log-contract fixture - all of which exist only to be deleted once the real
// suppression patch lands with its own key. Scaffolding should not cost a
// permanent key.
//
// WHY AN IAT HOOK AND NOT A PROXY
// -------------------------------
// WINHTTP.dll is a STATIC import of WWE2K23_x64.exe: 15 WinHttp* entries with
// real IAT slots, and the literal "winhttp" appears 0 times in the image (only
// "WINHTTP", once, as the import descriptor name), so there is no LoadLibrary
// path and no GetProcAddress fallback. Slots therefore exist before the game
// runs, which is what makes the verified W15-02 shape applicable unchanged:
// locate the slot by NAME at install time, refuse unless it lands on the
// asserted RVA, and write our address into it.
//
// Writing the slot needs no import of our own - we store the previous value and
// call through it - so this module keeps the plugin's KERNEL32+USER32-only
// import surface that build.sh enforces.
//
// WHAT IT DOES NOT DO
// -------------------
// It changes no argument, no return value and no control flow. Every wrapper
// calls the original and returns its result unchanged, and every pointer
// argument is passed through byte-for-byte. A wrapper that returned a fabricated
// success would let the observation bootstrap change the thing it observes,
// which would make the measurement worthless.
#ifndef WPATCH_PATCHES_NET_H
#define WPATCH_PATCHES_NET_H
#include "../wpatch.h"

// Install the observation hooks. Returns WP_TRUE when at least one slot was
// hooked; the caller treats it as diagnostic scaffolding, not as a patch that
// counts toward "N applied".
BOOL wp_net_observe_install(void);

// The log line for one request, as a pure function so the selftest can drive it
// without a game and without WinHTTP.
//
//   host  - pswzServerName from WinHttpConnect, may be WP_NULL
//   verb  - pwszVerb from WinHttpOpenRequest, may be WP_NULL
//   path  - pwszObjectName from WinHttpOpenRequest, may be WP_NULL
//
// Copies at most WP_NET_FIELD_MAX bytes of each field including no terminator,
// and substitutes "?" for a field that is missing or not readable as UTF-16.
// The three fields never run together in the output, so a truncated field
// cannot make two different requests print the same line.
u32 wp_net_request_line(const u16* host, const u16* verb, const u16* path,
                        char* out, u32 out_n);

// Copies a bounded run of a NUL-terminated UTF-16 string into a bounded ASCII
// buffer. Returns the number of bytes written, excluding a forced terminator.
// Non-ASCII code units become '?'. Exposed for the selftest.
u32 wp_net_wide_to_ascii(const u16* src, u32 src_max_units, char* out, u32 out_n);

#endif // WPATCH_PATCHES_NET_H
