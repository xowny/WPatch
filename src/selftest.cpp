// WPatch - in-binary selftest.
//
// Runs in two places: inside testhost.exe during the build, and inside the game
// when Diagnostics=1. It deliberately covers the pure logic - the INI parser, the
// formatter, the name matcher and the fast-forward decision - because that is
// where a wrong answer is silent. The parts that need the real game (whether the
// hooks bind, whether a movie actually advances) are not testable here and are
// not pretended to be.
//
// The discriminating contract test below is the important one. It asserts that
// the compiled default differs from the shipped INI value for every key where it
// can, and that parsing the shipped text reproduces the shipped value. A parser
// that silently ignored the file would produce defaults, so this test fails. That
// is the class of defect that cost the retired project seven silently-defaulted
// keys and a contaminated boot log.
//
// The game-side patch keys are pinned a different way, and the reason is worth
// keeping straight because an earlier version of this note had it backwards. The
// compiled default of every one of them is 0 and the shipped file turns the
// implemented set on, so they DO discriminate - a parser that ignored the file
// would return 0 where the shipped file says 1. What they cannot do is
// discriminate in the fixture below, which writes them all as 0 on purpose, to
// keep that fixture a test of the keys it was written for. So the parser is
// pinned separately, and in the only direction that can fail:
// contract_patch_keys_parser_live parses every one of them switched ON and
// asserts they come back ON. A dead parser returns the 0 default and that check
// fails. Both the fixture and the expectation are generated from the single key
// table in src/patchkeys.h, so they cannot describe a key set the code does not
// have.
#include "wpatch.h"
#include "patches.h"
#include "patches/input.h"
#include "patches/net.h"
#include "patches/oversight.h"
#include "d3d12/d3d12.h"
#include "dxil/dxil_container.h"
#include "d3d12/pso_substitute.h"
// patches/boot.h is no longer included (wave-22, 2026-09-27): the only test that
// reached it was the withdrawn-key contract, which went with B1. B4 and B2 are
// still installed - nothing about their removal is implied by this line.

// --- BEGIN SHIPPED INI CONTRACT ---
// The shipped-INI declaration, as text: the keys WPatch.ini ships that are not
// game-side patch keys, and the keys the mod author has deliberately commented
// out. tools/ini_contract_check.sh extracts these lines and compares them with
// the real file.
//
// Why the game-side keys are NOT listed here. There are eighteen of them and
// they were once written out in this block by hand, in five other places in the
// and in the shipped file. The list now lives once, with each key's shipped
// code, and in the shipped file. The list now lives once, with each key's shipped
// value, in the WP_GAME_PATCH_KEYS table in src/patchkeys.h - and the checker
// reads that table as text too, so the set it compares against WPatch.ini is this
// block plus the table. Repeating them here would put back the copy this comment
// exists to explain away.
//
// EXEMPT-ABSENT marks a key that is deliberately COMMENTED OUT of the shipped
// file because its feature does not work yet; the value after the `=` is what it
// will ship with once it does, and ini_shipped_values_parse below pins those
// values. The marker is load-bearing, not decoration: the checker fails if an
// exempted key is missing from this block, if this block exempts a key that the
// checker's own list does not name, or if an exempted key turns up as a live key
// in WPatch.ini. Deleting these lines would make the file claim the keys do not
// exist; leaving them unmarked would make it claim they ship. Neither is true.
//
// 2026-09-15 (wave-18): no key carries the marker. SkipIntroMovies,
// IntroWindowSeconds and SkipMovieNames were exempt from 2026-09-14 while the
// feature was off; the B6 NULL-skip crash was fixed by reverting to the
// budget-force fast-forward (see src/hooks.cpp header), and the three keys ship
// live again. The mechanism stays: a key whose feature breaks again goes back
// to EXEMPT-ABSENT here AND in tools/ini_contract_check.sh, which is the two-
// edit tripwire the design exists for.
//
// ConfigVersion=1
// Enabled=1
// SkipIntroMovies=1
// IntroWindowSeconds=90
// SkipMovieNames=None
// Diagnostics=0
// --- END SHIPPED INI CONTRACT ---

// TWO KEYS LEFT THIS BLOCK ON 2026-09-27 (wave-22), and the divergence note that
// used to follow it is gone with them because it no longer describes anything.
//
//   BackgroundCakMount - the key that divergence note was about. B1 was withdrawn
//     on 2026-09-13 (its worker-thread TOC deferral raced the boot thread's own
//     readers and crashed the 2026-09-12 23:24 boot) and was removed outright in
//     wave-22, with its installer, its config field and its table row. The whole
//     story, and the crash that withdrew it, is in src/patches/boot.cpp. Note what
//     its presence cost this block: shipped-as-1 plus always-WP_FALSE meant the
//     boot line's "M skipped" column could never read 0, and every boot logged a
//     skipped key for a feature that had none. With the key gone, nothing is
//     skipped on a normal boot and this block needs no divergence marker at all.
//
//   SkipSplashScreen - the one plugin-side key (not a game-side row) in the
//     contract. Its marker line is deleted above; a shipped INI that still carries
//     the key now reads it as an unknown key and installs nothing. It was a
//     USER32!LoadImageA hook answering NULL to a "splash.bmp" load, and
//     splash.bmp is not shipped in the game directory, so the hook reproduced
//     the retail build's own behaviour at the cost of an IAT detour and a
//     filesystem probe that could only fail. See the tombstones in src/hooks.cpp.
//
// Both removals are why the six non-table keys listed above became five, and why
// ini_shipped_key_count below counts 5 rather than 6. That literal is the one
// hand-written number in this file that a table edit can move.

// MSVC SEH is an extension clang supports on the msvc target but warns about.
// It is the intent here, and the real safety net is check_seh.py plus the
// probes below rather than a warning nobody reads.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"
// Why the test helpers are noinline, and why this is not a style choice.
//
// This image is freestanding: it has no CRT, so it has no __chkstk. clang emits
// `call __chkstk` as soon as ONE function's stack frame crosses 4096 bytes, and
// nothing warns - the failure is a link error naming an intrinsic rather than the
// function that caused it. The static test_* helpers below each allocate scratch
// buffers, and because every one of them is called exactly once from
// wp_selftest_run the compiler inlines them into it and adds their frames
// together: the runner's frame reached 0x1018 and the link broke (2026-09-14,
// measured: `mov eax,0x1018 / call __chkstk / sub rsp,rax`).
//
// Keeping the helpers in their own frames is the fix, and it is structural rather
// than a buffer that was made one byte smaller: with it, adding a test costs the
// runner nothing and the 4096 ceiling cannot be re-crossed from here.
#define WP_NOINLINE __attribute__((noinline))


static i32 g_pass = 0;
static i32 g_fail = 0;
// The D3D12 module reports its own total through this. It is a separate counter
// rather than a shared one so the module's checks cannot be interleaved with
// ours and miscounted; the runner folds it in explicitly.
static i32 g_d3d12_ran = 0;
// The guarded substitution module reports its total the same way. Its own
// counter, same reason as the two above: so its checks cannot interleave with
// ours in a shared tally that a miscount would quietly inflate.
static i32 g_subst_ran = 0;

// The DXIL container parser reports its total the same way the D3D12 module
// does. Separate counter, same reason: so its checks cannot interleave with
// ours and miscount. Its 40 checks include a KNOWN-ANSWER round trip over our
// own embedded blobs, which is the only proof of that parser that does not need
// a game boot.
static i32 g_dxil_ran = 0;

// Fixture text for the INI contract checks, at file scope on purpose.
//
// This image has no CRT, so the compiler's __chkstk stack probe is not available
// to link against. Clang asks for it when a function's frame passes one page, and
// it folds the single-call `static` test functions into wp_selftest_run, so the
// frames add up: 2 KB of line buffer plus two WpConfig already came within a few
// hundred bytes of the limit, and adding a 2 KB fixture local to test_ini asked
// for __chkstk and failed the link ("undefined symbol: __chkstk >>> referenced by
// build/selftest.obj:(wp_selftest_run)"). These buffers are built fresh by each
// run of the suite and are only read while the parser runs in place on
// wp_selftest_run's own stack buffer, so file scope costs nothing but keeps the
// suite linkable.
static char g_fixture_shipped[2048];
static char g_fixture_all_on[2048];

static void check(const char* name, BOOL ok) {
    if (ok) { ++g_pass; wp_logf("selftest PASS %s", name); }
    else    { ++g_fail; wp_logf("selftest FAIL %s", name); }
}

// A WpMovieSlot-sized region of STORAGE, deliberately not zero. It is the fixture
// half of the boundary check that asks whether a stop reason can be decided by
// anything in the slot other than this movie's own fields.
//
// Storage rather than a stack slot, and that choice is the fix for a flaky test. A
// stack slot can be poisoned reliably enough for the stop-reason fixture below, but
// only because the compiler happens to leave the caller's frame where the callee's
// local was; add one declaration to the function and the region moves. A file-scope
// object sits at a fixed address, is written by an explicit loop the optimiser
// cannot fold away, and reads back non-zero every time. So "no field outside the
// ones the check assigns can reach the writer" is measured, not hoped for.
static WpMovieSlot g_dirty_slot;

// Writes the whole object with one pattern through a volatile pointer. Volatile
// because the point is that these stores HAPPEN: without it the loop is a dead
// write to an object nothing reads, and the fixture silently becomes the zeroed
// thing it exists to disprove.
static void dirty_slot_fill(WpMovieSlot* s, u8 pattern) {
    volatile u8* p = (volatile u8*)s;
    for (usize i = 0; i < sizeof(*s); ++i) p[i] = pattern;
}

// Fills a WpMovieSlot-sized region of the CALLER's next stack slot with a
// non-zero pattern, so that a WpMovieSlot declared immediately afterwards and
// left uninitialised reads that pattern rather than whatever the previous test
// happened to leave behind.
//
// WHY IT EXISTS: without it, a check that reads an uninitialised fixture and
// passes is asserting that the stack was zero, not that the code is right - and
// "the stack was zero" is a property of this function's frame at -O2 today, not
// of the source. The stop-reason fixture was exactly that case: it read
// s->total_skipped, which the writer consulted before anything else, and the
// suite passed. That field is gone in wave 20; the helper is not, and it stays
// load-bearing: the `= {}` gate on that fixture goes red the moment the
// initialiser is dropped, which is the only reason anyone can tell the difference
// between an initialised fixture and a lucky one. The boundary fixture below
// cannot use it - it has to be dirty on purpose - which is why that one is
// file-scope and filled by dirty_slot_fill instead.
//
// The buffer is volatile and every byte is written, so the stores cannot be
// folded away; the read-back stops the compiler treating them as dead.
static WP_NOINLINE void poison_the_next_slot(void) {
    volatile WpMovieSlot dirt;
    for (usize i = 0; i < sizeof(dirt); ++i) ((u8*)&dirt)[i] = (u8)0xA5;
    volatile u8 sink = ((volatile u8*)&dirt)[0];
    (void)sink;
}

static void ini_from(WpConfig* c, WpIniStats* st, char* buf, usize cap, const char* text) {
    wp_strcpy_z(buf, cap, text);
    wp_config_defaults(c);
    // `bytes` and `truncated` belong to whoever read the file and are carried
    // through by the parser untouched, so they have to be set before the call or
    // the parser is reading uninitialised memory. Zero is the honest stand-in for
    // "no file was read here"; test_ini_stats_contract is what pins the
    // carry-through.
    st->bytes = 0;
    st->truncated = 0;
    wp_ini_parse(buf, c, st);
}

// Appends to a fixture buffer, truncating rather than overrunning - wp_strcpy_z
// bounds the copy. The contract fixtures below are assembled from the key table
// instead of being written out by hand, so the appends have to be as safe as the
// parser they feed.
static void buf_append(char* buf, usize cap, const char* s) {
    usize n = wp_strlen(buf);
    if (n + 1 >= cap) return;
    wp_strcpy_z(buf + n, cap - n, s);
}

// File-scope parse scratch for test_ini (wave-17): the 20-key table plus
// the shipped fixture grew the locals past the 4096-byte frame limit
// and the image has no __chkstk; same pattern as g_fixture_shipped.
static char g_ini_test_buf[2048];

// --------------------------------------------------------------------- INI
static WP_NOINLINE void test_ini(void) {
    #define buf g_ini_test_buf

    WpConfig c;
    WpIniStats st;

    WpConfig def2;
    wp_config_defaults(&def2);

    ini_from(&c, &st, buf, sizeof(buf), "");
    check("ini_empty_gives_defaults",
          c.enabled == 0 && c.skip_intro_movies == 0 && c.intro_window_seconds == 0 &&
          c.config_version == 0);

    // The shipped-INI fixture, assembled rather than typed: the five keys that are
    // not game-side patch keys (the ones the contract block in this file lists),
    // then one line per WP_GAME_PATCH_KEYS row, then Diagnostics in its own
    // section. Written into its own buffer so the text and the buffer it is
    // parsed in-place in are not the same array.
    //
    // The game-side keys are written as 0 here on purpose, and that is the one
    // thing to keep in mind when reading the checks below: this fixture is about
    // the non-game-side keys, whose shipped values all differ from their compiled
    // defaults. It is NOT a copy of what WPatch.ini ships for those table keys -
    // that comparison is tools/ini_contract_check.sh's job, against the table's
    // shipped column - and it is not what pins their parser either; see
    // contract_patch_keys_parser_live.
    g_fixture_shipped[0] = 0;
    buf_append(g_fixture_shipped, sizeof(g_fixture_shipped),
               "[WPatch]\r\n"
               "ConfigVersion=1\r\n"
               "Enabled=1\r\n"
               "SkipIntroMovies=1\r\n"
               "IntroWindowSeconds=90\r\n"
               "SkipMovieNames=None\r\n");
#define WP_FIXTURE_OFF(field, inikey, kind, shipped_value, installer) \
    buf_append(g_fixture_shipped, sizeof(g_fixture_shipped), inikey "=0\r\n");
    WP_GAME_PATCH_KEYS(WP_FIXTURE_OFF)
#undef WP_FIXTURE_OFF
    buf_append(g_fixture_shipped, sizeof(g_fixture_shipped),
               "[Diagnostics]\r\nDiagnostics=0\r\n");

    ini_from(&c, &st, buf, sizeof(buf), g_fixture_shipped);
    check("ini_shipped_values_parse",
          c.config_version == 1 && c.enabled == 1 && c.skip_intro_movies == 1 &&
          c.intro_window_seconds == 90 &&
          c.diagnostics == 0 && c.skip_movie_names[0] == 0
          // every game-side key reads back at the 0 this fixture wrote
#define WP_ASSERT_OFF(field, inikey, kind, shipped_value, installer) && c.field == 0
          WP_GAME_PATCH_KEYS(WP_ASSERT_OFF));
#undef WP_ASSERT_OFF
    // 5 non-table keys in [WPatch] + the table's own length + Diagnostics. The
    // table half is not a literal - it is whatever the table says it is - but the
    // 5 is, and it was 6 until wave-22 removed the SkipSplashScreen line from the
    // fixture above. It is the one hand-written number here that a key removal
    // moves, and the check above is what catches a fixture that was edited
    // without it. 5 + 19 + 1 == 25, which is the shipped INI's live key count.
    check("ini_shipped_key_count", st.keys_parsed == 5 + WP_GAME_PATCH_KEY_COUNT + 1);
    check("ini_shipped_no_duplicates", st.duplicate_keys == 0);
    check("ini_shipped_no_dropped_keys", st.keys_dropped == 0);

    // Every game-side key is off in the compiled defaults, which is what makes "a
    // missing INI installs no game-side patch" true - and a key that ever shipped
    // a default of 1 would quietly break it. Generated from the table, so a key
    // added there without a default of 0 is caught here.
#define WP_ASSERT_DEF_OFF(field, inikey, kind, shipped_value, installer) \
          && def2.field == 0
    check("contract_patch_keys_default_off",
          def2.enabled == 0
          WP_GAME_PATCH_KEYS(WP_ASSERT_DEF_OFF));
#undef WP_ASSERT_DEF_OFF

    // The discriminating contract: parsing the shipped text must move every
    // discriminating key OFF its compiled default.
    WpConfig def;
    wp_config_defaults(&def);
    check("contract_enabled_discriminates", def.enabled != c.enabled);
    check("contract_intro_discriminates", def.skip_intro_movies != c.skip_intro_movies);
    check("contract_window_discriminates", def.intro_window_seconds != c.intro_window_seconds);
    check("contract_version_discriminates", def.config_version != c.config_version);

    // Every game-side key must still be READ from the file, and this is the check
    // that says so. The value each one is switched to is the value that turns its
    // feature on - for the tri-state key, 2, which is also the value that proves
    // the tri-state path is the one being read rather than a bool test that
    // happens to accept it. A parser that ignored the file returns the 0 default
    // and fails here. The fixture and the expectation are both generated from the
    // table, so neither can name a key the code does not have. Uses a fresh config
    // so the discriminating checks above keep `c` as the shipped parse.
    {
        WpConfig live;
        WpIniStats lst;
        g_fixture_all_on[0] = 0;
        buf_append(g_fixture_all_on, sizeof(g_fixture_all_on), "[WPatch]\r\n");
#define WP_FIXTURE_ON(field, inikey, kind, shipped_value, installer) { \
            buf_append(g_fixture_all_on, sizeof(g_fixture_all_on), inikey "="); \
            buf_append(g_fixture_all_on, sizeof(g_fixture_all_on), \
                       WP_PK_ON_VALUE(kind) == 2 ? "2\r\n" : "1\r\n"); \
        }
        WP_GAME_PATCH_KEYS(WP_FIXTURE_ON)
#undef WP_FIXTURE_ON
        ini_from(&live, &lst, buf, sizeof(buf), g_fixture_all_on);
#define WP_ASSERT_ON(field, inikey, kind, shipped_value, installer) \
              && live.field == WP_PK_ON_VALUE(kind)
        check("contract_patch_keys_parser_live",
              1
              WP_GAME_PATCH_KEYS(WP_ASSERT_ON)
              && lst.keys_parsed == WP_GAME_PATCH_KEY_COUNT
              && lst.keys_dropped == 0);
#undef WP_ASSERT_ON
    }

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nEnabled = 1  ; turn it on\n");
    check("ini_inline_comment_stripped_value", c.enabled == 1);
    check("ini_inline_comment_counted", st.inline_comments_stripped == 1);

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nEnabled=yes\n");
    check("ini_malformed_bool_keeps_default", c.enabled == 0 && st.keys_dropped == 1);

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nEnabled=2\n");
    check("ini_bool_out_of_range_keeps_default", c.enabled == 0);

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nIntroWindowSeconds=9999\n");
    check("ini_window_clamped_high", c.intro_window_seconds == 600);

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nIntroWindowSeconds=-5\n");
    check("ini_window_clamped_low", c.intro_window_seconds == 0);

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nEnabled=1\nEnabled=0\n");
    check("ini_duplicate_first_wins", c.enabled == 1 && st.duplicate_keys == 1);

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nNoSuchKey=1\n");
    check("ini_unknown_key_counted", st.keys_dropped == 1 && st.keys_parsed == 0);

    ini_from(&c, &st, buf, sizeof(buf), "Enabled=1\n[WPatch]\n");
    check("ini_key_outside_section_counted", c.enabled == 0 && st.keys_dropped == 1);

    ini_from(&c, &st, buf, sizeof(buf), "[wpatch]\nEnabled=1\n");
    check("ini_section_case_insensitive", c.enabled == 1);

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch\nEnabled=1\n");
    check("ini_unterminated_section_counted", st.keys_dropped >= 1 && c.enabled == 0);

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nSkipMovieNames=a.bik#not-a-comment\n");
    check("ini_value_stops_at_hash", wp_streq_ci(c.skip_movie_names, "a.bik"));

    // "None" is the shipped spelling of "no extra names". The pair below is what
    // keeps it honest: the sentinel must produce an empty list, and a real name
    // must not be swallowed by it.
    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nSkipMovieNames=None\n");
    check("ini_none_means_no_extra_names",
          c.skip_movie_names[0] == 0 && st.keys_parsed == 1);
    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nSkipMovieNames=noNe\n");
    check("ini_none_is_case_insensitive", c.skip_movie_names[0] == 0);
    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nSkipMovieNames=NoneOther.bik\n");
    check("ini_none_prefix_is_not_a_sentinel",
          wp_streq_ci(c.skip_movie_names, "NoneOther.bik"));

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nEnabled\n");
    check("ini_line_without_equals_counted", st.keys_dropped == 1);

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nSkipMovieNames=LogoA.bik, logo_b.bik\n");
    check("ini_name_list_round_trip",
          wp_streq_ci(c.skip_movie_names, "LogoA.bik, logo_b.bik"));

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nEnabled=1\n\n\n; comment\n# comment2\n");
    check("ini_blank_and_comment_lines_skipped",
          c.enabled == 1 && st.comments_skipped == 2 && st.keys_parsed == 1);
}

// The parser must not touch the two fields that belong to the file reader.
//
// This is a regression test with a real failure behind it. The parser used to
// zero the whole stats struct, so a boot that had plainly read a 1695-byte INI
// logged "ini: 0 bytes, 7 keys applied" - a number that contradicts the rest of
// its own line, and the one field a reader would use to notice a missing or
// truncated file. The same reset cleared `truncated`, which is how a dropped tail
// came to be reported as a clean read.
static WP_NOINLINE void test_ini_stats_contract(void) {
    char buf[256];
    WpConfig c;
    WpIniStats st;

    wp_strcpy_z(buf, sizeof(buf), "[WPatch]\nEnabled=1\n");
    wp_config_defaults(&c);
    st.bytes = 4242;
    st.truncated = 1;
    wp_ini_parse(buf, &c, &st);
    check("ini_stats_bytes_survive_parse", st.bytes == 4242);
    check("ini_stats_truncated_survives_parse", st.truncated == 1);
    check("ini_stats_keys_still_counted", st.keys_parsed == 1 && c.enabled == 1);

    // The counters are the parser's own, so they must start from zero rather than
    // accumulate across calls - a caller that reuses a stats struct must not
    // inherit the previous file's counts.
    st.bytes = 10;
    st.truncated = 0;
    st.keys_parsed = 99;
    st.keys_dropped = 99;
    st.comments_skipped = 99;
    st.inline_comments_stripped = 99;
    st.duplicate_keys = 99;
    wp_strcpy_z(buf, sizeof(buf), "[WPatch]\nEnabled=1\n");
    wp_ini_parse(buf, &c, &st);
    check("ini_stats_counters_are_reset",
          st.keys_parsed == 1 && st.keys_dropped == 0 && st.comments_skipped == 0 &&
          st.inline_comments_stripped == 0 && st.duplicate_keys == 0);
}

// Diagnostics is the one key whose compiled default and shipped value are both 0,
// which makes it the one key the discriminating contract cannot test: a parser
// that dropped the whole [Diagnostics] section would still produce diagnostics==0
// on the shipped file and look perfect. So the section is exercised here by
// turning it ON, which is the only direction that can fail.
static WP_NOINLINE void test_diagnostics_section(void) {
    char buf[256];
    WpConfig c;
    WpIniStats st;

    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nEnabled=1\n[Diagnostics]\nDiagnostics=1\n");
    check("diagnostics_section_is_read", c.diagnostics == 1 && c.enabled == 1);
    check("diagnostics_counts_as_a_key", st.keys_parsed == 2 && st.keys_dropped == 0);

    ini_from(&c, &st, buf, sizeof(buf), "[Diagnostics]\nDiagnostics=1\n");
    check("diagnostics_key_needs_its_section", c.diagnostics == 1);

    // The same key name in the primary section is NOT the diagnostics key: the
    // parser routes by section, so putting it in the wrong one must have no
    // effect rather than silently working.
    ini_from(&c, &st, buf, sizeof(buf), "[WPatch]\nDiagnostics=1\n");
    check("diagnostics_in_primary_section_has_no_effect",
          c.diagnostics == 0 && st.keys_dropped == 1);

    ini_from(&c, &st, buf, sizeof(buf), "[Diagnostics]\nDiagnostics=yes\n");
    check("diagnostics_malformed_keeps_default", c.diagnostics == 0 && st.keys_dropped == 1);

    ini_from(&c, &st, buf, sizeof(buf), "[Diagnostics]\nEnabled=1\n");
    check("primary_key_in_diagnostics_section_has_no_effect",
          c.enabled == 0 && st.keys_dropped == 1);
}

// -------------------------------------------------------------- parse_int
static WP_NOINLINE void test_parse_int(void) {
    i32 v = 0;
    check("int_accept_plain", wp_parse_int("42", &v) && v == 42);
    check("int_accept_spaces", wp_parse_int("  42  ", &v) && v == 42);
    check("int_accept_negative", wp_parse_int("-3", &v) && v == -3);
    check("int_accept_zero", wp_parse_int("0", &v) && v == 0);
    check("int_accept_hex", wp_parse_int("0x1f", &v) && v == 31);
    check("int_reject_empty", !wp_parse_int("", &v));
    check("int_reject_spaces_only", !wp_parse_int("   ", &v));
    check("int_reject_trailing_junk", !wp_parse_int("12abc", &v));
    check("int_reject_leading_junk", !wp_parse_int("abc12", &v));
    check("int_reject_double_sign", !wp_parse_int("--1", &v));
    check("int_reject_bare_minus", !wp_parse_int("-", &v));
    check("int_reject_too_many_digits", !wp_parse_int("99999999999", &v));
    check("int_reject_null", !wp_parse_int(WP_NULL, &v));
}

// ---------------------------------------------------------------- strings
static WP_NOINLINE void test_strings(void) {
    check("streq_ci_equal", wp_streq_ci("BinkOpen", "binkopen"));
    check("streq_ci_differs", !wp_streq_ci("BinkOpen", "BinkWait"));
    check("streq_ci_prefix_not_equal", !wp_streq_ci("Bink", "BinkOpen"));

    check("contains_ci_hit", wp_contains_ci("movies/2Klogo.bik", "2klogo"));
    check("contains_ci_miss", !wp_contains_ci("movies/2Klogo.bik", "visualconcepts"));
    // Negative control for the empty-needle case: an empty needle must match
    // nothing, otherwise an empty SkipMovieNames would skip every movie.
    check("contains_ci_empty_needle_matches_nothing", !wp_contains_ci("anything", ""));

    check("name_list_hit_first", wp_name_list_matches("LogoA.bik,LogoB.bik", "x/LogoA.bik"));
    check("name_list_hit_second_case_insensitive",
          wp_name_list_matches("LogoA.bik,LogoB.bik", "X/LOGOb.BIK"));
    check("name_list_ignores_spaces", wp_name_list_matches("  LogoA.bik , LogoB.bik ", "LogoA.bik"));
    check("name_list_miss", !wp_name_list_matches("LogoA.bik,LogoB.bik", "titantron"));
    check("name_list_empty_matches_nothing", !wp_name_list_matches("", "anything"));
    check("name_list_only_commas_matches_nothing", !wp_name_list_matches(",,,", "anything"));
    check("name_list_trailing_comma_ok", wp_name_list_matches("LogoA.bik,", "LogoA.bik"));

    char t[8];
    wp_strcpy_z(t, sizeof(t), "abcdefghij");
    check("strcpy_z_truncates_and_terminates", wp_strlen(t) == 7 && t[7] == 0);

    char v[32];
    wp_strcpy_value(v, sizeof(v), "  hello   ");
    check("strcpy_value_trims_trailing", wp_streq_ci(v, "hello"));
    wp_strcpy_value(v, sizeof(v), "a;b");
    check("strcpy_value_stops_at_semicolon", wp_streq_ci(v, "a"));
}

// wp_strcpy_name is what keeps binary out of a text log, and it was untested.
//
// BinkOpen's first argument is a raw pointer to the Bink file image when bit 26 of
// the flags word is set, and a real boot logged exactly those bytes. If the
// sanitiser ever stopped sanitising, the log would grow embedded newlines and the
// `movie:` lines would stop parsing - which reads as "the plugin did nothing"
// rather than as "the logging is broken".
static WP_NOINLINE void test_name_sanitiser(void) {
    char n[32];

    check("strcpy_name_keeps_printable",
          wp_strcpy_name(n, sizeof(n), "UI/Assets/movies/general/x.bk2") &&
          wp_streq_ci(n, "UI/Assets/movies/general/x.bk2"));

    // The literal bytes a memory-backed open produced in the 2026-09-12 boot: the
    // Bink 2 file magic followed by the version fields, which the log shows escaped
    // as KB2j\xf4\x01\x19\x0a-\x0d.
    const char raw[] = { 'K', 'B', '2', 'j', (char)0xf4, 0x01, 0x19, 0x0a, '-', 0x0d, 0 };
    // Spelled as an initialiser list rather than "KB2j....-." on purpose: a run of
    // dots inside a string literal is easy to miscount, and the first version of
    // this test was wrong by exactly one dot. sizeof() then pins the length too.
    const char expect[] = { 'K', 'B', '2', 'j', '.', '.', '.', '.', '-', '.', 0 };
    check("strcpy_name_dots_non_printable",
          !wp_strcpy_name(n, sizeof(n), raw) && wp_streq_ci(n, expect) &&
          sizeof(expect) == sizeof(raw));
    check("strcpy_name_output_length_is_input_length", wp_strlen(n) == 10);

    // A name that is entirely non-printable must still be reported as not-a-name,
    // not as an empty-but-valid path.
    const char ctl[] = { 0x01, 0x02, 0 };
    check("strcpy_name_all_non_printable_is_not_a_name",
          !wp_strcpy_name(n, sizeof(n), ctl) && wp_streq_ci(n, ".."));

    check("strcpy_name_empty_is_not_a_name", !wp_strcpy_name(n, sizeof(n), ""));
    check("strcpy_name_null_is_not_a_name", !wp_strcpy_name(n, sizeof(n), WP_NULL));

    char tiny[4];
    wp_strcpy_name(tiny, sizeof(tiny), "abcdefgh");
    check("strcpy_name_truncates_and_terminates", wp_strlen(tiny) == 3 && tiny[3] == 0);
}

// ----------------------------------------------------------------- format
static WP_NOINLINE void test_format(void) {
    char b[128];
    wp_format(b, sizeof(b), "s=%s d=%d u=%u x=%x", "hi", -7, 7u, 255u);
    check("fmt_basic", wp_streq_ci(b, "s=hi d=-7 u=7 x=ff"));

    wp_format(b, sizeof(b), "100%%");
    check("fmt_literal_percent", wp_streq_ci(b, "100%"));

    wp_format(b, sizeof(b), "%S", "a\"b");
    check("fmt_quoted_escapes_quote", wp_streq_ci(b, "\"a\\\"b\""));

    wp_format(b, sizeof(b), "%p", (void*)0x1405169f0ull);
    check("fmt_pointer_is_16_hex_digits", wp_streq_ci(b, "0x00000001405169f0"));

    wp_format(b, sizeof(b), "%llu", (u64)123456789012ull);
    check("fmt_u64", wp_streq_ci(b, "123456789012"));

    char small[5];
    usize n = wp_format(small, sizeof(small), "abcdefgh");
    check("fmt_truncation_terminates", n == 8 && small[4] == 0);

    wp_format(b, sizeof(b), "%s", (const char*)WP_NULL);
    check("fmt_null_string_safe", wp_streq_ci(b, "(null)"));

    // Width. These exist because patches.cpp's byte-drift refusal line is built
    // from "%02x" and printed the specifier instead of the bytes, so the one
    // diagnostic that says WHICH bytes moved said nothing at all.
    wp_format(b, sizeof(b), "%02x", 5u);
    check("fmt_width_zero_pads", wp_streq_ci(b, "05"));

    wp_format(b, sizeof(b), "%04x", 0x1a2u);
    check("fmt_width_pads_to_requested", wp_streq_ci(b, "01a2"));

    wp_format(b, sizeof(b), "%02x", 0x1234u);
    check("fmt_width_never_truncates", wp_streq_ci(b, "1234"));

    wp_format(b, sizeof(b), "%04u", 7u);
    check("fmt_width_unsigned", wp_streq_ci(b, "0007"));

    // The refusal line's exact shape, so the fix is pinned to the real use.
    wp_format(b, sizeof(b), "(expected %02x %02x, found %02x %02x)", 0x8u, 0xbu, 0xdu, 0xeu);
    check("fmt_refusal_line_shape", wp_streq_ci(b, "(expected 08 0b, found 0d 0e)"));
}

// ------------------------------------------------------------ movie logic
// wp_movie_stop_reason is internal to hooks.cpp; its `static` was dropped there so
// this suite can pin the suffix it returns on the close line. Both TUs link into
// the same image in the plugin and the testhost build alike (see build.sh source
// lists), so a local extern is the whole contract.
extern const char* wp_movie_stop_reason(const WpMovieSlot* s, u32 dur_ms);

static WP_NOINLINE void test_movie_logic(void) {
    WpMovieCfg cfg;
    cfg.skip_intro_movies = 1;
    cfg.intro_window_seconds = 90;
    cfg.name_list = "";

    // Which films the fast-forward may touch is decided by LENGTH. The frame
    // counts below are the ones actually observed, so these cases are the
    // measurement and not an invented scenario.
    //
    // WHICH FILM IS WHICH. The next two lines used to have these the wrong way
    // round, and the inversion is not cosmetic: it put the threshold check on the
    // wrong side of the only two film lengths that matter. Corrected 2026-09-27.
    //   3373  KB2j....-.             the MENU BACKGROUND (61 s, opened twice
    //                                 in one boot)      -> must be skipped
    //    832  WWE_Signature_open.bk2 the INTRO (opens at t=10375ms, once)
    //                                              -> must be skipped
    //    451  KB2j.UZ                the longest clip that must keep playing
    //    300  titantron/ent_*, arena billboards     -> must play
    //    228  Load_Screen_Log..., loading screen    -> must play
    //  103-272  nine entrance cutscenes              -> must play
    check("movie_intro_length_matches",     wp_movie_matches(&cfg, "WWE_Signature_open.bk2", 832u));
    check("movie_menu_background_matches",  wp_movie_matches(&cfg, "KB2j....-.", 3373u));
    check("movie_arena_billboard_does_not", !wp_movie_matches(&cfg, "Movies/titantron/ent_0578.bk2", 300u));
    check("movie_loading_screen_does_not",  !wp_movie_matches(&cfg, "Load_Screen_Log.bk2", 228u));
    check("movie_entrance_cutscene_does_not", !wp_movie_matches(&cfg, "KB2j...", 272u));

    // The intro, named the way the game names it. This is the check the 2026-09-27
    // 16:56 boot should have failed: WWE_Signature_open.bk2 is the INTRO, it is
    // 832 frames, and a threshold of 2000 sat above it - so the plugin never
    // matched it, never forced an advance, and the intro played in real time
    // (525 frames in 17562ms, 29.9 fps) while the menu background was being
    // rushed. The film the key exists for was the one film the rule excluded.
    check("movie_signature_intro_matches",
          wp_movie_matches(&cfg, "UI/Assets/movies/general/WWE_Signature_open.bk2", 832u));

    // BOTH EDGES OF THE MEASURED BAND, and the edges are films rather than
    // invented numbers, because that is what makes them worth pinning.
    //
    // Measured over all 24 archived boots (the `end=` on every `movie: close`
    // line, which carries the name and the length together), the distinct film
    // lengths observed are:
    //
    //   41 47 48 103 106 151 154 161 162 181 220 228 234 240 241 243 247 249
    //   250 253 255 266 269 270 272 296 299 300 451 832 3373
    //
    // 451 and 832 are the only two values anywhere between 300 and 3373. So the
    // admissible band for the threshold is (451, 832]: at or above 451+1 the
    // intro is skipped, and at or below 451 the user's own longest clip keeps
    // playing. A threshold outside that band cannot separate the two, and 2000
    // was outside it - above 832, so the intro was never skipped.
    //
    // Both edges are asserted as FILMS, not as threshold-minus-one, so the
    // safety argument survives a change to the constant: if a future edit moved
    // the threshold above 832 the intro check goes red, and if it dropped to 451
    // or below the long-clip check does. `movie_just_below_threshold_no` and
    // `movie_exactly_threshold_yes` below pin the constant's own arithmetic on
    // top of that.
    check("movie_long_clip_band_edge_plays", !wp_movie_matches(&cfg, "KB2j.UZ", 451u));
    check("movie_intro_band_edge_skips",      wp_movie_matches(&cfg, "WWE_Signature_open.bk2", 832u));
    check("movie_just_below_threshold_no", !wp_movie_matches(&cfg, "edge", 599u));
    check("movie_exactly_threshold_yes",    wp_movie_matches(&cfg, "edge", 600u));

    // The window no longer selects anything. It used to, and it selected every
    // film the game played in its first N seconds - which is how the entrance
    // cutscenes were skipped and never closed. Pinned here so it cannot come back
    // through a reordering rather than an edit.
    cfg.intro_window_seconds = 90;
    check("movie_long_film_matches_even_outside_any_window",
          wp_movie_matches(&cfg, "KB2j....-.", 3373u));
    cfg.intro_window_seconds = 0;
    check("movie_long_film_matches_with_zero_window",
          wp_movie_matches(&cfg, "KB2j....-.", 3373u));
    // 832 is the INTRO and it matches whatever the window says - the window
    // selects nothing. The film that must keep playing is the 451-frame one.
    check("movie_short_film_does_not_match_with_zero_window",
          !wp_movie_matches(&cfg, "KB2j.UZ", 451u));
    cfg.intro_window_seconds = 90;

    // An explicit name list stays exhaustive: naming a film is saying "this one
    // and no other", so it decides alone and the length rule does not widen it.
    cfg.name_list = "titantron";
    check("movie_list_is_exhaustive", !wp_movie_matches(&cfg, "KB2j....-.", 3373u));
    check("movie_list_hit_still_matches", wp_movie_matches(&cfg, "movies/titantron/x.bk2", 300u));
    // A short film that IS on the list still matches - the list overrides the
    // length downward as well as upward, which is what makes it exhaustive in
    // both directions rather than a union of two rules.
    check("movie_list_overrides_short_length", wp_movie_matches(&cfg, "movies/titantron/x.bk2", 103u));
    cfg.name_list = "";

    // The feature flag is still the master switch, and it gates the HOOKS too -
    // with it off nothing is watched and nothing is skipped, which is what made
    // the observation boot safe.
    cfg.skip_intro_movies = 0;
    check("movie_no_match_when_feature_off", !wp_movie_matches(&cfg, "KB2j....-.", 3373u));
    cfg.skip_intro_movies = 1;

    WpMovieSlot s;
    s.handle = (void*)0x1000;
    s.waits = s.advances = s.skips = 0;
    s.forced = 0;
    s.budget = 3600;
    s.opened_ms = 1000;
    s.in_window = 1;
    s.matched = 1;
    s.closed = 0;
    // The per-tick and frame-stall bounds are read by wp_movie_should_force, so a slot that
    // leaves them uninitialised would be tested against stack garbage. Set explicitly.
    s.skip_tick = 0;
    s.frame_num = 0;
    s.frame_end = 0;
    s.frame_stall = 0;
    s.frame_seen = 0;
    check("force_normal", wp_movie_should_force(&s, 1100u));

    s.forced = 3600;
    check("force_stops_at_budget", !wp_movie_should_force(&s, 1100u));

    s.forced = 0;
    check("force_stops_at_wall_cap", !wp_movie_should_force(&s, 1000u + WP_FORCE_MAX_MS));

    s.matched = 0;
    check("force_skips_unmatched", !wp_movie_should_force(&s, 1100u));

    s.matched = 1;
    s.closed = 1;
    check("force_skips_closed", !wp_movie_should_force(&s, 1100u));

    s.closed = 0;
    s.handle = WP_NULL;
    check("force_skips_null_handle", !wp_movie_should_force(&s, 1100u));

    check("force_skips_null_slot", !wp_movie_should_force(WP_NULL, 1100u));

    // --- the per-tick quota and the frame-stall bound -------------------------
    //
    // Both exist because of one measured failure. Forcing BinkShouldSkip to 1 until a frame
    // budget was spent ran the WHOLE budget inside one pump call, presenting nothing, and the
    // screen held one frame for 12.2 s (2026-09-12 05:15). The pump leaves its catch-up loop
    // only on a zero from BinkShouldSkip, so the quota has to make the hook return zero - see
    // wp_movie_should_release - and the checks below pin that the two functions disagree in
    // exactly the window where that matters. A version where should_release never said yes
    // would pass every other check in this file and still freeze the screen.
    WpMovieSlot q;
    q.handle = (void*)0x1000;
    q.waits = q.advances = q.skips = 0;
    q.forced = 0;
    q.budget = 3600;
    q.opened_ms = 1000;
    q.in_window = 1;
    q.matched = 1;
    q.closed = 0;
    q.skip_tick = 0;
    q.frame_num = 0;
    q.frame_end = 0;
    q.frame_stall = 0;
    q.frame_seen = 0;
    q.frame_live = 0;

    q.skip_tick = WP_SKIP_PER_TICK - 1u;
    check("force_inside_tick_quota", wp_movie_should_force(&q, 1100u));
    check("no_release_inside_tick_quota", !wp_movie_should_release(&q, 1100u));

    q.skip_tick = WP_SKIP_PER_TICK;
    check("force_stops_at_tick_quota", !wp_movie_should_force(&q, 1100u));
    check("release_when_tick_quota_spent", wp_movie_should_release(&q, 1100u));

    // Once the budget is spent, the loop's own exit is correct and the real value is right.
    q.forced = 3600;
    check("no_release_once_budget_spent", !wp_movie_should_release(&q, 1100u));

    // Same at the wall cap: ending the fast-forward is not ours to do there.
    q.forced = 0;
    check("no_release_at_wall_cap",
          !wp_movie_should_release(&q, 1000u + WP_FORCE_MAX_MS));

    WpMovieSlot f;
    f.handle = (void*)0x1000;
    f.waits = f.advances = f.skips = 0;
    f.forced = 0;
    f.budget = 3600;
    f.opened_ms = 1000;
    f.in_window = 1;
    f.matched = 1;
    f.closed = 0;
    f.skip_tick = 0;
    f.frame_num = 0;
    f.frame_end = 0;
    f.frame_stall = 0;
    f.frame_seen = 0;
    f.frame_live = 0;

    wp_movie_note_frame(&f, 10u);
    check("frame_first_read_is_not_a_stall", f.frame_stall == 0 && f.frame_num == 10u);
    check("frame_not_live_after_one_read", !f.frame_live);

    // A field that NEVER moves must not be able to stop the fast-forward: if the offset were
    // wrong, a rule that fired here would silently turn the feature off instead of failing.
    for (u32 i = 0; i < WP_SKIP_STALL_LIMIT + 2u; ++i) wp_movie_note_frame(&f, 10u);
    check("stall_silent_when_never_moved", f.frame_stall == 0);
    check("force_survives_never_moving_field", wp_movie_should_force(&f, 1100u));

    // A field that moves and then stops is the end of the movie, and the only case that ends
    // the fast-forward without spending the budget.
    f.frame_num = 0; f.frame_stall = 0; f.frame_seen = 0; f.frame_live = 0;
    wp_movie_note_frame(&f, 100u);
    wp_movie_note_frame(&f, 101u);
    check("frame_live_once_it_moves", f.frame_live && f.frame_stall == 0);
    for (u32 i = 0; i < WP_SKIP_STALL_LIMIT; ++i) wp_movie_note_frame(&f, 101u);
    check("stall_counts_once_moving_stops", f.frame_stall == WP_SKIP_STALL_LIMIT);
    check("force_stops_at_last_frame", !wp_movie_should_force(&f, 1100u));
    check("release_at_last_frame", wp_movie_should_release(&f, 1100u));

    // Only CONSECUTIVE non-advances mean the end, so one move clears the count.
    wp_movie_note_frame(&f, 102u);
    check("stall_reset_by_a_move", f.frame_stall == 0);

    // And the tick reset is what makes the quota per-tick rather than per-movie.
    f.skip_tick = WP_SKIP_PER_TICK;
    wp_movie_note_tick(&f);
    check("note_tick_clears_quota", f.skip_tick == 0);

    // --- a film is ended by the game, not by this plugin ---------------------
    //
    // The per-tick quota above exists so the fast-forward is paid out in visible
    // steps and resumed, and resuming is the whole design: wp_movie_note_tick
    // re-arms the quota on every BinkWait, so a film costs as many pump ticks as
    // it needs frames and the picture is presented between them.
    //
    // What it costs to get that wrong is a movie the pump stops driving. The pump
    // reads `if (BinkWait(bink) == 1) continue`, so a forced 1 from that hook does
    // not end a film - it removes the film from the pump, and the last composited
    // frame is held for the rest of the session. Two builds did that: the wave-18
    // latch fired on `frame_num > 0`, which the fast-forward's own first advance
    // satisfies, and froze the 3373-frame menu background at frame 66 of 3373 with
    // `waits=301`; the wave-19 latch fired on wp_movie_at_end and froze the 832-frame
    // intro at 831 of 832, one or two frames before the library was going to say so
    // itself. Both are the same mistake wearing a different predicate.
    //
    // So the invariant the checks below pin is not "the latch is narrower now". It
    // is that there is no latch: hook_BinkWait has exactly one forced return left,
    // a zero, and a zero means "the frame is ready". Every other tick - including
    // the two at the end of the film - passes the library's own value through, so
    // the game closes the movie and the close reason it logs is the library's.
    WpMovieSlot film;
    film.handle = (void*)0x1000;
    film.waits = film.advances = film.skips = 0;
    film.forced = WP_SKIP_PER_TICK;   // one full burst is already spent
    film.force_polls = WP_SKIP_PER_TICK;
    film.budget = 3600;
    film.opened_ms = 1000;
    film.in_window = 1;
    film.matched = 1;
    film.closed = 0;
    film.skip_tick = 0;
    film.frame_end = 3373;
    film.frame_stall = 0;
    film.frame_seen = 1;
    film.frame_live = 1;
    film.frame_num = WP_SKIP_PER_TICK + 2u;   // 66: the first burst's own advances

    // The tick AFTER the first burst. wp_movie_note_tick re-arms the quota on
    // every BinkWait, so the movie is willing to force again. This is the property
    // the latch used to destroy: with `frame_num > 0` in the predicate, tick 2 of
    // every matched movie returned a permanent 1 and this assertion could not hold.
    wp_movie_note_tick(&film);
    check("force_resumes_on_the_tick_after_a_burst", wp_movie_should_force(&film, 1100u));
    // And it is the property that makes the film fast at all, so it is pinned twice
    // with different numbers behind it: 1.96% in on the menu background, and
    // 99.9% in on the intro. A predicate that stopped forcing early would satisfy
    // the first and fail the second.
    check("movie_forcing_continues_across_bursts", wp_movie_should_force(&film, 1100u));
    film.frame_num = 800u;
    check("movie_still_forced_one_frame_short_of_its_end", wp_movie_should_force(&film, 1100u));
    film.frame_num = WP_SKIP_PER_TICK + 2u;

    // The zero-frame rule, restated against the predicate that survived. A movie
    // that has decoded NOTHING is the NULL-handle/never-closed shape the design
    // exists to avoid, and it must never be read as over - not even by a two-frame
    // film, which is the case the latch's own `frame_num > 0` half existed to
    // exclude. frame_end <= WP_SKIP_END_MARGIN is the "end unknown" fallback in
    // wp_movie_at_end, so 0 + 2 >= 2 must not be taken as the film's end.
    film.frame_num = 0;
    film.frame_end = 2;
    check("zero_frame_movie_is_never_at_its_own_end", !wp_movie_at_end(&film));
    film.frame_num = 66;
    film.frame_end = 3373;

    // --- the end of a fast-forwarded film, at the boundary ------------------
    //
    // END_MARGIN is 2, so a film of `end` frames is at its end from frame end-2
    // onward and the last frame the plugin ever forces is end-3. Both edges are
    // pinned, on the two films the user actually sees, because END_MARGIN=2 is
    // exactly the window the removed latch used to fire inside: a predicate gated
    // on "at its own end" declared a film over at end-1 and end-2, and the
    // 2026-09-27 18:35 boot closed WWE_Signature_open.bk2 at frame 831 of 832 for
    // that reason. A future re-introduction has to be caught HERE, at the boundary
    // it would live in, not a hundred frames away where it looks like a slow film.
    //
    // The intro, 832 frames: forced to 829, still two frames short of the end.
    film.forced = 817;          // the 18:35 boot's count, on a clean slot
    film.frame_end = 832;
    film.frame_num = 829;
    check("intro_still_forcing_two_frames_before_its_end", wp_movie_should_force(&film, 1100u));
    film.frame_num = 830;       // end-2
    check("intro_at_its_own_end_from_end_minus_two", wp_movie_at_end(&film));
    check("intro_stops_forcing_at_end_minus_two", !wp_movie_should_force(&film, 1100u));
    film.frame_num = 831;       // end-1
    check("intro_at_its_own_end_at_end_minus_one", wp_movie_at_end(&film));
    check("intro_stops_forcing_at_end_minus_one", !wp_movie_should_force(&film, 1100u));
    // At the end the real BinkShouldSkip is already 0, so the hook must force
    // nothing AND release nothing: forcing a 0 there is indistinguishable from the
    // real value and forcing a 1 is the bug that made the 05:15 boot of 09-12 rush
    // a finished film for twelve seconds. Releasing is the same mistake from the
    // other side - the loop is leaving on the library's own signal and must be
    // allowed to.
    check("intro_does_not_release_at_its_own_end", !wp_movie_should_release(&film, 1100u));

    // The menu background, 3373 frames, which is the 18:35 boot's other close:
    // forced=3319, frame 3372 of 3373, and the slot still open at exit.
    film.forced = 3319;
    film.frame_end = 3373;
    film.frame_num = 3370;
    check("menu_background_still_forcing_two_frames_before_its_end",
          wp_movie_should_force(&film, 1100u));
    film.frame_num = 3372;      // end-1
    check("menu_background_at_its_own_end_at_end_minus_one", wp_movie_at_end(&film));
    check("menu_background_stops_forcing_at_end_minus_one",
          !wp_movie_should_force(&film, 1100u));
    check("menu_background_does_not_release_at_its_own_end",
          !wp_movie_should_release(&film, 1100u));

    // And what those two films REPORT when the game closes them, which is the
    // output the whole defect was invisible in. The 09-12 07:50 reference and the
    // 18:35 build agree on the numbers and disagree on the reason: 817 forced
    // advances, frame 831 of 832, `at-last-frame` against `total-skipped`. With
    // the latch gone there is no code path that can produce the second answer, and
    // these two are the shapes it was producing.
    check("intro_close_is_the_libraries_own_end",
          wp_streq_ci(wp_movie_stop_reason(&film, 1000u), " at-last-frame"));
    film.forced = 817;
    film.frame_end = 832;
    film.frame_num = 831;
    check("intro_close_at_end_minus_one_is_at_last_frame",
          wp_streq_ci(wp_movie_stop_reason(&film, 1000u), " at-last-frame"));
    film.forced = 1;
    check("intro_close_reports_at_last_frame_on_one_forced_advance",
          wp_streq_ci(wp_movie_stop_reason(&film, 1000u), " at-last-frame"));

    // The precedence that keeps the label honest. wp_movie_at_end is consulted
    // BEFORE the budget, so a film that reaches its end with its budget unspent -
    // the ordinary good outcome, and the reference boot's - is not reported as
    // budget-exhausted. It is also consulted before the wall cap, which bounds
    // forcing and not the film: a film that ran out its frames and then sat on its
    // last one for a while is still a film that ended on its own terms.
    film.forced = film.budget;
    check("end_outranks_the_budget_on_a_film_that_reached_it",
          wp_streq_ci(wp_movie_stop_reason(&film, 1000u), " at-last-frame"));
    check("end_outranks_the_wall_cap_on_a_film_that_reached_it",
          wp_streq_ci(wp_movie_stop_reason(&film, WP_FORCE_MAX_MS), " at-last-frame"));

    // --- the end of the movie, by the library's own rule ----------------------
    //
    // bink2w64.dll's BinkShouldSkip returns 0 by itself once `[bink+0xc] + 2 >= [bink+8]`
    // (0x38d3-0x38dc), so the catch-up loop leaves on the library's own signal at the end of
    // the film. The old hook overrode that zero with a forced 1 until the frame budget was
    // spent, which is where the wasted decodes and the 12-second frozen picture came from.
    // These checks pin that the hook now stops forcing exactly where the library stops
    // skipping, and - just as important - that it does not start overriding in the other
    // direction: at the end the real value is already correct, so should_release must be
    // FALSE and the real value must be what reaches the game.
    check("end_margin_matches_the_library", WP_SKIP_END_MARGIN == 2u);

    f.frame_stall = 0;
    f.frame_seen = 1;
    f.frame_end = 1000u;
    f.frame_num = 997u;
    check("end_test_boundary_is_not_the_end", !wp_movie_at_end(&f));
    f.frame_num = 998u;
    check("end_test_fires_at_the_librarys_margin", wp_movie_at_end(&f));
    check("force_stops_at_movie_end", !wp_movie_should_force(&f, 1100u));
    // The correction, stated as a check: the hook must NOT force anything at the end. Forcing a
    // 0 here would be indistinguishable from the real value, but forcing is the habit that
    // produced the bug, so the decision is pinned rather than left to look harmless.
    check("no_release_at_movie_end", !wp_movie_should_release(&f, 1100u));

    // An unknown end frame must fall back to the budget, not read as "the movie is over". A
    // wrong offset would otherwise turn the feature off silently instead of leaving `end=0`
    // visible in the log beside a full budget.
    f.frame_end = 0u;
    f.frame_num = 9999u;
    check("end_test_silent_when_end_unknown", !wp_movie_at_end(&f));
    check("force_survives_unknown_end", wp_movie_should_force(&f, 1100u));

    // And it needs a real reading: before the first advance there is no frame number to
    // compare, and a default of 0 must not be read as "past the end" of a short movie.
    f.frame_end = 3u;
    f.frame_seen = 0;
    check("end_test_needs_a_read", !wp_movie_at_end(&f));
    f.frame_seen = 1;
    check("end_test_reads_a_short_movie_as_ended", wp_movie_at_end(&f));

    check("budget_in_window", wp_movie_budget(1, 90) == 3600u);
    check("budget_out_of_window", wp_movie_budget(0, 90) == 6000u);
    // These two checks replace a pair that asserted a MARGIN OVER A REQUIREMENT, and the
    // requirement was not real. They read `wp_movie_budget(1,90) >= 3601*4` and
    // `WP_FORCE_MAX_MS >= 5953*4`, i.e. "the budget must clear the 3601 advances a startup
    // movie was measured to need". 3601 was not the movie's requirement: with
    // forced == budget guaranteed by the pump's loop structure (see wp_movie_budget) and
    // exactly one extra advance from the loop's exit path, `advances` is `budget + 1` by
    // construction - 3601 against a 3600 budget, 20001 against a 20000 budget. So the
    // checks were asserting a margin over our own bound read back to us, and they are what
    // let a 5.5x budget raise look like a fix rather than a 13-second regression.
    //
    // What replaces them pins the value and then asserts the one property that matters:
    // the FRAME budget must stay the binding bound rather than the wall clock. Measured
    // worst case is 1.65 ms per forced advance (3600 advances in 5953 ms), so spending a
    // 3600-advance budget costs about 5.9 s against a 30 s cap. Asserted as a ratio, so a
    // future raise cannot quietly hand the decision to the clock - a 20000 budget fails
    // this check, which is exactly the regression it exists to catch.
    check("wall_cap_clears_the_budget_cost",
          WP_FORCE_MAX_MS >= 3u * ((wp_movie_budget(1, 90) * 165u) / 100u));

    // Wrap-safe: opened just before the 32-bit tick counter wraps.
    WpMovieSlot w;
    w.handle = (void*)0x1000;
    w.waits = w.advances = w.skips = 0;
    w.forced = 0;
    w.budget = 3600;
    w.opened_ms = 0xFFFFFFF0u;
    w.in_window = 1;
    w.matched = 1;
    w.closed = 0;
    w.skip_tick = 0;
    w.frame_num = 0;
    w.frame_end = 0;
    w.frame_stall = 0;
    w.frame_seen = 0;
    w.frame_live = 0;
    check("force_wrap_safe_inside_cap", wp_movie_should_force(&w, 0x00000010u));
    check("force_wrap_safe_past_cap",
          !wp_movie_should_force(&w, (u32)(0xFFFFFFF0u + WP_FORCE_MAX_MS)));

    // --- the close-line stop reason (W1c) ------------------------------------
    //
    // The wall cap leaves no slot field - wp_movie_should_force tests the wall
    // clock directly - so dur at close is the observable, and the reason has to
    // separate a close past the cap from a close mid-force under budget and not
    // at the end, which is the black-hold tail shape the B5 probe explains
    // (audit P2-1: the old catch-all hid it behind the cap's name).
    // The fixture for the whole stop-reason block, and the one FIX 4 is about.
    //
    // It used to be `WpMovieSlot r;` with twelve fields assigned, and every check
    // from here to the end of this function read s->total_skipped out of it - which
    // wp_movie_stop_reason consulted FIRST, before anything else. Those checks
    // passed only because that stack slot happened to be zero. A stale non-zero
    // byte in a RECYCLED slot is exactly what a live boot logged as a false
    // `total-skipped`, so a suite that passes on luck here is a suite that cannot
    // see the defect it is written for.
    //
    // The stack under this declaration is dirtied first, so an uninitialised
    // `WpMovieSlot r;` reads non-zero here and movie_stop_reason_every_output_
    // pinned goes red. That is deliberate: it makes "the fixture is value-
    // initialised" a measured property with a failing side, instead of a habit
    // that happens to hold on this toolchain today. The fix is the initialiser.
    //
    // The initialiser is the fix and the read below is what proves it took: with
    // `WpMovieSlot r;` - the original declaration - the dirtied stack makes this
    // read non-zero and the check fails, and with `= {}` the whole struct is zero
    // before any of the twelve assignments below. Nothing else in this function
    // depends on the eighteen unnamed fields being zero, which is exactly why the
    // original version passed for as long as it did. The field that made the read
    // matter is gone in wave 20; the check stays, because the next field a writer
    // consults before anything else will be as easy to add and as hard to notice.
    // THE CHECK THAT FAILS IF THE PLUGIN EVER DECLARES A FILM OVER AGAIN.
    //
    // movie_ends_on_its_own_not_declared_finished drives a matched, forced movie to
    // the two frames the removed latch lived in - end-2 and end-1 - and requires the
    // close reason to be the library's, `at-last-frame`, and NOT the plugin's,
    // `total-skipped`.
    //
    // WHY THE FIXTURE IS DELIBERATELY FULL OF NON-ZEROS. Every field the stop-reason
    // writer reads is assigned below - forced, frame_end, frame_num, frame_stall,
    // budget, and frame_seen through the frame notes - so the reason is fully
    // determined by this movie. Everything else in the slot keeps the 0xA5 that
    // dirty_slot_fill wrote, which is a value no reset produces and no field means
    // anything by.
    //
    // That is the point of the check, and it is the part a value-initialised fixture
    // cannot say. Until wave 20 one of those unset fields was `total_skipped`, the
    // writer consulted it before anything else, and 0xA5A5A5A5 is non-zero - so a
    // writer that still consults it answers `total-skipped` and this check goes red
    // at the boundary where the last latch fired. With the field gone nothing in the
    // slot reaches the decision, and the reason is `at-last-frame` because the
    // library's end test says so and for no other reason.
    //
    // So the claim is not "the reason is at-last-frame", which the boundary pins
    // above already establish on a clean fixture. It is "the reason is at-last-frame
    // AND nothing else in the slot can override it" - the invariant that a second
    // latch could not be added without this going red, at the two frames where the
    // last one fired, before it reaches a boot.
    //
    // frame_end is 1000 and the two frames under test are 998 (end-2) and 999 (end-1).
    // END_MARGIN is 2, so both are at the end by the library's own rule and both sit
    // inside the window the wave-19 latch occupied. `forced` is 817 against a 3600
    // budget, so no bound can be selected instead, and `dur` is inside the wall cap,
    // so the cap cannot be either: the close has to be attributed to the film.
    dirty_slot_fill(&g_dirty_slot, 0xA5);
    WpMovieSlot* film_end = &g_dirty_slot;
    film_end->handle = (void*)0x1000;
    film_end->waits = film_end->advances = film_end->skips = 0;
    film_end->forced = 817;
    film_end->budget = 3600;
    film_end->opened_ms = 1000;
    film_end->in_window = 1;
    film_end->matched = 1;
    film_end->closed = 0;
    film_end->skip_tick = 0;
    film_end->frame_end = 1000;
    film_end->frame_stall = 0;
    wp_movie_note_frame(film_end, 998u);

    i32 ends_on_its_own =
        // end-2: the first frame at which wp_movie_at_end is true.
        wp_movie_at_end(film_end) &&
        wp_streq_ci(wp_movie_stop_reason(film_end, 1000u), " at-last-frame") &&
        !wp_streq_ci(wp_movie_stop_reason(film_end, 1000u), " total-skipped");
    // end-1: still the end, still the library's, and the hook forces nothing and
    // releases nothing - together, the two conditions that mean the real
    // BinkShouldSkip and the real BinkWait both reach the game here.
    wp_movie_note_frame(film_end, 999u);
    ends_on_its_own = ends_on_its_own &&
        wp_movie_at_end(film_end) &&
        !wp_movie_should_force(film_end, 1100u) &&
        !wp_movie_should_release(film_end, 1100u) &&
        wp_streq_ci(wp_movie_stop_reason(film_end, 1000u), " at-last-frame") &&
        !wp_streq_ci(wp_movie_stop_reason(film_end, 1000u), " total-skipped");
    check("movie_ends_on_its_own_not_declared_finished", ends_on_its_own);

    // That the dirt actually landed, asserted rather than assumed. Every field the
    // check assigned has been overwritten, so the bytes still holding the pattern
    // ARE the bytes the writer could have consulted and the check never named. Zero
    // of them means the fixture was not dirty and the check above proved nothing -
    // and "passes for the wrong reason" is the one outcome this check exists to
    // rule out. Read together with the check above: a red here invalidates a green
    // there.
    {
        const u8 pattern = 0xA5;
        usize still_dirty = 0;
        for (usize i = 0; i < sizeof(g_dirty_slot); ++i) {
            if (((u8*)&g_dirty_slot)[i] == pattern) still_dirty++;
        }
        check("end_margin_fixture_is_dirty_in_the_fields_under_test", still_dirty > 0);
    }

    poison_the_next_slot();
    WpMovieSlot r = {};
    i32 fixture_all_zero = 1;
    for (usize i = 0; i < sizeof(r); ++i) if (((u8*)&r)[i] != 0) fixture_all_zero = 0;

    r.handle = (void*)0x1000;
    r.waits = r.advances = r.skips = 0;
    r.forced = 1;
    r.budget = 3600;
    r.opened_ms = 1000;
    r.in_window = 1;
    r.matched = 1;
    r.closed = 0;
    r.skip_tick = 0;
    r.frame_num = 0;
    r.frame_end = 1000;
    r.frame_stall = 0;
    r.frame_seen = 1;
    r.frame_live = 0;
    check("stop_reason_mid_force_under_budget",
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " still-under-budget"));
    check("stop_reason_wall_cap_only_past_the_cap",
          wp_streq_ci(wp_movie_stop_reason(&r, WP_FORCE_MAX_MS), " wall-capped"));

    // --- the other three outputs, and the precedence between them -----------
    //
    // The close line is not decoration: it is the signal wave-18's V1 gate reads
    // (criterion iii accepts a stop reason from exactly these four, and an empty
    // one on a forced movie is the anomaly). Two of the five outputs were pinned
    // above; the rest were not, so a boot's most common close - a movie that was
    // never forced at all - had no test, and neither had the ordering.
    //
    // The ordering is the part that would misreport a healthy boot. The 0750
    // boot ended at frame 831 of 832 with 817 forced against a 3600 budget, so
    // a film that finishes while the budget is still unspent is the ORDINARY
    // good outcome; if the budget test were ever consulted first, that close
    // would be labelled budget-exhausted and would read as the plugin's bound
    // firing when the library had simply ended the film. Each check below sets
    // the competing conditions deliberately true at the same time.

    // Never forced: no reason at all, however long the movie ran. The wall cap
    // bounds FORCING, so an untouched movie that happens to outlive it must not
    // be reported as wall-capped - that would invent a plugin bound where the
    // plugin forced nothing.
    r.forced = 0;
    check("stop_reason_empty_when_never_forced",
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), ""));
    check("stop_reason_empty_when_never_forced_past_the_cap",
          wp_streq_ci(wp_movie_stop_reason(&r, WP_FORCE_MAX_MS), ""));

    // The library's own end test: frame_num + WP_SKIP_END_MARGIN >= frame_end.
    r.forced = 1;
    r.frame_num = 998u;   // 998 + 2 == frame_end (1000)
    check("stop_reason_at_the_movies_own_end",
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " at-last-frame"));
    r.frame_num = 997u;   // one frame short of the margin: still not the end
    check("stop_reason_one_frame_short_is_not_the_end",
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " still-under-budget"));

    // The second at-last-frame trigger: the counter stopped moving short of the
    // end. Same label, different cause, and both are "the film is over".
    r.frame_num = 0u;
    r.frame_stall = WP_SKIP_STALL_LIMIT;
    check("stop_reason_stalled_short_of_the_end_is_the_end_too",
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " at-last-frame"));
    r.frame_stall = WP_SKIP_STALL_LIMIT - 1u;
    check("stop_reason_one_stall_short_is_not_the_end",
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " still-under-budget"));
    r.frame_stall = 0u;

    // Budget spent, film not over, short of the cap: the plugin's own bound.
    r.forced = r.budget;
    check("stop_reason_budget_spent_without_the_end",
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " budget-exhausted"));

    // Precedence, both directions. At the end AND at the budget: the end wins,
    // because the film finished on its own terms.
    r.frame_num = 998u;
    check("stop_reason_the_end_outranks_the_budget",
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " at-last-frame"));
    r.frame_num = 0u;

    // Past the wall cap AND at the budget: the budget wins, being the tighter
    // and more specific of the two plugin bounds.
    check("stop_reason_the_budget_outranks_the_wall_cap",
          wp_streq_ci(wp_movie_stop_reason(&r, WP_FORCE_MAX_MS), " budget-exhausted"));

    // Past the wall cap with the budget intact and the film unfinished: the cap.
    r.forced = r.budget - 1u;
    check("stop_reason_wall_cap_while_film_unfinished",
          wp_streq_ci(wp_movie_stop_reason(&r, WP_FORCE_MAX_MS), " wall-capped"));

    // --- the label the plugin can no longer produce -------------------------
    //
    // `total-skipped` was the writer's first line for two waves, above the
    // `forced == 0` early-out, because a movie the plugin declared finished before
    // any ShouldSkip return was forced has forced == 0 by definition. It named the
    // plugin telling the GAME a film was over - the 16:56 boot's six closes, four
    // of them `forced=0` movies it had never touched.
    //
    // The latch that set it is gone, so the writer has no path to that answer, and
    // this is the check that says so from the reader's side: whatever the slot
    // holds, the reason for a film at its own end is the library's. It is the
    // negative form of the boundary pins above, and it is kept as its own check
    // because "no output is named X" is a different claim from "output Y is
    // produced", and only the first one catches a reason being reintroduced for a
    // case nothing in the suite happens to construct.
    r.frame_num = 998u;         // at its own end: 998 + 2 == frame_end (1000)
    r.forced = 1;
    check("stop_reason_at_the_end_is_never_a_plugin_declared_finish",
          !wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " total-skipped") &&
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " at-last-frame"));
    r.frame_num = 0u;
    r.forced = 1;
    check("stop_reason_under_budget_is_never_a_plugin_declared_finish",
          !wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " total-skipped") &&
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " still-under-budget"));
    r.forced = 0;
    check("stop_reason_never_forced_is_never_a_plugin_declared_finish",
          !wp_streq_ci(wp_movie_stop_reason(&r, 1000u), " total-skipped") &&
          wp_streq_ci(wp_movie_stop_reason(&r, 1000u), ""));

    // Every output the writer can emit, in one check, so a reason added later
    // without a case here is a visible gap rather than an untested string. The
    // list is the writer's own five named returns plus the empty one, walked with
    // the fields that select each.
    {
        i32 all = 1;
        WpMovieSlot z = {};
        z.handle = (void*)0x1000;
        z.budget = 3600;
        z.opened_ms = 1000;
        z.matched = 1;
        z.frame_end = 1000;
        z.frame_seen = 1;
        // 1: never forced
        z.forced = 0;
        all = all && wp_streq_ci(wp_movie_stop_reason(&z, 1000u), "");
        // 2: the library's own end
        z.forced = 1;
        z.frame_num = 998u;
        all = all && wp_streq_ci(wp_movie_stop_reason(&z, 1000u), " at-last-frame");
        // 3: the stall backstop, the other at-last-frame trigger
        z.frame_num = 0u;
        z.frame_stall = WP_SKIP_STALL_LIMIT;
        all = all && wp_streq_ci(wp_movie_stop_reason(&z, 1000u), " at-last-frame");
        // 4: the plugin's own frame bound
        z.frame_stall = 0u;
        z.forced = z.budget;
        all = all && wp_streq_ci(wp_movie_stop_reason(&z, 1000u), " budget-exhausted");
        // 5: the wall clock
        z.forced = z.budget - 1u;
        all = all && wp_streq_ci(wp_movie_stop_reason(&z, WP_FORCE_MAX_MS), " wall-capped");
        // 6: closed mid-force, under budget, not at the end
        all = all && wp_streq_ci(wp_movie_stop_reason(&z, 1000u), " still-under-budget");
        // 7: no slot at all
        all = all && wp_streq_ci(wp_movie_stop_reason(WP_NULL, 1000u), "");
        // FIX 4, both halves, in the one gate-named check: the fixture reads as
        // all-zero before anything was assigned to it, and every reason the
        // writer can emit is produced. The first half is what the uninitialised
        // declaration fails; the second is what was never asserted at all.
        check("movie_stop_reason_every_output_pinned",
              fixture_all_zero != 0 && all != 0);
    }
}

// The burst timer is the instrument GATES.md R10 asks for: it separates the time spent
// INSIDE the game's catch-up loop from the time spent waiting for the game to come back.
// It changes no decision, so nothing else in the suite would notice it drifting - which is
// exactly why it is driven here, with a fabricated clock, instead of being left to a boot.
// Every number below is a difference of two GetTickCount values the caller supplies, so
// the test needs no clock of its own.
static WP_NOINLINE void test_burst_timer(void) {
    WpMovieSlot s;
    WpBurst b = { 0, 0, 0, 0, 0, 0, 0, 0 };

    s.opened_ms = 1000;
    s.burst_open = s.burst_frames = 0;
    s.burst_start_ms = s.burst_polls = s.burst_last_end = 0;
    s.burst_index = s.burst_logged = s.waits_since_burst = 0;

    // A call that declines to force with no run open is not the end of anything. Without
    // this, the first BinkShouldSkip of every entry - the one at 0x1c912c9, which presents
    // rather than loops - would log a zero-frame burst and inflate the count.
    check("burst_no_line_without_open_run",
          !wp_movie_burst_note(&s, 1100u, 0, &b) && s.burst_index == 0);

    // The first run: three forced advances over 100 ms, opening 1000 ms after the movie did.
    // `since` is measured from the movie's open here because there is no earlier run to
    // measure from, which is what makes the first line say how long the open sat untouched.
    check("burst_open_returns_false", !wp_movie_burst_note(&s, 2000u, 1, &b));
    check("burst_counts_forced_advances",
          !wp_movie_burst_note(&s, 2040u, 1, &b) && !wp_movie_burst_note(&s, 2080u, 1, &b));
    check("burst_close_reports_the_run",
          wp_movie_burst_note(&s, 2100u, 0, &b) && b.index == 1u && b.frames == 3u &&
          b.dur_ms == 100u && b.since_ms == 1000u && b.polls == 0u && b.end_ms == 2100u &&
          b.log == 1 && b.first_suppressed == 0);

    // Two pump ticks in the gap, then a second run. `since` is measured from the first run's
    // END rather than its start, so `dur + since` covers the movie without overlap, and
    // `polls` is the number of times the game came back and the fast-forward did not run.
    wp_movie_note_poll(&s);
    wp_movie_note_poll(&s);
    check("burst_second_run_opens", !wp_movie_burst_note(&s, 3000u, 1, &b));
    // A poll arriving while a run is open belongs to the NEXT gap, not to this one: the
    // catch-up loop never calls BinkWait, so this can only be a re-entry, and counting it in
    // the run's own `polls` would report the same tick twice.
    wp_movie_note_poll(&s);
    check("burst_second_run_measures_from_the_first_runs_end",
          wp_movie_burst_note(&s, 3050u, 0, &b) && b.index == 2u && b.frames == 1u &&
          b.dur_ms == 50u && b.since_ms == 900u && b.polls == 2u);
    check("burst_poll_during_a_run_lands_in_the_next_gap",
          !wp_movie_burst_note(&s, 4000u, 1, &b) &&
          wp_movie_burst_note(&s, 4050u, 0, &b) && b.index == 3u && b.polls == 1u);

    // The cap, announced once and only once. A log that silently carried fewer runs than
    // the session ran is the defect class this project keeps paying for, and the fix that
    // keeps being applied to it is to say so in the log rather than to trust a reader to
    // count. Suppression is counted, not forgotten: burst_index keeps moving.
    s.burst_logged = WP_BURST_LOG_MAX;
    check("burst_cap_suppresses_the_line",
          !wp_movie_burst_note(&s, 5000u, 1, &b) &&
          wp_movie_burst_note(&s, 5100u, 0, &b) && b.log == 0 && b.first_suppressed == 1);
    check("burst_cap_announces_once",
          !wp_movie_burst_note(&s, 6000u, 1, &b) &&
          wp_movie_burst_note(&s, 6100u, 0, &b) && b.log == 0 && b.first_suppressed == 0 &&
          b.index == 5u);
}

// The session totals exist only because a slot is reused, so the property worth
// testing is that reuse does not erase them. The 2026-09-12 boot is the case: two
// movies each forced 3600 advances, the second reused the first movie's slot, and
// the summary line reported one movie and 3601 advances.
static WP_NOINLINE void test_session_totals(void) {
    // Static, not automatic: wp_movies_configure keeps a pointer to the name-list
    // buffer, so a stack local would leave a dangling pointer for whatever runs
    // next.
    static WpConfig c;
    wp_config_defaults(&c);
    c.skip_intro_movies = 1;
    c.intro_window_seconds = 90;
    wp_movies_configure(&c, 0u);

    WpMovieTotals t;
    wp_movies_session_totals(&t);
    check("totals_start_at_zero",
          t.opens == 0 && t.matched == 0 && t.advances == 0 && t.forced == 0);

    // The same handle for both movies, which is what the game actually did. The end frame is
    // passed in as the hook would pass it; these are fabricated handles, so nothing here may
    // dereference one.
    void* h = (void*)0x4ad005000;
    // 3400 and 2600 are intro-length. The previous 1200 and 900 matched only
    // because they fell inside the startup window, and a short film that does
    // NOT match is the whole point of the length rule.
    WpMovieSlot* a = wp_movie_begin(h, "UI/Assets/movies/a.bk2", 1000u, 3400u);
    check("totals_first_open_tracked", a != WP_NULL && a->matched == 1);
    check("totals_end_frame_kept", a != WP_NULL && a->frame_end == 3400u);
    wp_movie_note_advance(a);
    wp_movie_note_advance(a);
    wp_movie_note_forced(a);
    wp_movie_end(h);

    WpMovieSlot* b2 = wp_movie_begin(h, "UI/Assets/movies/b.bk2", 2000u, 2600u);
    check("totals_second_open_tracked", b2 != WP_NULL && b2->matched == 1);
    check("totals_slot_was_reused", a == b2);
    wp_movie_note_advance(b2);
    wp_movie_note_forced(b2);

    wp_movies_session_totals(&t);
    check("totals_opens_survive_reuse", t.opens == 2);
    check("totals_matched_survive_reuse", t.matched == 2);
    check("totals_advances_survive_reuse", t.advances == 3);
    check("totals_forced_survive_reuse", t.forced == 2);
    // And the slot itself shows only the live movie - which is the distinction the
    // two log lines exist to make, and the reason summing the table was wrong.
    check("totals_slot_shows_only_the_live_movie", b2->advances == 1 && b2->forced == 1);

    // A SHORT film with no name list is not matched, so it counts as an open but
    // not as fast-forwarded. The reason used to be "outside the startup window";
    // it is now length, and the distinction matters because a window that matched
    // everything early is what skipped the entrance cutscenes.
    wp_movie_begin((void*)0x5ad005000, "titantron.bik", 999999u, 500u);
    wp_movies_session_totals(&t);
    check("totals_unmatched_open_counted_but_not_matched", t.opens == 3 && t.matched == 2);

    // --- a recycled slot must not carry the previous movie's counters ---------
    //
    // `totals_slot_shows_only_the_live_movie` above asserts that for the four
    // counters wp_movie_begin resets by name. One it did NOT reset is
    // `force_polls`, and it is printed on the close line - so a slot reused from a
    // movie that forced 64 advances reports `polls=128` for a movie that forced
    // nothing. The other was `total_skipped`, which had the same defect and is
    // gone with the latch that set it; a slot reused from a latched movie reported
    // `total-skipped` for a movie the plugin never touched. The 2026-09-27 16:56
    // boot has four such closes, all with `forced=0 polls=128` and a
    // `total-skipped` suffix: a log that describes a plugin skipping films it did
    // not skip.
    //
    // `polls=128` is not a cap and never was. Nothing bounds `force_polls`; the
    // 00:39 and 04:41 boots reach 192 on the same two-movie slot. It is a running
    // sum across every movie that ever occupied the slot, and that is exactly why
    // it has to be a function of THIS movie.
    //
    // The invariant: every field a close line or a slot line prints is a function
    // of the movie currently in the slot. This is asserted on the field the old
    // per-field list missed, after deliberately dirtying it the way a previous
    // movie would have - and the dirtying is done byte-wise over the whole slot
    // rather than by naming fields, so it keeps testing what it is meant to test if
    // a field is added to WpMovieSlot tomorrow.
    WpMovieSlot* first = wp_movie_slot_for((void*)0x4ad005000, WP_FALSE);
    check("reuse_probe_found_the_slot", first != WP_NULL);
    if (first) {
        // What two 64-frame bursts and a close leave behind: every byte set, which
        // is strictly more than naming the two fields that were actually missed.
        for (usize i = 0; i < sizeof(*first); ++i) ((u8*)first)[i] = (u8)0x5A;
        wp_movie_end((void*)0x4ad005000);
        WpMovieSlot* second = wp_movie_begin((void*)0x4ad005000,
                                             "UI/Assets/movies/reused.bk2", 4000u, 2600u);
        check("reuse_probe_reused_the_same_slot", second == first);
        check("movie_slot_reuse_does_not_carry_state",
              second != WP_NULL && second->force_polls == 0);
        // And the close line's own reason must be a function of this movie too. A
        // slot whose every byte was 0x5A before wp_movie_begin must not describe
        // itself as a film the plugin declared over, or as anything else its own
        // fields do not say.
        check("movie_slot_reuse_does_not_carry_the_stop_reason",
              second != WP_NULL &&
              wp_streq_ci(wp_movie_stop_reason(second, 10u), ""));
    }
}

// ---------------------------------------------------------- exception barrier
//
// READ THIS BEFORE TOUCHING A __try ANYWHERE IN THIS PROJECT.
//
// clang only emits an MSVC SEH handler when the __try body contains a CALL. A
// body made purely of loads and stores gets its handler dropped without a word.
// Measured on this toolchain, not assumed:
//
//     __try { sink = *(volatile int*)1; }   ->  no .pdata entry, no handler
//     __try { sink = *(volatile int*)p; }   ->  no .pdata entry, no handler
//     __try { sink = opaque_call(); }       ->  Handler: __C_specific_handler
//
// The result still compiles and still runs. It simply has no barrier, which is
// the worst failure shape available: it reads as protection while providing
// none. Hence the rule - a WP_BARRIER body must contain at least one call - and
// tools/check_seh.py, which fails the build when a barrier in the sources did
// not become a handler in the objects.
//
// The probes below call through a volatile function pointer, which is both what
// satisfies the rule and the realistic failure: a stale or null game function
// pointer. The first probe was originally written as a load from address 1 and
// silently lost its barrier; the crash that followed is what produced this note.
typedef int (*WpProbeFn)(void);

static volatile int g_seh_sink;
static volatile WpProbeFn g_probe_fn;

static int probe_ok(void) { return 41; }

// Trips a real access violation inside the barrier and checks control came back.
// This is the only way to prove the whole chain at once: the compiler emitted
// SEH, the linker kept the .xdata scope tables, the language-specific handler
// resolved at runtime, and __except caught the fault. Every one of those can
// fail quietly.
static __attribute__((noinline)) void probe_fault_is_contained(void) {
    u32 before = wp_fault_probe_count();
    g_probe_fn = (WpProbeFn)(usize)1;   // an indirect call to address 1
    int survived = 0;

    wp_fault_probe_begin();
    WP_BARRIER_BEGIN
        g_seh_sink = g_probe_fn();
    WP_BARRIER_END
    wp_fault_probe_end();
    survived = 1;

    // `survived` is only reachable if the fault was contained; the counter is
    // what proves it was this barrier that contained it rather than luck.
    check("seh_barrier_catches_fault",
          survived == 1 && wp_fault_probe_count() == before + 1);
}

// The other half of the claim: a body that does not fault must pass through
// untouched. A barrier that swallowed the normal path would be as broken as one
// that swallowed nothing, and far harder to notice.
static __attribute__((noinline)) void probe_clean_body_passes(void) {
    u32 before = wp_fault_probe_count();
    g_probe_fn = probe_ok;
    int ran_body = 0;

    WP_BARRIER_BEGIN
        g_seh_sink = g_probe_fn() + 1;
        ran_body = 1;
    WP_BARRIER_END

    check("seh_barrier_passes_clean_body",
          ran_body == 1 && g_seh_sink == 42 && wp_fault_probe_count() == before);
}

static WP_NOINLINE void test_seh_barrier(void) {
    check("seh_handler_resolved", wp_seh_ready());
    probe_fault_is_contained();
    probe_clean_body_passes();
}

// ------------------------------------------------------------ patch engine
//
// The detour engine is ported from the retired project, where these exact
// checks (its tests 8 and 8b) caught the bugs that mattered: a hook that
// clobbered the return value, a relocated E8 whose callee returned past the
// trampoline, and a remove that restored from re-derived rather than captured
// bytes. They run on memory the test allocates itself; nothing here touches
// the host image.

static int pe_hook_calls;
static __attribute__((noinline)) int pe_hook_fn(void) {
    ++pe_hook_calls;
    return 0x9999;
}

static WP_NOINLINE void test_patch_engine(void) {
    // --- decoder spot checks (the retired project's refusal suite) -------
    i32 rip = 0, rel = 0;
    check("insn_len_push_r",     wp_insn_len((const u8*)"\x53", 8, 0, 0) == 1);
    check("insn_len_mov_rm",     wp_insn_len((const u8*)"\x48\x8B\x05\x11\x22\x33\x44", 8, &rip, 0) == 7 && rip == 1);
    check("insn_len_jcc_rel8",   wp_insn_len((const u8*)"\x74\x05", 4, 0, &rel) == 2 && rel == 1);
    check("insn_len_call_rel32", wp_insn_len((const u8*)"\xE8\x00\x00\x00\x00", 5, 0, &rel) == 5 && rel == 1);
    check("insn_len_ret",        wp_insn_len((const u8*)"\xC3", 1, 0, 0) == 1);
    check("insn_len_vex_decodes",
          wp_insn_len((const u8*)"\xC5\xF8\x0F\x1E\x05\x11\x22\x33\x44", 9, 0, 0) > 0);

    // --- detour round-trip on a function we own --------------------------
    // VirtualAlloc'd scratch, not .text: patching our own image would trip the
    // SEH checker's barrier expectations and is unnecessary - the retired
    // project proved the machinery this way.
    u8* buf = wp_alloc_rwx_for_test(64);
    if (!buf) { check("pe_alloc_rwx", 0); return; }

    // f(): mov eax,0x1111 ; mov ecx,0x2222 ; add eax,ecx ; ret -> 0x3333
    static const u8 f13[] = {
        0xB8, 0x11, 0x11, 0x00, 0x00,
        0xB9, 0x22, 0x22, 0x00, 0x00,
        0x01, 0xC8,
        0xC3,
    };
    for (u32 i = 0; i < sizeof(f13); ++i) buf[i] = f13[i];
    int (*fn)(void) = (int (*)(void))buf;
    check("detour_orig_call", fn() == 0x3333);

    void* tramp = 0;
    check("detour_install", wp_detour_test_hook(buf, (void*)&pe_hook_fn, &tramp));
    if (tramp) {
        pe_hook_calls = 0;
        check("detour_hook_call", fn() == 0x9999 && pe_hook_calls == 1);
        int (*tr)(void) = (int (*)(void))tramp;
        check("detour_trampoline_call", tr() == 0x3333);
    } else {
        check("detour_trampoline_call", 0);   // install claimed success
    }
    check("detour_remove", wp_detour_test_unhook(buf));
    check("detour_restored_call", fn() == 0x3333);

    // --- detour with an E8 rel32 inside the stolen window ---------------
    // g(): mov eax,0x10 ; add eax,2 ; call add5 ; ret, with add5 after g.
    // The trampoline must relocate the call as call [rip+2] with an EB 08
    // bridge so the callee's ret lands back INSIDE the trampoline.
    u8* gbuf = wp_alloc_rwx_for_test(64);
    if (!gbuf) { check("pe_alloc_rwx2", 0); return; }
    static const u8 g_prog[] = {
        0xB8, 0x10, 0x00, 0x00, 0x00,              // 0: mov eax,0x10
        0x83, 0xC0, 0x02,                          // 5: add eax,2
        0xE8, 0x03, 0x00, 0x00, 0x00,              // 8: call rel32 -> +5+3 = 16 (add5)
        0xC3,                                       // 13: ret
        0x90, 0x90, 0x90,                           // 14..16: pad; add5 at 16
        0x83, 0xC0, 0x05,                           // 16: add eax,5
        0xC3,                                       // 19: ret
    };
    for (u32 i = 0; i < sizeof(g_prog); ++i) gbuf[i] = g_prog[i];
    int (*gf)(void) = (int (*)(void))gbuf;
    check("detour_reloc_orig_call", gf() == 0x17);

    void* gtramp = 0;
    check("detour_reloc_install", wp_detour_test_hook(gbuf, (void*)&pe_hook_fn, &gtramp));
    if (gtramp) {
        pe_hook_calls = 0;
        check("detour_reloc_hook_call", gf() == 0x9999 && pe_hook_calls == 1);
        int (*gtr)(void) = (int (*)(void))gtramp;
        check("detour_reloc_trampoline_call", gtr() == 0x17);
    } else {
        check("detour_reloc_trampoline_call", 0);
    }
    check("detour_reloc_remove", wp_detour_test_unhook(gbuf));
    check("detour_reloc_restored_call", gf() == 0x17);

    // --- r11 preservation through the trampoline (2026-09-13 crash) --------
    // Both WER dumps (32120/4752) crashed identically at game+0x2423cd,
    // 4d 89 73 10 MOV [R11+0x10],R14, with R11 = gbase+0x2423ac - the resume
    // address the old tail loaded via movabs r11,resume; jmp r11. C2's
    // prologue at 0x2423a0 starts 4c 8b dc MOV R11,RSP: r11 is that
    // function's frame pointer, live long past the 12-byte stolen window. A
    // prologue may make ANY register live past the window, so every transfer
    // the engine emits must be register-neutral (and flag-neutral). The three
    // victims below each establish r11 inside the stolen window and read it
    // after the resume - v() pins the tail itself, w() the E8 relocation,
    // u() the E9 relocation - and each returns the expected value only if no
    // transfer touched r11. This check was RED against the movabs engine and
    // is the regression pin for the register-neutral encodings in patches.cpp.

    int r11_ok = 1;

    // v(): r11 set in the window, read after the resume. Pins the tail.
    u8* vbuf = wp_alloc_rwx_for_test(64);
    if (vbuf) {
        static const u8 v_prog[] = {
            0x49, 0xC7, 0xC3, 0x78, 0x56, 0x34, 0x12,  // 0:  mov r11,0x12345678
            0xB8, 0x11, 0x11, 0x00, 0x00,              // 7:  mov eax,0x1111
            0x49, 0x81, 0xFB, 0x78, 0x56, 0x34, 0x12,  // 12: cmp r11,0x12345678
            0x75, 0x03,                                // 19: jne 24
            0x83, 0xC0, 0x01,                          // 21: add eax,1
            0xC3,                                      // 24: ret
        };
        for (u32 i = 0; i < sizeof(v_prog); ++i) vbuf[i] = v_prog[i];
        int (*vf)(void) = (int (*)(void))vbuf;
        r11_ok = r11_ok && vf() == 0x1112;
        void* vtramp = 0;
        r11_ok = r11_ok && wp_detour_test_hook(vbuf, (void*)&pe_hook_fn, &vtramp);
        if (vtramp) {
            pe_hook_calls = 0;
            r11_ok = r11_ok && vf() == 0x9999 && pe_hook_calls == 1;
            r11_ok = r11_ok && ((int (*)(void))vtramp)() == 0x1112;
            r11_ok = r11_ok && wp_detour_test_unhook(vbuf);
            r11_ok = r11_ok && vf() == 0x1112;
        } else {
            r11_ok = 0;
        }
    } else {
        r11_ok = 0;
    }

    // w(): r11 set in the window, then a relocated E8, then r11 read after
    // the resume. Pins the call relocation (the callee returns through the
    // trampoline's call sequence back to the tail, then to the resume).
    u8* wbuf = wp_alloc_rwx_for_test(64);
    if (wbuf) {
        static const u8 w_prog[] = {
            0x49, 0xC7, 0xC3, 0x78, 0x56, 0x34, 0x12,  // 0:  mov r11,0x12345678
            0xE8, 0x10, 0x00, 0x00, 0x00,              // 7:  call +16 -> 28
            0x49, 0x81, 0xFB, 0x78, 0x56, 0x34, 0x12,  // 12: cmp r11,0x12345678
            0x75, 0x03,                                // 19: jne 24
            0x83, 0xC0, 0x01,                          // 21: add eax,1
            0xC3,                                      // 24: ret
            0x90, 0x90, 0x90,                          // 25..27: pad
            0xB8, 0x05, 0x00, 0x00, 0x00,              // 28: mov eax,5
            0xC3,                                      // 33: ret
        };
        for (u32 i = 0; i < sizeof(w_prog); ++i) wbuf[i] = w_prog[i];
        int (*wf)(void) = (int (*)(void))wbuf;
        r11_ok = r11_ok && wf() == 0x06;
        void* wtramp = 0;
        r11_ok = r11_ok && wp_detour_test_hook(wbuf, (void*)&pe_hook_fn, &wtramp);
        if (wtramp) {
            pe_hook_calls = 0;
            r11_ok = r11_ok && wf() == 0x9999 && pe_hook_calls == 1;
            r11_ok = r11_ok && ((int (*)(void))wtramp)() == 0x06;
            r11_ok = r11_ok && wp_detour_test_unhook(wbuf);
            r11_ok = r11_ok && wf() == 0x06;
        } else {
            r11_ok = 0;
        }
    } else {
        r11_ok = 0;
    }

    // u(): r11 set in the window, then a relocated E9 out of it; the block
    // it lands on reads r11 (the resume tail is dead code here, exactly as
    // for any prologue that jumps away inside the stolen window). Pins the
    // jmp relocation.
    u8* ubuf = wp_alloc_rwx_for_test(64);
    if (ubuf) {
        static const u8 u_prog[] = {
            0x49, 0xC7, 0xC3, 0x78, 0x56, 0x34, 0x12,  // 0:  mov r11,0x12345678
            0xE9, 0x04, 0x00, 0x00, 0x00,              // 7:  jmp +4 -> 16
            0x90, 0x90, 0x90, 0x90,                    // 12..15: pad (resume, dead)
            0xB8, 0x20, 0x00, 0x00, 0x00,              // 16: mov eax,0x20
            0x49, 0x81, 0xFB, 0x78, 0x56, 0x34, 0x12,  // 21: cmp r11,0x12345678
            0x75, 0x03,                                // 28: jne 33
            0x83, 0xC0, 0x01,                          // 30: add eax,1
            0xC3,                                      // 33: ret
        };
        for (u32 i = 0; i < sizeof(u_prog); ++i) ubuf[i] = u_prog[i];
        int (*uf)(void) = (int (*)(void))ubuf;
        r11_ok = r11_ok && uf() == 0x21;
        void* utramp = 0;
        r11_ok = r11_ok && wp_detour_test_hook(ubuf, (void*)&pe_hook_fn, &utramp);
        if (utramp) {
            pe_hook_calls = 0;
            r11_ok = r11_ok && uf() == 0x9999 && pe_hook_calls == 1;
            r11_ok = r11_ok && ((int (*)(void))utramp)() == 0x21;
            r11_ok = r11_ok && wp_detour_test_unhook(ubuf);
            r11_ok = r11_ok && uf() == 0x21;
        } else {
            r11_ok = 0;
        }
    } else {
        r11_ok = 0;
    }
    check("detour_r11_preserved", r11_ok);

    // --- /GS cookie-load relocation inside the stolen window (AU1) ----
    // k(): the AU1 prologue shape, scaled down to a test: the stack-cookie
    // load `mov rax,[rip+disp32]` inside the stolen window, then a ret whose
    // value is the loaded qword. The ORIGINAL function returns the cell's
    // value, so a trampoline that copied the instruction verbatim would read
    // the hook patch bytes (the movabs rax opcode prefix) and return garbage,
    // and one that refused the shape would never install at all. The
    // relocated trampoline must load the SAME cell - via movabs rax,<cell>;
    // mov rax,[rax] - so tr() == the cell value is the pin, and the post-
    // remove call re-verifies the restored original bytes.
    u8* kbuf = wp_alloc_rwx_for_test(64);
    if (!kbuf) { check("pe_alloc_rwx3", 0); return; }
    static const u8 k_prog[] = {
        0x48, 0x8B, 0x05, 0x09, 0x00, 0x00, 0x00,  // 0:  mov rax,[rip+9] -> cell at 16
        0x90, 0x90, 0x90, 0x90, 0x90,              // 7:  pad to cum 12
        0xC3,                                       // 12: ret (resumes here)
        0x90, 0x90, 0x90,                          // 13-15: pad (cell at 16)
        // 16: the cookie cell. Distinctive value - if the trampoline reads
        // anywhere else (hook bytes, wrong endianness, off-by-one cell) the
        // check fails with a number a reader can recognize.
        0x99, 0x77, 0x55, 0x33, 0x11, 0x22, 0x44, 0x66,
    };
    for (u32 i = 0; i < sizeof(k_prog); ++i) kbuf[i] = k_prog[i];
    u64 (*kf)(void) = (u64 (*)(void))kbuf;
    check("detour_rip_orig_call", kf() == 0x6644221133557799ull);

    void* ktramp = 0;
    check("detour_rip_install", wp_detour_test_hook(kbuf, (void*)&pe_hook_fn, &ktramp));
    if (ktramp) {
        pe_hook_calls = 0;
        check("detour_rip_hook_call", kf() == 0x9999 && pe_hook_calls == 1);
        u64 (*ktr)(void) = (u64 (*)(void))ktramp;
        // THE pin: the trampoline must load the same cell the original read.
        check("detour_rip_load_relocated", ktr() == 0x6644221133557799ull);
    } else {
        check("detour_rip_load_relocated", 0);
    }
    check("detour_rip_remove", wp_detour_test_unhook(kbuf));
    check("detour_rip_restored_call", kf() == 0x6644221133557799ull);

    // --- lea-rip relocation inside the stolen window (W15-01) ----
    // l(): the shape W15-01's target opens with, `lea rcx,[rip+disp32]`, and
    // the direct sibling of the cookie test above. The ORIGINAL function loads a
    // cell through rcx and returns it, so a trampoline that copied the
    // instruction verbatim would resolve its disp32 against the trampoline's own
    // address and read whatever happens to be there, and one that refused the
    // shape would never install at all - which is exactly what happened before
    // this relocation existed: the W15-01 detour was declined by the engine with
    // "prologue uses RIP-relative addressing". The relocated trampoline must
    // load the SAME cell (movabs rcx,<absolute cell>), so ltr() == the cell
    // value is the pin, and the post-remove call re-verifies the restored bytes.
    u8* lbuf = wp_alloc_rwx_for_test(64);
    if (!lbuf) { check("pe_alloc_rwx4", 0); return; }
    static const u8 l_prog[] = {
        0x48, 0x8D, 0x0D, 0x09, 0x00, 0x00, 0x00,  // 0:  lea rcx,[rip+9] -> cell at 16
        0x48, 0x8B, 0x01,                          // 7:  mov rax,[rcx]
        0x90, 0x90,                                // 10: pad to cum 12
        0xC3,                                      // 12: ret (resumes here)
        0x90, 0x90, 0x90,                          // 13-15: pad (cell at 16)
        // 16: the cell, with a value that is recognisable if a wrong address is
        // read - and different from the cookie test's, so a mixed-up cell fails
        // with a number a reader can tell apart.
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
    };
    for (u32 i = 0; i < sizeof(l_prog); ++i) lbuf[i] = l_prog[i];
    u64 (*lf)(void) = (u64 (*)(void))lbuf;
    check("detour_lea_rip_orig_call", lf() == 0x8877665544332211ull);

    void* ltramp = 0;
    check("detour_lea_rip_install", wp_detour_test_hook(lbuf, (void*)&pe_hook_fn, &ltramp));
    if (ltramp) {
        pe_hook_calls = 0;
        check("detour_lea_rip_hook_call", lf() == 0x9999 && pe_hook_calls == 1);
        u64 (*ltr)(void) = (u64 (*)(void))ltramp;
        // THE pin: the trampoline must reach the same cell the original reached,
        // with rcx - the register the original's own lea wrote.
        check("detour_lea_rip_relocated", ltr() == 0x8877665544332211ull);
    } else {
        check("detour_lea_rip_relocated", 0);
    }
    check("detour_lea_rip_remove", wp_detour_test_unhook(lbuf));
    check("detour_lea_rip_restored_call", lf() == 0x8877665544332211ull);

    // --- the relocation is NARROW: every other RIP-relative shape still refuses ----
    // The engine relocates `48 8D 0D` (lea rcx,[rip+disp32]) and the cookie load,
    // and nothing else. This pins that boundary with the closest shape that is
    // NOT relocated - the same lea into rdx - because a relocation branch that
    // widened to "any modrm with mod=00 rm=101" would pass every other test in
    // this file while silently moving a register whose liveness inside the
    // stolen window nobody reasoned about. The refusal has to leave the code
    // untouched as well as decline.
    u8* mbuf = wp_alloc_rwx_for_test(64);
    if (!mbuf) { check("pe_alloc_rwx5", 0); return; }
    static const u8 m_prog[] = {
        0x48, 0x8D, 0x15, 0x09, 0x00, 0x00, 0x00,  // 0:  lea rdx,[rip+9]
        0x48, 0x8B, 0x02,                          // 7:  mov rax,[rdx]
        0x90, 0x90,                                // 10: pad to cum 12
        0xC3,                                      // 12: ret
        0x90, 0x90, 0x90,                          // 13-15: pad
        0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x00, 0x11,
    };
    for (u32 i = 0; i < sizeof(m_prog); ++i) mbuf[i] = m_prog[i];
    void* mtramp = (void*)0x1;
    BOOL mok = wp_detour_test_hook(mbuf, (void*)&pe_hook_fn, &mtramp);
    check("detour_rip_other_shape_refused",
          mok == WP_FALSE &&
          // untouched: a refused detour must not have written anything
          mbuf[0] == 0x48 && mbuf[1] == 0x8D && mbuf[2] == 0x15 && mbuf[3] == 0x09 &&
          mbuf[12] == 0xC3);
}

// ---------------------------------------------- W15-01 / W15-02 pure decisions
// Each of these wave-15 fixes reduces to one pure decision, so they are driven
// here directly rather than only being reachable through a game. The
// installer-side half - that the error-name table really is 127 entries, that
// the body-part table really is 20, and that the API's failure really means
// (UINT)-1 - is not testable without the game and is not pretended to be; what
// IS testable is that the arithmetic around it is bounded, which is the part
// that decides whether a bad number can read outside a table or write outside a
// caller's buffer.
static WP_NOINLINE void test_w15_pure(void) {
    const i32 last = (i32)WP_ERRNAME_TABLE_ENTRIES - 1;

    // The clamp saturates at both ends and never moves an in-range index, so no
    // legitimate lookup can observe it.
    check("errname_clamp_bounds",
          wp_errname_clamp(0) == 0 &&
          wp_errname_clamp(1) == 1 &&
          wp_errname_clamp(last) == last &&
          wp_errname_clamp(last + 1) == last &&
          wp_errname_clamp(0x7fffffff) == last &&
          wp_errname_clamp(-1) == 0 &&
          wp_errname_clamp(-0x7fffffff) == 0);

    // The body-part clamp (W15-14), the same shape one table over: below range
    // saturates to the first name, above range to the last, and everything
    // inside passes through untouched. The boundaries are spelled from
    // WP_BODYPART_TABLE_ENTRIES rather than as 0 and 19 so this check cannot
    // drift away from the number the installer re-derives and refuses on.
    const i32 plast = (i32)WP_BODYPART_TABLE_ENTRIES - 1;
    check("bodypart_clamp_bounds",
          wp_bodypart_clamp(0) == 0 &&
          wp_bodypart_clamp(1) == 1 &&
          wp_bodypart_clamp(plast) == plast &&
          wp_bodypart_clamp(plast + 1) == plast &&
          wp_bodypart_clamp(0x7fffffff) == plast &&
          wp_bodypart_clamp(-1) == 0 &&
          wp_bodypart_clamp(-0x7fffffff) == 0);

    // The zeroed span: never wider than the caller declared, never wider than the
    // API's post-call requirement when that is smaller, never wider than the
    // absolute cap, and nothing at all for a caller that declared nothing.
    check("gri_zero_span_bounds",
          wp_gri_zero_span(0x50, 0x50) == 0x50 &&          // the observed caller
          wp_gri_zero_span(0x50, 0x1000) == 0x50 &&        // never widens to the API's number
          wp_gri_zero_span(0x50, 0x20) == 0x20 &&          // a smaller post-call value narrows
          wp_gri_zero_span(0x50, 0) == 0x50 &&             // no size pointer: declared wins
          wp_gri_zero_span(0, 0x50) == 0 &&                // declared zero writes nothing
          wp_gri_zero_span(0, 0) == 0 &&
          wp_gri_zero_span(0x2000, 0) == 4096 &&           // absolute cap
          wp_gri_zero_span(0xffffffffu, 0xffffffffu) == 4096);

    // The network observer's two pure functions. Both are pinned here because
    // the alternative is a truncation rule that nothing checks until a long URL
    // overruns a log buffer in the game.
    {
        u16 w_get[8];
        w_get[0] = 'G'; w_get[1] = 'E'; w_get[2] = 'T'; w_get[3] = 0;
        char small[32];

        // Stops at the terminator, does not run to src_max_units.
        BOOL a1 = wp_net_wide_to_ascii(w_get, 7, small, sizeof(small)) == 3;
        a1 = a1 && wp_streq_ci(small, "GET");

        // A NULL source writes an empty, terminated string rather than reading.
        BOOL a2 = wp_net_wide_to_ascii(WP_NULL, 7, small, sizeof(small)) == 0;
        a2 = a2 && small[0] == 0;

        // A zero-length output buffer writes nothing at all, including no
        // terminator, because there is no room for one.
        BOOL a3 = wp_net_wide_to_ascii(w_get, 7, small, 0) == 0;

        // Truncation is bounded AND still terminated - the property that keeps
        // a long path from becoming a buffer overrun in the log call.
        u16 w_long[40];
        for (u32 i = 0; i < 39; ++i) w_long[i] = (u16)('a' + (i % 26));
        w_long[39] = 0;
        char tight[8];
        u32 n = wp_net_wide_to_ascii(w_long, 40, tight, sizeof(tight));
        BOOL a4 = (n == 7) && (tight[7] == 0);
        for (u32 i = 0; i < n; ++i) a4 = a4 && tight[i] == (char)('a' + (i % 26));

        // A non-ASCII code unit becomes '?', never a dropped byte: the output
        // length then always equals the input's unit count, which is what makes
        // two different requests distinguishable even when one is truncated.
        u16 w_hi[4];
        w_hi[0] = 0x00e9; w_hi[1] = 'x'; w_hi[2] = 0; w_hi[3] = 0;
        char hbuf[16];
        BOOL a5 = wp_net_wide_to_ascii(w_hi, 4, hbuf, sizeof(hbuf)) == 2;
        a5 = a5 && hbuf[0] == '?' && hbuf[1] == 'x' && hbuf[2] == 0;

        check("net_wide_to_ascii_bounds", a1 && a2 && a3 && a4 && a5);
    }
    {
        u16 w_host[32];
        u16 w_verb[8];
        w_host[0] = 'h'; w_host[1] = 0;
        w_verb[0] = 'G'; w_verb[1] = 'E'; w_verb[2] = 'T'; w_verb[3] = 0;
        char line[64];

        // A missing field prints as "?", not as an empty run, so a line with no
        // verb is distinguishable from one whose verb was the empty string.
        wp_net_request_line(WP_NULL, WP_NULL, WP_NULL, line, sizeof(line));
        BOOL b1 = wp_streq_ci(line, "net: request ? ? ?");
        // A missing field does not blank the others.
        wp_net_request_line(w_host, w_verb, WP_NULL, line, sizeof(line));
        BOOL b2 = wp_streq_ci(line, "net: request GET h ?");

        // Every field present, in verb host path order.
        u16 w_path[16];
        w_path[0] = '/'; w_path[1] = 'a'; w_path[2] = 'b'; w_path[3] = 0;
        wp_net_request_line(w_host, w_verb, w_path, line, sizeof(line));
        BOOL b3 = wp_streq_ci(line, "net: request GET h /ab");

        // A destination too small to hold the line is still terminated. The
        // wrapper logs this buffer, so an unterminated truncation is the one
        // failure that would corrupt the log rather than merely shorten it.
        char tiny[6];
        u32 n = wp_net_request_line(w_host, w_verb, w_path, tiny, sizeof(tiny));
        BOOL b4 = (n == 5) && (tiny[5 - 1] != 0 || n < 5);
        b4 = (n == 5) && (tiny[n] == 0);

        // A zero-length buffer is refused outright.
        BOOL b5 = wp_net_request_line(w_host, w_verb, w_path, line, 0) == 0;

        check("net_request_line_shape", b1 && b2 && b3 && b4 && b5);
    }

    // The version formatter that the startup log now uses: a.b.c.d out of the two
    // dwords, plus the boundary that matters - a buffer too small to hold the
    // whole string must still come back terminated, because the caller logs it.
    char v[32];
    char tiny[3];
    wp_format_version(0x00010000u, 0x00000000u, v, sizeof(v));
    BOOL ver_ok = wp_streq_ci(v, "1.0.0.0");            // the real game's value
    wp_format_version(0x000A0002u, 0x00030004u, v, sizeof(v));
    ver_ok = ver_ok && wp_streq_ci(v, "10.2.3.4");      // multi-digit fields
    wp_format_version(0u, 0u, v, sizeof(v));
    ver_ok = ver_ok && wp_streq_ci(v, "0.0.0.0");       // no version at all
    tiny[0] = (char)0x7f; tiny[1] = (char)0x7f; tiny[2] = (char)0x7f;
    wp_format_version(0x000A0002u, 0x00030004u, tiny, sizeof(tiny));
    ver_ok = ver_ok && (tiny[sizeof(tiny) - 1] == 0);   // always terminated
    v[0] = (char)0x7f;
    wp_format_version(1u, 2u, v, 1);                    // cap 1: room for '\0' only
    ver_ok = ver_ok && (v[0] == 0);
    check("version_format", ver_ok);
}

// ---------------------------------------------------- withdrawn-key contract
// GONE (wave-22, 2026-09-27), and there is no section to replace it.
//
// This is where test_b1_withdrawn_key lived, and what it pinned is worth keeping
// as the reason rather than as a test. B1 (BackgroundCakMount) was withdrawn on
// 2026-09-13 - its worker-thread TOC deferral raced the boot thread's own TOC
// readers and crashed the 2026-09-12 23:24 boot, and the whole story is in
// src/patches/boot.cpp - so the key shipped as 1 against an installer that logged
// a withdrawal line and returned WP_FALSE. The check here was that key=1 must
// report NOT-installed, because wp_patches_install sums these returns into the
// "N applied" boot line and the defect class this repo keeps paying for is a
// summary that claims work the binary did not do.
//
// That property is now enforced by something stronger than a test: the row, the
// field, the parse branch, the duplicate counter and the installer are all gone,
// so there is no return value left to be wrong. A stub returning WP_FALSE would
// still spend a table row, a config field, a log line and a status row on
// describing an absence, and the boot line's "M skipped" would keep counting a
// key for a feature that has none. Check b1_withdrawn_key1_reports_not_installed
// and its call in the runner below are deleted with the section; nothing replaces
// them. A future B1 starts from the note in boot.cpp, not from this file.

// ------------------------------------------------------------------- runner
i32 wp_selftest_run(i32* ran) {
    g_pass = 0;
    g_fail = 0;
    wp_logf("selftest: begin");
    test_ini();
    test_ini_stats_contract();
    test_diagnostics_section();
    test_parse_int();
    test_strings();
    test_name_sanitiser();
    test_format();
    test_movie_logic();
    test_burst_timer();
    test_session_totals();
    test_patch_engine();
    test_w15_pure();
    test_seh_barrier();
    // The D3D12 module keeps its own counters rather than using the shared
    // g_pass/g_fail, and its runner has the same i32* ran shape as ours for one
    // reason: the build asserts `summary == logged PASS lines`, and a module
    // that counted its checks somewhere else would silently drop out of that
    // accounting while still printing a plausible total. So both its return
    // value AND its *ran are folded into ours, and both of ours are computed
    // after it has run.
    {
        i32 d3d12_fail = wp_d3d12_selftest_run(&g_d3d12_ran);
        // *ran is TOTAL checks and the return is FAILURES, so passes is the
        // difference. Adding *ran straight to g_pass would count every failure
        // as a pass, which is the one error the build's
        // "summary == logged PASS lines" check would then have to catch.
        g_fail += d3d12_fail;
        g_pass += g_d3d12_ran - d3d12_fail;
    }
    // The DXIL parser, folded with the same arithmetic and for the same reason:
    // *ran is the TOTAL and the return is FAILURES, so adding *ran straight to
    // g_pass would count every failure as a pass.
    {
        i32 dxil_fail = wp_dxil_selftest_run(&g_dxil_ran);
        g_fail += dxil_fail;
        g_pass += g_dxil_ran - dxil_fail;
    }
    // The substitution module, folded with the same arithmetic and for the same
    // reason. It runs AFTER the capture module on purpose: its checks publish
    // synthetic root-signature rows and assert on the capture's own counters, so
    // running it first would have it assert against state the capture module then
    // overwrites.
    {
        i32 subst_fail = wp_pso_substitute_selftest_run(&g_subst_ran);
        g_fail += subst_fail;
        g_pass += g_subst_ran - subst_fail;
    }
    if (ran) *ran = g_pass + g_fail;
    wp_logf("selftest: done - %d passed, %d failed", g_pass, g_fail);
    return g_fail;
}
