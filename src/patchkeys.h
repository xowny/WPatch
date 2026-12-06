// WPatch - the game-side INI key table. ONE declaration per key.
//
// WHY THIS FILE EXISTS
//
// Twelve game-side keys used to be written out by hand in five places: the
// WpConfig fields (wpatch.h), the parse chain plus its per-key duplicate
// counters plus the defaults (ini.cpp), the installer ladder (patches.cpp), the
// name list and its array bound (main.cpp), and the shipped-INI contract block
// plus the contract selftests (selftest.cpp). Adding a key meant five edits, and
// forgetting one failed silently in the worst way available: main.cpp's array
// bound of 11 outlived the key it counted, the spare iteration read past the
// array, and the access violation inside DllMain was swallowed by the ASI loader
// - every install after that line died while the game ran on, unpatched
// (2026-09-13). A count typed by hand is a live hazard in this project, not a
// style nit.
//
// So the key list lives here once, and every site above is generated from it by
// an X-macro expansion. Adding or removing a key is one line in the table below:
//
//     src/wpatch.h      declares the WpConfig fields        (WP_PK_DECL_FIELD)
//     src/ini.cpp       parses each key, one seen[] slot each (WP_TRY_PATCH_KEY)
//                       and zeroes each compiled default    (WP_PK_DEFAULT)
//     src/patches.cpp   dispatches each installer            (WP_DISPATCH)
//     src/main.cpp      names the keys that are on           (WP_LOG_KEY)
//     src/selftest.cpp  drives the contract checks           (WP_*_KEY_*)
//     tools/ini_contract_check.sh reads the table as TEXT and compares each key
//                       and its shipped value against the shipped WPatch.ini
//
// The length of the table is WP_GAME_PATCH_KEY_COUNT, derived by counting rows
// (never typed), and it is what the boot line's "N applied, M skipped"
// arithmetic and the selftest's expected key count both use.
//
// THE KEYS HAVE COMPILED DEFAULT 0 = OFF, AND THAT IS LOAD-BEARING
//
// A missing or unreadable WPatch.ini must install no game-side patches at all,
// which is why every default here is 0 and the shipped file turns the
// implemented set on. It is also why the shipped value is a column rather than a
// constant in the code: tools/ini_contract_check.sh compares that column against
// what WPatch.ini actually ships, so a key whose shipped value changed (or a key
// that quietly stopped being shipped) fails the build instead of being noticed by
// whoever reads the next boot log.
//
// THE PATCHES THEMSELVES
//
// Candidate IDs are the analysis/scratch/WPATCH_CANDIDATES_v1.md entries and the
// byte-verified sites are in analysis/scratch/VERIFIED_SITES.md; every installer
// re-asserts its expected bytes before writing and refuses on drift (that
// refusal, not a separate tool, is the runtime guard). Notes that do not fit on a
// table row:
//
//   E2 FixMovesInit - NOT the memset. The full-region memset is the SURVIVING
//     pass (ctor loop first, memset last), so dropping it exposes garbage ctor
//     writes. The correct patch NOPs the 4 ctor-loop calls - VERIFIED_SITES.md
//     E2 inverted the original "memset drop" plan.
//   F3 DisableCrashUpload - crash-upload neuter + handler arming NOP; WER owns
//     crash dumps (crashpad local dumps died with the handler - see
//     src/patches/hygiene.cpp).
//   M1 SkipBinkSkipDecode - drops the full decode + infinite wait the Bink skip
//     loop pays for frames it discards anyway.
//   AU1 ChainsawSfxFix - the only tri-state key: 0=off 1=block 2=log-only.
//
// TWO ROWS AND TWO NOTES ARE GONE (wave-22, 2026-09-27). Both were keys that
// bought nothing. The table is now 19 rows long, and NOT every row ships "1":
// dump_decoded_oodle (below) ships "0" as a temporary roster diagnostic.
//
//   B1 BackgroundCakMount - WITHDRAWN 2026-09-13 and inert since: the
//     worker-thread deferral of the cak TOC mount loop raced the boot thread's
//     own TOC readers and crashed the 2026-09-12 23:24 boot, and the row's
//     installer had been a log line and a WP_FALSE ever since. The key shipped
//     as 1 and was counted by nothing, which is why the boot line read
//     "N applied, M skipped" with an M that could never reach 0. The whole
//     story, and the crash that withdrew it, are in src/patches/boot.cpp.
//
//   W15-07 EnableDebugDirectorGate - the only key that shipped 0. It flipped the
//     director condition "GameType.IsDebug" from a hardcoded FALSE to TRUE,
//     and what that enables downstream was never verified: the condition's
//     value slot and the exact bytes at rva 0x194d297 are, the consumer and
//     the data-side effect are not. An unverified key that ships off is a key
//     nobody can evaluate, and a constantly-true debug gate can break or hang a
//     scene, so it is removed rather than left as an experiment. The bytes are
//     gone with it (see the tombstone in src/patches/oversight.cpp).
//
// Both removals are rows plus prose, never code: a retired key that leaves a
// stub behind would leave the boot line able to claim work that no longer
// exists. WP_GAME_PATCH_KEY_COUNT is derived from the rows, so it followed
// them from 20 to 18 without being touched.
//   W15-14 ClampBodyPartIndex - a HARDENING key, and its shipped 1 says nothing
//     about reachability. The defect shape is proven: a 20-entry body-part name
//     table indexed by the caller's fifth argument, sign-extended at rva
//     0x3051fd with nothing comparing it before either table read. What is NOT
//     proven is that any of the six call sites can deliver a value outside
//     [0,19]; no out-of-range index has been observed. Also worth knowing before
//     reading the wave-15 notes: docs/W15-FINDINGS.md records this site as
//     `movsxd r15, r9d`, and that instruction (rva 0x30520e) is a different,
//     separately bounds-checked index into a different table. The re-read that
//     corrects it, with the bytes, is in src/patches/oversight.cpp.
//
// RULES FOR EDITING THE TABLE
//
//   * One row per key, one physical line, ending with a backslash (except the
//     last row).
//   * Use /* ... */ for the notes inside the table. NEVER a // comment: after
//     the backslash-newlines are spliced the whole table is ONE logical line, so
//     a // comment would delete every row after it, and the build would carry on
//     with a silently short table.
//   * Keep the row shape exactly five arguments with the key name and the
//     shipped value quoted:
//         X(field, "IniKey", WP_PK_KIND, "shipped", installer_fn) /* note */
//     tools/ini_contract_check.sh parses that shape as text. A row it cannot
//     parse makes it fail loudly ("a row this script cannot parse") rather than
//     check fewer keys than the table holds.
#ifndef WPATCH_PATCHKEYS_H
#define WPATCH_PATCHKEYS_H

// The value grammar a key's INI value is read with. src/ini.cpp dispatches the
// strict parse on this, and the selftest uses it to know which value turns a key
// on. Both grammars keep the compiled default on anything malformed - a value is
// never partially accepted, and a typo cannot silently turn a feature on.
#define WP_PK_BOOL      0   // strictly 0 or 1
#define WP_PK_TRISTATE  1   // strictly 0, 1 or 2 (AU1: 0=off, 1=block, 2=log-only)

// The value that turns a key's feature ON, given its kind. The selftest builds
// its "every key switched on" fixture from this and asserts the parse against the
// same expression, so the fixture and the expectation cannot disagree - and a
// third kind gets its on-value in one place rather than in two literals.
#define WP_PK_ON_VALUE(kind) ((kind) == WP_PK_TRISTATE ? 2 : 1)

// THE TABLE. Order is the order WPatch.ini documents the keys in, which is also
// the order the installers run in and the order the boot log lists them; keeping
// those three the same is the point of having one list.
#define WP_GAME_PATCH_KEYS(X) \
    /* field                       INI key                   kind            shipped  installer              note */ \
    X(fast_fail_dead_servers,      "FastFailDeadServers",    WP_PK_BOOL,     "1",     wp_patch_gb_install)  /* G-b: retry-storm fail-fast */ \
    X(fix_message_pump,            "FixMessagePump",        WP_PK_BOOL,     "1",     wp_patch_c1_install)  /* C1: dual-Sleep removal in the message pump */ \
    X(disable_crash_upload,        "DisableCrashUpload",    WP_PK_BOOL,     "1",     wp_patch_f3_install)  /* F3: see the header note */ \
    X(lazy_boot_registry,          "LazyBootRegistry",      WP_PK_BOOL,     "1",     wp_patch_b2_install)  /* B2: 695-record registry deferral */ \
    X(fix_event_leak,              "FixEventLeak",          WP_PK_BOOL,     "1",     wp_patch_e1_install)  /* E1: Tspe event-object leak fix */ \
    X(cache_marker_names,          "CacheMarkerNames",      WP_PK_BOOL,     "1",     wp_patch_c2_install)  /* C2: marker-name widen-cache */ \
    X(parallel_asset_decompress,   "ParallelAssetDecompress", WP_PK_BOOL,   "1",     wp_patch_d1_install)  /* D1: Oodle decompress lock narrowing */ \
    X(dump_decoded_oodle,          "DumpDecodedOodle",     WP_PK_BOOL,     "0",     wp_patch_d1_install)  /* D1: TEMPORARY roster diagnostic - ship 0, arm for one validation boot, then remove */ \
    X(fix_moves_init,              "FixMovesInit",          WP_PK_BOOL,     "1",     wp_patch_e2_install)  /* E2: see the header note - NOT the memset */ \
    X(skip_benchmark_probe,        "SkipBenchmarkProbe",    WP_PK_BOOL,     "1",     wp_patch_b4_install)  /* B4: benchmark.dat probe suppression */ \
    X(skip_bink_skip_decode,       "SkipBinkSkipDecode",    WP_PK_BOOL,     "1",     wp_patch_m1_install)  /* M1: drop the skip loop's discarded-frame decode+wait */ \
    X(chainsaw_sfx_fix,            "ChainsawSfxFix",        WP_PK_TRISTATE, "1",     wp_patch_au1_install) /* AU1: 0=off 1=block 2=log-only */ \
    X(clamp_error_name_index,      "ClampErrorNameIndex",   WP_PK_BOOL,     "1",     wp_patch_w15_01_install) /* W15-01: error-name index clamp */ \
    X(clamp_body_part_index,       "ClampBodyPartIndex",    WP_PK_BOOL,     "1",     wp_patch_w15_14_install) /* W15-14: body-part index clamp; hardening - reachability NOT proven */ \
    X(guard_raw_input_failure,     "GuardRawInputFailure",  WP_PK_BOOL,     "1",     wp_patch_w15_02_install) /* W15-02: GetRawInputData failure guard */ \
    X(disable_redirect_follow,     "DisableRedirectFollow", WP_PK_BOOL,     "1",     wp_patch_w16_redirect_install) /* W16-G7: 300..399 band can no longer re-send; hardening */ \
    X(wrap_replay_counter,         "WrapReplayCounter",     WP_PK_BOOL,     "1",     wp_patch_sa5_install)     /* W17-SA5: replay file counter bound to ring writeIdx */ \
    X(mute_gates_first,            "MuteGatesFirst",        WP_PK_BOOL,     "1",     wp_patch_au3_install)    /* W17-AU3: mute gates hoisted above SFX resolvers */ \
    X(skip_dead_movie_cs,          "SkipDeadMovieCs",       WP_PK_BOOL,     "1",     wp_patch_mnest_install)  /* W17-MNEST: net-zero per-frame CS block skipped */ \
    X(d3d12_pso_substitute,        "D3D12PsoSubstitute",    WP_PK_BOOL,     "0",     wp_patch_d3d12_subst_install) /* OPT-IN, ships 0: arm engine-level DXIL blob substitution; inert until a slice owns a shader compiled against a measured root signature */

// Per-key slot numbers, and the table's length. src/ini.cpp needs one "have I
// seen this key already" counter per key, and asking each row for an index
// literal would put a number in the table for the compiler to trust; deriving
// the enum from the same rows means the counters and the fields cannot get out of
// step. WP_GAME_PATCH_KEY_COUNT is the last enumerator, so a count that
// disagrees with the table cannot be written down at all.
enum {
#define WP_PK_IDX_ROW(field, inikey, kind, shipped, installer) WP_KEY_IDX_##field,
    WP_GAME_PATCH_KEYS(WP_PK_IDX_ROW)
#undef WP_PK_IDX_ROW
    WP_GAME_PATCH_KEY_COUNT
};

#endif // WPATCH_PATCHKEYS_H
