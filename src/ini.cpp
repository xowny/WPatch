// WPatch - INI parsing.
//
// Design rules this parser exists to enforce (each one earned the hard way in the
// retired MyFactionUnlock project):
//   * a malformed value falls back to the documented default, never to a partial
//     parse of the text;
//   * the first occurrence of a key wins, and every repeat is counted, so a
//     duplicate cannot silently override the value the user sees;
//   * a key that has no effect is counted, so a typo shows up in the log instead
//     of looking like a feature that does nothing;
//   * a value ends at the first ';' or '#', so an inline comment cannot become
//     part of the value.
#include "wpatch.h"

void wp_config_defaults(WpConfig* c) {
    if (!c) return;
    // Every default here is deliberately the SAFE value, and deliberately
    // different from the shipped INI's declared value, so a parser that ignores
    // the file produces observably different behaviour. The one exception is
    // Diagnostics, whose default and shipped value are both 0 by design; its
    // discriminating direction is checked by turning it on, not by the file.
    c->config_version       = 0;    // shipped: 1
    c->enabled              = 0;    // shipped: 1  (a missing key must not enable patches)
    c->skip_intro_movies    = 0;    // shipped: 1
    c->intro_window_seconds = 0;    // shipped: 90
    c->diagnostics          = 0;    // shipped: 0
    c->skip_movie_names[0]  = 0;
    // Game-side patch keys. Compiled default 0 (off) for every one of them, and
    // the shipped template 1 (see the shipped column in src/patchkeys.h): a
    // missing or ignored INI installs no game-side patches at all, which is the
    // safe direction for every feature here. Generated from the table so a new
    // key cannot be added without a default.
#define WP_PK_DEFAULT(field, inikey, kind, shipped, installer) c->field = 0;
    WP_GAME_PATCH_KEYS(WP_PK_DEFAULT)
#undef WP_PK_DEFAULT
}

static BOOL parse_bool_strict(const char* v, i32* out) {
    i32 n = 0;
    if (!wp_parse_int(v, &n)) return WP_FALSE;
    if (n != 0 && n != 1) return WP_FALSE;   // "yes", "2", "-1" are all malformed
    *out = n;
    return WP_TRUE;
}

// ChainsawSfxFix is the one tri-state key: 0=off, 1=block, 2=log-only.
// Strict like parse_bool_strict - anything but exactly 0/1/2 is malformed
// and keeps the default, so a typo cannot turn blocking into logging.
static BOOL parse_tri_state(const char* v, i32* out) {
    i32 n = 0;
    if (!wp_parse_int(v, &n)) return WP_FALSE;
    if (n != 0 && n != 1 && n != 2) return WP_FALSE;
    *out = n;
    return WP_TRUE;
}

// Which strict grammar a game-side key's value is read with. The kind comes from
// the key's own table row (src/patchkeys.h), so the row names its grammar and
// this is the only place that knows what each grammar is. A kind with no case
// here refuses the value rather than guessing at it.
static BOOL parse_by_kind(i32 kind, const char* v, i32* out) {
    switch (kind) {
    case WP_PK_BOOL:     return parse_bool_strict(v, out);
    case WP_PK_TRISTATE: return parse_tri_state(v, out);
    default:             return WP_FALSE;
    }
}

BOOL wp_ini_parse(char* text, WpConfig* out, WpIniStats* stats) {
    // `bytes` and `truncated` belong to whoever read the file, not to the parser,
    // and are carried through untouched.
    //
    // This is not a style preference. Zeroing them here is how a truncated INI
    // came to be logged as a clean read: read_ini_file sets truncated=1, the
    // parser reset it to 0 a moment later, and nothing in the log would ever say
    // the tail of the file had been dropped. A real boot also printed
    // "ini: 0 bytes, 7 keys applied" for a file that had plainly been read, which
    // is what exposed it. The parser counts keys and nothing else.
    WpIniStats local;
    local.bytes = stats ? stats->bytes : 0;
    local.truncated = stats ? stats->truncated : 0;
    local.keys_parsed = 0;
    local.keys_dropped = 0;
    local.comments_skipped = 0;
    local.inline_comments_stripped = 0;
    local.duplicate_keys = 0;
    if (stats) *stats = local;
    if (!text || !out) return WP_FALSE;

    i32 in_primary = 0, in_diag = 0;
    u32 seen_version = 0, seen_enabled = 0, seen_intro = 0, seen_window = 0;
    u32 seen_names = 0, seen_diag = 0;
    // seen_splash is GONE (wave-22, 2026-09-27) with the SkipSplashScreen key:
    // it was the duplicate counter for the one hand-written key that no longer
    // has a parse branch below. What is left here is the hand-written set, and
    // every game-side key counts itself out of the `seen[]` array the table sizes.
    // One "have I seen this key already" counter per game-side key, indexed by the
    // slot number that key's own table row gives it (WP_KEY_IDX_* in
    // src/patchkeys.h). Twelve separately named locals used to live here, which is
    // twelve chances to add a sixteenth key and forget its counter - the array is
    // the same information with the table as its only source.
    u32 seen[WP_GAME_PATCH_KEY_COUNT] = { 0 };

    char* p = text;
    for (;;) {
        char* line = p;
        while (*p && *p != '\n') ++p;
        if (*p == '\n') { *p = 0; ++p; }
        else if (*p == 0 && line == p) break;

        usize len = wp_strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t'))
            line[--len] = 0;

        char* s = line;
        while (*s == ' ' || *s == '\t') ++s;

        if (*s == 0) { if (!*p) break; continue; }                 // blank line
        if (*s == ';' || *s == '#') { local.comments_skipped++; if (!*p) break; continue; }

        if (*s == '[') {
            char* close = s;
            while (*close && *close != ']') ++close;
            if (*close == ']') {
                *close = 0;
                in_primary = wp_streq_ci(s + 1, "WPatch");
                in_diag    = wp_streq_ci(s + 1, "Diagnostics");
            } else {
                local.keys_dropped++;                              // unterminated header
            }
            if (!*p) break;
            continue;
        }

        char* eq = s;
        while (*eq && *eq != '=') ++eq;
        if (!*eq) { local.keys_dropped++; if (!*p) break; continue; }  // not a key=value line

        *eq = 0;
        char* key = s;
        usize klen = wp_strlen(key);
        while (klen > 0 && (key[klen - 1] == ' ' || key[klen - 1] == '\t')) key[--klen] = 0;

        char* val = eq + 1;
        while (*val == ' ' || *val == '\t') ++val;
        for (char* q = val; *q; ++q) {
            if (*q == ';' || *q == '#') { local.inline_comments_stripped++; break; }
        }
        char value[WP_LIST_MAX];
        wp_strcpy_value(value, sizeof(value), val);

        if (klen == 0) {
            local.keys_dropped++;
        } else if (in_primary) {
            i32 v = 0;
            if (wp_streq_ci(key, "ConfigVersion")) {
                if (seen_version++) local.duplicate_keys++;
                else if (wp_parse_int(value, &v)) { out->config_version = v; local.keys_parsed++; }
                else local.keys_dropped++;
            } else if (wp_streq_ci(key, "Enabled")) {
                if (seen_enabled++) local.duplicate_keys++;
                else if (parse_bool_strict(value, &v)) { out->enabled = v; local.keys_parsed++; }
                else local.keys_dropped++;
            } else if (wp_streq_ci(key, "SkipIntroMovies")) {
                if (seen_intro++) local.duplicate_keys++;
                else if (parse_bool_strict(value, &v)) { out->skip_intro_movies = v; local.keys_parsed++; }
                else local.keys_dropped++;
            } else if (wp_streq_ci(key, "IntroWindowSeconds")) {
                if (seen_window++) local.duplicate_keys++;
                else if (wp_parse_int(value, &v)) {
                    if (v < 0) v = 0;                 // clamp to the documented range
                    if (v > 600) v = 600;
                    out->intro_window_seconds = v;
                    local.keys_parsed++;
                } else local.keys_dropped++;
            } else if (wp_streq_ci(key, "SkipMovieNames")) {
                if (seen_names++) local.duplicate_keys++;
                else {
                    // "None" is the documented way to say "no extra names". The
                    // shipped-file linter rejects a bare `Key=` and it is right:
                    // an empty value reads as a mistake or a broken edit. "None"
                    // cannot be mistaken for either.
                    if (wp_streq_ci(value, "None")) out->skip_movie_names[0] = 0;
                    else wp_strcpy_z(out->skip_movie_names, WP_LIST_MAX, value);
                    local.keys_parsed++;
                }
            }
            // The SkipSplashScreen branch is GONE (wave-22, 2026-09-27). It was the
            // sixth hand-written [WPatch] branch; the five above plus Diagnostics in
            // its own section are all that is left of the hand-written set.
            // and it is gone with the key: the splash suppression it fed is gone
            // (see the tombstone on the field in src/wpatch.h), so a shipped INI
            // that still says SkipSplashScreen=1 now falls through every branch
            // here and is counted as an unknown key rather than parsed into a
            // field that no longer exists. That is the intended reading of a
            // retired key - the same reading every other key WPatch.ini has ever
            // dropped got, and the one the shipped file's prose no longer claims.
            // The game-side keys, one generated branch per row of
            // WP_GAME_PATCH_KEYS. Each branch is the same three rules the
            // hand-written ones above follow: a repeat is counted and ignored (the
            // first occurrence wins), a value that fails the key's own strict
            // grammar counts as dropped and leaves the compiled default in place,
            // and anything else is written to the field and counted as parsed.
            // The order of these branches is the table's order and changes nothing:
            // the key names are distinct, so a key matches exactly one branch.
#define WP_TRY_PATCH_KEY(field, inikey, kind, shipped, installer) \
            else if (wp_streq_ci(key, inikey)) { \
                if (seen[WP_KEY_IDX_##field]++) local.duplicate_keys++; \
                else if (parse_by_kind(kind, value, &v)) { out->field = v; local.keys_parsed++; } \
                else local.keys_dropped++; \
            }
            WP_GAME_PATCH_KEYS(WP_TRY_PATCH_KEY)
#undef WP_TRY_PATCH_KEY
            else {
                local.keys_dropped++;                 // unknown key: had no effect
            }
        } else if (in_diag) {
            i32 v = 0;
            if (wp_streq_ci(key, "Diagnostics")) {
                if (seen_diag++) local.duplicate_keys++;
                else if (parse_bool_strict(value, &v)) { out->diagnostics = v; local.keys_parsed++; }
                else local.keys_dropped++;
            } else {
                local.keys_dropped++;
            }
        } else {
            local.keys_dropped++;                     // a key outside any known section
        }

        if (!*p) break;
    }

    if (stats) *stats = local;
    return WP_TRUE;
}
