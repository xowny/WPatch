// WPatch - entry point and initialisation.
//
// Loaded by the Ultimate ASI Loader (dinput8.dll) that is already present in the
// game directory, which loads every *.asi next to the executable.
//
// DllMain runs under the loader lock, so it does only what is safe there: read
// the INI, open the log, and install hooks if the modules they need are already
// resident. Anything that could need to wait - in particular bink2w64.dll not
// being loaded yet - is handed to a worker thread instead of blocking the loader.
#include "wpatch.h"
#include "patches.h"
#include "patches/net.h"
#include "patches/gfx.h"
#include "d3d12/d3d12.h"
//
// The plugin's own version, and what the scheme is: the middle number is the
// audit WAVE the artifact was cut from, so a log line names the work it came
// from instead of a constant that outlived fourteen waves of changes. It was
// "0.1.0" from the first build through wave 14, which made the startup banner
// unable to say which artifact produced the log - the one job it has.
//
// Bumping it is a deliberate act with one house rule: nothing reads this string
// as a contract. tools/analyze_boot.py parses the banner with RE_BANNER and
// asserts only that SOME version is present (a missing banner means the plugin
// never loaded), and tools/check_log_contract.py renders its own synthetic
// banner value rather than this one so its round-trip test cannot be confounded
// by the real version. The archived logs in analysis/boots/ carry the version
// that was shipping when they were captured and are records, not fixtures - they
// are not rewritten to match this one.
#define WPATCH_VERSION "0.15.0"

// The supported executable. Verified against the real file by
// tools/verify_sites.py, which fails the build if either value drifts.
static const char* WP_HOST_SHA256 =
    "5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4";
static const u32 WP_HOST_SIZE = 60611944u;

static char     g_ini_text[WP_INI_MAX];
static char     g_dir[512];
static char     g_ini_path[600];
static char     g_log_path[600];
static WpConfig g_cfg;
static u32      g_boot_ms = 0;
static i32      g_started = 0;

// --------------------------------------------------------------------- setup
static BOOL read_ini_file(WpIniStats* st) {
    st->truncated = 0;
    HANDLE h = CreateFileA(g_ini_path, WP_GENERIC_READ, WP_FILE_SHARE_READ, WP_NULL,
                           WP_OPEN_EXISTING, 0, WP_NULL);
    if (h == WP_INVALID_HANDLE) {
        wp_logf("ini: not found at %s - every setting takes its compiled default, "
                "which means all patches are OFF", g_ini_path);
        return WP_FALSE;
    }
    i64 size = 0;
    if (!GetFileSizeEx(h, &size) || size <= 0) {
        CloseHandle(h);
        wp_logf("ini: %s is empty or unreadable", g_ini_path);
        return WP_FALSE;
    }
    DWORD want = (size >= (i64)WP_INI_MAX) ? (DWORD)(WP_INI_MAX - 1) : (DWORD)size;
    DWORD got = 0;
    BOOL ok = ReadFile(h, g_ini_text, want, &got, WP_NULL);
    CloseHandle(h);
    if (!ok) {
        wp_logf("ini: read of %s failed", g_ini_path);
        return WP_FALSE;
    }
    g_ini_text[got] = 0;
    st->bytes = got;
    if ((i64)got < size) {
        st->truncated = 1;
        wp_logf("ini: %s is %lld bytes and only the first %u were read; the tail "
                "was ignored", g_ini_path, size, got);
    }
    return WP_TRUE;
}

static void log_game_patches(void) {
    // Names every game-side key that is on, so a user sees the full set without
    // opening the INI, or is told plainly that none are. The names, the fields
    // they are read from and their number all come from the one table
    // (WP_GAME_PATCH_KEYS), so they cannot disagree with each other.
    //
    // There is deliberately no array bound written as a number here. One lived
    // here once: an 11 outlived the C3/SlimRenderClear key it had counted, the
    // spare iteration read `on[10]` past the array and `names[10]` out of .rdata,
    // and the access violation that took inside DllMain was swallowed by the ASI
    // loader - so every install after this line died while the game ran on,
    // unpatched (WPatch.log ended at the SkipMovieNames line, 2026-09-13). A
    // table has no spare iteration to run.
    //
    // 32 bytes per key bounds the buffer without a second number to keep in step:
    // the longest INI key name is 23 characters, and wp_strcpy_z truncates rather
    // than overruns if a future key is ever longer than this allowance.
    char list[WP_GAME_PATCH_KEY_COUNT * 32];
    list[0] = 0;
#define WP_LOG_KEY(field, inikey, kind, shipped, installer) \
    if (g_cfg.field) { \
        usize n = wp_strlen(list); \
        if (n) { wp_strcpy_z(list + n, sizeof(list) - n, ","); n = wp_strlen(list); } \
        wp_strcpy_z(list + n, sizeof(list) - n, inikey); \
    }
    WP_GAME_PATCH_KEYS(WP_LOG_KEY)
#undef WP_LOG_KEY
    if (list[0]) wp_logf("patches: on=%s", list);
    else wp_logf("patches: none on - every game-side patch key is 0 in the INI; "
                 "set one to 1 to enable it");
}

static void log_config(void) {
    // SkipMovieNames is a COUNT here, not the list, and it is the count because
    // that is the question a log reader actually has: was a name list ACTIVE for
    // this boot? wp_movie_matches gives a present list the decision alone, so
    // without the count a `matched=1` on the intro is ambiguous between "it was
    // long" and "it was named" - and the two imply different things when the skip
    // does or does not happen. It is read from the parsed config rather than from
    // the INI on disk, like every other value on this line: the log is the
    // authority on what the game actually loaded, and a disk file is only what
    // someone believes it says. The list itself is on the next line; the count is
    // here because it belongs beside the other switches it qualifies.
    // SkipSplashScreen is off this line (wave-22, 2026-09-27): the field, the %d
    // and the argument went together, so the format string and the argument list
    // are still in step. A `cfg:` line is the authority on what the game loaded,
    // which is the whole reason a retired key is struck from it rather than left
    // printing a constant.
    wp_logf("cfg: Enabled=%d SkipIntroMovies=%d IntroWindowSeconds=%d "
            "SkipMovieNames=%d Diagnostics=%d ConfigVersion=%d",
            g_cfg.enabled, g_cfg.skip_intro_movies, g_cfg.intro_window_seconds,
            wp_name_list_count(g_cfg.skip_movie_names),
            g_cfg.diagnostics, g_cfg.config_version);
    wp_logf("cfg: SkipMovieNames=%S", g_cfg.skip_movie_names);
    log_game_patches();
}

static void log_host(void) {
    u32 ts = 0, sum = 0, img = 0;
    if (wp_host_identity(&ts, &sum, &img)) {
        wp_logf("host: pe timestamp=0x%x checksum=0x%x image_size=0x%x", ts, sum, img);
    } else {
        wp_logf("host: could not read the host PE headers");
    }
    wp_logf("host: supported build size=%u sha256=%s", WP_HOST_SIZE, WP_HOST_SHA256);

    // The version the game declares about itself. Separate from the identity line
    // above on purpose: the timestamp/checksum/size triple identifies the build
    // exactly, while this is the value a person compares against a patch note.
    char game_ver[32];
    if (wp_host_file_version(game_ver, sizeof(game_ver))) {
        wp_logf("host: game version=%s (from the host's RT_VERSION resource)", game_ver);
    } else {
        wp_logf("host: game version=unknown (no readable RT_VERSION resource)");
    }

    char exe[600];
    if (wp_join_path(exe, sizeof(exe), g_dir, "WWE2K23_x64.exe")) {
        HANDLE h = CreateFileA(exe, WP_GENERIC_READ, WP_FILE_SHARE_READ, WP_NULL,
                               WP_OPEN_EXISTING, 0, WP_NULL);
        if (h != WP_INVALID_HANDLE) {
            i64 size = 0;
            GetFileSizeEx(h, &size);
            CloseHandle(h);
            if ((u64)size != (u64)WP_HOST_SIZE) {
                // Not fatal: every hook independently refuses to install if the
                // import table moved. But say it plainly, because "it loaded" and
                // "it is the build this was written for" are different claims.
                wp_logf("host: WARNING executable size %lld does not match the "
                        "supported %u - this is not the build WPatch was verified "
                        "against", size, WP_HOST_SIZE);
            } else {
                // Size only, and the line has to say so. WP_HOST_SHA256 is a
                // compile-time constant and nothing hashes the file at runtime, so
                // a reader must not take this as "the bytes were verified" - they
                // were not, and only tools/verify_sites.py checks them.
                wp_logf("host: executable size matches the supported build (size only - "
                        "the sha256 above is the expected value, not a hash of this "
                        "file)");
            }
        }
    }
}

static void monitor_thread_body(void) {
    // A movie can open and close between status dumps, and BinkClose already logs
    // a per-movie summary. This only adds a couple of coarse snapshots so a log
    // from a session that never reached the menu still says something.
    for (i32 i = 0; i < 18; ++i) {
        Sleep(10000);
        wp_diagf("monitor: t=%ums hooks=%d", GetTickCount() - g_boot_ms,
                 wp_movies_installed());
    }
    wp_logf("monitor: final snapshot at t=%ums", GetTickCount() - g_boot_ms);
    wp_movies_dump_slots();
}

static u32 __stdcall monitor_thread(void*) {
    monitor_thread_body();
    return 0;
}

static u32 __stdcall init_thread(void*) {
    wp_logf("init: worker thread starting (bink2w64.dll was not resident at load)");
    i32 n = wp_movies_install();
    wp_logf("init: hook install finished, %d installed", n);
    wp_status_dump();
    CreateThread(WP_NULL, 0, monitor_thread, WP_NULL, 0, WP_NULL);
    return 0;
}

static void startup(void) {
    g_boot_ms = GetTickCount();

    // First, before anything that could use WP_BARRIER. Resolving this needs only
    // kernel32 and a module the loader has already mapped, so it is safe here.
    wp_seh_init();

    if (!wp_host_dir(g_dir, sizeof(g_dir))) {
        // Without the game directory there is nowhere to put a log, and no INI to
        // read. Nothing can be reported, so do nothing at all rather than guess.
        return;
    }
    wp_join_path(g_ini_path, sizeof(g_ini_path), g_dir, "WPatch.ini");
    wp_join_path(g_log_path, sizeof(g_log_path), g_dir, "WPatch.log");

    if (!wp_log_open(g_log_path)) return;

    wp_logf("WPatch %s", WPATCH_VERSION);
    // No __DATE__/__TIME__ anywhere in the plugin: a clock stamp baked into the
    // binary makes every rebuild a different file, which turns "is the deployed
    // ASI the one I built?" into a question that can never be answered. The link
    // uses /Brepro, so the module's own PE timestamp is derived from its content
    // and is stable across identical builds - that is the build id, and it is
    // logged here so a user's log can be matched to a deployed artifact.
    u32 ts = 0, sum = 0, img = 0;
    if (wp_self_identity(&ts, &sum, &img)) {
        // 0x%08x, not 0x%x: the build id is an IDENTIFIER, and an identifier whose
        // width depends on its value is two different strings for one build. Build
        // 0x04ac8413 printed as "4ac8413" here while the receipt wrote "0x04ac8413",
        // so a reader comparing them as text reported a build mismatching itself.
        // Every earlier build id happened to start with a non-zero nibble and the
        // two forms agreed by luck. checksum and image_size stay unpadded: they
        // are quantities rather than names, and nothing compares them to a
        // fixed-width literal.
        wp_logf("self: build id=0x%08x checksum=0x%x image_size=0x%x", ts, sum, img);
    } else {
        wp_logf("self: could not read WPatch's own PE headers");
    }
    wp_logf("seh: exception handler resolved: %s",
            wp_seh_ready() ? "yes" : "NO - hooks will refuse to install");
    log_host();

    wp_config_defaults(&g_cfg);
    WpIniStats st;
    if (read_ini_file(&st)) {
        wp_ini_parse(g_ini_text, &g_cfg, &st);
        wp_logf("ini: %u bytes, %u keys applied, %u keys ignored, %u comments, "
                "%u inline comments stripped, %u duplicates (first wins)%s",
                st.bytes, st.keys_parsed, st.keys_dropped, st.comments_skipped,
                st.inline_comments_stripped, st.duplicate_keys,
                st.truncated ? ", TRUNCATED" : "");
        if (st.keys_dropped) {
            wp_logf("ini: WARNING %u key(s) had no effect - check for a typo or a "
                    "key placed in the wrong section", st.keys_dropped);
        }
        if (st.duplicate_keys) {
            wp_logf("ini: WARNING %u duplicated key(s) - the first value in the "
                    "file is the one in use", st.duplicate_keys);
        }
    }
    log_config();
    wp_set_diagnostics(g_cfg.diagnostics);

    if (!g_cfg.enabled) {
        wp_logf("cfg: Enabled=0 - no patches installed. Nothing further will be logged.");
        wp_status_set("all patches", WP_ST_OFF, "Enabled=0");
        wp_status_dump();
        return;
    }

    if (g_cfg.diagnostics) {
        // Runs BEFORE wp_movies_configure on purpose: test_session_totals calls
        // wp_movies_configure with a partial config of its own, which writes the
        // live movie globals (g_boot_ms, the window, the movie flags) and drops
        // the slot table. Run here, before any live state exists, so the run
        // cannot corrupt the real config applied on the next line - running it
        // after was the defect the 2026-09-12 addendum calls F2 (Diagnostics=1
        // zeroed the boot clock and turned the fast-forward off mid-session).
        i32 ran = 0;
        // DELIBERATELY NOT calling wp_gfx_census_allow_stress(1) before the run
        // below, and that absence is the point rather than an oversight. The
        // census concurrency stress publishes synthetic entries into the same
        // WP_GFX_CENSUS_MAX table the live census writes to - order 190 of the
        // 256 entries - so running it in the game would have the fake resource
        // pointers fill that table before the renderer had created a single
        // real view, and every genuine target after it would hit the cap and go
        // undescribed. The test host opts in; this process does not.
        //
        // It cannot be inferred from state here either: this run happens before
        // the d3d12 patch below installs the D3D12CreateDevice hook, so g_device
        // is still NULL here exactly as it is in the test host. Only an explicit
        // signal from the host can separate the two, so the flag stays unset.
        i32 failed = wp_selftest_run(&ran);
        wp_logf("selftest: in-game run finished, %d check(s), %d failed", ran, failed);
    }

    wp_movies_configure(&g_cfg, g_boot_ms);

    // Game-side patches (byte patches + detours on the main exe) install
    // before the movie hooks: they modify the boot path itself (B1/B2/B4),
    // so they must be armed before the exe's init runs any further. The exe
    // is already mapped when the ASI loads, and every installer refuses
    // individually on drift, so a refusal here degrades that feature only.

    // Wave-24 scaffolding, not a feature: see src/patches/net.h. Gated on
    // Diagnostics rather than on its own key, so it costs no permanent INI
    // surface, and it is deliberately NOT counted in `applied` - the boot
    // line's "N applied" means patches that change the game, and this
    // changes nothing. Placed here so it is after the Enabled=0 early return
    // and after wp_set_diagnostics, which is what its gate reads.
    // The D3D12 render-target census is scaffolding for the same reason, and on
    // the same gate: Diagnostics, not a key of its own. It is not counted in
    // `applied` either - the census only observes and logs, it changes nothing
    // about how the game renders, so counting it would make the boot line claim
    // a patch that does not exist. What it DOES do is install the slot-guarded
    // hooks, so it does cost something; the guard is what keeps that bounded,
    // and every refusal logs and leaves the feature off.
    if (g_cfg.diagnostics) {
        wp_net_observe_install();
        wp_patch_gfx_install(&g_cfg);
    } else {
        // THE CENSUS WAS NEVER INSTALLED, AND SAYING SO IS THE POINT. The summary
        // at shutdown prints "SUSPENDED" for a zero bind count, which is honest
        // wording but cannot say WHY it is zero - so a boot with Diagnostics=0
        // produces a log that reads exactly like a working census that captured
        // nothing, and the reader goes looking for a hook fault instead of at the
        // key that was off. Every engine-level capture line is downstream of this
        // branch: no device patch, no CreateRootSignature hook, no PSO rows, no
        // root-signature layouts.
        wp_logf("gfx: engine-level capture NOT installed - Diagnostics=0, and the "
                "whole capture path hangs off that key. The shutdown summary will "
                "read SUSPENDED with zero rows, which is this line, not a hook "
                "fault. Set Diagnostics=1 in the game folder's WPatch.ini and "
                "relaunch to capture anything.");
    }

    i32 applied = wp_patches_install(&g_cfg);
    // The table's own length, not a literal: a second copy of the key count is
    // one more thing that can be left behind by an added or removed key, and this
    // arithmetic feeds a user-visible line.
    wp_logf("init: game patches: %d applied, %d skipped (key=0 or refused)",
            applied, WP_GAME_PATCH_KEY_COUNT - applied);

    u8* base = WP_NULL;
    usize size = 0;
    if (wp_module_range("bink2w64.dll", &base, &size)) {
        // Safe to install here: everything the hooks need is already resident.
        i32 n = wp_movies_install();
        wp_logf("init: installed synchronously, %d hook(s)", n);
        wp_status_dump();
    } else {
        wp_logf("init: bink2w64.dll not resident yet - deferring hook install to a "
                "worker thread so the loader lock is not held while waiting");
        if (!CreateThread(WP_NULL, 0, init_thread, WP_NULL, 0, WP_NULL)) {
            wp_status_set("movie fast-forward", WP_ST_FAILED,
                          "could not create the init thread");
            wp_logf("init: FAILED to create the worker thread - no hooks installed");
            wp_status_dump();
            return;
        }
    }

    CreateThread(WP_NULL, 0, monitor_thread, WP_NULL, 0, WP_NULL);
}

// ------------------------------------------------------------------- DllMain
extern "C" BOOL __stdcall DllMain(HMODULE mod, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == 1 /* DLL_PROCESS_ATTACH */) {
        DisableThreadLibraryCalls(mod);
        if (!__atomic_exchange_n(&g_started, 1, __ATOMIC_ACQ_REL)) {
            // Everything here is file I/O and memory writes: no LoadLibrary, no
            // COM, no waiting on another thread, so holding the loader lock for it
            // is safe.
            startup();
        }
    } else if (reason == 0 /* DLL_PROCESS_DETACH */) {
        u32 faults = wp_hook_fault_count();
        u32 probes = wp_fault_probe_count();
        // WHY HERE. wp_gfx_census_dump is the census's totals line - the other
        // half of the evidence to the per-resource "gfx: rtv res=..." lines, and
        // what acceptance gate G6d reads. The function was written, declared in
        // d3d12.h and documented as the shutdown reporter, and NOTHING EVER
        // CALLED IT: grep for census_dump found only the declaration and the
        // definition, and analysis/boots/2026-10-01-w27-census-boot.log contains
        // zero "census:" lines. So the reporting path was dead end to end, and a
        // boot emitted per-resource lines a reader could not sum, because the
        // count of what was being summed was never written.
        //
        // This detach branch and not somewhere else: it is the only place in the
        // plugin that runs after the session's recording has stopped, and it
        // already logs at detach (the two lines below), so a wp_logf call here is
        // established and loader-lock-safe - counters read, log written, no
        // waiting on another thread. Nothing in the census touches D3D12, so
        // there is no device call here to make unsafe under the lock.
        //
        // BEFORE the two shutdown lines, not after. Those read as the session's
        // verdict - what went wrong, faults excluded and counted - and a verdict
        // belongs last, so it stays adjacent to the other teardown dumps below.
        // Putting the census first leaves the largest block of output at the top
        // of the tail, where it is read as part of the census it completes rather
        // than as part of the fault report.
        wp_gfx_census_dump();
        if (probes) {
            // Say it out loud so a session that ran the selftest is not read as a
            // session that hit a real fault.
            wp_logf("shutdown: %u deliberate selftest probe fault(s) excluded; "
                    "hook faults seen this session: %u", probes, faults);
        } else {
            wp_logf("shutdown: hook faults seen this session: %u", faults);
        }
        wp_movies_dump_slots();
        wp_status_dump();
        wp_log_close();
    }
    return WP_TRUE;
}
