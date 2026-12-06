// WPatch - freestanding runtime: string helpers and compiler-emitted symbols.
//
// This translation unit exists because the plugin is linked with -nostdlib. The
// compiler may still emit calls to memcpy/memset/memmove for struct copies and
// array initialisation, so those symbols must resolve here or the link fails.
#include "wpatch.h"

// ---------------------------------------------------------------- CRT stubs
extern "C" void* memcpy(void* dst, const void* src, usize n) {
    u8* d = (u8*)dst;
    const u8* s = (const u8*)src;
    for (usize i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}
extern "C" void* memset(void* dst, int v, usize n) {
    u8* d = (u8*)dst;
    for (usize i = 0; i < n; ++i) d[i] = (u8)v;
    return dst;
}
extern "C" void* memmove(void* dst, const void* src, usize n) {
    u8* d = (u8*)dst;
    const u8* s = (const u8*)src;
    if (d == s || n == 0) return dst;
    if (d < s) { for (usize i = 0; i < n; ++i) d[i] = s[i]; }
    else       { for (usize i = n; i > 0; --i) d[i - 1] = s[i - 1]; }
    return dst;
}
extern "C" int memcmp(const void* a, const void* b, usize n) {
    const u8* x = (const u8*)a; const u8* y = (const u8*)b;
    for (usize i = 0; i < n; ++i) { if (x[i] != y[i]) return (int)x[i] - (int)y[i]; }
    return 0;
}
// ------------------------------------------------------------------- strings
usize wp_strlen(const char* s) {
    usize n = 0;
    if (!s) return 0;
    while (s[n]) ++n;
    return n;
}

static u8 lower_ascii(u8 c) { return (c >= 'A' && c <= 'Z') ? (u8)(c + 32) : c; }

// CONTRACT, and it is the opposite of strcmp: this returns NON-ZERO WHEN THE STRINGS
// ARE EQUAL and ZERO WHEN THEY DIFFER, and 0 if either side is NULL. It is a BOOLEAN,
// not a magnitude - the return is exactly 1, never a byte count or an ordering.
//
// Stated here because on 2026-10-05 this tree was bitten by that twice in one day,
// in two different files, by two different readers:
//
//   * a distinctness check asserted `wp_streq_ci(a, b) != 0` when it meant "these
//     two refusal names are DIFFERENT", so it asserted the opposite of its own
//     name - and the comment directly above it documented the inversion as fact;
//   * a lookup in src/d3d12/d3d12.cpp used `!= 0` where `== 0` was meant, which
//     reads as plausible at a glance and fails by never resolving.
//
// Both compiled, both were commented as if correct, and both were only caught
// because something else happened to exercise them. So: `== 0` means NOT equal,
// `!= 0` means equal, and `if (wp_streq_ci(a, b))` means "a matches b". The
// selftests pin all three spellings at src/selftest.cpp:test_strings
// ("streq_ci_equal", "streq_ci_differs", "streq_ci_prefix_not_equal").
i32 wp_streq_ci(const char* a, const char* b) {
    if (!a || !b) return 0;
    for (usize i = 0;; ++i) {
        u8 x = lower_ascii((u8)a[i]);
        u8 y = lower_ascii((u8)b[i]);
        if (x != y) return 0;
        if (!x) return 1;
    }
}

i32 wp_contains_ci(const char* hay, const char* needle) {
    if (!hay || !needle) return 0;
    usize n = wp_strlen(needle);
    if (n == 0) return 0;              // an empty needle matches nothing
    for (usize i = 0; hay[i]; ++i) {
        usize j = 0;
        while (j < n && hay[i + j] && lower_ascii((u8)hay[i + j]) == lower_ascii((u8)needle[j]))
            ++j;
        if (j == n) return 1;
    }
    return 0;
}

void wp_strcpy_z(char* dst, usize cap, const char* src) {
    if (!dst || cap == 0) return;
    usize i = 0;
    if (src) {
        for (; i + 1 < cap && src[i]; ++i) dst[i] = src[i];
    }
    dst[i] = 0;
}

void wp_strcpy_value(char* dst, usize cap, const char* src) {
    if (!dst || cap == 0) return;
    // Leading and trailing spaces and tabs are not part of a value. The INI
    // parser trims the line before calling this, but this function is also
    // called directly and from the selftest, so it trims for itself instead of
    // relying on every caller to have done it.
    while (src && (*src == ' ' || *src == '\t')) ++src;
    usize i = 0;
    if (src) {
        for (; i + 1 < cap && src[i]; ++i) {
            // A value ends at the first comment marker. The shipped INI carries
            // no inline comments, but honouring them here means a user who adds
            // one gets the value they meant instead of a silent default.
            if (src[i] == ';' || src[i] == '#') break;
            dst[i] = src[i];
        }
    }
    // trim trailing spaces and tabs
    while (i > 0 && (dst[i - 1] == ' ' || dst[i - 1] == '\t')) --i;
    dst[i] = 0;
}

// Copies a movie name for logging, matching and the slot dump.
//
// The first argument to BinkOpen is NOT reliably a filename. When bit 26 of the
// flags is set the game passes a pointer to the Bink file image instead, and a
// real boot logged `KB2j\xf4\x01\x19\x0a-\x0d` - the Bink 2 file magic, not a
// path. Writing that straight into the log puts binary into a text file and makes
// the line unreadable, so non-printable bytes become '.'.
//
// Returns WP_FALSE when the source was not a plain printable name, so the caller
// can say so rather than presenting a sanitised blob as though it were a path.
BOOL wp_strcpy_name(char* dst, usize cap, const char* src) {
    if (!dst || cap == 0) return WP_FALSE;
    usize i = 0;
    BOOL printable = WP_TRUE;
    if (src) {
        for (; i + 1 < cap && src[i]; ++i) {
            u8 c = (u8)src[i];
            if (c < 0x20 || c > 0x7E) { dst[i] = '.'; printable = WP_FALSE; }
            else                      { dst[i] = (char)c; }
        }
    }
    dst[i] = 0;
    if (i == 0) printable = WP_FALSE;
    return printable;
}

BOOL wp_name_list_matches(const char* list, const char* name) {
    if (!list || !name) return WP_FALSE;
    usize i = 0;
    while (list[i]) {
        while (list[i] == ' ' || list[i] == '\t' || list[i] == ',') ++i;
        if (!list[i]) break;
        char entry[WP_NAME_MAX];
        usize n = 0;
        while (list[i] && list[i] != ',' && n + 1 < sizeof(entry)) {
            char c = list[i++];
            if (c != ' ' && c != '\t') entry[n++] = c;
        }
        while (list[i] && list[i] != ',') ++i;   // skip to the next separator
        entry[n] = 0;
        if (n > 0 && wp_contains_ci(name, entry)) return WP_TRUE;
    }
    return WP_FALSE;
}

// How many names the list above holds, walked the SAME way the matcher walks it:
// leading spaces, tabs and commas skipped, spaces and tabs stripped out of each
// entry, an entry counted only once something is left of it. One list, one way of
// reading it, deliberately - a count taken by a second walk would be free to
// disagree with the entries the matcher actually used, and this number exists to
// be quoted in a log line as the thing the matcher saw.
//
// A list that is unset, spelled "None", empty, or nothing but separators counts 0,
// and 0 is the value that means "no list, so LENGTH decided" - which is the
// distinction a boot log needs to make about any `matched=` it reads.
u32 wp_name_list_count(const char* list) {
    if (!list || !list[0]) return 0u;
    u32 count = 0;
    usize i = 0;
    while (list[i]) {
        while (list[i] == ' ' || list[i] == '\t' || list[i] == ',') ++i;
        if (!list[i]) break;
        usize n = 0;
        while (list[i] && list[i] != ',' && n + 1 < WP_NAME_MAX) {
            char c = list[i++];
            if (c != ' ' && c != '\t') ++n;
        }
        while (list[i] && list[i] != ',') ++i;   // skip to the next separator
        if (n > 0) ++count;
    }
    return count;
}

// ------------------------------------------------------------------ integers
// Strict: the whole token must be digits (or a 0x prefix followed by hex), with
// optional surrounding space. Anything else is a malformed value and the caller
// falls back to the documented default rather than using a partial parse.
BOOL wp_parse_int(const char* s, i32* out) {
    if (!s || !out) return WP_FALSE;
    while (*s == ' ' || *s == '\t') ++s;
    i32 sign = 1;
    if (*s == '-') { sign = -1; ++s; }
    else if (*s == '+') { ++s; }
    if (!*s) return WP_FALSE;

    i64 v = 0;
    i32 digits = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        for (; *s; ++s) {
            i32 d;
            char c = *s;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else break;
            v = v * 16 + d;
            if (++digits > 8) return WP_FALSE;
        }
    } else {
        for (; *s; ++s) {
            if (*s < '0' || *s > '9') break;
            v = v * 10 + (*s - '0');
            if (++digits > 9) return WP_FALSE;
        }
    }
    if (digits == 0) return WP_FALSE;
    while (*s == ' ' || *s == '\t') ++s;
    if (*s != 0) return WP_FALSE;            // trailing junk -> malformed
    *out = (i32)(sign * v);
    return WP_TRUE;
}
