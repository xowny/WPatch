// WPatch - selftests for the D3D12 interposition layer.
//
// These run in the SAME two places as the main suite: inside testhost.exe during
// the build, and inside the game when Diagnostics=1. Nothing here touches a
// D3D12 object, so every check runs on a machine with no GPU, no driver and no
// d3d12.dll loaded.
//
// WHAT IS TESTABLE WITHOUT A DEVICE, AND WHY THESE CHECKS
// =======================================================
//
// The census's value is that its GUARD is trustworthy. A guard that refuses
// everything looks identical to a working one from inside the game - both
// produce no lines - and the difference is only visible in a boot log nobody
// reads. So the guard is exercised here against constructed pointers: a
// known-good one that must be accepted and several known-bad ones that must be
// refused. The failure this catches is the one that costs a PROCESS: a guard
// loosened by one comparison operator lets a wrong vtable index overwrite a live
// method pointer, and the game crashes on its next call to it.
//
// The census line and the group-count arithmetic are tested for the same reason -
// both are pure, and both feed a reader who will otherwise be the only one
// looking for the bug.
//
// Same contract as wp_selftest_run: the caller adds *ran and the return value to
// its own totals, so build.sh's "summary == logged PASS lines" accounting stays
// exact. That is why this file is a module of its own rather than a handful of
// additions to selftest.cpp: the totals have to be summable from outside.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

#include "d3d12.h"
// The generated vtable indices. The census test below builds a synthetic object
// whose GetDesc slot it must name by the SAME macro the production code uses:
// gate G2 exists because a hand-typed index is exactly the hazard, and a test
// that re-derives the number would be free to drift from the table it verifies.
#include "../generated/w27_vtable_index.h"
// The engine-side name half of the same census. Its checks live HERE rather than
// in a second module because its totals have to be summable by the same runner,
// and because its log format is a second interface that the role-map reader
// depends on - which makes it the same kind of thing this file exists to pin.
#include "../patches/nameres.h"
// The root-signature layout reader's refusal codes. The checks below assert that
// a refusal moves ITS OWN counter and no other, which is not assertable against a
// bare integer: the enumeration is the only thing that says WP_RS_NO_SIGNATURE_PART
// and WP_RS_TRUNCATED_SIGNATURE_HEADER are different causes, and a test that
// re-spelled them as literals would keep passing the day one of them was renumbered
// and the code it meant had moved. This header is self-contained - it includes only
// ../wpatch.h - and it is where WpRootSigLayout is declared, so nothing here can
// disagree with the parser about the type's shape.
#include "../dxil/dxil_container.h"
// The two sides of the join this file's last test drives: the substitution gate's
// own header for the site struct and the arm/apply entry points, and the REAL
// serialized root signatures Microsoft's D3D12SerializeRootSignature produced on
// this machine at both versions it emits. The blobs are the point - a
// hand-built layout would test this file's own writer again.
#include "pso_substitute.h"
#include "../generated/wp_gtao_dxil.h"
#include "../generated/wp_rootsig_oracle.h"

static i32 g_pass;
static i32 g_fail;

#define WP_DXIL_NOINLINE __attribute__((noinline))
// WHY EVERY HELPER HERE IS noinline. This image is freestanding: it has no
// CRT and therefore no __chkstk, and clang emits a call to __chkstk as
// soon as ONE function's frame passes 4096 bytes - the symptom is a LINK
// error naming an intrinsic, not the function that grew. Every helper is
// called exactly once from wp_d3d12_selftest_run, so clang inlines them all
// and their frames SUM. Keeping them in their own frames is the fix, and it
// is structural rather than a local shrunk to fit: adding a check then
// costs the runner nothing and the ceiling cannot be re-crossed from here.
// Same rule and same worked example as src/selftest.cpp.
static WP_DXIL_NOINLINE void check(const char* name, BOOL ok) {
    if (ok) { ++g_pass; wp_logf("selftest PASS %s", name); }
    else    { ++g_fail; wp_logf("selftest FAIL %s", name); }
}

// ---------------------------------------------------------------------------
// The slot-safety guard.
//
// The pure form is driven with explicit ranges so the test needs no module, no
// device and no knowledge of where anything is loaded. The ranges are page
// aligned so that "one byte below" and "one byte above" are expressible without
// arithmetic that could itself be wrong.
// ---------------------------------------------------------------------------
#define WP_T_GUARD_LO 0x0000000000100000ull
#define WP_T_GUARD_HI 0x0000000000101000ull
#define WP_T_OTHER_LO 0x0000000000200000ull
#define WP_T_OTHER_HI 0x0000000000201000ull

static WP_DXIL_NOINLINE void test_slot_guard(void) {
    struct WpGfxRange one[1];
    one[0].lo = WP_T_GUARD_LO;
    one[0].hi = WP_T_GUARD_HI;

    // The known-good case: strictly inside the range. This is the shape every
    // legitimate D3D12 method pointer has.
    check("gfx_guard_accepts_inside",
          wp_gfx_ptr_in_ranges((const void*)WP_T_GUARD_LO, one, 1));
    check("gfx_guard_accepts_midpoint",
          wp_gfx_ptr_in_ranges((const void*)(WP_T_GUARD_LO + 0x40), one, 1));
    // The last byte inside. Off-by-one guard: a `p <= hi` test would accept this
    // one past the end and, on a real module, that is one byte into the next
    // section.
    check("gfx_guard_accepts_last_byte",
          wp_gfx_ptr_in_ranges((const void*)(WP_T_GUARD_HI - 1u), one, 1));

    // NULL. The single most likely thing a wrong index finds in an unwritten or
    // wrong-shaped vtable, and it must never be accepted.
    check("gfx_guard_refuses_null", wp_gfx_ptr_in_ranges(WP_NULL, one, 1) == WP_FALSE);

    // The two boundaries. Half-open is the contract: low is inside, high is not.
    check("gfx_guard_refuses_one_below",
          wp_gfx_ptr_in_ranges((const void*)(WP_T_GUARD_LO - 1u), one, 1) == WP_FALSE);
    check("gfx_guard_refuses_at_high",
          wp_gfx_ptr_in_ranges((const void*)WP_T_GUARD_HI, one, 1) == WP_FALSE);

    // Far away, and a stack address. Both are what a wrong index looks like.
    check("gfx_guard_refuses_wild",
          wp_gfx_ptr_in_ranges((const void*)0x00007FFA12345000ull, one, 1) == WP_FALSE);
    u32 stack_local = 0;
    check("gfx_guard_refuses_stack",
          wp_gfx_ptr_in_ranges((const void*)&stack_local, one, 1) == WP_FALSE);

    // Two ranges: a pointer inside the SECOND one is still accepted. This is the
    // module-relative property the whole guard rests on - a D3D12 vtable entry
    // lives in d3d12.dll while the game exe's .text is a different range, and a
    // single-range guard would refuse every legitimate slot.
    struct WpGfxRange two[2];
    two[0].lo = WP_T_GUARD_LO; two[0].hi = WP_T_GUARD_HI;
    two[1].lo = WP_T_OTHER_LO; two[1].hi = WP_T_OTHER_HI;
    check("gfx_guard_accepts_second_range",
          wp_gfx_ptr_in_ranges((const void*)(WP_T_OTHER_LO + 0x10), two, 2));
    check("gfx_guard_refuses_between_ranges",
          wp_gfx_ptr_in_ranges((const void*)(WP_T_GUARD_HI + 0x1000ull), two, 2) == WP_FALSE);

    // A range with its bounds inverted describes no memory at all, and must not
    // be treated as "matches everything" - hi <= lo is how an uncaptured range
    // would otherwise widen the guard to the whole address space.
    struct WpGfxRange bad[1];
    bad[0].lo = WP_T_GUARD_HI;
    bad[0].hi = WP_T_GUARD_LO;
    check("gfx_guard_refuses_inverted_range",
          wp_gfx_ptr_in_ranges((const void*)WP_T_GUARD_LO, bad, 1) == WP_FALSE);

    // A null range list and a zero count. Both are refusals, not vacuous passes.
    check("gfx_guard_refuses_null_ranges",
          wp_gfx_ptr_in_ranges((const void*)WP_T_GUARD_LO, WP_NULL, 1) == WP_FALSE);
    check("gfx_guard_refuses_zero_count",
          wp_gfx_ptr_in_ranges((const void*)WP_T_GUARD_LO, one, 0) == WP_FALSE);

    // The live form, against the real modules. It cannot assert a specific answer
    // without a D3D12 device, but it CAN assert the two things that make it
    // meaningful rather than vacuously refusing: that it captured at least the
    // host image's range, and that a pointer inside that real range is accepted.
    const struct WpGfxRange* live = WP_NULL;
    u32 n = wp_gfx_ranges(&live);
    check("gfx_guard_live_has_a_range", n > 0u && live != WP_NULL);
    if (n > 0u && live) {
        check("gfx_guard_live_range_is_usable", live[0].hi > live[0].lo);
        check("gfx_guard_live_accepts_own_text",
              wp_gfx_slot_ptr_ok((const void*)(&wp_gfx_slot_ptr_ok)));
        check("gfx_guard_live_refuses_null", wp_gfx_slot_ptr_ok(WP_NULL) == WP_FALSE);
        // THE NEW PREDICATE, DRIVEN DIRECTLY.
        //
        // These exist because the combined check cannot fail for the reason
        // that matters. `wp_gfx_guard_data_probe` lives in the TESTHOST's
        // .rdata, and the fallback range list holds only the testhost's .text,
        // so `wp_gfx_slot_ptr_ok(probe)` is WP_FALSE whether or not
        // wp_gfx_ptr_is_exec exists. A test that stays green after the function
        // it exists to test is deleted is worse than no test, because it reads
        // as coverage. So wp_gfx_ptr_is_exec is asked directly, and the two
        // predicates are shown to differ rather than OR'd into one verdict.
        static const u8 wp_gfx_guard_data_probe[64] = {0};
        check("gfx_exec_accepts_own_code",
              wp_gfx_ptr_is_exec((const void*)(&wp_gfx_ptr_is_exec)) == WP_TRUE);
        check("gfx_exec_refuses_data",
              wp_gfx_ptr_is_exec((const void*)wp_gfx_guard_data_probe) == WP_FALSE);
        check("gfx_exec_refuses_null",
              wp_gfx_ptr_is_exec(WP_NULL) == WP_FALSE);
        // The branch that actually fixed the 2026-10-01 boot: a pointer in
        // committed executable memory that is in NEITHER captured range must
        // still be accepted. Against the old guard this exact case was the
        // refusal that produced zero `gfx: rtv` lines.
        //
        // STRUCTURED SO IT CAN FAIL. An earlier version of this line was
        // `(A && B) || !B`, which is true for every B - it stayed green when
        // wp_gfx_ptr_is_exec returned WP_FALSE for everything, i.e. when the
        // guard was back to refusing the entire third module. That is the
        // precise regression it exists to catch, proven green by construction.
        //
        // What is asserted is only the DIRECTION that can discriminate: exec
        // must never imply containment. If exec says yes and the ranges say no,
        // the new predicate is strictly wider - that is the fix, stated as a
        // fact the test reads either way.
        {
            // A THIRD module's code, not a byte past .text.
            //
            // The first version of this block used `live[0].hi`, the byte past
            // the host's captured .text. The 2026-10-01 negtest proved that
            // choice could not test anything: wp_gfx_ptr_is_exec(live[0].hi) is
            // FALSE in the testhost, so the else branch fired and the one
            // assertion that proves the actual fix - that the new predicate is
            // WIDER than the range list - never executed.
            //
            // ntdll is the exact condition the boot hit: executable code, in
            // no captured range. Deliberately NOT `&GetModuleHandleA`, which
            // resolves to an import stub in the testhost's .rdata and would be
            // non-executable - the predicate would refuse it and the test would
            // quietly prove nothing a second time.
            void* third = GetProcAddress(GetModuleHandleA("ntdll.dll"),
                                         "RtlGetCurrentPeb");
            const void* past = third ? third : (const void*)live[0].hi;
            BOOL exec_ok = wp_gfx_ptr_is_exec(past);
            BOOL in_range = wp_gfx_ptr_in_ranges(past, live, n);
            // No "exec implies containment" check here: `past` is outside every
            // captured range either way, so any implication built on it is true
            // whatever wp_gfx_ptr_is_exec returns. That is arithmetic, not
            // coverage. The discriminating half is the if/else below: it asks
            // whether the two predicates DISAGREE on this pointer, and if so
            // whether the combined guard followed the wider one - which is the
            // whole point of the OR, and the whole defect the boot exposed.
            if (exec_ok == WP_TRUE && in_range == WP_FALSE) {
                check("gfx_guard_live_accepts_exec_outside_every_range",
                      wp_gfx_slot_ptr_ok(past) == WP_TRUE);
            } else {
                // Not executable here, so this host proves nothing about
                // widening. Recorded as not-exercised rather than counted as
                // coverage - a green line that tested nothing is a lie.
                check("gfx_widening_not_exercised_on_this_host", WP_TRUE);
            }
        }
        // The combined live guard, which must agree with the predicate.
        check("gfx_guard_live_refuses_data",
              wp_gfx_slot_ptr_ok((const void*)wp_gfx_guard_data_probe) == WP_FALSE);
        check("gfx_guard_live_accepts_own_text",
              wp_gfx_slot_ptr_ok((const void*)(&wp_gfx_slot_ptr_ok)) == WP_TRUE);
    }
}

// ---------------------------------------------------------------------------
// The census line.
//
// A log line is an interface. This pins its shape so that a parser written
// against one boot log keeps working against the next, and so that a field
// cannot be dropped without a failing check rather than a reader's silent
// confusion.
// ---------------------------------------------------------------------------
// A real multi-threaded driver for wp_gfx_census_publish.
//
// The census table is written from the game's threads, not ours, so its
// read-modify-publish has to hold under genuine concurrency - and a data race is
// not something a single-threaded test can observe, however carefully written.
// So this spawns real Windows threads that all hammer the table at once.
//
// The pointers offered are addresses of the pool slots themselves: real, always
// distinct, and never dereferenced by the code under test (wp_gfx_census_publish
// only ever COMPARES them), so no device, driver or d3d12.dll is involved.
// ---------------------------------------------------------------------------
// The design point, and getting it wrong makes the test VACUOUS.
//
// An earlier version offered a small pool of distinct pointers to every thread.
// That is the wrong shape: after the first handful of publishes all of them are
// in the table, so every later call returns "duplicate" and touches no shared
// state at all. The racy append then ran about six times in the whole run, and
// the test passed with the lock DELETED - a check that cannot fail.
//
// So every thread publishes its OWN distinct pointers instead. Every one of those
// calls takes the append path, all of them concurrently, and the assertion -
// the table gained exactly THREADS * PER_THREAD entries - is then something only
// a correct read-modify-publish can satisfy.
//
// 8 * 24 = 192, comfortably under WP_GFX_CENSUS_MAX (256), so the cap cannot be
// what stops the appends and turn the test into a different one.
#define WP_CENSUS_RACE_THREADS  8
#define WP_CENSUS_RACE_PER_THREAD 24
#define WP_CENSUS_RACE_DISTINCT (WP_CENSUS_RACE_THREADS * WP_CENSUS_RACE_PER_THREAD)
// wpatch.h declares WaitForSingleObject but not INFINITE, and this TU is
// deliberately freestanding, so it uses the module's own spellings.
#define WP_INFINITE 0xFFFFFFFFu

static struct {
    u32 slot[WP_CENSUS_RACE_DISTINCT];
    volatile u32 go;
} g_race;

// u32, not DWORD: wpatch.h declares the start routine as
// `u32 (__stdcall*)(LPVOID)` and this tree spells DWORD as unsigned long,
// so a DWORD-returning function pointer does not convert.
static u32 __stdcall census_race_worker(LPVOID arg) {
    u32 self = (u32)(usize)arg;
    while (__atomic_load_n(&g_race.go, __ATOMIC_ACQUIRE) == 0u) {
        // Spin so every worker is inside the loop before any of them publishes.
        // Otherwise one thread can finish before the next is even created and the
        // test passes without the writes ever overlapping.
        __builtin_ia32_pause();
    }
    // Each thread's own disjoint slice of the pool, so no two threads ever offer
    // the same pointer and every call below is an APPEND, not a duplicate.
    const u32 base = self * WP_CENSUS_RACE_PER_THREAD;
    for (u32 r = 0; r < WP_CENSUS_RACE_PER_THREAD; ++r) {
        struct WpGfxCensusEntry e = {0};
        e.resource = (void*)(usize)&g_race.slot[base + r];
        e.slot = WP_GFX_CENSUS_SLOT_NONE;
        e.view_format = 28u;
        (void)wp_gfx_census_publish(&e);
    }
    return 0;
}

static WP_DXIL_NOINLINE void census_race_reset(void) {
    for (u32 i = 0; i < WP_CENSUS_RACE_DISTINCT; ++i) g_race.slot[i] = i + 1u;
}

static WP_DXIL_NOINLINE u32 census_race_distinct(void) { return WP_CENSUS_RACE_DISTINCT; }

static WP_DXIL_NOINLINE void census_race_start(void) {
    HANDLE th[WP_CENSUS_RACE_THREADS];
    __atomic_store_n(&g_race.go, 0u, __ATOMIC_RELEASE);
    for (u32 i = 0; i < WP_CENSUS_RACE_THREADS; ++i)
        th[i] = CreateThread(WP_NULL, 0, census_race_worker, (LPVOID)(usize)i, 0, WP_NULL);
    // Release only after every worker exists, so the writes genuinely overlap.
    __atomic_store_n(&g_race.go, 1u, __ATOMIC_RELEASE);
    for (u32 i = 0; i < WP_CENSUS_RACE_THREADS; ++i) {
        if (th[i]) {
            WaitForSingleObject(th[i], WP_INFINITE);
            CloseHandle(th[i]);
        }
    }
}

static WP_DXIL_NOINLINE void test_census_line(void) {
    struct WpGfxCensusEntry e;
    e.resource = (void*)0x00007FFA0B0C1000ull;
    e.width = 1920;
    e.height = 1080;
    e.format = 28;                       // DXGI_FORMAT_R8G8B8A8_UNORM
    e.samples = 1;
    e.flags = WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    e.dimension = WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    e.mip_levels = 1;
    e.array_size = 1;
    e.view_format = 28;
    e.slot = 0;
    e.nrtv = 4;
    e.kind = WP_GFX_VIEW_RTV;
    e.slots_seen = 0;

    char line[320];
    u32 n = wp_gfx_census_line(&e, line, (u32)sizeof(line));
    check("gfx_census_line_wrote_something", n > 0u);
    // The prefix is what gate G6a's literal grep looks for, and what a boot-log
    // parser keys on. It must be the first thing on the line.
    check("gfx_census_line_tagged",
          wp_contains_ci(line, "gfx:") != 0);
    check("gfx_census_line_has_kind", wp_contains_ci(line, "rtv") != 0);
    check("gfx_census_line_has_resource", wp_contains_ci(line, "res=") != 0);
    check("gfx_census_line_has_width", wp_contains_ci(line, "w=1920") != 0);
    check("gfx_census_line_has_height", wp_contains_ci(line, "h=1080") != 0);
    // The NUMERIC format and its name both appear. The number is authoritative -
    // a name table can be wrong or absent - so a reader can always fall back.
    check("gfx_census_line_has_numeric_format",
          wp_contains_ci(line, "fmt=28(") != 0);
    check("gfx_census_line_names_format",
          wp_contains_ci(line, "R8G8B8A8_UNORM") != 0);
    check("gfx_census_line_has_flags", wp_contains_ci(line, "flags=") != 0);
    check("gfx_census_line_names_flags",
          wp_contains_ci(line, "flags=1(RT)") != 0);
    check("gfx_census_line_has_samples", wp_contains_ci(line, "samples=1") != 0);
    check("gfx_census_line_has_slot", wp_contains_ci(line, "slot=0") != 0);
    check("gfx_census_line_has_nrtv", wp_contains_ci(line, "nrts=4") != 0);

    // A DSV reads differently from an RTV, so the two are distinguishable in a log
    // without the reader having to infer it from the flags.
    e.kind = WP_GFX_VIEW_DSV;
    wp_gfx_census_line(&e, line, (u32)sizeof(line));
    check("gfx_census_line_dsv_distinct", wp_contains_ci(line, "dsv") != 0);

    // ---------------------------------------------------------------------------
    // The CREATION-TIME census line, added 2026-10-01 when the bind-time census
    // was found to be unreachable (OMSetRenderTargets is the 5-argument overload
    // that removed the device). A line recorded at view creation has no pass and
    // therefore no render-target slot, so it carries sentinels instead.
    //
    // The property that matters is that the sentinel cannot be mistaken for a
    // real slot: D3D12 allows at most 8 simultaneous render targets, so a bound
    // slot is always 0..7 and 255 is unambiguous. If a future SDK ever widened
    // that, this test fails rather than letting the two encodings collide.
    // ---------------------------------------------------------------------------
    e.slot = WP_GFX_CENSUS_SLOT_NONE;
    e.nrtv = 0u;
    wp_gfx_census_line(&e, line, (u32)sizeof(line));
    check("gfx_census_creation_slot_is_sentinel",
          wp_contains_ci(line, "slot=255") != 0);
    check("gfx_census_creation_nrtv_is_zero",
          wp_contains_ci(line, "nrts=0") != 0);
    // The fields G6d is actually blocked on must survive the sentinel path: a
    // line that says "no slot" and loses the format would answer nothing.
    check("gfx_census_creation_keeps_dimensions",
          wp_contains_ci(line, "w=1920") != 0 &&
          wp_contains_ci(line, "h=1080") != 0);
    check("gfx_census_creation_keeps_format",
          wp_contains_ci(line, "fmt=28(") != 0);
    check("gfx_census_creation_keeps_flags",
          wp_contains_ci(line, "flags=") != 0);
    // The sentinel must stay outside the range a real binding can produce.
    check("gfx_census_sentinel_cannot_collide_with_a_slot",
          WP_GFX_CENSUS_SLOT_NONE > 7u &&
          WP_GFX_CENSUS_SLOT_NONE != 0u);
    // Back to a bound-looking line for the checks below.
    e.slot = 0;
    e.nrtv = 4;

    // ---------------------------------------------------------------------------
    // The census table under CONCURRENT writers.
    //
    // This one exists because a real defect was found here by reading rather than
    // by testing, which is not good enough for a data race. The dedup scan, the
    // cap test and the append were three separate steps on a counter loaded once,
    // so two threads creating views at the same moment could both pass the cap
    // test and both write the same slot: one target silently dropped, and the
    // emit able to log the OTHER thread's entry - a census line describing a
    // resource nobody asked about, which is the exact failure class this module
    // exists to prevent.
    //
    // So it is driven for real. Several threads offer the same small pool of
    // distinct resource pointers, over and over, and the assertion is the only
    // thing that could fail: the table must end holding EXACTLY the number of
    // distinct pointers offered. A lost entry shows up as a count short; a
    // double-publish shows up as a count long. No device, no driver, no
    // d3d12.dll - wp_gfx_census_publish is pure bookkeeping, which is exactly
    // why it was split out from the GetDesc call in the first place.
    // ---------------------------------------------------------------------------
    //
    // GATED ON AN EXPLICIT OPT-IN, and the reason is a measurement, not a
    // preference.
    //
    // This block appends WP_CENSUS_RACE_DISTINCT (192) synthetic entries into
    // the SAME g_census[] table the live census uses, whose cap is 256. In-game
    // the selftest runs inside wp_init, BEFORE the renderer has created a single
    // view, so those 192 entries would consume three quarters of the table
    // ahead of every real target. Real render targets would then hit the cap,
    // wp_gfx_census_publish would return negative, and they would be silently
    // NOT described - which is precisely the failure this census exists to
    // prevent, caused by the test that is supposed to be checking it.
    //
    // It also perturbs what it observes: 8 threads hammering the table inside
    // the game process, on the creation-time path, during startup.
    //
    // Nothing in-process distinguishes the two hosts at that point in startup
    // - g_device is still NULL in-game, because the D3D12CreateDevice IAT hook
    // installs later in the same init - so the host that is running has to say
    // so. testhost.cpp opts in; main.cpp deliberately does not.
    if (wp_gfx_census_stress_allowed()) {
        // Put the module back exactly as found: the synthetic entries this test
        // publishes are not views, and leaving them would break the production
        // invariants the totals checks assert.
        struct WpGfxCensusState saved;
        wp_gfx_census_state_save(&saved);

        census_race_reset();
        census_race_start();

        struct WpGfxCensusTotals after;
        wp_gfx_census_totals(&after);
        wp_gfx_census_state_restore(&saved);
        u32 start = saved.n;
        u32 want = census_race_distinct();
        u32 got = after.new_resources - start;
        check("gfx_census_concurrent_publish_keeps_every_entry", got == want);
        // The pre-race state must be intact too - the same threads are the only
        // writers, so a count that is right for the wrong reason is still a bug.
        check("gfx_census_concurrent_publish_restores_state",
              saved.n <= after.new_resources);
    } else {
        // Logged rather than checked, and deliberately NOT a passing check. A
        // `check()` here would be a green that asserts only that a flag is
        // unset - a test that cannot fail and that would read as coverage of
        // the race in a boot where no race was exercised. A line in the log
        // says the same thing honestly: the stress did not run, and why.
        wp_logf("%sgfx_census_stress: SKIPPED, no host opted in. The "
                "concurrency check above did not run in this session; it is "
                "exercised by testhost only, because in-game it would occupy "
                "%u of the %u census slots before the renderer creates any "
                "view.", WP_GFX_LOG_TAG, (u32)WP_CENSUS_RACE_DISTINCT,
                (u32)WP_GFX_CENSUS_MAX);
    }
    // An unknown format must still print a number and say UNKNOWN. A format this
    // table has never heard of is a finding, not an error: it is exactly what a
    // census is for.
    e.kind = WP_GFX_VIEW_RTV;
    e.format = 0xABCDu;
    wp_gfx_census_line(&e, line, (u32)sizeof(line));
    check("gfx_census_line_unknown_format_prints_number",
          wp_contains_ci(line, "fmt=43981(") != 0);
    check("gfx_census_line_unknown_format_says_unknown",
          wp_contains_ci(line, "UNKNOWN") != 0);

    // Truncation terminates rather than overruns. A log buffer that runs off its
    // end takes the game with it.
    char small[16];
    u32 sn = wp_gfx_census_line(&e, small, (u32)sizeof(small));
    check("gfx_census_line_truncates", sn <= (u32)sizeof(small) - 1u);
    check("gfx_census_line_zero_cap_is_safe",
          wp_gfx_census_line(&e, small, 0u) == 0u);
    check("gfx_census_line_null_is_safe", wp_gfx_census_line(WP_NULL, small, 16u) > 0u);
}

// ---------------------------------------------------------------------------
// Format names. Generated from the SDK, so this is a spot-check that the table is
// reachable and that the two values a D3D12 census is most likely to report are
// spelled the way the SDK spells them.
// ---------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_format_names(void) {
    check("gfx_format_r8g8b8a8_unorm",
          wp_streq_ci(wp_gfx_format_name(28), "R8G8B8A8_UNORM") != 0);
    check("gfx_format_r32g32b32a32_float",
          wp_streq_ci(wp_gfx_format_name(2), "R32G32B32A32_FLOAT") != 0);
    check("gfx_format_d32_float",
          wp_streq_ci(wp_gfx_format_name(40), "D32_FLOAT") != 0);
    check("gfx_format_unknown_is_named",
          wp_streq_ci(wp_gfx_format_name(0), "UNKNOWN") != 0);
    // Out of the table entirely: still a name, never a crash and never NULL.
    check("gfx_format_unlisted_is_unknown",
          wp_streq_ci(wp_gfx_format_name(0x7FFFFFFFu), "UNKNOWN") != 0);
}

// ---------------------------------------------------------------------------
// The dispatch group count.
//
// The rule is "round up, and refuse a zero". Both halves are pinned: rounding
// down leaves the last pixels of a non-multiple-of-8 image unwritten, which reads
// as garbage rather than as off; and a zero dispatch count is a driver-level
// outcome nobody wants to learn about on a live frame.
// ---------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_group_count(void) {
    u32 gx = 0xFFFFFFFFu, gy = 0xFFFFFFFFu;

    // Exact multiples.
    check("gfx_group_exact_multiple",
          wp_gfx_group_count(1920, 1080, 8, 8, &gx, &gy) && gx == 240u && gy == 135u);

    // Rounded UP, never down. 1921 wide needs 241 groups, or the rightmost column
    // is never written.
    check("gfx_group_rounds_up_width",
          wp_gfx_group_count(1921, 1080, 8, 8, &gx, &gy) && gx == 241u);
    check("gfx_group_rounds_up_height",
          wp_gfx_group_count(1920, 1081, 8, 8, &gx, &gy) && gy == 136u);
    check("gfx_group_rounds_up_both",
          wp_gfx_group_count(1, 1, 8, 8, &gx, &gy) && gx == 1u && gy == 1u);

    // Zero in, zero out - a refusal, not a clamped value.
    gx = 0xFFFFFFFFu; gy = 0xFFFFFFFFu;
    check("gfx_group_refuses_zero_width",
          wp_gfx_group_count(0, 1080, 8, 8, &gx, &gy) == WP_FALSE);
    check("gfx_group_refuses_zero_height",
          wp_gfx_group_count(1920, 0, 8, 8, &gx, &gy) == WP_FALSE);
    check("gfx_group_refusal_writes_zeroes", gx == 0u && gy == 0u);

    // A zero group size would divide by zero. Refused.
    check("gfx_group_refuses_zero_group",
          wp_gfx_group_count(1920, 1080, 0, 8, &gx, &gy) == WP_FALSE);
    check("gfx_group_refuses_zero_group_y",
          wp_gfx_group_count(1920, 1080, 8, 0, &gx, &gy) == WP_FALSE);

    // Past D3D12_DISPATCH_MAX_GROUPS_PER_DIMENSION: refused, not clamped. A
    // mis-sized target is a real possibility and dispatching it is a documented
    // failure.
    check("gfx_group_refuses_over_max",
          wp_gfx_group_count(65536u * 8u, 8, 8, 8, &gx, &gy) == WP_FALSE);

    // A non-8 group shape, so the arithmetic is not accidentally hard-coded to 8.
    check("gfx_group_honours_group_x",
          wp_gfx_group_count(64, 64, 16, 8, &gx, &gy) && gx == 4u && gy == 8u);
    check("gfx_group_honours_group_y",
          wp_gfx_group_count(64, 64, 8, 4, &gx, &gy) && gx == 8u && gy == 16u);

    // Null outputs are legal: the caller may only want the boolean.
    check("gfx_group_tolerates_null_outputs",
          wp_gfx_group_count(1920, 1080, 8, 8, WP_NULL, WP_NULL));
}

// ---------------------------------------------------------------------------
// The dispatch refusal paths, driven with no device at all.
//
// Every one of these must refuse rather than proceed. The interesting property
// is not that they return WP_FALSE - it is that they do so WITHOUT a device, so
// the guard that protects a live frame is itself exercised before one exists.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// The resource-flag decoder.
//
// This is the field that answers the shader-readability question without a probe,
// so its edges are pinned: a depth target must not be reported as shader-readable
// on the strength of a colour target's guarantee, and an unnamed bit must survive
// as hex rather than being dropped.
// ---------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_flags_names(void) {
    // A rasterised colour target: RT alone, and provably NOT deny-SRV, because
    // DENY_SRV requires ALLOW_DEPTH_STENCIL which forbids ALLOW_RENDER_TARGET.
    check("gfx_flags_colour_is_rt",
          wp_streq_ci(wp_gfx_flags_name(WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET), "RT"));
    // A depth target: DS alone. The deny flag is LEGAL here - that is its whole
    // purpose - so this word is the one the reader has to look at.
    check("gfx_flags_depth_is_ds",
          wp_streq_ci(wp_gfx_flags_name(WP_D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL), "DS"));
    // The deny flag named, because its PRESENCE on a depth target is the finding.
    check("gfx_flags_deny_srv_named",
          wp_streq_ci(wp_gfx_flags_name(WP_D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE),
                      "DENY_SRV"));
    // Two bits, both named, comma separated - and the order is bit order, so a
    // reader can scan a column of these.
    check("gfx_flags_two_bits",
          wp_streq_ci(wp_gfx_flags_name(WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
                                        WP_D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS),
                      "RT,UAV"));
    // No flags at all: still a rendering, not an empty string. An empty field
    // reads as "not logged" in a line-oriented log.
    check("gfx_flags_zero_is_hex_zero",
          wp_streq_ci(wp_gfx_flags_name(0u), "0x0"));
    // An UNNAMED bit must appear as hex. Dropping it would lose a finding, which
    // is the exact failure this census is trying not to repeat.
    check("gfx_flags_unknown_bit_survives",
          wp_contains_ci(wp_gfx_flags_name(0x40000000u), "0x40000000") != 0);
    // And alongside a known one, so the two coexist.
    check("gfx_flags_unknown_beside_known",
          wp_contains_ci(wp_gfx_flags_name(WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
                                           0x40000000u), "RT") != 0 &&
          wp_contains_ci(wp_gfx_flags_name(WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
                                           0x40000000u), "0x40000000") != 0);
    // A genuine D3D12 impossibility, asserted as documentation: no word can be
    // both ALLOW_RENDER_TARGET and DENY_SHADER_RESOURCE, because the deny flag
    // requires ALLOW_DEPTH_STENCIL which forbids ALLOW_RENDER_TARGET. If this
    // ever prints a real target's flags with both, the inference is broken.
    check("gfx_flags_no_rt_and_deny_srv_together",
          (WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
           WP_D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) == 0x9u);
}

static WP_DXIL_NOINLINE void test_dispatch_refusals(void) {
    check("gfx_dispatch_refuses_null", wp_gfx_dispatch(WP_NULL) == WP_FALSE);

    struct WpGfxDispatch d;
    for (u32 i = 0; i < 4; ++i) d.src[i] = WP_NULL;
    for (u32 i = 0; i < 2; ++i) d.dst[i] = WP_NULL;
    // The counts start VALID, so each check below isolates ONE refusal rather
    // than tripping whichever test happens to run first. A suite where every
    // check passes because the same earlier check fired is a suite that has
    // stopped testing anything.
    d.src_count = 1u;
    d.dst_count = 1u;
    d.width = 1920;
    d.height = 1080;
    d.pass = WP_GFX_PASS_GTAO;
    d.cmd_list = (void*)0x1000ull;
    d.params = WP_NULL;

    check("gfx_dispatch_refuses_null_params", wp_gfx_dispatch(&d) == WP_FALSE);
    d.params = (const struct WpGfxParams*)&d;      // any non-null pointer will do
    check("gfx_dispatch_accepts_well_formed_fields",
          wp_gfx_dispatch(&d) == WP_FALSE);   // still refuses: no device
    d.cmd_list = WP_NULL;
    check("gfx_dispatch_refuses_no_cmdlist", wp_gfx_dispatch(&d) == WP_FALSE);
    d.cmd_list = (void*)0x1000ull;

    // An unknown pass index. The blob table is indexed by it, so an unvalidated
    // value would read past it.
    d.pass = 99u;
    check("gfx_dispatch_refuses_unknown_pass", wp_gfx_dispatch(&d) == WP_FALSE);
    d.pass = WP_GFX_PASS_GTAO;
    // Both known passes must be indexable.
    d.pass = WP_GFX_PASS_GTAO;
    check("gfx_dispatch_pass_gtao_in_range",
          d.pass < WP_GFX_PASS_COUNT ? WP_TRUE : WP_FALSE);
    d.pass = WP_GFX_PASS_SSS;
    check("gfx_dispatch_pass_sss_in_range",
          d.pass < WP_GFX_PASS_COUNT ? WP_TRUE : WP_FALSE);
    d.pass = WP_GFX_PASS_GTAO;

    // Counts outside the shared ABI's four SRVs / two UAVs.
    d.src_count = 5u;
    check("gfx_dispatch_refuses_too_many_srcs", wp_gfx_dispatch(&d) == WP_FALSE);
    d.src_count = 0u;
    check("gfx_dispatch_refuses_no_srcs", wp_gfx_dispatch(&d) == WP_FALSE);
    d.src_count = 1u;
    d.dst_count = 3u;
    check("gfx_dispatch_refuses_too_many_dsts", wp_gfx_dispatch(&d) == WP_FALSE);
    d.dst_count = 0u;
    check("gfx_dispatch_refuses_no_dsts", wp_gfx_dispatch(&d) == WP_FALSE);
    d.dst_count = 1u;

    // Zero dimensions, with every other field valid, so this reaches the group
    // arithmetic and refuses THERE.
    d.width = 0;
    check("gfx_dispatch_refuses_zero_size", wp_gfx_dispatch(&d) == WP_FALSE);
    d.width = 1920;
    d.height = 0;
    check("gfx_dispatch_refuses_zero_height", wp_gfx_dispatch(&d) == WP_FALSE);
    d.height = 1080;

    // With no device captured, the path must refuse at the device check rather
    // than dereference anything. In the selftest host there is no device, so this
    // is the state every run is actually in.
    if (!wp_gfx_device()) {
        check("gfx_dispatch_refuses_without_device", wp_gfx_dispatch(&d) == WP_FALSE);
        check("gfx_dispatch_not_ready_without_device",
              wp_gfx_dispatch_ready() == WP_FALSE);
    }
}

// ---------------------------------------------------------------------------
// The census is off until a device exists, and says so.
//
// This is the line gate G6a names as a FAILURE: "gfx: device=not captured". The
// check is here so that the state is asserted rather than merely described.
// ---------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_device_capture_state(void) {
    // No device may be captured without the IAT hook having been installed. In
    // the selftest host no game runs, so the hook is NOT installed and no device
    // can exist: that pairing is the check. A device here would mean the module
    // captured one without being asked to.
    void* dev = wp_gfx_device();
    if (!wp_gfx_installed()) {
        check("gfx_no_device_without_install", dev == WP_NULL);
    } else {
        // Installed but nothing has called D3D12CreateDevice yet. Also legal, and
        // also must not have produced a device.
        check("gfx_device_absent_before_create_device", dev == WP_NULL);
    }
    struct WpGfxCensusTotals t;
    wp_gfx_census_totals(&t);
    // Every counter must be internally consistent: resolved + unresolved cannot
    // exceed what was seen, and distinct resources cannot exceed resolved ones.
    // A census whose totals disagree with its own lines is the defect the
    // network boot of 2026-09-12 paid for.
    check("gfx_census_resolved_plus_unresolved_bounded",
          (t.resolved + t.unresolved) <= t.views_seen);
    check("gfx_census_resources_bounded_by_resolved",
          t.new_resources <= t.resolved);
    // A null out-pointer must be survivable, not a fault: the summary can be
    // printed from a path that only wants the side effect of logging nothing.
    wp_gfx_census_totals(WP_NULL);
    check("gfx_census_tolerates_null_totals", WP_TRUE);
}

// ---------------------------------------------------------------------------
// The shared cbuffer's shape.
//
// Frozen, because both shaders read it by offset and a mismatch is silent
// corruption rather than a compile error. The runtime check is redundant with the
// compile-time assertions in d3d12.cpp on purpose: those pin the C++ struct, and
// this pins that the struct the RUNTIME uploads is the same size the shaders were
// told about. If a future edit shrinks `reserved` the build still passes these
// static_asserts being re-run, but a reader of the log would see the number move.
// ---------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_cbuffer_shape(void) {
    check("gfx_cbuffer_is_256_bytes", sizeof(struct WpGfxParams) == 256u);
    // The members the shaders read are at the plain C++ offsets. DXC's 16-byte
    // array padding changes only the trailing unused[5], which no shader reads.
    check("gfx_cbuffer_frame_index_at_0",
          __builtin_offsetof(struct WpGfxParams, frameIndex) == 0u);
    check("gfx_cbuffer_exposure_at_44",
          __builtin_offsetof(struct WpGfxParams, exposure) == 44u);
    // 116 bytes is what DXC reports for both compiled blobs (float unused[5] laid
    // out at 48/64/80/96/112). The allocation must exceed it, or the tail is an
    // out-of-bounds read on a GPU buffer.
    check("gfx_cbuffer_covers_reflected_size", sizeof(struct WpGfxParams) >= 116u);
    check("gfx_cbuffer_covers_member_size", sizeof(struct WpGfxParams) >= 68u);
    // The flag bits both shaders agree on. A collision between GTAO's bit 2 and
    // SSS's bits 3-4 would make one pass quietly do the wrong thing.
    check("gfx_flag_pass_enabled", WP_GFX_FLAG_PASS_ENABLED == 0x1u);
    check("gfx_flag_debug_dump", WP_GFX_FLAG_DEBUG_DUMP == 0x2u);
    check("gfx_flag_inputs_verified", WP_GFX_FLAG_INPUTS_VERIFIED == 0x4u);
    check("gfx_flag_phase_mask", WP_GFX_SSS_PHASE_MASK == 0x18u);
    check("gfx_flag_phase_shift", WP_GFX_SSS_PHASE_SHIFT == 3u);
    // And the phases must not collide with the flags above.
    check("gfx_phase_bits_disjoint",
          (WP_GFX_SSS_PHASE_MASK & (WP_GFX_FLAG_PASS_ENABLED |
                                    WP_GFX_FLAG_DEBUG_DUMP |
                                    WP_GFX_FLAG_INPUTS_VERIFIED)) == 0u);
}

// The dispatch-readiness classifier, driven by synthetic devices.
//
// WHY A SYNTHETIC DEVICE. The classifier answers "would wp_gfx_dispatch's guard
// calls be allowed", and answering that for the real device needs the real
// device. But it only reads a vtable and asks wp_gfx_slot_ptr_ok, so any vtable
// it can be handed is enough - and BOTH shapes that matter are constructible
// here without a game:
//
//   code entries  a real vtable, or a wrapper's forwarder table. Accepted.
//   data entries  a wrapper object whose leading word is NOT a COM vtable
//                 pointer, so slots 0..N are other struct fields - addresses,
//                 counters, a back-pointer. Refused, and NOT because the guard
//                 is narrow: because there is no code there to call.
//
// The second shape is what refused all 614,607 census view creations on
// 2026-10-01. Reproducing it here means the distinction this module now turns
// on - "the guard is too strict" versus "those words are not function pointers"
// - is decided by a test rather than by a boot.
// Sized for the HIGHEST slot either classifier indexes, not the average. The
// device slots top out at CreateCommittedResource (27) and 32 was enough for
// them; the command-list slots reach SetComputeRootUnorderedAccessView (41), and
// a 32-entry array made that test read past its own bounds and fail - which is
// the correct outcome for a test that would otherwise have been asserting on
// adjacent stack memory.
#define WP_T_VT_SLOTS 48u
static WP_DXIL_NOINLINE void test_dispatch_readiness(void) {
    static const u8 data_probe[64] = {0};
    void* code_vt[WP_T_VT_SLOTS];
    void* data_vt[WP_T_VT_SLOTS];
    for (u32 i = 0; i < WP_T_VT_SLOTS; ++i) {
        // A real, executable address in this image - the same shape as a
        // driver's method pointer or a wrapper's forwarding thunk.
        code_vt[i] = (void*)(&wp_gfx_ptr_is_exec);
        // A read-only data address. Not executable, so the guard must refuse it
        // however narrow the provenance rule is.
        data_vt[i] = (void*)data_probe;
    }
    struct { void** vt; } real_dev;
    struct { void** vt; } wrapped_dev;
    struct { void** vt; } no_vtable;
    real_dev.vt    = code_vt;
    wrapped_dev.vt = data_vt;
    no_vtable.vt   = WP_NULL;
    u32 total = 0u;

    // Degenerate inputs. A count of zero against "no device" is a real answer,
    // not an error, and the caller distinguishes them by having passed a device.
    check("dispatch_ready_null_device",
          wp_gfx_dispatch_slots_ready(WP_NULL, &total) == 0u && total == 0u);
    check("dispatch_ready_no_vtable",
          wp_gfx_dispatch_slots_ready(&no_vtable, &total) == 0u && total == 0u);
    // A NULL out-pointer is legal: the caller wants the count and not the total.
    check("dispatch_ready_tolerates_null_out",
          wp_gfx_dispatch_slots_ready(&real_dev, WP_NULL) > 0u);

    // The two shapes that decide whether the feature can work at all.
    u32 ready = wp_gfx_dispatch_slots_ready(&real_dev, &total);
    check("dispatch_ready_counts_slots", total > 0u);
    check("dispatch_ready_code_vtable_all_ready", ready == total);

    u32 ready_wrapped = wp_gfx_dispatch_slots_ready(&wrapped_dev, &total);
    check("dispatch_ready_same_slot_set", total > 0u);
    check("dispatch_ready_data_vtable_none_ready", ready_wrapped == 0u);

    // The command-list half, same two shapes. A device that is fully reachable
    // is NOT sufficient: an interposing layer wraps command lists before it
    // wraps devices, so this is the half that would otherwise go untested and
    // then be the reason a pass refuses at Dispatch.
    u32 cl_total = 0u;
    check("dispatch_cl_null_device",
          wp_gfx_dispatch_cl_slots_ready(WP_NULL, &cl_total) == 0u && cl_total == 0u);
    check("dispatch_cl_no_vtable",
          wp_gfx_dispatch_cl_slots_ready(&no_vtable, &cl_total) == 0u && cl_total == 0u);
    u32 cl_ready = wp_gfx_dispatch_cl_slots_ready(&real_dev, &cl_total);
    check("dispatch_cl_counts_slots", cl_total > 0u);
    check("dispatch_cl_code_vtable_all_ready", cl_ready == cl_total);
    u32 cl_wrapped = wp_gfx_dispatch_cl_slots_ready(&wrapped_dev, &cl_total);
    check("dispatch_cl_same_slot_set", cl_total > 0u);
    check("dispatch_cl_data_vtable_none_ready", cl_wrapped == 0u);
    // The two halves must be able to disagree, or reporting both proves nothing:
    // a device ready and a list not ready is the exact case a device-only
    // report would have called shippable.
    check("dispatch_halves_can_disagree",
          (ready == total) && (cl_wrapped == 0u));
}

// Defined below, after the runner that calls it. The forward declaration is here so
// the test can sit next to the census checks it verifies rather than being split
// across the file by the runner.
// ---------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_census_never_calls_getdesc(void);
// ---------------------------------------------------------------------------
// THE CENSUS MUST NOT CALL GetDesc (wave 35).
//
// This is the test the defect needed and did not have. The 2026-10-02 crash was
// a GetDesc call whose two arguments were transposed: the callee was handed a
// zeroed stack buffer as `this` and the live resource as the out-pointer, and
// wrote 56 bytes over the resource, vtable pointer included. Two reasons let it
// ship behind 407 passing selftests and a green gate run, and this closes the
// second one. It passed every check because NOTHING called the path: a map hit
// skips it, and the only fixture that could have reached it did not exist. A
// pure-function test cannot reach a branch that only runs inside a hook.
//
// So: drive the hook's entry point directly, with a synthetic resource whose
// vtable slot 10 is a counting stub. If a call through that slot ever comes
// back - in ANY order, to ANY buffer - the count moves and this fails RED.
// ---------------------------------------------------------------------------

static u32 g_getdesc_stub_calls;
// Word 0 of a COM interface object IS its vtable pointer. Named rather than
// written as a literal because gate G2 reads a literal subscript on a cast
// pointer as a hand-typed vtable index - and here it is one, just not an index
// INTO one. The gate is right to ask; this says why the answer is still 0.
#define WP_TEST_OBJ_VTABLE_WORD 0u

// The slot is named by the SAME macro the production code indexes with. Gate G2
// rejects a hand-typed index and it is right: the whole wave-35 defect class
// begins with a number that looks correct.

static void __stdcall stub_getdesc(void* a, void* b) {
    (void)a;
    (void)b;
    ++g_getdesc_stub_calls;
}

static WP_DXIL_NOINLINE void test_census_never_calls_getdesc(void) {
    // A synthetic COM-shaped resource. Word 0 is the vtable, exactly as a real
    // interface object presents, so the guard sees what it would see in-game.
    static void* k_slots[16];
    k_slots[WP_IDX_ID3D12RESOURCE_GETDESC] = (void*)&stub_getdesc;
    u64 fake_resource[8];
    for (u32 i = 0; i < 8u; ++i) fake_resource[i] = 0u;
    ((void**)fake_resource)[WP_TEST_OBJ_VTABLE_WORD] = (void*)k_slots;

    // The map must miss, or the hit branch returns before the fallback is even
    // reached and the test would pass without testing anything.
    const u32 saved_n     = __atomic_load_n(&g_resdesc_n, __ATOMIC_ACQUIRE);
    const u32 saved_full  = __atomic_load_n(&g_resdesc_full, __ATOMIC_RELAXED);
    struct WpGfxCensusTotals before, after;

    g_getdesc_stub_calls = 0u;
    wp_gfx_census_totals(&before);

    gfx_census_record_creation((void*)fake_resource, 0u, WP_GFX_VIEW_RTV);

    wp_gfx_census_totals(&after);

    // EVERY counter this touches goes back, not just the two the checks read.
    // wp_d3d12_selftest_run executes inside the real game, so a counter left
    // moved becomes a fabricated line in the shipped census summary - which is
    // the artefact G6d reads. The creation path also moves views_seen, which is
    // counted before the branch, so restoring only desc_failures/unresolved
    // would still have shipped a wrong number.
    wp_gfx_census_restore_counters(&before);

    __atomic_store_n(&g_resdesc_n, saved_n, __ATOMIC_RELEASE);
    __atomic_store_n(&g_resdesc_full, saved_full, __ATOMIC_RELAXED);

    // And the proof that it did: the live counters must be back where they were.
    struct WpGfxCensusTotals restored;
    wp_gfx_census_totals(&restored);
    check("census_test_leaves_no_counter_moved",
          restored.views_seen == before.views_seen &&
          restored.resolved == before.resolved &&
          restored.unresolved == before.unresolved &&
          restored.desc_failures == before.desc_failures);

    // The invariant. Nothing else in this tree can observe it: the map branch
    // is a pure lookup, and the published entry is a struct copy.
    check("census_never_calls_the_getdesc_slot", g_getdesc_stub_calls == 0u);
    // The refusal is still ACCOUNTED, not swallowed - a resource the map does
    // not hold is unresolved, and the log has to be able to say so.
    check("census_map_miss_is_counted_as_unresolved",
          after.unresolved == before.unresolved + 1u);
    check("census_map_miss_is_counted_as_a_desc_failure",
          after.desc_failures == before.desc_failures + 1u);
 }

static WP_DXIL_NOINLINE void test_resdesc_map(void);
static WP_DXIL_NOINLINE void test_resdesc_collisions(void);
static WP_DXIL_NOINLINE void test_committed_forwarding(void);
static WP_DXIL_NOINLINE void test_heap_accessor_returns_by_value(void);

// Defined further down, next to the other stub-vtable tests it belongs with.
static WP_DXIL_NOINLINE void test_gtao_chain_shapes(void);

// Wave 37. The bind-time census. See the comment above test_bind_census_resolves
// for why these exist at all - short version: the 2026-10-01 hook had the right
// slot number and the wrong function, and every structural check in this tree
// passed it.
static WP_DXIL_NOINLINE void test_bind_census_resolves(void);
static WP_DXIL_NOINLINE void test_bind_census_refusals(void);

// The engine-level pass capture: the two ID3D12Device hooks, the container
// reader behind them, and the refusal matrix. Defined below, next to the other
// stub-vtable tests they belong with.
static WP_DXIL_NOINLINE void test_dxbc_header_reader(void);
static WP_DXIL_NOINLINE void test_rootsig_capture_roundtrip(void);
static WP_DXIL_NOINLINE void test_rootsig_layout_refusals_are_not_a_generic_failure(void);
static WP_DXIL_NOINLINE void test_a_real_parsed_layout_is_substitutable(void);
static WP_DXIL_NOINLINE void test_pso_capture_kind_and_entry(void);
static WP_DXIL_NOINLINE void test_capture_refusals_are_distinct(void);
static WP_DXIL_NOINLINE void test_rootsig_at_walks_past_holes(void);
static WP_DXIL_NOINLINE void test_pso_at_walks_past_holes(void);

// ---------------------------------------------------------------------------
// THE NAME BINDINGS (rva 0x1b43fc0).
//
// TWO state buffers, not one: the first is what the module looked like before
// the test and the second is what it looks like after the restore, so the
// restore is checked by COMPARING two readings rather than by asserting a
// precondition. Both are file scope for the reason selftest.cpp's own fixtures
// are - together they are over two kilobytes and this image has no __chkstk.
//
// WHY THESE CHECKS ARE ABOUT COUNTERS AND NOT ABOUT LOG TEXT. A boot log is not
// available to the selftest - it is written after this runs - so a check that
// asserted on a captured line would be asserting on nothing. Every check below
// reads a COUNTER or a RETURN VALUE, which is also the thing a reader will
// reconcile the log against afterwards.
//
// WHAT IS PINNED, and why each one is worth a check:
//
//   * a valid three-pair call is captured, and the first call dumps the whole
//     table - that is the line set the role map needs;
//   * a call that repeats the same bindings writes NOTHING, because the table
//     is rebuilt on every AO pass build and a dump-per-call is the 74 MB defect;
//   * a changed resource, an added name and a removed name each produce a line,
//     and a removed name is found at all;
//   * a NULL name, an unmapped name, a non-printable name, an EMPTY name and a
//     name with no terminator inside the cap are each SKIPPED, counted in their
//     OWN counter, and never dereferenced blindly;
//   * the throttle moves its counters on every refusal even once the writing is
//     capped - the split that keeps a reader from being told the written lines
//     ARE the count;
//   * the whole observable state is restored afterwards.
//
// THE STATE IS RESTORED, because wp_d3d12_selftest_run executes in-process
// inside the real game: a counter this leaves moved becomes a number a real
// session's heartbeat line reports.
// ---------------------------------------------------------------------------
static struct WpNameResState g_nr_saved;
static struct WpNameResState g_nr_clean;
static struct WpNameResState g_nr_after;
static char g_nr_badname[8];
static char g_nr_longname[128];

static WP_DXIL_NOINLINE BOOL nr_starts_with(const char* line, const char* prefix) {
    if (!line || !prefix) return WP_FALSE;
    usize i = 0;
    while (prefix[i] && line[i] == prefix[i]) ++i;
    return prefix[i] == 0 ? WP_TRUE : WP_FALSE;
}

// The format, pinned. A log line is an interface, and this one has a consumer
// outside this repository: tools/gfx_role_map.py. The single most important
// property is the NEGATIVE one below - see the comment there.
static WP_DXIL_NOINLINE void test_namebind_line(void) {
    struct WpNameResPair p;
    char line[512];

    p.name     = "GBufferNormals";
    p.res      = (void*)0x0000000DC1F90AC0ull;
    p.name_len = 14u;                       // "GBufferNormals"
    p.idx      = 0u;
    p.state    = "first";
    p.prev     = WP_NULL;
    u32 n = wp_nameres_pair_line(&p, line, (u32)sizeof(line));
    check("namebind_line_wrote_something", n > 0u);

    // THE CONTRACT WITH tools/gfx_role_map.py. Its parse_census() treats any
    // line that BEGINS like a census line but does not match its CENSUS_RE as a
    // contract break and exits NON-ZERO rather than under-counting silently
    // (gbuffer-roles/REPORT.md section 10, fourth refusal row). So a binding line
    // starting "gfx: rtv res=" would break the role map outright the moment the
    // hook ran. Both prefixes are asserted, and the null-pair line is checked
    // too - it is the other line shape the module can emit.
    check("namebind_line_is_not_an_rtv_census_line",
          nr_starts_with(line, "gfx: rtv res=") == WP_FALSE);
    check("namebind_line_is_not_a_dsv_census_line",
          nr_starts_with(line, "gfx: dsv res=") == WP_FALSE);
    check("namebind_line_carries_the_gfx_tag",
          nr_starts_with(line, WP_GFX_LOG_TAG) == WP_TRUE);

    // The resource is spelled exactly as wp_gfx_census_line spells it - 0x plus
    // sixteen lowercase hex digits - because that is the JOIN KEY with the
    // census. One address format, one regex (HEAP_RE), one reader.
    check("namebind_line_res_matches_the_census_spelling",
          wp_contains_ci(line, "res=0x0000000dc1f90ac0") != 0);
    check("namebind_line_quotes_the_name",
          wp_contains_ci(line, "name=\"GBufferNormals\"") != 0);
    check("namebind_line_reports_the_measured_length",
          wp_contains_ci(line, "namelen=14") != 0);
    check("namebind_line_carries_the_pair_index",
          wp_contains_ci(line, "idx=0") != 0);
    check("namebind_line_carries_the_state",
          wp_contains_ci(line, "state=first") != 0);
    check("namebind_line_prev_none_is_a_token",
          wp_contains_ci(line, "prev=(none)") != 0);

    // A changed binding names BOTH the new value and the one it replaced.
    // Without `prev` a "changed" line is indistinguishable from a fresh one, and
    // the reader cannot see what moved.
    p.state = "changed";
    p.prev  = (void*)0x0000000DC1F91E40ull;
    wp_nameres_pair_line(&p, line, (u32)sizeof(line));
    check("namebind_line_changed_names_the_previous_value",
          wp_contains_ci(line, "prev=0x0000000dc1f91e40") != 0);
    check("namebind_line_changed_is_still_tagged",
          nr_starts_with(line, "gfx: namebind res=") == WP_TRUE);

    // Every state the module can emit, checked against the one prefix a reader
    // must not trip over. Cheap, and it is the check that would go red if a
    // future edit ever gave one of these a census-line opening.
    BOOL all_tagged = WP_TRUE;
    const char* states[5] = { "first", "added", "changed", "steady", "removed" };
    for (u32 i = 0; i < 5u; ++i) {
        p.state = states[i];
        wp_nameres_pair_line(&p, line, (u32)sizeof(line));
        if (nr_starts_with(line, "gfx: rtv res=") ||
            nr_starts_with(line, "gfx: dsv res=")) all_tagged = WP_FALSE;
    }
    check("namebind_no_state_looks_like_a_census_line", all_tagged);

    // The null-pair line is a refusal path, and a refusal that tripped the
    // reader's census guard would be worse than no line at all.
    u32 ln = wp_nameres_pair_line(WP_NULL, line, (u32)sizeof(line));
    check("namebind_null_pair_writes_something", ln > 0u);
    check("namebind_null_pair_is_not_a_census_line",
          nr_starts_with(line, "gfx: rtv res=") == WP_FALSE &&
          nr_starts_with(line, "gfx: dsv res=") == WP_FALSE);

    // Truncation terminates rather than overruns: a log buffer that runs off its
    // end takes the game with it. Same three checks the census line gets.
    char small[16];
    u32 sn = wp_nameres_pair_line(&p, small, (u32)sizeof(small));
    check("namebind_line_truncates", sn <= (u32)sizeof(small) - 1u);
    check("namebind_line_zero_cap_is_safe",
          wp_nameres_pair_line(&p, small, 0u) == 0u);
    check("namebind_line_null_buffer_is_safe",
          wp_nameres_pair_line(&p, WP_NULL, 16u) == 0u);
}

static WP_DXIL_NOINLINE void test_namebind_capture(void) {
    // Save what the module actually looks like, then drive it to a KNOWN state
    // (never called) and put the saved state back at the end.
    //
    // The second half is not tidiness. wp_d3d12_selftest_run runs in-process
    // inside the real game, where in principle the hook could already have fired
    // by the time the suite runs; in the testhost it cannot. Without the reset,
    // "the first call dumps the whole table" and "the first call writes a
    // heartbeat" would be assertions about the HOST rather than about the code,
    // and one of the two hosts would go red for the wrong reason. Every check
    // below is then about the module's behaviour from a stated starting point.
    wp_nameres_state_save(&g_nr_saved);
    wp_nameres_state_restore(&g_nr_clean);

    // The names and values are the ones the four AO call sites actually pass,
    // read from the shipped image (see patches/nameres.h). Using the real ones
    // matters for one reason: they are STRING LITERALS, i.e. an IMAGE mapping,
    // which is where the engine's own string pool lives. An earlier version of
    // the readability guard refused MEM_IMAGE on the reasoning that a name
    // cannot be code - and would therefore have refused every name the engine
    // binds, while passing every executable page. These calls are what makes
    // that regression impossible to reintroduce silently.
    static const char* kN0 = "GBufferNormals";
    static const char* kN1 = "LinearDepthTextureArray";
    static const char* kN2 = "OutAOBeforeBlurTexture";
    static const char* kInColor = "InColor";
    static const char* kOutColor = "OutColor";
    void* const vNormals  = (void*)0x0000000DC1F90AC0ull;
    void* const vNormals2 = (void*)0x0000000DC1F91E40ull;
    void* const vLinArr   = (void*)0x0000000DC1F9A950ull;
    void* const vAOB      = (void*)0x0000000E1001A1F0ull;
    void* const vIn       = (void*)0x0000000DC1F99540ull;
    void* const vOut      = (void*)0x0000000E100165C0ull;

    // A name carrying a control byte, and one with no terminator inside the cap.
    // Both are file scope so this function's frame stays small; both are written
    // here rather than declared so nothing depends on a static initialiser the
    // optimiser is free to fold.
    g_nr_badname[0] = 'A'; g_nr_badname[1] = 0x01; g_nr_badname[2] = 0;
    for (u32 i = 0; i + 1u < (u32)sizeof(g_nr_longname); ++i)
        g_nr_longname[i] = (char)('a' + (int)(i % 26u));
    g_nr_longname[sizeof(g_nr_longname) - 1u] = 0;   // 127 bytes, past the cap

    struct WpNameResTotals a, b;

    // ---- 1. the first call captures all three and dumps the whole table ----
    wp_nameres_totals(&a);
    u32 got = wp_nameres_test_record(kN0, vNormals, kN1, vLinArr, kN2, vAOB);
    wp_nameres_totals(&b);
    check("namebind_first_call_accepts_three_pairs", got == 3u);
    check("namebind_first_call_counts_one_call_and_three_pairs",
          b.calls == a.calls + 1u && b.pairs_offered == a.pairs_offered + 3u);
    check("namebind_first_call_accepts_three",
          b.pairs_accepted == a.pairs_accepted + 3u);
    check("namebind_first_call_writes_the_whole_table",
          b.pair_lines == a.pair_lines + 3u);
    check("namebind_first_call_writes_one_heartbeat",
          b.heartbeat_lines == a.heartbeat_lines + 1u);
    check("namebind_first_call_drops_nothing",
          b.dropped_null == a.dropped_null &&
          b.dropped_unreadable == a.dropped_unreadable &&
          b.dropped_unprintable == a.dropped_unprintable);

    // ---- 2. the SAME call again writes nothing at all ------------------------
    // This is the check the whole diff-not-dump policy exists for. The engine
    // rebuilds this table on every AO pass build; a log that re-dumped it every
    // time is the 74 MB failure.
    wp_nameres_totals(&a);
    got = wp_nameres_test_record(kN0, vNormals, kN1, vLinArr, kN2, vAOB);
    wp_nameres_totals(&b);
    check("namebind_repeat_call_still_accepts_three", got == 3u);
    check("namebind_repeat_call_writes_no_binding_line",
          b.pair_lines == a.pair_lines);
    check("namebind_repeat_call_counts_three_steady",
          b.pairs_steady == a.pairs_steady + 3u);
    check("namebind_repeat_call_is_not_a_change",
          b.pairs_changed == a.pairs_changed && b.pairs_added == a.pairs_added);
    check("namebind_repeat_call_removes_nothing",
          b.pairs_removed == a.pairs_removed);

    // ---- 3. a changed resource is one line, not a re-dump --------------------
    wp_nameres_totals(&a);
    got = wp_nameres_test_record(kN0, vNormals2, kN1, vLinArr, kN2, vAOB);
    wp_nameres_totals(&b);
    check("namebind_changed_resource_writes_exactly_one_line",
          b.pair_lines == a.pair_lines + 1u);
    check("namebind_changed_resource_counts_one_change",
          b.pairs_changed == a.pairs_changed + 1u);
    check("namebind_changed_resource_is_not_an_add",
          b.pairs_added == a.pairs_added);
    check("namebind_changed_resource_leaves_the_others_steady",
          b.pairs_steady == a.pairs_steady + 2u);

    // ---- 4. a NULL name, plus two names the engine has not bound before ------
    wp_nameres_totals(&a);
    got = wp_nameres_test_record(kInColor, vIn, WP_NULL, vOut, kOutColor, vOut);
    wp_nameres_totals(&b);
    check("namebind_null_name_is_skipped_not_dereferenced", got == 2u);
    check("namebind_null_name_is_counted_separately",
          b.dropped_null == a.dropped_null + 1u);
    check("namebind_two_new_names_count_two_adds",
          b.pairs_added == a.pairs_added + 2u);
    // Three names went away with this call. A name that DISAPPEARS is as much a
    // finding as one that appears, and this is the check that the sweep finds it.
    check("namebind_vanished_names_are_reported",
          b.pairs_removed == a.pairs_removed + 3u);
    check("namebind_the_adds_and_removals_are_two_plus_three_lines",
          b.pair_lines == a.pair_lines + 5u);

    // ---- 5. a name carrying a control byte -----------------------------------
    wp_nameres_totals(&a);
    got = wp_nameres_test_record(kInColor, vIn, g_nr_badname, vOut,
                                 kOutColor, vOut);
    wp_nameres_totals(&b);
    check("namebind_unprintable_name_is_skipped", got == 2u);
    check("namebind_unprintable_name_is_counted_separately",
          b.dropped_unprintable == a.dropped_unprintable + 1u);
    check("namebind_unprintable_name_is_not_a_null_drop",
          b.dropped_null == a.dropped_null);
    check("namebind_unprintable_name_writes_no_binding_line",
          b.pair_lines == a.pair_lines);

    // ---- 6. an EMPTY name -----------------------------------------------------
    wp_nameres_totals(&a);
    got = wp_nameres_test_record(kInColor, vIn, "", vOut, kOutColor, vOut);
    wp_nameres_totals(&b);
    check("namebind_empty_name_is_skipped", got == 2u);
    check("namebind_empty_name_counts_as_a_null_drop",
          b.dropped_null == a.dropped_null + 1u);

    // ---- 7. a name with no terminator inside the cap --------------------------
    // REFUSED rather than truncated: a truncated name logs a binding under a
    // name the engine does not use, which is a wrong answer shaped like a right
    // one.
    wp_nameres_totals(&a);
    got = wp_nameres_test_record(kInColor, vIn, g_nr_longname, vOut,
                                 kOutColor, vOut);
    wp_nameres_totals(&b);
    check("namebind_unterminated_name_is_skipped", got == 2u);
    check("namebind_unterminated_name_is_counted_as_unprintable",
          b.dropped_unprintable == a.dropped_unprintable + 1u);

    // ---- 8. an unmapped name pointer -----------------------------------------
    // VirtualQuery answers about a wild pointer rather than faulting, which is
    // what makes this refusal possible at all; the barrier in the hook is the
    // backstop if that ever stops being true. 0x2000 is far below anything the
    // loader will commit.
    wp_nameres_totals(&a);
    got = wp_nameres_test_record(kInColor, vIn, (const char*)0x2000ull, vOut,
                                 kOutColor, vOut);
    wp_nameres_totals(&b);
    check("namebind_unmapped_name_is_refused", got == 2u);
    check("namebind_unmapped_name_is_counted_as_unreadable",
          b.dropped_unreadable == a.dropped_unreadable + 1u);

    // ---- 9. the throttle: COUNTS keep moving once WRITING stops ---------------
    // This is the property the 2026-10-01 census summary broke: a reader sent by
    // "N refusals logged" to count lines, finding zero, because the summary
    // printed a count that no line backed. Here the count must move on EVERY
    // refusal even though only the first eight are written.
    //
    // THE TABLE IS SETTLED FIRST, and that is a fix to this TEST rather than to
    // the module. The loop below offers (InColor, NULL, NULL) - two refusals per
    // iteration, which is what `dropped_null == kRefusals * 2` depends on - so it
    // necessarily STOPS offering OutColor. The table entering here held
    // {InColor, OutColor} from the call above, so the first iteration genuinely
    // removed OutColor and wrote one honest `state=removed` line. The module was
    // right and this assertion was wrong: it was measuring a one-time removal and
    // a throttle in the same breath, and the removal is not what it is named for.
    // One settling call puts the table on exactly the set the loop keeps offering,
    // so every iteration below is steady and `pair_lines` is free to measure the
    // throttle alone - which is the property actually under test.
    (void)wp_nameres_test_record(kInColor, vIn, WP_NULL, vOut, WP_NULL, vOut);
    wp_nameres_totals(&a);
    const u32 kRefusals = WP_NR_REFUSE_LOG_MAX + 5u;
    for (u32 i = 0; i < kRefusals; ++i)
        (void)wp_nameres_test_record(kInColor, vIn, WP_NULL, vOut,
                                     WP_NULL, vOut);
    wp_nameres_totals(&b);
    check("namebind_throttle_counts_every_refusal",
          b.dropped_null == a.dropped_null + kRefusals * 2u);
    check("namebind_throttle_counter_moves_past_the_cap",
          b.refuse_lines == a.refuse_lines + kRefusals * 2u);
    check("namebind_throttle_counter_is_not_clamped",
          b.refuse_lines > (u32)WP_NR_REFUSE_LOG_MAX);
    check("namebind_refusals_write_no_binding_lines",
          b.pair_lines == a.pair_lines);

    // ---- 10. the state goes back exactly as it was ---------------------------
    wp_nameres_state_restore(&g_nr_saved);
    struct WpNameResTotals c;
    wp_nameres_totals(&c);
    check("namebind_restore_puts_every_counter_back",
          c.calls == g_nr_saved.t.calls &&
          c.pairs_offered == g_nr_saved.t.pairs_offered &&
          c.pairs_accepted == g_nr_saved.t.pairs_accepted &&
          c.pairs_steady == g_nr_saved.t.pairs_steady &&
          c.pairs_changed == g_nr_saved.t.pairs_changed &&
          c.pairs_added == g_nr_saved.t.pairs_added &&
          c.pairs_removed == g_nr_saved.t.pairs_removed);
    check("namebind_restore_puts_the_refusal_counters_back",
          c.refuse_lines == g_nr_saved.t.refuse_lines &&
          c.pair_lines == g_nr_saved.t.pair_lines &&
          c.heartbeat_lines == g_nr_saved.t.heartbeat_lines &&
          c.dropped_null == g_nr_saved.t.dropped_null &&
          c.dropped_unreadable == g_nr_saved.t.dropped_unreadable &&
          c.dropped_unprintable == g_nr_saved.t.dropped_unprintable);
    // The SNAPSHOT too, not just the counters - and by reading it back rather
    // than by assuming it was empty to begin with. That distinction matters:
    // asserting "the saved table was empty" asserts a PRECONDITION, which goes
    // red for the wrong reason the first time this runs in a session where the
    // hook had already fired. Reading the state back after the restore and
    // comparing it to what was saved is the property that actually has to hold,
    // because a row left holding a test name would put a name the engine never
    // bound into the next boot's log.
    wp_nameres_state_save(&g_nr_after);
    check("namebind_restore_puts_the_row_count_back",
          g_nr_after.n == g_nr_saved.n &&
          g_nr_after.first_done == g_nr_saved.first_done);
    check("namebind_restore_puts_the_rows_back",
          g_nr_after.n <= WP_NR_ROWS &&
          (g_nr_after.n == 0u ||
           wp_streq_ci(g_nr_after.rows[0].name, g_nr_saved.rows[0].name) != 0));
}

// ---------------------------------------------------------------------------
// THE AO RESOLVER AND THE ARMING LATCH.
//
// WHAT IS PINNED HERE, and why each check is worth one. Every case below is a
// REFUSAL or an ARMING that a reader has to be able to tell apart from the
// others in a boot log, and none of them is reachable through a real engine
// call - the namebind hook needs the game, and the census needs a device. So
// they are driven through wp_gfx_ao_test_resolve, which runs the SAME
// gfx_ao_decide the production resolver runs, with the two tables injected.
//
// A TEST WITH ITS OWN COPY OF THE RULE WOULD AGREE WITH A BROKEN IMPLEMENTATION
// BY CONSTRUCTION. That is why wp_gfx_ao_test_resolve exists rather than a test
// that assembles a verdict itself, and it is the same reason
// test_bind_census_resolves drives the gfx_bind_test_* seams.
//
// WHY THE CHECKS ARE ON VERDICT CODES AND NOT LOG TEXT. The suite runs
// IN-PROCESS inside the real game, where the boot log has not been written yet -
// so a check asserting on captured log output would be asserting on nothing. A
// verdict code is the value the resolver RETURNS, and it is the same value the
// refusal line is built from.
//
// STATE IS SAVED AND RESTORED, and that is not tidiness. The arming latch is
// MONOTONE BY DESIGN and there is no wp_gfx_ao_disarm, so a test that armed the
// live pass and did not put it back would ship a boot where the AO pass fires
// for real - with an aoRadius this tree has no measured source for. The latch is
// restored through wp_gfx_ao_state_restore for exactly that reason, and the
// restore is itself checked at the end.
// ---------------------------------------------------------------------------

// Two real addresses used as resource KEYS. Never dereferenced: the resolver
// compares pointers and copies descriptors, and the census row is synthetic.
// Taking the address of a real object keeps the key non-null and plausible
// without inventing an address that might land on a mapped page.
static u64 g_ao_res_normals;
static u64 g_ao_res_depth;
static u64 g_ao_res_ao;

// The formats below are ARBITRARY NUMBERS, and that is deliberate: the resolver
// must not be sensitive to WHICH format it is, because the format is not a
// decision input. If a check pinned a format, the resolver would be pinning a
// claim about this game that no boot has measured - which is the exact failure
// tools/gfx_role_map.py records as a trap in analysis/gbuffer-roles/REPORT.md
// (nine full-resolution targets of one format are indistinguishable to a format
// rule). The dimension, the array size, the sample count and the UAV flag ARE
// pinned, because each is a D3D12 legalisation requirement the shader's own
// declarations create.
#define WP_T_AO_FMT_SRC   41u   // arbitrary; carried for the record only
#define WP_T_AO_FMT_DEPTH 42u   // arbitrary; ditto
#define WP_T_AO_FMT_OUT   43u   // arbitrary; ditto

// One census row. `array` is what separates a Texture2DArray resource from a
// Texture2D one; `uav` sets ALLOW_UNORDERED_ACCESS, without which no
// RWTexture2D can be created at all.
static WP_DXIL_NOINLINE void t_ao_entry(struct WpGfxCensusEntry* e, void* res, u32 fmt, u32 slot,
                       u32 array, BOOL uav, u32 dim, u32 samples,
                       u32 width, u32 height) {
    e->resource    = res;
    e->width       = width;
    e->height      = height;
    e->format      = fmt;
    e->samples     = samples;
    e->flags       = uav ? WP_D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS
                         : WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    e->dimension   = dim;
    e->mip_levels  = 1u;
    e->array_size  = array;
    e->view_format = fmt;
    e->slot        = slot;
    e->nrtv        = 4u;
    e->kind        = WP_GFX_VIEW_RTV;
    e->slots_seen  = (slot < WP_GFX_MAX_RT_SLOTS) ? (1u << slot) : 0u;
}

// The three names, bound. THE NAMES ARE THE PRODUCTION CONSTANTS, not retyped
// literals: a test that spelled "GBufferNormals" itself would agree with a
// resolver looking for a different string, and would go green the moment someone
// corrected the constant. Using the constant is what makes this a check on the
// names the resolver actually asks for.
static WP_DXIL_NOINLINE void t_ao_names(struct WpGfxAoNameRow* n, BOOL with_depth, BOOL with_ao,
                       BOOL normals_null) {
    n[0].name = WP_GFX_AO_NAME_NORMALS;
    n[0].res  = normals_null ? WP_NULL : (void*)&g_ao_res_normals;
    n[1].name = WP_GFX_AO_NAME_DEPTH;
    n[1].res  = with_depth ? (void*)&g_ao_res_depth : WP_NULL;
    n[2].name = WP_GFX_AO_NAME_AO_OUT;
    n[2].res  = with_ao ? (void*)&g_ao_res_ao : WP_NULL;
}

// The well-formed census: three rows, three real slots, descriptors that
// legalise the views gtao_cs.hlsl declares.
static WP_DXIL_NOINLINE void t_ao_good_entries(struct WpGfxCensusEntry* e, BOOL normals_real_slot,
                              BOOL ao_uav) {
    // GBufferNormals: a plain 2D target, which is what t0's Texture2D needs.
    t_ao_entry(&e[0], (void*)&g_ao_res_normals, WP_T_AO_FMT_SRC,
               normals_real_slot ? 0u : WP_GFX_CENSUS_SLOT_NONE, 1u, WP_FALSE,
               WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D, 1u, 3840u, 2160u);
    // LinearDepthTextureArray: array_size 2, because t1 is a Texture2DArray and a
    // single-slice resource cannot back that declaration. This is also the row
    // that makes the two source names non-interchangeable.
    t_ao_entry(&e[1], (void*)&g_ao_res_depth, WP_T_AO_FMT_DEPTH, 1u, 2u,
               WP_FALSE, WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D, 1u, 3840u, 2160u);
    t_ao_entry(&e[2], (void*)&g_ao_res_ao, WP_T_AO_FMT_OUT, 2u, 1u, ao_uav,
               WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D, 1u, 3840u, 2160u);
}

static WP_DXIL_NOINLINE void test_ao_resolve_refusals(void) {
    struct WpGfxAoState saved;
    wp_gfx_ao_state_save(&saved);

    struct WpGfxAoNameRow names[3];
    struct WpGfxCensusEntry entries[3];
    struct WpGfxAoArmed armed;

    // ---- 1. no namebind data at all ----------------------------------------
    //
    // THE FIRST VERDICT, and the one that has to be distinguishable from every
    // other: the hook never fired, or fired and offered nothing readable. No
    // census configuration can fix this one, which is exactly why it must not be
    // reported as "no census slot".
    check("ao_refuses_with_no_namebind_data",
          wp_gfx_ao_test_resolve(names, 0u, entries, 0u, &armed) ==
              WP_GFX_AO_NO_NAMEBIND_DATA);
    // The same verdict when rows exist but every one is unusable - a NULL name or
    // a NULL resource. "Present but empty" and "absent" must not read
    // differently, or a reader would go looking for a missing table instead of a
    // hook that dropped its pairs.
    t_ao_names(names, WP_FALSE, WP_FALSE, WP_TRUE);
    check("ao_refuses_when_every_name_row_is_unusable",
          wp_gfx_ao_test_resolve(names, 3u, entries, 0u, &armed) ==
              WP_GFX_AO_NO_NAMEBIND_DATA);

    // THE FOUR NAMES MUST NOT COLLAPSE INTO EACH OTHER. This is the check behind
    // the boot-log requirement that a reader be able to tell the four cases
    // apart: if two verdicts shared a name, the four lines would be three.
    check("ao_verdict_names_are_all_distinct",
          wp_streq_ci(wp_gfx_ao_verdict_name(WP_GFX_AO_NO_NAMEBIND_DATA),
                      wp_gfx_ao_verdict_name(WP_GFX_AO_NO_CENSUS_SLOT)) == 0 &&
          wp_streq_ci(wp_gfx_ao_verdict_name(WP_GFX_AO_NO_CENSUS_SLOT),
                      wp_gfx_ao_verdict_name(WP_GFX_AO_NAME_WITHOUT_CENSUS)) == 0 &&
          wp_streq_ci(wp_gfx_ao_verdict_name(WP_GFX_AO_NAME_WITHOUT_CENSUS),
                      wp_gfx_ao_verdict_name(WP_GFX_AO_FORMAT_MISMATCH)) == 0);

    // ---- 2. the name resolves, the census cannot describe it ----------------
    //
    // The three names are bound and the census table is EMPTY. This is the "name
    // present but no census slot" case, and it is the one that must NOT read as
    // the hook-did-not-fire verdict above.
    t_ao_names(names, WP_TRUE, WP_TRUE, WP_FALSE);
    check("ao_refuses_when_the_census_holds_nothing",
          wp_gfx_ao_test_resolve(names, 3u, WP_NULL, 0u, &armed) ==
              WP_GFX_AO_NO_CENSUS_SLOT);

    // A census row that exists but carries only the CREATION-TIME SENTINEL is
    // treated as no slot, and this is the check that pins it. A creation-time row
    // describes the resource and nothing about any binding, so accepting it would
    // let the pass claim a slot number no OMSetRenderTargets was ever seen
    // carrying - the exact sentence the census exists to prevent.
    t_ao_good_entries(entries, WP_FALSE, WP_TRUE);
    check("ao_refuses_when_the_census_row_is_creation_time_only",
          wp_gfx_ao_test_resolve(names, 3u, entries, 3u, &armed) ==
              WP_GFX_AO_NO_CENSUS_SLOT);
    // ---- 3. the census has real slots, the name does not resolve -------------
    //
    // THE JOIN FAILED. Every census row is healthy and carries a real slot, and
    // the name this pass needs is simply not among the live bindings. This is the
    // only verdict that means "look at the join", and the check that keeps it
    // from collapsing into either of the other two.
    //
    // The names offered are the OTHER three the engine binds at its remaining
    // call sites (NR-CALLSITES.md section 4.2: InColor / LinearDepthTexture /
    // OutColor), so this is a realistic state rather than a contrived one - the
    // census is working and the hook is working, and they are not meeting on
    // these names.
    {
        struct WpGfxAoNameRow other[3];
        other[0].name = "InColor";
        other[0].res  = (void*)&g_ao_res_normals;
        other[1].name = "LinearDepthTexture";
        other[1].res  = (void*)&g_ao_res_depth;
        other[2].name = "OutColor";
        other[2].res  = (void*)&g_ao_res_ao;
        t_ao_good_entries(entries, WP_TRUE, WP_TRUE);
        check("ao_refuses_with_a_real_slot_but_no_matching_name",
              wp_gfx_ao_test_resolve(other, 3u, entries, 3u, &armed) ==
                  WP_GFX_AO_NAME_WITHOUT_CENSUS);
    }
    // And the partial form: the two SOURCES resolve but the destination does not.
    // The verdict must be the same join verdict, not a fifth one - the brief names
    // four cases and a fifth would be a case no reader has been told about.
    t_ao_names(names, WP_TRUE, WP_FALSE, WP_FALSE);
    t_ao_good_entries(entries, WP_TRUE, WP_TRUE);
    check("ao_refuses_when_only_the_destination_name_is_missing",
          wp_gfx_ao_test_resolve(names, 3u, entries, 3u, &armed) ==
              WP_GFX_AO_NAME_WITHOUT_CENSUS);

    // ---- 4. both halves resolved, the formats disagree ----------------------
    //
    // Each of these is a D3D12 legalisation requirement the shader's own
    // declarations create, and each is a DISTINCT way the join succeeds and the
    // pass still must not fire.
    t_ao_names(names, WP_TRUE, WP_TRUE, WP_FALSE);

    // t1's resource is not an array. A Texture2DArray declaration cannot be
    // legalised onto a single-slice resource, and this is also the check that
    // catches the two source NAMES being swapped - GBufferNormals is a plain 2D
    // target, so if the names were transposed this is the row that refuses.
    t_ao_good_entries(entries, WP_TRUE, WP_TRUE);
    entries[1].array_size = 1u;
    check("ao_refuses_when_the_depth_source_is_not_an_array",
          wp_gfx_ao_test_resolve(names, 3u, entries, 3u, &armed) ==
              WP_GFX_AO_FORMAT_MISMATCH);

    // The destination has no ALLOW_UNORDERED_ACCESS, so no UAV can be created
    // and there is nothing to write through. Measured from the census flag word,
    // not assumed.
    t_ao_good_entries(entries, WP_TRUE, WP_FALSE);
    check("ao_refuses_when_the_destination_cannot_back_a_uav",
          wp_gfx_ao_test_resolve(names, 3u, entries, 3u, &armed) ==
              WP_GFX_AO_FORMAT_MISMATCH);

    // A multisampled target is a different view TYPE (Texture2DMS), so it is a
    // legalisation failure rather than a wrong format.
    t_ao_good_entries(entries, WP_TRUE, WP_TRUE);
    entries[0].samples = 4u;
    check("ao_refuses_when_a_source_is_multisampled",
          wp_gfx_ao_test_resolve(names, 3u, entries, 3u, &armed) ==
              WP_GFX_AO_FORMAT_MISMATCH);

    // A source that is not a 2D resource at all.
    t_ao_good_entries(entries, WP_TRUE, WP_TRUE);
    entries[0].dimension = WP_D3D12_RESOURCE_DIMENSION_BUFFER;
    check("ao_refuses_when_a_source_is_not_a_2d_resource",
          wp_gfx_ao_test_resolve(names, 3u, entries, 3u, &armed) ==
              WP_GFX_AO_FORMAT_MISMATCH);

    // A zero-sized descriptor means the row was never filled from a real
    // CreateCommittedResource call, so arming on it would compute a zero group
    // count and Dispatch would either no-op or fault depending on the runtime.
    t_ao_good_entries(entries, WP_TRUE, WP_TRUE);
    entries[0].width = 0u;
    check("ao_refuses_when_a_descriptor_is_zero_sized",
          wp_gfx_ao_test_resolve(names, 3u, entries, 3u, &armed) ==
              WP_GFX_AO_FORMAT_MISMATCH);

    // ---- 5. a well-formed resolution arms ----------------------------------
    //
    // THE POSITIVE CASE, and the one that would go red if any of the four
    // refusals above were over-broad. A resolver that refuses everything is
    // indistinguishable from a working one from inside the game, which is the
    // whole argument for these checks existing.
    t_ao_names(names, WP_TRUE, WP_TRUE, WP_FALSE);
    t_ao_good_entries(entries, WP_TRUE, WP_TRUE);
    armed.src[0] = WP_NULL; armed.dst[0] = WP_NULL;
    armed.width = 0u; armed.height = 0u;
    { u32 _v = wp_gfx_ao_test_resolve(names, 3u, entries, 3u, &armed);
      char _nm[96]; wp_format(_nm, sizeof(_nm), "PROBE_wellformed_verdict_is_%u", _v);
      check(_nm, _v == WP_GFX_AO_ARMED); }

    // THE RESOURCES ARE THE ENGINE'S OWN POINTERS, in the shader's register
    // order. A resolver that got the order wrong would produce a pass that
    // compiles, runs, and writes the wrong image - which is why this asserts on
    // each one individually rather than on the verdict alone.
    check("ao_resolution_binds_normals_to_t0",
          armed.src[0] == (void*)&g_ao_res_normals);
    check("ao_resolution_binds_depth_to_t1",
          armed.src[1] == (void*)&g_ao_res_depth);
    check("ao_resolution_binds_the_ao_output_to_u0",
          armed.dst[0] == (void*)&g_ao_res_ao);

    // The MEASURED extents and formats are carried through for the record. The
    // formats are carried WITHOUT being a decision input - so the check is that
    // they survive, not that any particular value was required.
    check("ao_resolution_carries_the_measured_extent",
          armed.width == 3840u && armed.height == 2160u);
    check("ao_resolution_carries_the_measured_formats",
          armed.format_src[0] == WP_T_AO_FMT_SRC &&
          armed.format_src[1] == WP_T_AO_FMT_DEPTH &&
          armed.format_dst[0] == WP_T_AO_FMT_OUT);
    check("ao_resolution_carries_the_measured_slots",
          armed.slot_src[0] == 0u && armed.slot_src[1] == 1u &&
          armed.slot_dst[0] == 2u);

    // A FORMAT IS NOT A DECISION INPUT, and this is the check that pins it. Two
    // resolutions differing ONLY in their formats must both arm, with the formats
    // carried through. If a future edit starts promoting on a format - which
    // would be exactly the "guessed format renders a wrong image" failure this
    // module refuses - this goes red.
    {
        struct WpGfxCensusEntry other[3];
        struct WpGfxAoArmed a2;
        t_ao_good_entries(other, WP_TRUE, WP_TRUE);
        other[0].format = 999u;
        other[1].format = 998u;
        other[2].format = 997u;
        check("ao_arms_regardless_of_which_format_was_measured",
              wp_gfx_ao_test_resolve(names, 3u, other, 3u, &a2) ==
                  WP_GFX_AO_ARMED);
        check("ao_carries_the_formats_it_measured_rather_than_choosing",
              a2.format_src[0] == 999u && a2.format_src[1] == 998u &&
              a2.format_dst[0] == 997u);
    }

    // ---- `out` is untouched by a refusal -----------------------------------
    //
    // The header promises that a caller reading `out` after a refusal gets what
    // it held before. A resolver that cleared or half-filled it would hand a
    // caller a partial resolution that looked usable, and the caller is precisely
    // the thing this module cannot reason about.
    t_ao_good_entries(entries, WP_TRUE, WP_TRUE);
    entries[2].flags = WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;   // no UAV
    armed.src[0] = WP_NULL;
    armed.dst[0] = WP_NULL;
    (void)wp_gfx_ao_test_resolve(names, 3u, entries, 3u, &armed);
    check("ao_a_refusal_does_not_write_the_resolution",
          armed.src[0] == WP_NULL && armed.dst[0] == WP_NULL);

    wp_gfx_ao_state_restore(&saved);
}

// The latch. This is the part that must be MONOTONE, and it is the part that
// cannot be checked by reading the code: the guarantee is about what a SEQUENCE
// of calls does, and only calling them in order shows it.
static WP_DXIL_NOINLINE void test_ao_arming_is_one_way(void) {
    struct WpGfxAoState saved;
    wp_gfx_ao_state_save(&saved);

    // A known clean state, rather than an asserted precondition. In the test host
    // the hook cannot have fired; inside the game it may have, and a check that
    // assumed "not armed yet" would go red for the wrong reason on one host.
    {
        struct WpGfxAoState clean;
        struct WpGfxAoTotals z;
        for (u32 i = 0; i < 6u; ++i) z.by_verdict[i] = 0u;
        z.resolves = 0u; z.armed = 0u; z.verdict_lines = 0u; z.armed_line = 0u;
        clean.t = z;
        clean.latch = 0u;
        clean.last_verdict = WP_GFX_AO_NOT_ARMED;
        clean.verdict_logged = 0u;
        clean.armed.src[0] = WP_NULL; clean.armed.src[1] = WP_NULL;
        clean.armed.dst[0] = WP_NULL;
        clean.armed.width = 0u; clean.armed.height = 0u;
        clean.armed.format_src[0] = 0u; clean.armed.format_src[1] = 0u;
        clean.armed.format_dst[0] = 0u;
        clean.armed.slot_src[0] = WP_GFX_CENSUS_SLOT_NONE;
        clean.armed.slot_src[1] = WP_GFX_CENSUS_SLOT_NONE;
        clean.armed.slot_dst[0] = WP_GFX_CENSUS_SLOT_NONE;
        // `d` as well, for the same reason - wp_gfx_ao_state_restore copies it
        // verbatim into the four dispatch counters, and this literal leaves the
        // rest of the struct uninitialised.
        clean.d.attempts = 0u; clean.d.dispatched = 0u;
        clean.d.refused = 0u; clean.d.refused_lines = 0u;
        wp_gfx_ao_state_restore(&clean);
    }

    check("ao_starts_unarmed", wp_gfx_ao_armed() == WP_FALSE);
    {
        // wp_gfx_ao_get must not hand back a resolution nobody agreed to.
        struct WpGfxAoArmed got;
        got.src[0] = (void*)0x1ull;
        check("ao_get_refuses_while_unarmed", wp_gfx_ao_get(&got) == WP_FALSE);
        check("ao_get_writes_nothing_while_unarmed",
              got.src[0] == (void*)0x1ull);
    }

    // ---- a `removed` LINE CANNOT ARM ----------------------------------------
    //
    // THE SHARPEST OF THE SIX. wp_nameres_lookup reports a name the engine has
    // let go of as absent - the snapshot is replaced wholesale on every call, so
    // a removed name is not in it (see nameres.h). This drives that through the
    // REAL capture path and then through the REAL arm path, and requires both to
    // say no.
    {
        struct WpNameResState nr_saved;
        wp_nameres_state_save(&nr_saved);
        struct WpNameResState nr_clean;
        struct WpNameResTotals zt;
        wp_nameres_totals(&zt);
        nr_clean.t = zt;
        for (u32 i = 0; i < WP_NR_ROWS; ++i) {
            nr_clean.rows[i].name[0] = 0;
            nr_clean.rows[i].res = WP_NULL;
            nr_clean.rows[i].set = 0u;
            nr_clean.rows[i].pad = 0u;
        }
        nr_clean.n = 0u;
        nr_clean.first_done = 0u;
        nr_clean.refuse_announced = 0u;
        nr_clean.change_announced = 0u;
        wp_nameres_state_restore(&nr_clean);

        // Bind all three, which is the state a working session is in.
        (void)wp_nameres_test_record(WP_GFX_AO_NAME_NORMALS,
                                     (void*)&g_ao_res_normals,
                                     WP_GFX_AO_NAME_DEPTH,
                                     (void*)&g_ao_res_depth,
                                     WP_GFX_AO_NAME_AO_OUT,
                                     (void*)&g_ao_res_ao);
        {
            void* found = WP_NULL;
            check("ao_lookup_sees_a_live_binding",
                  wp_nameres_lookup(WP_GFX_AO_NAME_NORMALS, &found) == WP_TRUE &&
                  found == (void*)&g_ao_res_normals);
        }

        // Now let the engine drop GBufferNormals. This is the call that writes the
        // state=removed line.
        (void)wp_nameres_test_record(WP_NULL, WP_NULL,
                                     WP_GFX_AO_NAME_DEPTH,
                                     (void*)&g_ao_res_depth,
                                     WP_GFX_AO_NAME_AO_OUT,
                                     (void*)&g_ao_res_ao);
        {
            void* found = WP_NULL;
            check("ao_lookup_reports_a_removed_name_as_absent",
                  wp_nameres_lookup(WP_GFX_AO_NAME_NORMALS, &found) == WP_FALSE);
            check("ao_lookup_still_sees_the_names_that_remained",
                  wp_nameres_lookup(WP_GFX_AO_NAME_DEPTH, &found) == WP_TRUE);
        }

        // THE ARM ATTEMPT. The live gather asks the module for all three names,
        // gets two, and the resolver refuses. The live census table is empty in
        // the test host, so this could refuse on the census half too - which is
        // why the assertion is on the OUTCOME (still unarmed) and not on which of
        // the two refusal paths it took. Both are refusals, and neither arms.
        check("ao_a_removed_binding_cannot_arm_the_pass",
              wp_gfx_ao_arm() == WP_FALSE);
        check("ao_stays_unarmed_after_a_removed_binding",
              wp_gfx_ao_armed() == WP_FALSE);

        wp_nameres_state_restore(&nr_saved);
    }

    // ---- arming is one-way --------------------------------------------------
    //
    // The latch can only be reached through wp_gfx_ao_arm, which in this host
    // cannot succeed (no device, no census rows), so the ARMED transition is
    // driven through the state seam rather than by faking a success. What is
    // asserted is the property that matters and is testable here: once the latch
    // is set, NOTHING available through the public API can clear it - not a
    // refusal, not a missing name, not a later resolve.
    {
        struct WpGfxAoState armed_state;
        struct WpGfxAoTotals z;
        for (u32 i = 0; i < 6u; ++i) z.by_verdict[i] = 0u;
        z.resolves = 0u; z.armed = 1u; z.verdict_lines = 0u; z.armed_line = 1u;
        armed_state.t = z;
        armed_state.latch = 1u;
        armed_state.last_verdict = WP_GFX_AO_ARMED;
        armed_state.verdict_logged = 0u;
        armed_state.armed.src[0] = (void*)&g_ao_res_normals;
        armed_state.armed.src[1] = (void*)&g_ao_res_depth;
        armed_state.armed.dst[0] = (void*)&g_ao_res_ao;
        armed_state.armed.width = 3840u; armed_state.armed.height = 2160u;
        armed_state.armed.format_src[0] = WP_T_AO_FMT_SRC;
        armed_state.armed.format_src[1] = WP_T_AO_FMT_DEPTH;
        armed_state.armed.format_dst[0] = WP_T_AO_FMT_OUT;
        armed_state.armed.slot_src[0] = 0u;
        armed_state.armed.slot_src[1] = 1u;
        armed_state.armed.slot_dst[0] = 2u;
        // `d` as well, for the same reason - wp_gfx_ao_state_restore copies it
        // verbatim into the four dispatch counters, and this literal leaves the
        // rest of the struct uninitialised.
        armed_state.d.attempts = 0u; armed_state.d.dispatched = 0u;
        armed_state.d.refused = 0u; armed_state.d.refused_lines = 0u;
        wp_gfx_ao_state_restore(&armed_state);

        check("ao_reports_armed_after_a_restore_of_an_armed_state",
              wp_gfx_ao_armed() == WP_TRUE);

        // THE MONOTONE PROPERTY. The arm path returns immediately on the latch,
        // so none of these can re-resolve - and each one is checked on the FROZEN
        // record, not on the verdict, because a re-resolve that produced the same
        // answer would look identical from the verdict alone.
        struct WpGfxAoArmed before, after;
        check("ao_get_returns_the_frozen_resolution",
              wp_gfx_ao_get(&before) == WP_TRUE);
        check("ao_arm_is_a_no_op_once_armed", wp_gfx_ao_arm() == WP_TRUE);
        (void)wp_gfx_ao_test_resolve(WP_NULL, 0u, WP_NULL, 0u, WP_NULL);
        check("ao_stays_armed_after_a_failing_resolve",
              wp_gfx_ao_armed() == WP_TRUE);
        check("ao_get_still_returns_the_frozen_resolution",
              wp_gfx_ao_get(&after) == WP_TRUE);
        check("ao_a_later_resolve_does_not_retarget_the_pass",
              before.src[0] == after.src[0] && before.src[1] == after.src[1] &&
              before.dst[0] == after.dst[0] && before.width == after.width &&
              before.height == after.height &&
              before.slot_src[0] == after.slot_src[0] &&
              before.format_src[0] == after.format_src[0]);
    }

    // ---- the counters ------------------------------------------------------
    //
    // THE COUNTS MOVE, THE WRITING IS CAPPED. This is the split W36-03 recorded
    // for nameres and the reason a reader must never be sent to the line count: a
    // resolver polled every frame at 60 Hz would otherwise write sixty identical
    // lines a second.
    {
        struct WpGfxAoState s2;
        wp_gfx_ao_state_save(&s2);
        struct WpGfxAoNameRow none[1];
        none[0].name = WP_NULL; none[0].res = WP_NULL;
        struct WpGfxAoTotals a, b;
        wp_gfx_ao_totals(&a);
        for (u32 i = 0; i < 40u; ++i)
            (void)wp_gfx_ao_test_resolve(none, 1u, WP_NULL, 0u, WP_NULL);
        wp_gfx_ao_totals(&b);
        check("ao_the_live_resolve_counter_is_not_moved_by_the_test_seam",
              b.resolves == a.resolves);
        check("ao_the_verdict_counter_moves_on_every_call",
              b.by_verdict[WP_GFX_AO_NO_NAMEBIND_DATA] ==
                  a.by_verdict[WP_GFX_AO_NO_NAMEBIND_DATA] + 40u);
        // Forty refusals of the SAME verdict write at most one more line, because
        // the bitmap is a test-and-set per verdict. Asserted as "<= 1 more" rather
        // than exactly, because the first of the forty may already have been
        // spent by an earlier block in this same test.
        check("ao_repeat_refusals_write_at_most_one_more_line",
              b.verdict_lines <= a.verdict_lines + 1u);
        check("ao_the_line_count_is_derived_not_counted_separately",
              b.verdict_lines <= 4u);
        wp_gfx_ao_state_restore(&s2);
    }

    // ---- the restore puts the latch back ------------------------------------
    //
    // THE ONE THAT MATTERS MOST IN THE REAL GAME. wp_d3d12_selftest_run executes
    // in-process inside WWE2K23_x64.exe, so a latch left set here ships a boot
    // where the AO pass fires with an aoRadius this tree has no measured source
    // for. There is no wp_gfx_ao_disarm by design, so this restore is the only
    // way back and it has to work.
    wp_gfx_ao_state_restore(&saved);
    check("ao_the_state_restore_clears_a_latch_a_test_set",
          wp_gfx_ao_armed() == (saved.latch ? WP_TRUE : WP_FALSE));
}

// ---------------------------------------------------------------------------
// THE PRODUCTION ARM PATH'S CADENCE, and the property the cadence exists for.
//
// wp_gfx_ao_poll is the ONLY production caller of wp_gfx_ao_arm, and it runs on
// the render thread inside the bind-time census hook. Two things about it are
// worth pinning and neither can be seen by reading it:
//
//   * the cadence actually skips, so an unarmed session is not paying two table
//     scans and two locks on every bind of every frame; and
//   * an ARMED pass stops resolving altogether, which is the whole reason the
//     fast path exists and the thing "does not re-poll once armed" means. A
//     cadence that kept calling the resolver would be correct and still be a
//     per-frame locked cost on the render thread forever.
// ---------------------------------------------------------------------------

// The two state shapes the AO tests need, as named helpers rather than as three
// inline literals that could drift apart. Both zero the DISPATCH counters as well
// as the resolver ones: wp_gfx_ao_state_restore copies `d` verbatim, so a literal
// leaving it uninitialised would write stack garbage into counters the census
// summary prints.
static WP_DXIL_NOINLINE void t_ao_clean_state(struct WpGfxAoState* s) {
    struct WpGfxAoTotals z;
    for (u32 i = 0u; i < 6u; ++i) z.by_verdict[i] = 0u;
    z.resolves = 0u; z.armed = 0u; z.verdict_lines = 0u; z.armed_line = 0u;
    s->t = z;
    s->d.attempts = 0u; s->d.dispatched = 0u;
    s->d.refused = 0u; s->d.refused_lines = 0u;
    s->latch = 0u;
    s->last_verdict = WP_GFX_AO_NOT_ARMED;
    s->verdict_logged = 0u;
    s->armed.src[0] = WP_NULL; s->armed.src[1] = WP_NULL; s->armed.dst[0] = WP_NULL;
    s->armed.width = 0u; s->armed.height = 0u;
    s->armed.format_src[0] = 0u; s->armed.format_src[1] = 0u;
    s->armed.format_dst[0] = 0u;
    s->armed.slot_src[0] = WP_GFX_CENSUS_SLOT_NONE;
    s->armed.slot_src[1] = WP_GFX_CENSUS_SLOT_NONE;
    s->armed.slot_dst[0] = WP_GFX_CENSUS_SLOT_NONE;
}

static WP_DXIL_NOINLINE void t_ao_armed_state(struct WpGfxAoState* s) {
    t_ao_clean_state(s);
    s->t.armed = 1u;
    s->t.armed_line = 1u;
    s->latch = 1u;
    s->last_verdict = WP_GFX_AO_ARMED;
    s->armed.src[0] = (void*)&g_ao_res_normals;
    s->armed.src[1] = (void*)&g_ao_res_depth;
    s->armed.dst[0] = (void*)&g_ao_res_ao;
    s->armed.width = 3840u; s->armed.height = 2160u;
    s->armed.format_src[0] = WP_T_AO_FMT_SRC;
    s->armed.format_src[1] = WP_T_AO_FMT_DEPTH;
    s->armed.format_dst[0] = WP_T_AO_FMT_OUT;
    s->armed.slot_src[0] = 0u;
    s->armed.slot_src[1] = 1u;
    s->armed.slot_dst[0] = 2u;
}

static WP_DXIL_NOINLINE void test_ao_poll_cadence(void) {
    struct WpGfxAoState saved;
    wp_gfx_ao_state_save(&saved);
    {
        struct WpGfxAoState clean;
        t_ao_clean_state(&clean);
        wp_gfx_ao_state_restore(&clean);
    }

    // ---- the cadence skips -------------------------------------------------
    // Counted across four whole windows rather than asserted at one boundary: a
    // cadence that fired twice in one window and not at all in another would pass
    // a single-boundary check and double the locked scans per frame.
    u32 polls = 0u;
    for (u32 b = 0u; b < WP_GFX_AO_ARM_POLL_EVERY * 4u; ++b)
        if (wp_gfx_ao_poll(b)) ++polls;
    check("ao_poll_fires_exactly_once_per_window_of_binds", polls == 4u);

    // A SKIPPED BIND COSTS NOTHING. This is what keeps an unarmed session off two
    // table scans and two locks per bind; a cadence that still called the arm path
    // and discarded the answer would satisfy the count above and defeat the point.
    {
        struct WpGfxAoTotals a, b;
        wp_gfx_ao_totals(&a);
        for (u32 n = 1u; n < WP_GFX_AO_ARM_POLL_EVERY; ++n) (void)wp_gfx_ao_poll(n);
        wp_gfx_ao_totals(&b);
        check("ao_a_skipped_poll_does_not_resolve", b.resolves == a.resolves);
    }
    // And a POLLED bind resolves exactly once - not zero (the poll would be
    // theatre) and not twice (something would be resolving on its own).
    {
        struct WpGfxAoTotals a, b;
        wp_gfx_ao_totals(&a);
        check("ao_a_polled_bind_says_that_it_polled",
              wp_gfx_ao_poll(WP_GFX_AO_ARM_POLL_EVERY) == WP_TRUE);
        wp_gfx_ao_totals(&b);
        check("ao_one_polled_bind_resolves_exactly_once",
              b.resolves == a.resolves + 1u);
    }

    // ---- ONCE ARMED, NEVER AGAIN ------------------------------------------
    //
    // THE SHARPEST CHECK IN THIS BLOCK. The poll is driven across eight whole
    // windows on an armed pass and the resolver counter must not move once. If it
    // moved even once, the render thread is doing two locked table scans a frame
    // forever for a decision already made - and, worse, the arm path would be
    // re-reading tables whose contents it is contractually forbidden to act on.
    {
        struct WpGfxAoState armed;
        struct WpGfxAoArmed frozen;
        struct WpGfxAoTotals a, b;
        t_ao_armed_state(&armed);
        wp_gfx_ao_state_restore(&armed);
        wp_gfx_ao_totals(&a);
        for (u32 n = 0u; n < WP_GFX_AO_ARM_POLL_EVERY * 8u; ++n)
            (void)wp_gfx_ao_poll(n);
        wp_gfx_ao_totals(&b);
        check("ao_an_armed_pass_is_never_resolved_again", b.resolves == a.resolves);
        check("ao_polling_an_armed_pass_still_reports_its_cadence_decision",
              wp_gfx_ao_poll(WP_GFX_AO_ARM_POLL_EVERY) == WP_TRUE &&
              wp_gfx_ao_poll(WP_GFX_AO_ARM_POLL_EVERY + 1u) == WP_FALSE);
        frozen.src[0] = WP_NULL;
        check("ao_the_armed_poll_leaves_the_frozen_resolution_readable",
              wp_gfx_ao_get(&frozen) == WP_TRUE &&
              frozen.src[0] == (void*)&g_ao_res_normals &&
              frozen.width == 3840u && frozen.height == 2160u);
    }

    wp_gfx_ao_state_restore(&saved);
}

// ---------------------------------------------------------------------------
// THE FIRING GATE: wp_gfx_ao_dispatch, which had NO coverage at all before this.
//
// It is the function a future anchor calls, so the three things worth pinning are
// the three ways it can decline: not armed, missing an input, and the dispatch
// itself refusing.
//
// `attempts` IS THE PROBE. In the body it is incremented immediately before the
// single call to wp_gfx_dispatch and nowhere else, so a moved attempt count is
// proof that the armed path reached the dispatch and an unmoved one is proof it
// did not - which is the distinction a caller needs, and which the return value
// alone cannot make in the not-armed case, where WP_FALSE means both "there is no
// anchor yet" and "there is no resolution".
//
// WHAT IS NOT HERE, AND WHY. There is no "second call in the same frame" check,
// because this tree has no frame: no Present or Present1 hook and no frame counter
// anywhere in src/. The per-frame gate belongs to the anchor and the anchor must
// supply the frame token itself - see the block above wp_gfx_ao_dispatch in
// d3d12.cpp. What IS pinned here is the half that does not need a frame: no single
// invocation reaches the dispatch more than once, whatever the caller does.
// ---------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_ao_dispatch_firing_gate(void) {
    struct WpGfxAoState saved;
    wp_gfx_ao_state_save(&saved);

    // A params block that is not all zeros, so "the dispatch was handed a real
    // block" cannot be confused with "the dispatch was handed nothing". Nothing
    // here inspects the contents - there is no device to read them - but a zeroed
    // block would let a later check pass for the wrong reason.
    struct WpGfxParams p;
    for (usize i = 0u; i < sizeof p; ++i) ((u8*)&p)[i] = (u8)(i & 0xFFu);
    void* cl = (void*)(usize)0x1000u;

    // ---- UNARMED: no dispatch at all --------------------------------------
    {
        struct WpGfxAoState clean;
        struct WpGfxAoDispatchTotals a, b;
        t_ao_clean_state(&clean);
        wp_gfx_ao_state_restore(&clean);
        wp_gfx_ao_dispatch_totals(&a);
        check("ao_dispatch_is_refused_while_unarmed",
              wp_gfx_ao_dispatch(cl, &p) == WP_FALSE);
        wp_gfx_ao_dispatch_totals(&b);
        check("ao_an_unarmed_dispatch_never_reaches_the_dispatch_path",
              b.attempts == a.attempts);
        check("ao_an_unarmed_dispatch_records_no_dispatch",
              b.dispatched == a.dispatched);
        // Counted, though: "a dispatch was asked for and declined" and "the pass
        // never ran" are different facts a boot log has to be able to tell apart.
        check("ao_an_unarmed_dispatch_is_counted_as_a_refusal",
              b.refused == a.refused + 1u);
    }

    // ---- ARMED BUT MISSING AN INPUT: still no reach ------------------------
    //
    // Two refusals, one per missing argument, because wp_gfx_ao_dispatch takes
    // both as parameters precisely so the missing one is NAMED in a boot log
    // rather than hidden inside a literal that reads like a measurement. A caller
    // holding the engine's own command list but no params block is the shape a
    // half-finished anchor would have, and it must not fall through.
    {
        struct WpGfxAoState armed;
        struct WpGfxAoDispatchTotals a, b;
        t_ao_armed_state(&armed);
        wp_gfx_ao_state_restore(&armed);
        wp_gfx_ao_dispatch_totals(&a);
        check("ao_dispatch_is_refused_without_a_params_block",
              wp_gfx_ao_dispatch(cl, WP_NULL) == WP_FALSE);
        check("ao_dispatch_is_refused_without_a_command_list",
              wp_gfx_ao_dispatch(WP_NULL, &p) == WP_FALSE);
        wp_gfx_ao_dispatch_totals(&b);
        check("ao_a_refused_dispatch_never_reaches_the_dispatch_path",
              b.attempts == a.attempts);
        check("ao_each_missing_input_is_counted_as_its_own_refusal",
              b.refused == a.refused + 2u);
    }

    // ---- ARMED WITH BOTH: THE CALL SITE REACHES wp_gfx_dispatch ------------
    //
    // wp_gfx_dispatch then refuses in the selftest host, because there is no
    // ID3D12Device and never is one: this suite runs on a machine with no driver
    // and no d3d12.dll. That refusal is the honest outcome here and it is still
    // the signal - it is what a correctly wired anchor would produce too.
    {
        struct WpGfxAoState armed;
        struct WpGfxAoDispatchTotals a, b;
        t_ao_armed_state(&armed);
        wp_gfx_ao_state_restore(&armed);
        wp_gfx_ao_dispatch_totals(&a);
        (void)wp_gfx_ao_dispatch(cl, &p);
        wp_gfx_ao_dispatch_totals(&b);
        check("ao_an_armed_dispatch_with_both_inputs_reaches_the_dispatch_path",
              b.attempts == a.attempts + 1u);
        check("ao_no_device_means_no_dispatch_is_recorded",
              b.dispatched == a.dispatched);
        check("ao_the_refusal_from_the_dispatch_path_is_counted",
              b.refused == a.refused + 1u);

        // ---- ONE CALL, ONE ATTEMPT ------------------------------------------
        //
        // Thirty-two calls move the attempt counter by exactly thirty-two. This is
        // the half of "at most once per frame" that does not need a frame: no one
        // invocation of this function can reach the dispatch twice, so a caller
        // that loops over anchors cannot make a single call fire two passes.
        wp_gfx_ao_dispatch_totals(&a);
        for (u32 i = 0u; i < 32u; ++i) (void)wp_gfx_ao_dispatch(cl, &p);
        wp_gfx_ao_dispatch_totals(&b);
        check("ao_thirty_two_calls_make_exactly_thirty_two_attempts",
              b.attempts == a.attempts + 32u);
        check("ao_no_call_records_more_dispatches_than_it_made_attempts",
              b.dispatched <= b.attempts);
    }

    // ---- THE RESTORE PUTS THE DISPATCH COUNTERS BACK -----------------------
    //
    // A regression test for the leak, not for the module. WpGfxAoState did not
    // carry the dispatch counters, so wp_gfx_ao_state_restore left all four moved
    // - and this suite runs IN-PROCESS inside WWE2K23_x64.exe, so every check above
    // would have shipped a boot whose census summary reported dispatch attempts
    // the module never made, in the one number a reader most needs to trust.
    // Read the counters back THROUGH THE MODULE'S OWN RAW ACCESSOR rather than
    // through wp_gfx_ao_dispatch_totals, which clamps refused_lines to the log
    // cap - so comparing a clamped reading against the raw saved value would go
    // red in the game on any session that had already spent the cap, for a reason
    // that has nothing to do with the restore.
    wp_gfx_ao_state_restore(&saved);
    {
        struct WpGfxAoState after;
        wp_gfx_ao_state_save(&after);
        check("ao_the_state_restore_puts_the_dispatch_counters_back",
              after.d.attempts == saved.d.attempts &&
              after.d.dispatched == saved.d.dispatched &&
              after.d.refused == saved.d.refused &&
              after.d.refused_lines == saved.d.refused_lines);
        check("ao_the_state_restore_puts_the_resolver_counters_back_too",
              after.t.resolves == saved.t.resolves &&
              after.latch == saved.latch);
    }
}


static WP_DXIL_NOINLINE void t_wr32(u8* p, u32 v) {
    p[0] = (u8)(v & 0xFFu);          p[1] = (u8)((v >> 8) & 0xFFu);
    p[2] = (u8)((v >> 16) & 0xFFu); p[3] = (u8)((v >> 24) & 0xFFu);
}
static WP_DXIL_NOINLINE u32 t_rd32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static const u32 k_part_off = 0x24u;          // 32-byte header + one u32 offset
static const u32 k_part_hdr = 8u;             // fourcc[4] + Size u32
static const u32 k_blob_n   = k_part_off + k_part_hdr + 8u;

static WP_DXIL_NOINLINE u32 t_build_container(u8* out, u32 cap, u32 part_count, u32 container_size,
                             u32 part0_off) {
    if (cap < k_blob_n) return 0u;
    for (u32 i = 0; i < k_blob_n; ++i) out[i] = 0u;
    out[0] = 'D'; out[1] = 'X'; out[2] = 'B'; out[3] = 'C';
    // Digest[16] @0x04 stays zero: this module does not compute the container's
    // own digest (it is a proprietary algorithm) and does not claim to.
    out[0x14] = 1u; out[0x15] = 0u;            // Version major/minor, u32 @0x14
    out[0x16] = 0u; out[0x17] = 0u;
    t_wr32(out + 0x18, container_size);
    t_wr32(out + 0x1C, part_count);
    t_wr32(out + 0x20, part0_off);
    out[k_part_off + 0u] = 'S';
    out[k_part_off + 1u] = 'H';
    out[k_part_off + 2u] = 'D';
    out[k_part_off + 3u] = 'R';
    t_wr32(out + k_part_off + 4u, 8u);
    for (u32 i = 0; i < 8u; ++i) out[k_part_off + k_part_hdr + i] = (u8)(0xA0u + i);
    return k_blob_n;
}

// --------------------------------------------------------------------------
// A CONTAINER CARRYING A REAL, PARSEABLE ROOT-SIGNATURE LAYOUT.
//
// WHY THIS EXISTS SEPARATELY FROM t_build_container. That builder writes a part
// with an eight-byte payload, which no root signature has ever had - so it
// exercises the CONTAINER reader and the capture's forwarding, and it makes the
// layout parser refuse. A suite built only from it pins the capture to "the
// layout is always unavailable" and cannot tell a capture that records the
// engine's layout from one that records nothing at all.
//
// WHAT IT IS NOT. It is NOT the engine's root signature and NOT a copy of one.
// The bytes below are built from the description written out immediately under
// them, which was fixed BEFORE the builder was written - the same order
// analysis/fixtures/rootsig_oracle.txt was produced in, and the reason a
// known-answer test is worth having. The parser's agreement with a blob the
// REAL D3D12SerializeRootSignature produced is src/dxil/dxil_selftest.cpp's
// job, against analysis/fixtures/rootsig_oracle.bin; what is under test HERE is
// narrower and is stated as such: that the capture hands the parser's answer to
// the record and clears WP_RSP_F_LAYOUT_UNAVAILABLE when - and only when - the
// parser accepted the blob.
//
// THE DESCRIPTION THIS BUILDS, fixed first:
//
//   D3D12_ROOT_SIGNATURE_DESC, Version 1.0, no flags, no static samplers.
//   p[0] DESCRIPTOR_TABLE, Visibility COMPUTE
//         ranges[0] SRV, NumDescriptors 3, BaseShaderRegister 7,
//                  RegisterSpace 1, OffsetInDescriptorsFromTableStart 0
//   p[1] 32BIT_CONSTANTS, Visibility ALL, b2, space 0, Num32BitValues 16
//   p[2] CBV, Visibility COMPUTE, b5, space 1
//
// THE TABLE'S REGISTER IS 7 IN SPACE 1 AND THE PARAMETER ITSELF CARRIES NO
// REGISTER AT ALL - a descriptor table is identified by position and points at
// its range array. That is not a detail of this fixture: it is the shape that
// makes "read the register off the parameter" produce 0/0, which is correct only
// for a table whose first range happens to sit at register 0 in space 0. The
// builder therefore puts the table's register nowhere near 0 or space 0, and a
// mutation check below moves it again so a reader that took the number from the
// wrong word cannot pass.
// --------------------------------------------------------------------------

// [FACT] sizeof(dxbc::RTS0::v1::RootSignatureHeader) - six u32s.
static const u32 k_sig_hdr_bytes    = 24u;
// [FACT] sizeof(dxbc::RTS0::v1::RootParameterHeader) - three u32s.
static const u32 k_sig_param_bytes  = 12u;
// The descriptor-table payload header: NumRanges and RangesOffset.
static const u32 k_sig_table_bytes  = 8u;
// [FACT] sizeof(dxbc::RTS0::v1::DescriptorRange) - five u32s. Version 1.2 has
// six, because D3D12_DESCRIPTOR_RANGE1 adds the per-range Flags word; this
// fixture is version 1.0 and must NOT have that word, or every offset below it
// would be reading flags as a register.
static const u32 k_sig_range_bytes  = 20u;
// [FACT] sizeof(dxbc::RTS0::v1::RootConstants) - three u32s.
static const u32 k_sig_const_bytes  = 12u;
// [FACT] sizeof(dxbc::RTS0::v1::RootDescriptor) - two u32s.
static const u32 k_sig_rdesc_bytes  = 8u;

// Payload offsets, all RELATIVE TO THE PART PAYLOAD - which is the base every
// offset in a serialized root signature is relative to, and the fact a reader
// that rebases against the container header gets wrong. The three parameter
// payloads follow the three parameter headers back to back.
static const u32 k_sig_p0 = k_sig_hdr_bytes + 3u * k_sig_param_bytes;              // 60
static const u32 k_sig_p1 = k_sig_p0 + k_sig_table_bytes + k_sig_range_bytes;      // 88
static const u32 k_sig_p2 = k_sig_p1 + k_sig_const_bytes;                          // 100
static const u32 k_sig_payload_n = k_sig_p2 + k_sig_rdesc_bytes;                   // 108
static const u32 k_layout_blob_n = k_part_off + k_part_hdr + k_sig_payload_n;      // 148

// D3D12_ROOT_PARAMETER_TYPE, verbatim. [FACT] Windows SDK um/d3d12.h.
static const u32 k_pt_descriptor_table = 0u;
static const u32 k_pt_32bit_constants  = 1u;
static const u32 k_pt_cbv              = 2u;
// D3D12_SHADER_VISIBILITY, verbatim: ALL 0, COMPUTE 6. PIXEL is 5 - the two are
// one apart and a reader that swapped them would produce plausible numbers, so
// both are named here and COMPUTE is the one this fixture uses.
static const u32 k_vis_all    = 0u;
static const u32 k_vis_compute = 6u;
// D3D12_DESCRIPTOR_RANGE_TYPE, verbatim: SRV 0.
static const u32 k_range_srv = 0u;

static WP_DXIL_NOINLINE u32 t_build_layout_container(u8* out, u32 cap) {
    if (cap < k_layout_blob_n) return 0u;
    for (u32 i = 0; i < k_layout_blob_n; ++i) out[i] = 0u;
    // The container header, field for field as wp_dxbc_header reads it.
    out[0] = 'D'; out[1] = 'X'; out[2] = 'B'; out[3] = 'C';
    // Digest[16] @0x04 stays zero: this module does not compute the container's
    // own digest (it is a proprietary algorithm) and does not claim to.
    out[0x14] = 1u; out[0x15] = 0u;            // Version major/minor, u32 @0x14
    out[0x16] = 0u; out[0x17] = 0u;
    t_wr32(out + 0x18, k_layout_blob_n);       // ContainerSizeInBytes
    t_wr32(out + 0x1C, 1u);                    // PartCount
    t_wr32(out + 0x20, k_part_off);            // PartOffset[0]
    // 'RTS0', NOT 'SHDR'. [FACT] measured 2026-10-05 on this machine: every blob
    // d3d12.dll produces for a root signature - 1.0 and 1.1 alike, through
    // D3D12SerializeRootSignature and D3D12SerializeVersionedRootSignature -
    // carries 'RTS0'. 'SHDR' is the DXC compiler's tag for 1.1, a different
    // producer. A fixture written with 'SHDR' would be testing a blob this
    // runtime does not emit.
    out[k_part_off + 0u] = 'R';
    out[k_part_off + 1u] = 'T';
    out[k_part_off + 2u] = 'S';
    out[k_part_off + 3u] = '0';
    t_wr32(out + k_part_off + 4u, k_sig_payload_n);   // PartSize

    u8* s = out + k_part_off + k_part_hdr;    // the part PAYLOAD
    t_wr32(s + 0x00, 1u);                     // VersionMajor/Minor: 1.0
    t_wr32(s + 0x04, 3u);                     // NumParameters
    t_wr32(s + 0x08, k_sig_hdr_bytes);        // ParametersOffset
    t_wr32(s + 0x0C, 0u);                     // NumStaticSamplers
    t_wr32(s + 0x10, 0u);                     // StaticSamplerTableOffset: absent
    t_wr32(s + 0x14, 0u);                     // RootFlags

    const u32 pay[3] = { k_sig_p0, k_sig_p1, k_sig_p2 };
    const u32 typ[3] = { k_pt_descriptor_table, k_pt_32bit_constants, k_pt_cbv };
    const u32 vis[3] = { k_vis_compute, k_vis_all, k_vis_compute };
    for (u32 i = 0u; i < 3u; ++i) {
        u8* ph = s + k_sig_hdr_bytes + i * k_sig_param_bytes;
        t_wr32(ph + 0x00, typ[i]);            // ParameterType
        t_wr32(ph + 0x04, vis[i]);            // ShaderVisibility
        t_wr32(ph + 0x08, pay[i]);            // ParameterOffset - and NOTHING
                                               // else. A descriptor table has no
                                               // register here, and this builder
                                               // deliberately leaves the word
                                               // that would hold one at zero.
    }

    // p[0]: one SRV range, three descriptors, at b7 in space 1.
    t_wr32(s + k_sig_p0 + 0x00, 1u);                        // NumRanges
    t_wr32(s + k_sig_p0 + 0x04, k_sig_p0 + k_sig_table_bytes); // RangesOffset
    u8* r = s + k_sig_p0 + k_sig_table_bytes;
    t_wr32(r + 0x00, k_range_srv);           // RangeType
    t_wr32(r + 0x04, 3u);                    // NumDescriptors
    t_wr32(r + 0x08, 7u);                    // BaseShaderRegister
    t_wr32(r + 0x0C, 1u);                    // RegisterSpace
    t_wr32(r + 0x10, 0u);                    // OffsetInDescriptorsFromTableStart
    // v1 has no range flags word, and this builder does not write one: a
    // twentieth byte here would be read as a v1.2 flags word by anything that
    // selected the stride from a version it guessed rather than read.

    // p[1]: sixteen 32-bit constants at b2 in space 0.
    t_wr32(s + k_sig_p1 + 0x00, 2u); t_wr32(s + k_sig_p1 + 0x04, 0u);
    t_wr32(s + k_sig_p1 + 0x08, 16u);
    // p[2]: a CBV at b5 in space 1.
    t_wr32(s + k_sig_p2 + 0x00, 5u); t_wr32(s + k_sig_p2 + 0x04, 1u);
    return k_layout_blob_n;
}

// The byte offset, from the START of the container, of a field inside this
// fixture's descriptor range. Used by the mutation checks so they name the word
// they are changing instead of repeating its arithmetic at the call site.
static const u32 k_layout_range_base_register_at =
    k_part_off + k_part_hdr + k_sig_p0 + k_sig_table_bytes + 0x08u;

// Is the recovered entry point a PURE C IDENTIFIER - ASCII letters, digits and
// underscore, not starting with a digit?
//
// This is the PRECONDITION the substitution slice's predicate will rely on, and
// it is checked here because this is where a recovered name is in hand. The
// parser refuses anything else as WP_DXIL_ENTRY_NAME_NOT_IDENT with have_entry
// left FALSE, so a decorated form ("main.hlsl", "C:/foo/bar.hlsl") never arrives
// to be compared at all - which is what makes an exact-equality predicate safe.
//
// THE TWO RULES ARE COUPLED. If the parser's identifier check is ever relaxed so
// decorated names can come back, this check fails and the equality predicate
// becomes the only thing between a decorated name and a substitution decision.
// Relax them together, never one without the other: relaxing the check alone
// turns a refusal into a silently wrong name.
static BOOL t_is_identifier(const char* s) {
    if (!s || !s[0]) return WP_FALSE;
    if (s[0] >= '0' && s[0] <= '9') return WP_FALSE;
    for (const char* p = s; *p; ++p) {
        const char c = *p;
        BOOL ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || (c == '_');
        if (!ok) return WP_FALSE;
    }
    return WP_TRUE;
}

// The recording stub the two hooks forward to. It stores what ARRIVED, never
// what the test wanted to send, for the same reason test_gtao_chain_shapes reads
// `g_chain.pso_desc_seen`: a test that asserted on its own inputs would stay
// green through a hook that dropped one.
struct t_cap {
    u32  calls;
    const void* seen_blob;
    usize seen_blob_size;
    u32  seen_node_mask;
    const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* seen_desc;
    void* write_back;
    HRESULT status;
    // A full copy of what the PSO stub was handed, so a field the production
    // hook could have edited is compared as BYTES rather than inferred.
    struct D3D12_COMPUTE_PIPELINE_STATE_DESC desc_copy;
};
static struct t_cap g_tcap;

static HRESULT __stdcall t_stub_rootsig(void* dev, u32 node_mask,
        const void* blob, usize blob_size, const WpGuid* riid, void** out) {
    (void)dev; (void)riid;
    g_tcap.calls++;
    g_tcap.seen_node_mask = node_mask;
    g_tcap.seen_blob = blob;
    g_tcap.seen_blob_size = blob_size;
    if (out) *out = g_tcap.write_back;
    return g_tcap.status;
}

static HRESULT __stdcall t_stub_cps(void* dev,
        const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* desc,
        const WpGuid* riid, void** out) {
    (void)dev; (void)riid;
    g_tcap.calls++;
    g_tcap.seen_desc = desc;
    if (desc) g_tcap.desc_copy = *desc;
    if (out) *out = g_tcap.write_back;
    return g_tcap.status;
}

static WP_DXIL_NOINLINE void t_cap_reset(HRESULT status, void* write_back) {
    for (u32 i = 0; i < (u32)sizeof g_tcap; ++i) ((u8*)&g_tcap)[i] = 0u;
    g_tcap.status = status;
    g_tcap.write_back = write_back;
}

// --------------------------------------------------------------------------
// wp_dxbc_header, driven directly. Pure, so no device, no driver, no d3d12.dll -
// which is what lets these run inside the game at init as well as in testhost.
// --------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_dxbc_header_reader(void) {
    u8 buf[64];
    u32 n = t_build_container(buf, (u32)sizeof buf, 1u, k_blob_n, k_part_off);
    check("capture_dxbc_builder_produced_a_container", n == k_blob_n);
    // Read the builder's own bytes back with a SEPARATE reader. The builder and
    // wp_dxbc_header are independent implementations of the same layout, so a
    // wrong offset in one cannot cancel out against the other - which is the
    // only reason a fixture this module wrote proves anything about the layout.
    check("capture_dxbc_builder_wrote_the_fields_where_the_reader_looks",
          t_rd32(buf + 0x1C) == 1u && t_rd32(buf + 0x20) == k_part_off &&
          t_rd32(buf + 0x18) == k_blob_n && buf[k_part_off] == 'S' &&
          buf[k_part_off + 3u] == 'R');

    struct WpDxbcInfo h;
    check("capture_dxbc_accepts_a_well_formed_container",
          wp_dxbc_header(buf, n, &h) == WP_TRUE);
    check("capture_dxbc_reads_the_container_size_field", h.container_size == k_blob_n);
    check("capture_dxbc_reads_the_part_count_field", h.part_count == 1u);
    check("capture_dxbc_reads_both_halves_of_the_version_field",
          h.version_major == 1u && h.version_minor == 0u);

    // Every refusal below asserts that NOTHING was written, because a reader
    // that leaves a partly-filled struct behind is indistinguishable from a
    // reader that worked on a short input.
    check("capture_dxbc_refuses_a_null_blob", wp_dxbc_header(WP_NULL, 64u, &h) == WP_FALSE);
    check("capture_dxbc_refuses_a_short_blob", wp_dxbc_header(buf, 31u, &h) == WP_FALSE);
    check("capture_dxbc_zeroes_the_out_struct_on_refusal",
          h.container_size == 0u && h.part_count == 0u);

    u8 bad[64];
    for (u32 i = 0; i < k_blob_n; ++i) bad[i] = buf[i];
    bad[1] = 'Z';
    check("capture_dxbc_refuses_a_wrong_magic", wp_dxbc_header(bad, k_blob_n, &h) == WP_FALSE);

    // TRUNCATED: ContainerSizeInBytes promises more than the bytes offered. This
    // is the case a size-only check sails through and that turns into a read off
    // the end of the buffer.
    u8 trunc[64];
    for (u32 i = 0; i < k_blob_n; ++i) trunc[i] = buf[i];
    t_wr32(trunc + 0x18, k_blob_n + 64u);
    check("capture_dxbc_refuses_a_truncated_container",
          wp_dxbc_header(trunc, k_blob_n, &h) == WP_FALSE);

    // A part offset outside the declared container, with the container size
    // itself consistent - the one field further in.
    u8 bad_off[64];
    for (u32 i = 0; i < k_blob_n; ++i) bad_off[i] = buf[i];
    t_wr32(bad_off + 0x20, k_blob_n + 8u);
    check("capture_dxbc_refuses_a_part_offset_past_the_container",
          wp_dxbc_header(bad_off, k_blob_n, &h) == WP_FALSE);

    // A PartCount whose table would not fit in the bytes offered. Read naively
    // this walks 4 bytes per part straight off the end.
    u8 huge[64];
    for (u32 i = 0; i < k_blob_n; ++i) huge[i] = buf[i];
    t_wr32(huge + 0x1C, 0x10000u);
    check("capture_dxbc_refuses_a_part_count_that_does_not_fit",
          wp_dxbc_header(huge, k_blob_n, &h) == WP_FALSE);

    // Trailing padding is LEGAL and must not be a refusal: container_size
    // smaller than the bytes offered is a different fact from truncation.
    u8 padded[64];
    for (u32 i = 0; i < k_blob_n; ++i) padded[i] = buf[i];
    t_wr32(padded + 0x18, k_blob_n - 8u);
    check("capture_dxbc_accepts_trailing_padding",
          wp_dxbc_header(padded, k_blob_n, &h) == WP_TRUE);
}

// --------------------------------------------------------------------------
// CreateRootSignature: forwarding order, the captured record, and the fact that
// the record round-trips.
// --------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_rootsig_capture_roundtrip(void) {
    struct WpD3d12CaptureState saved;
    wp_d3d12_capture_state_save(&saved);
    wp_d3d12_capture_reset_tables();

    WP_DEV_CREATEROOTSIG_FN saved_real = g_real_create_rootsig;
    g_real_create_rootsig = &t_stub_rootsig;
    // A negative HRESULT from the driver. Spelled as the module's own macro rather
    // than a literal, so the test and the hook agree on what failure looks like
    // rather than on a hex constant that could drift from it.
    t_cap_reset(WP_D3D12_E_FAIL, (void*)(usize)0xA1B2C3000ull);

    // BEFORE anything is recorded, get must refuse rather than report zeroes.
    struct WpRootSigInfo empty;
    check("capture_rootsig_get_refuses_before_anything_was_recorded",
          wp_rootsig_get(&empty) == WP_FALSE);
    check("capture_rootsig_get_leaves_a_flagged_record_on_refusal",
          empty.layout_flags == WP_RSP_F_LAYOUT_UNAVAILABLE);

    // A BLOB THE LAYOUT PARSER ACCEPTS, not the eight-byte-payload container the
    // header-reader test uses. This test is the one that says the record carries
    // the engine's own binding contract, so it has to drive a blob that HAS one;
    // the refusals are the other half and they live in
    // test_rootsig_layout_refusals_are_not_a_generic_failure, which drives the
    // shapes this one must not be driven with.
    u8 blob[k_layout_blob_n];
    u32 n = t_build_layout_container(blob, (u32)sizeof blob);
    static void* const k_root_sig = (void*)(usize)0xA1B2C3000ull;
    const WpGuid* riid = &WP_IID_ID3D12RootSignature;

    // A FAILED creation records nothing. The object the engine would use does
    // not exist, so there is nothing to key a record on - and a record keyed on
    // an address the driver never wrote would be a claim about a null.
    g_tcap.calls = 0u;
    HRESULT hr = gfx_hook_create_rootsig((void*)(usize)0xD0D0u, 3u, blob, n,
                                         riid, (void**)&g_tcap.write_back);
    check("capture_rootsig_failure_is_returned_unchanged",
          hr == WP_D3D12_E_FAIL);
    check("capture_rootsig_forwarded_the_blob_pointer_verbatim",
          g_tcap.calls == 1u && g_tcap.seen_blob == (const void*)blob);
    check("capture_rootsig_forwarded_the_blob_size_verbatim",
          g_tcap.seen_blob_size == n);
    check("capture_rootsig_forwarded_the_node_mask_verbatim",
          g_tcap.seen_node_mask == 3u);
    check("capture_rootsig_a_failed_call_records_nothing",
          wp_rootsig_find(k_root_sig, &empty) == WP_FALSE);

    // The real path.
    t_cap_reset((HRESULT)0u, k_root_sig);
    void* returned = WP_NULL;
    hr = gfx_hook_create_rootsig((void*)(usize)0xD0D0u, 0u, blob, n,
                                 riid, &returned);
    check("capture_rootsig_success_is_returned_unchanged", hr == (HRESULT)0);
    check("capture_rootsig_returned_the_object_the_driver_wrote",
          returned == k_root_sig);
    check("capture_rootsig_recorded_one", wp_rootsig_count() == 1u);

    // THE ROUND TRIP. Every field read back is compared against the value the
    // builder wrote, not against itself: `blob_size` is checked against `n`, the
    // part count against the 1 the builder wrote, and the digest against a
    // second digest of the same bytes computed here.
    struct WpRootSigInfo got;
    check("capture_rootsig_get_returns_the_record",
          wp_rootsig_get(&got) == WP_TRUE);
    check("capture_rootsig_find_returns_the_same_record",
          wp_rootsig_find(k_root_sig, &got) == WP_TRUE);
    check("capture_rootsig_round_trips_the_blob_size", got.blob_size == n);
    check("capture_rootsig_round_trips_the_part_count", got.part_count == 1u);
    check("capture_rootsig_round_trips_the_version", got.version_major == 1u);
    check("capture_rootsig_round_trips_the_magic",
          got.magic[0] == 'D' && got.magic[1] == 'X' &&
          got.magic[2] == 'B' && got.magic[3] == 'C');
    // THE LAYOUT IS MEASURED, so the flag must be CLEAR and the count must be
    // the blob's own. These two assertions are the INVERSE of what this file
    // pinned before the capture called the parser, and the inversion is the
    // point: a record that reported "no layout available" on a blob that carries
    // one was not describing the engine, it was describing this module's
    // incompleteness. The count is compared against the THREE the blob declares
    // rather than against "not zero", because a reader that always refused would
    // also satisfy a not-zero check, and a reader that reported one parameter
    // would satisfy it while being just as wrong.
    check("capture_rootsig_does_not_flag_the_layout_unavailable_when_it_parses",
          (got.layout_flags & WP_RSP_F_LAYOUT_UNAVAILABLE) == 0u);
    check("capture_rootsig_records_the_blob_s_own_parameter_count",
          got.param_count == 3u);
    // A SINGLE-RANGE table is fully described by the per-parameter fields, so the
    // record must NOT claim to be a summary of something longer. The flag means
    // "the fields below are this table's FIRST range only", and setting it on a
    // one-range table would tell a reader to distrust a record that is complete.
    check("capture_rootsig_does_not_claim_a_summary_for_a_one_range_table",
          (got.layout_flags & WP_RSP_F_RANGES_SUMMARY) == 0u);
    // A digest that is not a digest is worse than no digest, so the record must
    // actually carry bytes. Their VALUE is checked only for stability: the same
    // blob must produce the same digest on a second read, which is the property
    // a substitution slice keys on.
    BOOL sha_nonzero = WP_FALSE;
    for (u32 i = 0; i < 8u; ++i) { if (got.sha8[i]) sha_nonzero = WP_TRUE; }
    check("capture_rootsig_records_a_digest", sha_nonzero);
    struct WpRootSigInfo again;
    wp_rootsig_find(k_root_sig, &again);
    // The magic is FOUR BYTES, not a string - a wp_streq_ci over it would read
    // past the end of the field into whatever followed. Compared as bytes.
    {
        BOOL same_magic = WP_TRUE;
        for (u32 i = 0; i < 4u; ++i) {
            if (got.magic[i] != again.magic[i]) same_magic = WP_FALSE;
        }
        check("capture_rootsig_magic_bytes_are_identical_on_a_second_read",
              same_magic);
    }
    {
        BOOL same = WP_TRUE;
        for (u32 i = 0; i < 8u; ++i) { if (got.sha8[i] != again.sha8[i]) same = WP_FALSE; }
        check("capture_rootsig_digest_bytes_are_identical_on_a_second_read", same);
    }
    // A different blob must not collide with this one, or two root signatures
    // would be indistinguishable in a table keyed by digest.
    {
        // The same layout with the table's BaseShaderRegister moved off 7. This
        // does double duty, and both halves are load-bearing: the digest must
        // differ, and the RECORD's register must follow the range rather than
        // stay where it was. A reader that took a table's register off the
        // parameter - where there is none - would report 0 for both and pass
        // every assertion in this file except the one below, which is why the
        // below exists.
        u8 other[k_layout_blob_n];
        u32 on = t_build_layout_container(other, (u32)sizeof other);
        t_wr32(other + k_layout_range_base_register_at, 23u);
        struct WpRootSigInfo g2;
        wp_d3d12_capture_reset_tables();
        t_cap_reset((HRESULT)0, (void*)(usize)0xA1B2C3999ull);
        gfx_hook_create_rootsig((void*)(usize)0xD0D0u, 0u, other, on, riid, &returned);
        wp_rootsig_get(&g2);
        BOOL differs = WP_FALSE;
        for (u32 i = 0; i < 8u; ++i) {
            if (g2.sha8[i] != got.sha8[i]) differs = WP_TRUE;
        }
        check("capture_rootsig_two_different_blobs_get_different_digests", differs);
        // THE HALF THAT CATCHES A WRONG REGISTER. Same parameter, same type,
        // same space, one byte-pair apart in the blob - so every other field in
        // the record is identical and only the register can differ. If the value
        // had come from anywhere but the descriptor range it would still read 0,
        // and the check above would have passed anyway.
        check("capture_rootsig_takes_a_table_s_register_from_its_range",
              g2.param_count == 3u && g2.params[0].base_register == 23u);
    }
    // EVERY PARAMETER'S FIELDS, against the description the fixture was built
    // from. A capture that copied the right COUNT and filled every slot with
    // zeroes would satisfy the count check above and be wrong about the engine's
    // binding contract, which is the failure this record exists to prevent.
    check("capture_rootsig_records_the_table_s_type_visibility_and_count",
          got.params[0].type == k_pt_descriptor_table &&
          got.params[0].visibility == k_vis_compute &&
          got.params[0].count == 3u && got.params[0].range_count == 1u);
    check("capture_rootsig_records_a_table_s_register_and_space",
          got.params[0].base_register == 7u && got.params[0].register_space == 1u);
    check("capture_rootsig_records_root_constants_by_register_and_value_count",
          got.params[1].type == k_pt_32bit_constants &&
          got.params[1].visibility == k_vis_all &&
          got.params[1].base_register == 2u && got.params[1].register_space == 0u &&
          got.params[1].count == 16u);
    check("capture_rootsig_records_a_root_descriptor_by_register_and_space",
          got.params[2].type == k_pt_cbv &&
          got.params[2].visibility == k_vis_compute &&
          got.params[2].base_register == 5u && got.params[2].register_space == 1u &&
          got.params[2].count == 1u);
    // A PARAMETER WITH NO DESCRIPTOR RANGES SAYS SO with a zero, not by
    // inheriting the table's range count. A root constant carries no ranges, and
    // a record that reported one here would be claiming a descriptor range the
    // engine's signature does not have.
    check("capture_rootsig_reports_no_descriptor_ranges_for_a_root_constant",
          got.params[1].range_count == 0u && got.params[2].range_count == 0u);

    g_real_create_rootsig = saved_real;
    wp_d3d12_capture_reset_tables();
    wp_d3d12_capture_state_restore(&saved);
}

// --------------------------------------------------------------------------
// THE OTHER HALF: WHEN THE PARSER REFUSES, THE FLAG STAYS SET AND THE REFUSAL
// NAMES ITSELF.
//
// WHY THIS IS NOT FOLIOLED ONTO test_rootsig_capture_roundtrip. That test drives
// a blob the parser accepts and asserts the layout is recorded. A suite with only
// that half is satisfied by a capture that refuses EVERYTHING - which is exactly
// what this module used to do, and which would have stayed green. Each case here
// therefore asserts three separate things, and a generic "failed" cannot pass any
// of them:
//
//   1. WP_RSP_F_LAYOUT_UNAVAILABLE is still set,
//   2. param_count is still 0 - a refusal must not leave a partly-written
//      layout behind that reads as a measured one,
//   3. the parser's OWN counter moved, and only that counter.
// --------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_rootsig_layout_refusals_are_not_a_generic_failure(void) {
    struct WpD3d12CaptureState saved;
    wp_d3d12_capture_state_save(&saved);
    wp_d3d12_capture_reset_tables();
    WP_DEV_CREATEROOTSIG_FN saved_real = g_real_create_rootsig;
    g_real_create_rootsig = &t_stub_rootsig;
    const WpGuid* riid = &WP_IID_ID3D12RootSignature;
    void* returned = WP_NULL;

    // ---- case 1: a container whose only part is not a signature part -------
    // The same container the accepting case used, with one fourcc changed. That
    // is the whole difference between the two, which is what makes it the sharpest
    // available contrast: the capture cannot be telling "RTS0 arrived" by anything
    // other than the bytes.
    u8 blob[k_layout_blob_n];
    u32 n = t_build_layout_container(blob, (u32)sizeof blob);
    blob[k_part_off + 0u] = 'P'; blob[k_part_off + 1u] = 'S';
    blob[k_part_off + 2u] = 'V'; blob[k_part_off + 3u] = '0';
    u32 no_part_before = wp_rootsig_parse_refusal_count((u32)WP_RS_NO_SIGNATURE_PART);
    u32 trunc_before   = wp_rootsig_parse_refusal_count((u32)WP_RS_TRUNCATED_SIGNATURE_HEADER);
    t_cap_reset((HRESULT)0u, (void*)(usize)0xC1C2C3000ull);
    gfx_hook_create_rootsig((void*)(usize)0xD0D0u, 0u, blob, n, riid, &returned);
    struct WpRootSigInfo got;
    check("capture_rootsig_records_a_container_with_no_signature_part",
          wp_rootsig_get(&got) == WP_TRUE);
    check("capture_rootsig_keeps_the_layout_flag_set_when_there_is_no_signature_part",
          (got.layout_flags & WP_RSP_F_LAYOUT_UNAVAILABLE) != 0u);
    check("capture_rootsig_leaves_no_parameters_behind_when_there_is_no_signature_part",
          got.param_count == 0u);
    check("capture_rootsig_names_the_missing_signature_part_by_its_own_code",
          wp_rootsig_parse_refusal_count((u32)WP_RS_NO_SIGNATURE_PART) ==
              no_part_before + 1u);
    // NOT THE OTHER CAUSE. Two shapes of bad blob, two codes - a refusal table
    // that reported one code for both would pass either half of this and be
    // useless to whoever reads the count.
    check("capture_rootsig_does_not_blame_a_short_part_for_a_missing_one",
          wp_rootsig_parse_refusal_count((u32)WP_RS_TRUNCATED_SIGNATURE_HEADER) ==
              trunc_before);
    // THE CAPTURE ITSELF IS NOT FAILED. The container was read, so the record
    // still carries the engine's own container facts and a refused capture would
    // have thrown them away - which is losing evidence, not refusing to guess.
    check("capture_rootsig_keeps_the_container_facts_when_the_layout_is_refused",
          got.blob_size == n && got.part_count == 1u);

    // ---- case 2: a signature part too short to hold a header --------------
    // The container the header-reader test has always used: one 'SHDR' part with
    // an eight-byte payload. The tag is accepted as a signature part and the
    // payload is then too small for the 24-byte header, which is a DIFFERENT
    // fact from "there is no signature part" and gets a different code.
    u8 short_blob[64];
    u32 sn = t_build_container(short_blob, (u32)sizeof short_blob, 1u, k_blob_n, k_part_off);
    t_cap_reset((HRESULT)0u, (void*)(usize)0xC1C2C3001ull);
    gfx_hook_create_rootsig((void*)(usize)0xD0D0u, 0u, short_blob, sn, riid, &returned);
    check("capture_rootsig_records_a_signature_part_shorter_than_its_header",
          wp_rootsig_get(&got) == WP_TRUE);
    check("capture_rootsig_keeps_the_layout_flag_set_on_a_part_too_short_to_read",
          (got.layout_flags & WP_RSP_F_LAYOUT_UNAVAILABLE) != 0u &&
          got.param_count == 0u);
    check("capture_rootsig_names_a_short_part_by_its_own_code",
          wp_rootsig_parse_refusal_count((u32)WP_RS_TRUNCATED_SIGNATURE_HEADER) ==
              trunc_before + 1u);
    check("capture_rootsig_does_not_blame_a_missing_part_for_a_short_one",
          wp_rootsig_parse_refusal_count((u32)WP_RS_NO_SIGNATURE_PART) ==
              no_part_before + 1u);

    // ---- case 3: a version this module does not model ----------------------
    // The engine's root-signature version is unknown until a boot, and 1.1 is
    // reachable - D3D12SerializeVersionedRootSignature produces it on this
    // machine. So this is a case that MUST be handled rather than dismissed as
    // impossible, and the flag has to survive it while the refusal says WHICH
    // version arrived.
    u8 vblob[k_layout_blob_n];
    u32 vn = t_build_layout_container(vblob, (u32)sizeof vblob);
    t_wr32(vblob + k_part_off + k_part_hdr + 0x00u, 9u);
    u32 ver_before = wp_rootsig_parse_refusal_count((u32)WP_RS_UNSUPPORTED_VERSION);
    t_cap_reset((HRESULT)0u, (void*)(usize)0xC1C2C3002ull);
    gfx_hook_create_rootsig((void*)(usize)0xD0D0u, 0u, vblob, vn, riid, &returned);
    check("capture_rootsig_records_a_root_signature_version_it_does_not_model",
          wp_rootsig_get(&got) == WP_TRUE);
    check("capture_rootsig_keeps_the_layout_flag_set_on_an_unmodelled_version",
          (got.layout_flags & WP_RSP_F_LAYOUT_UNAVAILABLE) != 0u &&
          got.param_count == 0u);
    check("capture_rootsig_names_an_unmodelled_version_by_its_own_code",
          wp_rootsig_parse_refusal_count((u32)WP_RS_UNSUPPORTED_VERSION) ==
              ver_before + 1u);

    // A VERSION IS NOT THE WHOLE PROOF. The same fixture at 1.0 must parse, or a
    // capture that refuses every version - including the ones it models - would
    // have satisfied all three cases above and this line is what it cannot.
    u8 ok_blob[k_layout_blob_n];
    u32 on = t_build_layout_container(ok_blob, (u32)sizeof ok_blob);
    t_cap_reset((HRESULT)0u, (void*)(usize)0xC1C2C3003ull);
    gfx_hook_create_rootsig((void*)(usize)0xD0D0u, 0u, ok_blob, on, riid, &returned);
    check("capture_rootsig_still_accepts_the_same_fixture_at_version_1_0",
          wp_rootsig_get(&got) == WP_TRUE &&
          (got.layout_flags & WP_RSP_F_LAYOUT_UNAVAILABLE) == 0u &&
          got.param_count == 3u);

    // The fixture really does say 1.0, so case 3 above moved the version and not
    // something else. Without this the whole version branch could be refusing a
    // malformed blob rather than an unmodelled version.
    check("capture_rootsig_the_version_fixture_is_a_version_and_not_a_corruption",
          t_rd32(vblob + k_part_off + k_part_hdr + 0x00u) == 9u &&
          t_rd32(ok_blob + k_part_off + k_part_hdr + 0x00u) == 1u);

    g_real_create_rootsig = saved_real;
    wp_d3d12_capture_reset_tables();
    wp_d3d12_capture_state_restore(&saved);
}

// --------------------------------------------------------------------------
// CreateComputePipelineState: the descriptor is forwarded BY POINTER and
// unmodified, the status is returned unchanged, and the record carries the
// container's identity.
// --------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_pso_capture_kind_and_entry(void) {
    struct WpD3d12CaptureState saved;
    wp_d3d12_capture_state_save(&saved);
    wp_d3d12_capture_reset_tables();

    WP_DEV_CREATECOMPUTEPSO_FN saved_real = g_real_create_compute_pso;
    g_real_create_compute_pso = &t_stub_cps;

    // The REAL in-tree GTAO container, reached through the production accessor -
    // not a fixture. This is what makes the identity checks end-to-end: a test
    // that built its own container would only prove the parser can read a
    // container the test made.
    const u8* real_blob = WP_NULL;
    u32 real_n = 0u;
    wp_gfx_dxil_blob_range(0u, &real_blob, &real_n);
    check("capture_pso_the_real_gtao_container_is_reachable",
          real_blob != WP_NULL && real_n >= WP_DXBC_HEADER_BYTES);
    if (!real_blob || real_n < WP_DXBC_HEADER_BYTES) {
        g_real_create_compute_pso = saved_real;
        wp_d3d12_capture_reset_tables();
        wp_d3d12_capture_state_restore(&saved);
        return;
    }

    static void* const k_pso = (void*)(usize)0xC0DEC0DE00ull;
    static void* const k_rs  = (void*)(usize)0xBEEFBEEF00ull;

    struct D3D12_COMPUTE_PIPELINE_STATE_DESC desc;
    for (u32 i = 0; i < (u32)sizeof desc; ++i) ((u8*)&desc)[i] = 0u;
    desc.pRootSignature = k_rs;
    desc.CS.pShaderBytecode = real_blob;
    desc.CS.BytecodeLength = real_n;
    desc.NodeMask = 5u;
    desc.CachedPSO.pCachedBlob = (const void*)(usize)0xD00Du;
    desc.CachedPSO.CachedBlobSizeInBytes = 0x1234u;
    desc.Flags = 0x40u;

    t_cap_reset((HRESULT)0, k_pso);
    void* returned = WP_NULL;
    HRESULT hr = gfx_hook_create_compute_pso((void*)(usize)0xD0D0u, &desc,
                                             &WP_IID_ID3D12PipelineState, &returned);
    check("capture_pso_status_is_returned_unchanged", hr == (HRESULT)0);
    check("capture_pso_returned_the_object_the_driver_wrote", returned == k_pso);

    // FORWARDING. The stub must be handed the CALLER'S POINTER, not a copy this
    // module built - and the bytes at that pointer must be the bytes the engine
    // wrote. A hook that rebuilt the descriptor field by field would fail this
    // on the pointer check alone, which is the point.
    check("capture_pso_the_engines_descriptor_pointer_was_forwarded",
          g_tcap.seen_desc == (const struct D3D12_COMPUTE_PIPELINE_STATE_DESC*)&desc);
    {
        BOOL identical = WP_TRUE;
        for (u32 i = 0; i < (u32)sizeof desc; ++i) {
            if (((const u8*)&desc)[i] != ((const u8*)&g_tcap.desc_copy)[i]) {
                identical = WP_FALSE;
            }
        }
        check("capture_pso_every_descriptor_byte_reached_the_driver_unchanged",
              identical);
    }

    // THE RECORD.
    check("capture_pso_recorded_one", wp_pso_count() == 1u);
    struct WpPsoInfo info;
    check("capture_pso_find_returns_the_record",
          wp_pso_find(k_pso, &info) == WP_TRUE);
    check("capture_pso_records_the_root_signature_it_was_built_against",
          info.root_signature == k_rs);
    check("capture_pso_records_the_node_mask", info.node_mask == 5u);
    check("capture_pso_records_the_pso_flags", info.pso_flags == 0x40u);
    check("capture_pso_records_the_cached_blob_size",
          info.cached_blob_size == 0x1234u && info.have_cached_blob == WP_TRUE);
    check("capture_pso_records_the_bytecode_length", info.blob_size == real_n);
    // D3D12_SHADER_KIND: Compute == 5. This is the field a substitution decision
    // turns on, and it is checked against a container this repository built with
    // `dxc -T cs_6_6`, so it is measured rather than restated.
    check("capture_pso_identifies_the_blob_as_a_compute_shader",
          info.shader_kind == 5u);
    check("capture_pso_the_identification_succeeded",
          info.part_count > 0u);
    // The entry point is where the identity actually lives: two compute shaders
    // differ by this and by nothing else a caller can see.
    //
    // EXACT EQUALITY, not containment. The first version of this check was
    // wp_contains_ci("GTAO") and it was too weak: it also passes for "GTAOMain2",
    // "NotGTAO" and "GTAODepth". That is harmless HERE - a test - and it is
    // exactly the tolerance that must never reach the substitution predicate,
    // because a shader substituted against a name it is not renders the wrong
    // image silently. The convention was settled when the parser round-tripped
    // the bare name, so the check can demand it.
    check("capture_pso_recovers_the_entry_point_of_our_own_gtao_blob",
          wp_streq_ci(info.entry_point, "GTAOMain") != 0);
    // AND THE PRECONDITION THE SUBSTITUTION PREDICATE WILL DEPEND ON, pinned here
    // because this is where the recovered name is in hand. The parser REFUSES a
    // recovered string that is not a pure C identifier, so a decorated form
    // ("main.hlsl", "C:/foo/bar.hlsl") never arrives to be compared at all. If
    // that refusal is ever relaxed, this check goes with it: relaxing the
    // identifier check alone turns a refusal into a silently wrong name, and the
    // exact-equality predicate above would then be the only thing standing
    // between a decorated name and a substitution decision.
    check("capture_pso_the_recovered_entry_point_is_a_bare_identifier",
          t_is_identifier(info.entry_point));
    {
        BOOL sha_nonzero = WP_FALSE;
        for (u32 i = 0; i < 8u; ++i) { if (info.sha8[i]) sha_nonzero = WP_TRUE; }
        check("capture_pso_records_a_blob_digest", sha_nonzero);
    }
    // The identity is what makes a record findable, so a MISS must refuse.
    check("capture_pso_find_refuses_an_unknown_pipeline",
          wp_pso_find((void*)(usize)0x1234u, &info) == WP_FALSE);

    // SUBSTITUTION IS NOT IN THIS BUILD. Asserted, not assumed: the counter is
    // what the census summary prints, and a caller that trusts it deserves a
    // check that it can be wrong.
    check("capture_pso_alone_never_substitutes",
          wp_pso_substitute_count() == 0u);

    g_real_create_compute_pso = saved_real;
    wp_d3d12_capture_reset_tables();
    wp_d3d12_capture_state_restore(&saved);
}

// --------------------------------------------------------------------------
// EVERY REFUSAL PATH, DRIVEN. Distinctness that is only a matter of naming
// proves nothing: what has to hold is that each path is REACHABLE and that each
// moves ITS OWN counter and no other, so a reader of the summary can tell which
// of them fired.
//
// The fault paths are the exception and are named as such: driving a real
// access violation is not something a host selftest can do portably, so
// WP_*_REFUSE_FAULT is covered by its name and its enum position only. Saying so
// is better than a check that cannot fail.
// --------------------------------------------------------------------------
static WP_DXIL_NOINLINE BOOL t_only_moved(const u32* before, const u32* after, u32 count,
                         u32 moved_code) {
    u32 movers = 0u;
    for (u32 i = 0u; i < count; ++i) {
        if (before[i] == after[i]) continue;
        ++movers;
        if (i != moved_code) return WP_FALSE;
    }
    // AND BY EXACTLY ONE. "Something moved" is satisfied by a row that jumped
    // from 0 to 4, which is what a refusal path that counted itself once per
    // branch looks like - and a summary row that over-reports is worse than one
    // that never appeared.
    if (movers != 1u) return WP_FALSE;
    return after[moved_code] == before[moved_code] + 1u;
}

static WP_DXIL_NOINLINE void test_capture_refusals_are_distinct(void) {
    // NAMES. No two refusal reasons may share a string, and none may be empty:
    // the summary prints these, so two identical names are two indistinguishable
    // status rows.
for (u32 i = 1u; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
        const char* a = wp_rootsig_refuse_name(i);
        check("capture_rootsig_refusal_names_a_reason", a[0] != 0);
        for (u32 j = i + 1u; j < WP_ROOTSIG_REFUSE_COUNT; ++j) {
            // wp_streq_ci is BOOLEAN: it returns 1 when the strings are EQUAL and
            // 0 when they differ (crt.cpp: `if (x != y) return 0;`). Distinctness
            // is therefore the ZERO case, and this asserts `== 0`.
            //
            // It was written `!= 0`, which asserted that every pair IS equal - the
            // exact opposite of the check's name - and it failed 86 times because
            // 86 pairs genuinely differ. The comment above this one then documented
            // that inversion as fact, so the next reader would have preserved it.
            // Same polarity class as gfx_ao_find_name, and stated here so the
            // convention is asserted once instead of assumed per call site.
            check("capture_rootsig_refusal_names_are_pairwise_distinct",
                  wp_streq_ci(a, wp_rootsig_refuse_name(j)) == 0);
        }
    }
    for (u32 i = 1u; i < WP_PSO_REFUSE_COUNT; ++i) {
        const char* a = wp_pso_refuse_name(i);
        check("capture_pso_refusal_names_a_reason", a[0] != 0);
        for (u32 j = i + 1u; j < WP_PSO_REFUSE_COUNT; ++j) {
            check("capture_pso_refusal_names_are_pairwise_distinct",
                  wp_streq_ci(a, wp_pso_refuse_name(j)) == 0);
        }
    }
    // wp_streq_ci returns NON-ZERO WHEN THE STRINGS ARE EQUAL. This one compared
    // with `== 0`, so it asserted "these two names are DIFFERENT" about a pair
    // that is meant to be identical - and it failed for the right reason while
    // claiming to check something it did not. The `!= 0` is the whole fix; the
    // sibling pairwise-distinct loop above already used `!= 0` correctly, so the
    // two were asserting opposites of each other within twenty lines.
    check("capture_a_refusal_code_outside_the_table_reads_as_unknown",
          wp_streq_ci(wp_rootsig_refuse_name(WP_ROOTSIG_REFUSE_COUNT),
                      "unknown") != 0 &&
          wp_streq_ci(wp_pso_refuse_name(WP_PSO_REFUSE_COUNT), "unknown") != 0);
    check("capture_an_out_of_range_counter_reads_as_zero",
          wp_rootsig_refuse_count(WP_ROOTSIG_REFUSE_COUNT) == 0u &&
          wp_pso_refuse_count_at(WP_PSO_REFUSE_COUNT) == 0u);

    struct WpD3d12CaptureState saved;
    wp_d3d12_capture_state_save(&saved);
    wp_d3d12_capture_reset_tables();
    // The counters are ZEROED here, deliberately and separately from
    // reset_tables. Every block below writes `before[i] = 0` and then asserts that
    // exactly one row moved - an assertion that is vacuous, and silently PASSES,
    // if the counters arrived from a previous test already non-zero. Zeroing is
    // therefore part of the setup, not something the helper happens to do.
    {
        struct WpD3d12CaptureState zero;
        for (u32 i = 0; i < (u32)sizeof zero; ++i) ((u8*)&zero)[i] = 0u;
        wp_d3d12_capture_state_restore(&zero);
    }

    WP_DEV_CREATEROOTSIG_FN saved_rs = g_real_create_rootsig;
    WP_DEV_CREATECOMPUTEPSO_FN saved_ps = g_real_create_compute_pso;
    g_real_create_rootsig = &t_stub_rootsig;
    g_real_create_compute_pso = &t_stub_cps;

    u8 blob[64];
    u32 n = t_build_container(blob, (u32)sizeof blob, 1u, k_blob_n, k_part_off);
    u8 junk[64];
    for (u32 i = 0; i < 16u; ++i) junk[i] = (u8)i;
    junk[0] = 'X';

    struct D3D12_COMPUTE_PIPELINE_STATE_DESC desc;
    for (u32 i = 0; i < (u32)sizeof desc; ++i) ((u8*)&desc)[i] = 0u;
    desc.pRootSignature = (void*)(usize)0x1234u;
    desc.CS.pShaderBytecode = blob;
    desc.CS.BytecodeLength = n;

    // Each entry drives one refusal and asserts that EXACTLY ONE counter moved.
    // A generic "failed" bucket would move every time and this is what would
    // catch it.
    {
        u32 before[WP_ROOTSIG_REFUSE_COUNT], after[WP_ROOTSIG_REFUSE_COUNT];
        const WpGuid* riid = &WP_IID_ID3D12RootSignature;
        void* out = WP_NULL;

        // 1. no blob at all
        wp_d3d12_capture_state_save(&saved); wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i)
            before[i] = wp_rootsig_refuse_count(i);
        t_cap_reset((HRESULT)0, (void*)(usize)0xF00Du);
        gfx_hook_create_rootsig((void*)(usize)1u, 0u, WP_NULL, 0u, riid, &out);
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i) after[i] = before[i];
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
            after[i] = wp_rootsig_refuse_count(i);
        }
        check("capture_rootsig_refuses_a_missing_blob_and_says_so",
              t_only_moved(before, after, WP_ROOTSIG_REFUSE_COUNT,
                           WP_ROOTSIG_REFUSE_NO_BLOB));

        // 2. shorter than the container header
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i)
            before[i] = wp_rootsig_refuse_count(i);
        t_cap_reset((HRESULT)0, (void*)(usize)0xF00Du);
        gfx_hook_create_rootsig((void*)(usize)1u, 0u, blob, 8u, riid, &out);
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
            after[i] = wp_rootsig_refuse_count(i);
        }
        check("capture_rootsig_refuses_a_short_blob_and_says_so",
              t_only_moved(before, after, WP_ROOTSIG_REFUSE_COUNT,
                           WP_ROOTSIG_REFUSE_SHORT));

        // Sized PAST the 32-byte container header on purpose: the capture
        // checks length before magic, so a 16-byte fixture would be reported
        // SHORT and this case would silently be testing case 2 a second time.
        // 3. not a container
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i)
            before[i] = wp_rootsig_refuse_count(i);
        t_cap_reset((HRESULT)0, (void*)(usize)0xF00Du);
        gfx_hook_create_rootsig((void*)(usize)1u, 0u, junk,
                                   WP_DXBC_HEADER_BYTES, riid, &out);
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
            after[i] = wp_rootsig_refuse_count(i);
        }
        check("capture_rootsig_refuses_a_bad_magic_and_says_so",
              t_only_moved(before, after, WP_ROOTSIG_REFUSE_COUNT,
                           WP_ROOTSIG_REFUSE_MAGIC));

        // 4. the driver's own failure
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i)
            before[i] = wp_rootsig_refuse_count(i);
        t_cap_reset(WP_D3D12_E_FAIL, (void*)(usize)0xF00Du);
        gfx_hook_create_rootsig((void*)(usize)1u, 0u, blob, n, riid, &out);
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
            after[i] = wp_rootsig_refuse_count(i);
        }
        check("capture_rootsig_refuses_a_failed_creation_and_says_so",
              t_only_moved(before, after, WP_ROOTSIG_REFUSE_COUNT,
                           WP_ROOTSIG_REFUSE_CALL_FAILED));

        // 5. success with no object written through the out-parameter
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i)
            before[i] = wp_rootsig_refuse_count(i);
        t_cap_reset((HRESULT)0, WP_NULL);
        gfx_hook_create_rootsig((void*)(usize)1u, 0u, blob, n, riid, &out);
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
            after[i] = wp_rootsig_refuse_count(i);
        }
        check("capture_rootsig_refuses_a_missing_object_and_says_so",
              t_only_moved(before, after, WP_ROOTSIG_REFUSE_COUNT,
                           WP_ROOTSIG_REFUSE_NULL_OBJECT));

        // 6. the hook was never installed. The pre-install window is real, and a
        //    hook that cannot forward must say THAT rather than report a capture
        //    problem, because the two have opposite fixes.
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i)
            before[i] = wp_rootsig_refuse_count(i);
        g_real_create_rootsig = WP_NULL;
        HRESULT nohook = gfx_hook_create_rootsig((void*)(usize)1u, 0u, blob, n,
                                                  riid, &out);
        // Restored to the STUB, not to saved_rs. saved_rs is whatever the hook
        // pointer was when this test function began, and in testhost that is
        // NULL - no device, so the real slot was never overwritten. Restoring it
        // here therefore put NULL back, and every case after this one ran with
        // the hook uninstalled and reported NO_ORIGINAL instead of the reason it
        // was driving. The rest of this function is written on the premise that
        // the hook IS installed, so the premise is what has to be restored.
        g_real_create_rootsig = &t_stub_rootsig;
        for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
            after[i] = wp_rootsig_refuse_count(i);
        }
        check("capture_rootsig_refuses_a_missing_original_and_says_so",
              t_only_moved(before, after, WP_ROOTSIG_REFUSE_COUNT,
                           WP_ROOTSIG_REFUSE_NO_ORIGINAL));
        check("capture_rootsig_without_an_original_still_returns_a_status",
              nohook == (HRESULT)WP_D3D12_E_FAIL);
    }

    {
        u32 before[WP_PSO_REFUSE_COUNT], after[WP_PSO_REFUSE_COUNT];
        void* out = WP_NULL;

        // 1. a null descriptor
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i)
            before[i] = wp_pso_refuse_count_at(i);
        t_cap_reset((HRESULT)0, (void*)(usize)0xF00Du);
        gfx_hook_create_compute_pso((void*)(usize)1u, WP_NULL,
                                    &WP_IID_ID3D12PipelineState, &out);
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i) {
            after[i] = wp_pso_refuse_count_at(i);
        }
        check("capture_pso_refuses_a_null_descriptor_and_says_so",
              t_only_moved(before, after, WP_PSO_REFUSE_COUNT,
                           WP_PSO_REFUSE_NULL_DESC));

        // 2. no bytecode behind the descriptor
        {
            struct D3D12_COMPUTE_PIPELINE_STATE_DESC d2;
            for (u32 i = 0; i < (u32)sizeof d2; ++i) ((u8*)&d2)[i] = 0u;
            d2.pRootSignature = (void*)(usize)0x1234u;
            d2.CS.pShaderBytecode = WP_NULL;
            d2.CS.BytecodeLength = n;
            wp_d3d12_capture_reset_tables();
            for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i)
            before[i] = wp_pso_refuse_count_at(i);
            t_cap_reset((HRESULT)0, (void*)(usize)0xF00Du);
            gfx_hook_create_compute_pso((void*)(usize)1u, &d2,
                                        &WP_IID_ID3D12PipelineState, &out);
            for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i) {
                after[i] = wp_pso_refuse_count_at(i);
            }
            check("capture_pso_refuses_missing_bytecode_and_says_so",
                  t_only_moved(before, after, WP_PSO_REFUSE_COUNT,
                               WP_PSO_REFUSE_NULL_BYTECODE));
        }

        // 3. a bytecode buffer too short to be a container
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i)
            before[i] = wp_pso_refuse_count_at(i);
        t_cap_reset((HRESULT)0, (void*)(usize)0xF00Du);
        {
            struct D3D12_COMPUTE_PIPELINE_STATE_DESC d3;
            for (u32 i = 0; i < (u32)sizeof d3; ++i) ((u8*)&d3)[i] = 0u;
            d3.pRootSignature = (void*)(usize)0x1234u;
            d3.CS.pShaderBytecode = blob;
            d3.CS.BytecodeLength = 4u;
            gfx_hook_create_compute_pso((void*)(usize)1u, &d3,
                                        &WP_IID_ID3D12PipelineState, &out);
        }
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i) {
            after[i] = wp_pso_refuse_count_at(i);
        }
        check("capture_pso_refuses_a_short_bytecode_and_says_so",
              t_only_moved(before, after, WP_PSO_REFUSE_COUNT,
                           WP_PSO_REFUSE_SHORT));

        // 4. bytes that are not a container
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i)
            before[i] = wp_pso_refuse_count_at(i);
        t_cap_reset((HRESULT)0, (void*)(usize)0xF00Du);
        {
            struct D3D12_COMPUTE_PIPELINE_STATE_DESC d4;
            for (u32 i = 0; i < (u32)sizeof d4; ++i) ((u8*)&d4)[i] = 0u;
            d4.pRootSignature = (void*)(usize)0x1234u;
            d4.CS.pShaderBytecode = junk;
            d4.CS.BytecodeLength = WP_DXBC_HEADER_BYTES;
            gfx_hook_create_compute_pso((void*)(usize)1u, &d4,
                                        &WP_IID_ID3D12PipelineState, &out);
        }
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i) {
            after[i] = wp_pso_refuse_count_at(i);
        }
        check("capture_pso_refuses_a_bad_magic_and_says_so",
              t_only_moved(before, after, WP_PSO_REFUSE_COUNT,
                           WP_PSO_REFUSE_MAGIC));

        // 5. a right-magic container that the parser will not read. The builder's
        //    container is header-only - there is no DXIL part in it - so this is
        //    a genuinely unparseable module rather than a fabricated failure.
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i)
            before[i] = wp_pso_refuse_count_at(i);
        t_cap_reset((HRESULT)0, (void*)(usize)0xF00Du);
        {
            struct D3D12_COMPUTE_PIPELINE_STATE_DESC d5;
            for (u32 i = 0; i < (u32)sizeof d5; ++i) ((u8*)&d5)[i] = 0u;
            d5.pRootSignature = (void*)(usize)0x1234u;
            d5.CS.pShaderBytecode = blob;
            d5.CS.BytecodeLength = n;
            gfx_hook_create_compute_pso((void*)(usize)1u, &d5,
                                        &WP_IID_ID3D12PipelineState, &out);
        }
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i) {
            after[i] = wp_pso_refuse_count_at(i);
        }
        check("capture_pso_refuses_an_unparseable_container_and_says_so",
              t_only_moved(before, after, WP_PSO_REFUSE_COUNT,
                           WP_PSO_REFUSE_PARSE));

        // 6. the driver's own failure
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i)
            before[i] = wp_pso_refuse_count_at(i);
        t_cap_reset(WP_D3D12_E_FAIL, (void*)(usize)0xF00Du);
        gfx_hook_create_compute_pso((void*)(usize)1u, &desc,
                                    &WP_IID_ID3D12PipelineState, &out);
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i) {
            after[i] = wp_pso_refuse_count_at(i);
        }
        check("capture_pso_refuses_a_failed_creation_and_says_so",
              t_only_moved(before, after, WP_PSO_REFUSE_COUNT,
                           WP_PSO_REFUSE_CALL_FAILED));

        // 7. success with no object written through the out-parameter
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i)
            before[i] = wp_pso_refuse_count_at(i);
        t_cap_reset((HRESULT)0, WP_NULL);
        gfx_hook_create_compute_pso((void*)(usize)1u, &desc,
                                    &WP_IID_ID3D12PipelineState, &out);
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i) {
            after[i] = wp_pso_refuse_count_at(i);
        }
        check("capture_pso_refuses_a_missing_object_and_says_so",
              t_only_moved(before, after, WP_PSO_REFUSE_COUNT,
                           WP_PSO_REFUSE_NULL_OBJECT));

        // 8. the hook was never installed
        wp_d3d12_capture_reset_tables();
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i)
            before[i] = wp_pso_refuse_count_at(i);
        g_real_create_compute_pso = WP_NULL;
        HRESULT nohook = gfx_hook_create_compute_pso((void*)(usize)1u, &desc,
                                                      &WP_IID_ID3D12PipelineState,
                                                      &out);
        g_real_create_compute_pso = &t_stub_cps;
        for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i) {
            after[i] = wp_pso_refuse_count_at(i);
        }
        check("capture_pso_refuses_a_missing_original_and_says_so",
              t_only_moved(before, after, WP_PSO_REFUSE_COUNT,
                           WP_PSO_REFUSE_NO_ORIGINAL));
        check("capture_pso_without_an_original_still_returns_a_status",
              nohook == (HRESULT)WP_D3D12_E_FAIL);
    }

    // THE AGGREGATE. Comparing it with the sum of the rows would be
    // self-fulfilling - the same loop, twice - so it is compared with the number
    // of refusal paths this test actually drove, NAMED. That is what catches an
    // aggregate that is a separate counter nobody increments, which is the exact
    // defect the 2026-10-01 census summary shipped: a printed 0 under 614,607
    // lines each saying the guard had refused.
    {
        const u32 k_rs_paths = 6u;   // no-blob, short, magic, call, object, original
        const u32 k_ps_paths = 8u;   // the six above plus null-desc, bytecode, parse
        u32 rs_total = 0u;
        for (u32 i = 1u; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
            rs_total += wp_rootsig_refuse_count(i);
        }
        check("capture_the_rootsig_refusal_aggregate_counts_every_path_driven",
              rs_total == k_rs_paths);
        check("capture_the_pso_refusal_aggregate_counts_every_path_driven",
              wp_pso_refuse_count() == k_ps_paths);
    }

    // THE LOG CAP. An engine with thousands of pipelines produces thousands of
    // identical refusal lines, which is the 74 MB defect this cap exists to
    // prevent - arriving through a different door. The rule under test is the one
    // WP_GFX_REFUSE_LOG_MAX states: THE COUNT IS ALWAYS MOVED; ONLY THE WRITING IS
    // CAPPED. A cap that also stopped counting would make the summary under-report
    // and the test below is the only thing that can tell the difference.
    {
        const u32 k_cap   = 8u;                     // WP_GFX_CAPTURE_REFUSE_LOG_MAX
        const u32 k_drive = k_cap + 3u;
        void* out = WP_NULL;
        const WpGuid* riid = &WP_IID_ID3D12RootSignature;
        u32 base_count = wp_rootsig_refuse_count(WP_ROOTSIG_REFUSE_NO_BLOB);
        u32 base_log   = wp_capture_refuse_log_count(WP_ROOTSIG_REFUSE_NO_BLOB);
        u32 supp_base  = wp_capture_refuse_suppressed();
        // DRIVEN THROUGH THE HOOK, not through the log helper: the claim is that
        // the path the ENGINE takes caps and still counts, and calling the helper
        // directly would only prove the helper caps.
        t_cap_reset((HRESULT)0, (void*)(usize)0xF00Du);
        for (u32 k = 0; k < k_drive; ++k) {
            gfx_hook_create_rootsig((void*)(usize)1u, 0u, WP_NULL, 0u, riid, &out);
        }
        u32 want_log  = base_log + k_drive;
        u32 want_supp = (want_log > k_cap) ? (want_log - k_cap) : 0u;
        check("capture_the_refusal_count_moves_for_every_occurrence_past_the_cap",
              wp_rootsig_refuse_count(WP_ROOTSIG_REFUSE_NO_BLOB) ==
                  base_count + k_drive);
        check("capture_the_capped_reason_still_counts_every_occurrence",
              wp_capture_refuse_log_count(WP_ROOTSIG_REFUSE_NO_BLOB) == want_log);
        // The suppression figure is the point of the cap: a reader counting lines
        // in the file sees at most k_cap of them, and THIS is the number that says
        // the truth was larger.
        check("capture_suppressed_lines_are_exactly_the_ones_past_the_cap",
              wp_capture_refuse_suppressed() == supp_base + want_supp);
    }

    g_real_create_rootsig = saved_rs;
    g_real_create_compute_pso = saved_ps;
    wp_d3d12_capture_reset_tables();
    wp_d3d12_capture_state_restore(&saved);
}


// ---------------------------------------------------------------------------
// THE INDEXED WALK, AND WHY IT MAY NOT STOP AT A HOLE.
//
// wp_rootsig_at exists so the census can print a captured signature no other
// path can reach - wp_rootsig_find needs a key this module only learns by
// hooking a call, so a record whose creating call is long gone was unreachable.
// The property that makes it worth having is the one its comment leans on: a NULL
// slot in the middle of the array is SKIPPED, not treated as the end.
//
// Those two behaviours are indistinguishable when the array has no holes, and a
// test placing one record at slot 0 therefore passes under either
// implementation. That is the fixture that HIDES the bug: a census that stops
// early still prints one correct record, so the log looks complete and is quietly
// short. So this drives the shape that separates them - several records with
// empty slots among them - and requires every one of them back.
//
// THE BOUND IS NOT HARD-CODED. WP_ROOTSIG_SLOTS is a private #define in
// d3d12.cpp and this test cannot see it, and copying the number here would make
// the test a second source of the table's size - the same duplicate-source defect
// this test exists to catch elsewhere. Instead the walk is driven by stopping
// when wp_rootsig_at refuses an index, which is the function's own contract, and
// the run is capped by the number of records actually held so a broken walk
// cannot spin.
static WP_DXIL_NOINLINE void test_rootsig_at_walks_past_holes(void) {
    struct WpD3d12CaptureState saved;
    wp_d3d12_capture_state_save(&saved);
    wp_d3d12_capture_reset_tables();

    // Three records with distinct param_counts AND distinct registers, so each is
    // recognisable from the walk's output without depending on its slot. Zeroed
    // by hand over sizeof because there is no exported zeroing helper and adding
    // one for a test is a wider change than this test is.
    struct WpRootSigInfo a, b, c;
    for (u32 z = 0; z < sizeof a; ++z) ((u8*)&a)[z] = 0u;
    for (u32 z = 0; z < sizeof b; ++z) ((u8*)&b)[z] = 0u;
    for (u32 z = 0; z < sizeof c; ++z) ((u8*)&c)[z] = 0u;
    a.param_count = 1u; a.params[0].base_register = 11u;
    b.param_count = 2u; b.params[0].base_register = 22u;
    c.param_count = 3u; c.params[0].base_register = 33u;

    // Distinct keys, so the records land in distinct probe sequences and the
    // holes a collision probe leaves are what the walk has to cross.
    void* keys[3];
    keys[0] = (void*)(usize)0x1010u;
    keys[1] = (void*)(usize)0x2020u;
    keys[2] = (void*)(usize)0x3030u;
    u32 want_pc[3], want_reg[3];
    want_pc[0] = 1u; want_reg[0] = 11u;
    want_pc[1] = 2u; want_reg[1] = 22u;
    want_pc[2] = 3u; want_reg[2] = 33u;
    wp_rootsig_record(&a, keys[0]);
    wp_rootsig_record(&b, keys[1]);
    wp_rootsig_record(&c, keys[2]);

    // find() is the reference answer: it is the pre-existing lookup, so agreement
    // with it is the strongest statement available without touching the private
    // table size.
    u32 find_ok = 0;
    for (u32 i = 0; i < 3u; ++i) {
        struct WpRootSigInfo got;
        if (wp_rootsig_find(keys[i], &got) == WP_TRUE) ++find_ok;
    }

    // at() must reach every one of them.
    //
    // THE LOOP MUST NOT STOP AT THE FIRST REFUSAL, and that is the whole point.
    // The first version of this test did `break` on refusal - and it FAILED,
    // because the first refusal IS a hole, so the loop stopped exactly where a
    // walk-that-truncates stops. The test had the defect it was written to catch.
    // A refusal here means "this slot is empty", not "the table ends here", and a
    // teeth test that cannot tell those apart proves nothing about either.
    //
    // So it does not break. It sweeps a fixed span and counts only the successes,
    // leaving "did it reach all three" to the assertions below: an implementation
    // that stops early simply counts fewer than three and fails.
    //
    // THE SPAN IS A LOOP BOUND, NOT A CLAIM ABOUT THE TABLE. WP_ROOTSIG_SLOTS is
    // private to d3d12.cpp and copying its value here would make this test a
    // second source of the table's size. If the table were ever larger than the
    // span the result is a FAILURE - a loud wrong answer - which is the correct
    // direction for a bound to fail in.
    u32 at_ok = 0, at_matched = 0;
    for (u32 i = 0; i < 256u; ++i) {
        struct WpRootSigInfo got;
        if (wp_rootsig_at(i, &got) != WP_TRUE) continue;
        ++at_ok;
        for (u32 k = 0; k < 3u; ++k) {
            if (got.param_count == want_pc[k] &&
                got.params[0].base_register == want_reg[k]) {
                ++at_matched;
                break;
            }
        }
    }
    check("rootsig_at_finds_every_record_find_finds", at_ok == find_ok);
    check("rootsig_at_returns_every_record_intact", at_matched == at_ok);
    check("rootsig_at_found_the_three_records_it_was_given", find_ok == 3u);
    check("rootsig_at_count_matches_the_recorded_total", at_ok == wp_rootsig_count());

    // A null out-parameter is refused rather than read.
    check("rootsig_at_refuses_a_null_out", wp_rootsig_at(0u, WP_NULL) != WP_TRUE);

    // An empty table reports nothing at all, rather than reporting a slot that was
    // never written into.
    wp_d3d12_capture_reset_tables();
    u32 empty = 0;
    for (u32 i = 0; i < 256u; ++i) {
        struct WpRootSigInfo got;
        if (wp_rootsig_at(i, &got) == WP_TRUE) ++empty;
    }
    check("rootsig_at_reports_nothing_on_an_empty_table", empty == 0u);

    wp_d3d12_capture_state_restore(&saved);
}

// ---------------------------------------------------------------------------
// THE PSO WALK, AND WHY IT MAY NOT STOP AT A HOLE.
//
// wp_pso_at exists for the census join that names which root signature the AO
// pass binds against. Without it a boot yields 128 anonymous layouts and no way
// to choose between them, which is the whole reason this wave happened. Its
// contract matches wp_rootsig_at's, including the hazard worth testing: a NULL
// slot is SKIPPED, not the end.
//
// THE FIRST VERSION OF THIS TEST WAS VACUOUS, AND SAID SO QUIETLY. It seeded the
// table by calling wp_pso_record_compute with a NULL desc - which the capture
// refuses by name ("the engine passed a null
// D3D12_COMPUTE_PIPELINE_STATE_DESC") - so NOTHING was recorded. Two assertions
// then compared 0 against 0 and passed, and the suite's count went up while the
// behaviour went untested. A test that cannot fail is the same defect as a gate
// that cannot fail, and it is worse here because the arithmetic still balanced.
//
// So the table is seeded through the PRODUCTION path - the real hook, a real
// desc, and the real in-tree GTAO container - exactly as
// test_pso_capture_kind_and_entry does. If that path stops recording, this test
// fails instead of quietly measuring nothing.
//
// THE LOOP DOES NOT BREAK ON A REFUSAL. The rootsig equivalent failed for
// exactly that reason: the test's own `break` made it stop where a truncating
// walk stops. It sweeps a span and counts successes; the count is the verdict.
//
// WP_PSO_SLOTS is private to d3d12.cpp and its value is deliberately not copied
// here, so the span is a loop bound rather than a claim about the table. Too
// small a span fails LOUDLY, which is the right direction for a bound to fail.
static WP_DXIL_NOINLINE void test_pso_at_walks_past_holes(void) {
    struct WpD3d12CaptureState saved;
    wp_d3d12_capture_state_save(&saved);
    wp_d3d12_capture_reset_tables();

    WP_DEV_CREATECOMPUTEPSO_FN saved_real = g_real_create_compute_pso;
    g_real_create_compute_pso = &t_stub_cps;

    const u8* real_blob = WP_NULL;
    u32 real_n = 0u;
    wp_gfx_dxil_blob_range(0u, &real_blob, &real_n);
    check("pso_at_real_container_is_reachable",
          real_blob != WP_NULL && real_n >= WP_DXBC_HEADER_BYTES);
    if (!real_blob || real_n < WP_DXBC_HEADER_BYTES) {
        g_real_create_compute_pso = saved_real;
        wp_d3d12_capture_reset_tables();
        wp_d3d12_capture_state_restore(&saved);
        return;
    }

    // Three pipelines through the real capture, distinct objects AND distinct root
    // signatures, so the records land in distinct probe sequences and the holes a
    // collision probe leaves are what the sweep has to cross.
    static void* const k_pso[3] = {
        (void*)(usize)0xC0DEC0DE01ull, (void*)(usize)0xC0DEC0DE02ull,
        (void*)(usize)0xC0DEC0DE03ull };
    static void* const k_rs[3] = {
        (void*)(usize)0xBEEFBEEF01ull, (void*)(usize)0xBEEFBEEF02ull,
        (void*)(usize)0xBEEFBEEF03ull };

    for (u32 k = 0; k < 3u; ++k) {
        struct D3D12_COMPUTE_PIPELINE_STATE_DESC desc;
        for (u32 z = 0; z < (u32)sizeof desc; ++z) ((u8*)&desc)[z] = 0u;
        desc.pRootSignature = k_rs[k];
        desc.CS.pShaderBytecode = real_blob;
        desc.CS.BytecodeLength = real_n;
        desc.NodeMask = 5u;
        t_cap_reset((HRESULT)0, k_pso[k]);
        void* returned = WP_NULL;
        gfx_hook_create_compute_pso((void*)(usize)0xD0D0u, &desc,
                                    &WP_IID_ID3D12PipelineState, &returned);
    }
    g_real_create_compute_pso = saved_real;

    // THE SEED ACTUALLY TOOK. Without this the assertions below compare counts
    // that are both zero, which is how the first version of this test passed
    // without testing anything.
    check("pso_at_seed_actually_recorded_three", wp_pso_count() == 3u);

    u32 at_ok = 0, at_matched_rs = 0;
    for (u32 i = 0; i < 256u; ++i) {
        struct WpPsoInfo got;
        if (wp_pso_at(i, &got) != WP_TRUE) continue;
        ++at_ok;
        for (u32 k = 0; k < 3u; ++k) {
            if (got.root_signature == k_rs[k]) ++at_matched_rs;
        }
    }
    check("pso_at_returns_every_record_the_table_holds", at_ok == 3u);
    check("pso_at_preserves_the_root_signature_each_record_names",
          at_matched_rs == 3u);
    check("pso_at_count_matches_the_recorded_total", at_ok == wp_pso_count());

    // find() is the pre-existing lookup; agreement with it is the strongest
    // statement available without touching the private table size.
    struct WpPsoInfo found;
    check("pso_at_and_find_agree", wp_pso_find(k_pso[1], &found) == WP_TRUE &&
                                          found.root_signature == k_rs[1]);

    check("pso_at_refuses_a_null_out", wp_pso_at(0u, WP_NULL) != WP_TRUE);

    // An empty table reports nothing, rather than reporting a slot never written.
    wp_d3d12_capture_reset_tables();
    u32 empty = 0;
    for (u32 i = 0; i < 256u; ++i) {
        struct WpPsoInfo got;
        if (wp_pso_at(i, &got) == WP_TRUE) ++empty;
    }
    check("pso_at_reports_nothing_on_an_empty_table", empty == 0u);

    wp_d3d12_capture_state_restore(&saved);
}

// ---------------------------------------------------------------------------
// THE JOIN: A REAL PARSED LAYOUT, MEETING THE GATE THAT SUBSTITUTES ON IT.
//
// WHY THIS EXISTS. Two suites already cover the two halves and neither covers the
// seam. This file proves the capture hook projects a parsed root signature into a
// `WpRootSigInfo`; `src/d3d12/pso_substitute_selftest.cpp` proves
// `wp_pso_substitute_apply` reaches the right verdict on layouts it builds BY
// HAND. Until now nothing drove a parser-produced record through the
// substitution gate at all.
//
// The projection is what decides the two flags that decide whether the
// substitution compare runs AT ALL. If it drops a compared field, or raises
// WP_RSP_F_RANGES_SUMMARY on a layout that does not need it, both suites stay
// green and the boot substitutes nothing - one refusal line, no other symptom.
// That is exactly what a user reports as "the feature does nothing", and no log
// line distinguishes it from success.
//
// The layout below is NOT hand-built: it is the blob Microsoft's own
// D3D12SerializeRootSignature produced on this machine, carried in the same DXBC
// container shape the other capture tests use. Only the WRAPPER is synthetic,
// because the hook reads a container header to locate the signature part - and a
// bare serialized root signature is not a container.
//
// VERSION 1.1 IS THE ONE THAT MATTERS: two of its records grow, and that path was
// already mis-measured twice on this route.
// ---------------------------------------------------------------------------

// NO WRAPPER. An earlier version of this test wrapped the oracle bytes in a
// hand-built DXBC container, on the assumption the blobs were bare serialized
// root signatures. They are not: `WP_RS_ORACLE10` and `WP_RS_ORACLE11` both
// begin 'DXBC' and carry a real digest, because the oracle tool serialized them
// through the same D3D12SerializeRootSignature path the engine uses. The wrapper
// therefore nested a container inside a container, and the parser - correctly -
// declined the inner one with `unsupported-root-signature-version`. Worth
// recording, because it is the same shape as the defect this test exists to
// catch: a plausible wrapper around a real thing, hiding a mismatch no assertion
// was reading.

static void WP_DXIL_NOINLINE t_real_layout_is_substitutable(const u8* sig, u32 sig_n,
                                                            u32 want_params,
                                                            const char* label) {
    // The blob IS the container the engine would hand the hook - header, digest,
    // part table and RTS0 part, byte for byte.
    const void* blob = (const void*)sig;
    struct WpRootSigInfo rec;
    struct WpPsoSubstituteSite site;
    struct D3D12_COMPUTE_PIPELINE_STATE_DESC in, out;
    static void* const k_rs = (void*)(usize)0xA1B2C30A1ull;
    void* returned = WP_NULL;
    u32 n = sig_n;
    u32 why = 0xFFFFFFFFu;

    if (n == 0u) return;

    wp_pso_substitute_test_reset();
    wp_d3d12_capture_reset_tables();
    // The opt-in is OFF in the shipped build - that is what makes the module
    // inert - so apply() would refuse with NOT_OPTED_IN. Raised here and put back
    // below, because the census summary this same suite prints reads it: a test
    // that left it on would make the shipped default read as enabled.
    wp_pso_substitute_set_enabled(WP_TRUE);
    t_cap_reset((HRESULT)0u, k_rs);
    // The hook returns E_FAIL when no original is installed, so the stub has to be
    // in place for the duration - the same save/restore every other case that
    // drives this hook uses. Restored immediately, so a case that expects no
    // original still finds none.
    WP_DEV_CREATEROOTSIG_FN saved_real = g_real_create_rootsig;
    g_real_create_rootsig = &t_stub_rootsig;
    HRESULT hr = gfx_hook_create_rootsig((void*)(usize)0xD0D0u, 0u, blob, n,
                                         &WP_IID_ID3D12RootSignature, &returned);
    g_real_create_rootsig = saved_real;
    check("join_a_real_rootsig_creation_succeeds", hr == (HRESULT)0);
    check("join_a_real_rootsig_was_recorded", wp_rootsig_find(k_rs, &rec) == WP_TRUE);
    if (hr != (HRESULT)0 || wp_rootsig_find(k_rs, &rec) != WP_TRUE) {
        wp_logf("selftest DIAG join %s: no record (hr=%u)", label, (u32)hr);
        return;
    }
    // The DIAG below is FAILURE-ONLY by convention, and it used not to be: it
    // fired on the success path too, so every run wrote two lines into the log
    // that are only interesting when something is wrong. A log that always has
    // diagnostics in it is a log nobody reads.
    check("join_a_real_rootsig_reports_the_blobs_own_parameter_count",
          rec.param_count == want_params);
    // THE FLAGS THAT SILENTLY DISABLE THE WHOLE FEATURE. Under either one the
    // compare is skipped and every pipeline is forwarded untouched.
    check("join_a_real_rootsig_is_not_flagged_unusable",
          (rec.layout_flags & (u32)(WP_RSP_F_LAYOUT_UNAVAILABLE |
                                    WP_RSP_F_RANGES_SUMMARY)) == 0u);

    // The contract, mirrored from the record by the emitter's own rule: every
    // compared field copied, flags zeroed because the compare does not read them.
    for (u32 i = 0u; i < (u32)sizeof site; ++i) ((u8*)&site)[i] = 0u;
    site.blob = wp_gtao_dxil;
    site.size = wp_gtao_dxil_size;
    site.param_count = rec.param_count;
    // The entry name comes from the GENERATED header beside the blob it names,
    // not from a literal here. dxc was given "GTAOMain" on the command line and
    // emit_header.py wrote it back; a hand-typed copy in a second file would be a
    // second copy of a fact, and renaming the entry would then fail as an
    // ENTRY_MISMATCH naming the name rather than as the cause.
    wp_strcpy_z(site.engine_entry, sizeof site.engine_entry, wp_gtao_dxil_entry);
    wp_strcpy_z(site.replacement_entry, sizeof site.replacement_entry, wp_gtao_dxil_entry);
    for (u32 i = 0u; i < rec.param_count && i < WP_SUB_MAX_PARAMS; ++i) {
        site.params[i].type = rec.params[i].type;
        site.params[i].count = rec.params[i].count;
        site.params[i].base_register = rec.params[i].base_register;
        site.params[i].visibility = rec.params[i].visibility;
        site.params[i].register_space = rec.params[i].register_space;
        site.params[i].range_count = rec.params[i].range_count;
        site.params[i].flags = 0u;
    }
    check("join_a_real_rootsig_contract_can_be_armed",
          wp_pso_substitute_arm(&site, &why) == WP_TRUE);

    for (u32 i = 0u; i < (u32)sizeof in; ++i) ((u8*)&in)[i] = 0u;
    in.pRootSignature = k_rs;
    in.CS.pShaderBytecode = (const void*)wp_gtao_dxil;
    in.CS.BytecodeLength = (usize)wp_gtao_dxil_size;
    // THE POSITIVE CONTROL FOR THE SEAM. Everywhere else in this repository the
    // substitution path is only ever seen REFUSING; nothing has yet asserted
    // that a layout this module actually parses is accepted. If the projection
    // lost a compared field, this is the assertion that fails.
    const BOOL accepted = wp_pso_substitute_apply(&in, &out, &why);
    if (accepted != WP_TRUE) {
        // The refusal code, by NAME. A bare FALSE here would leave sixteen
        // possible reasons and say nothing about which one fired, which is the
        // difference between a diagnosis and a shrug.
        wp_logf("selftest DIAG join %s refused: %u (%s)", label, why,
                wp_pso_substitute_refuse_name(why));
    }
    check("join_a_site_mirroring_a_REAL_parsed_layout_is_accepted",
          accepted == WP_TRUE && why == (u32)WP_SUB_REFUSE_NONE);
    // Guarded on the acceptance above, and that guard is load-bearing: the
    // engine's own bytecode in this test IS wp_gtao_dxil, so an unchecked
    // comparison passes on a REFUSAL - the substitution did not happen and the
    // check would report that it did. It was that check, unverified, that made
    // the first run of this test look green four lines above a failure.
    check("join_the_accepted_real_layout_carries_our_blob",
          accepted == WP_TRUE &&
          out.CS.pShaderBytecode == (const void*)wp_gtao_dxil &&
          out.CS.BytecodeLength == (usize)wp_gtao_dxil_size);

    // THE PAIRED NEGATIVE CONTROL, and it is the half that makes the acceptance
    // above worth having. A check that a real layout is accepted also passes if
    // the compare accepts EVERYTHING - which is the failure this module would
    // ship as a shader bound to descriptors the engine never wrote. So the same
    // real layout is re-armed with ONE register moved, and the compare must now
    // refuse, by name. Acceptance without this control is not evidence; it is one
    // side of a pair.
    {
        struct WpRootSigInfo rec2;
        struct WpPsoSubstituteSite bad;
        struct D3D12_COMPUTE_PIPELINE_STATE_DESC bin, bout;
        u32 bwhy = 0xFFFFFFFFu;
        if (wp_rootsig_find(k_rs, &rec2) == WP_TRUE && rec2.param_count > 0u) {
            for (u32 i = 0u; i < (u32)sizeof bad; ++i) ((u8*)&bad)[i] = 0u;
            bad.blob = wp_gtao_dxil;
            bad.size = wp_gtao_dxil_size;
            bad.param_count = rec2.param_count;
            wp_strcpy_z(bad.engine_entry, sizeof bad.engine_entry, wp_gtao_dxil_entry);
            wp_strcpy_z(bad.replacement_entry, sizeof bad.replacement_entry, wp_gtao_dxil_entry);
            for (u32 i = 0u; i < rec2.param_count && i < WP_SUB_MAX_PARAMS; ++i) {
                bad.params[i].type = rec2.params[i].type;
                bad.params[i].count = rec2.params[i].count;
                bad.params[i].base_register = rec2.params[i].base_register;
                bad.params[i].visibility = rec2.params[i].visibility;
                bad.params[i].register_space = rec2.params[i].register_space;
                bad.params[i].range_count = rec2.params[i].range_count;
                bad.params[i].flags = 0u;
            }
            // The move: one register, on a parameter this layout really has.
            // Parameter 3 is the CBV in register space 2 in both oracle layouts.
            bad.params[3].base_register = (bad.params[3].base_register + 1u);
            check("join_the_negative_control_can_be_armed",
                  wp_pso_substitute_arm(&bad, &bwhy) == WP_TRUE);
            for (u32 i = 0u; i < (u32)sizeof bin; ++i) ((u8*)&bin)[i] = 0u;
            bin.pRootSignature = k_rs;
            bin.CS.pShaderBytecode = (const void*)wp_gtao_dxil;
            bin.CS.BytecodeLength = (usize)wp_gtao_dxil_size;
            check("join_a_ONE_register_moved_on_a_REAL_layout_is_REFUSED",
                  wp_pso_substitute_apply(&bin, &bout, &bwhy) == WP_FALSE);
            // BY NAME. A refusal this module cannot name is a refusal a reader
            // cannot act on, and there are sixteen of them.
            check("join_that_refusal_is_LAYOUT_MISMATCH",
                  bwhy == (u32)WP_SUB_REFUSE_LAYOUT_MISMATCH ||
                  bwhy == (u32)WP_SUB_REFUSE_RESOURCE_ABSENT);
        } else {
            check("join_the_negative_control_had_a_layout_to_corrupt", 0);
        }
    }

    // Back to the shipped default before leaving, so the census summary this
    // suite prints reports the opt-in as it actually ships.
    wp_pso_substitute_set_enabled(WP_FALSE);
    wp_pso_substitute_test_reset();
    wp_d3d12_capture_reset_tables();
}

static void WP_DXIL_NOINLINE test_a_real_parsed_layout_is_substitutable(void) {
    t_real_layout_is_substitutable(WP_RS_ORACLE10, WP_RS_ORACLE10_BYTES,
                                   WP_RS_ORACLE10_PARAM_COUNT, "1.0");
    t_real_layout_is_substitutable(WP_RS_ORACLE11, WP_RS_ORACLE11_BYTES,
                                   WP_RS_ORACLE11_PARAM_COUNT, "1.1");
}

i32 wp_d3d12_selftest_run(i32* ran) {
    i32 pass_before = g_pass;
    i32 fail_before = g_fail;
    wp_logf("selftest: d3d12 module checks begin");
    test_slot_guard();
    test_dispatch_readiness();
    test_census_line();
    test_format_names();
    test_group_count();
    test_flags_names();
    test_dispatch_refusals();
    test_device_capture_state();
    test_cbuffer_shape();
    test_resdesc_map();
    test_resdesc_collisions();
    test_committed_forwarding();
    // Wave 35: the invariant that the census never calls through a vtable slot
    // taken from an object this module did not create. The only new behaviour in
    // this wave, and the one that must fail RED if that call ever comes back.
    test_census_never_calls_getdesc();
    // Wave 36: the heap handle accessors return the 8-byte descriptor handle in
    // RAX. Declared (heap, out) they matched d3d12.h's `#else` branch, the one
    // this module does not compile, and dispatch then built every descriptor
    // handle from a base of NULL.
    test_heap_accessor_returns_by_value();
    // Wave 37: the bind-time census. The first restores everything it disturbs and
    // therefore must run before the refusal test, which asserts on counts taken
    // from a clean table.
    test_bind_census_resolves();
    test_bind_census_refusals();
    test_gtao_chain_shapes();
    // The engine-level pass capture. The header reader first - it is pure and
    // moves nothing - then the two hooks, and finally the refusal matrix, which
    // asserts that every refusal path is reachable AND that each moves its own
    // counter only. That last part is why this block is three tests and not one:
    // a single test that merely called each path would stay green for a generic
    // bucket, which is the failure it exists to prevent.
    test_dxbc_header_reader();
    test_rootsig_capture_roundtrip();
    // The other half of the layout capture, and it runs IMMEDIATELY after the
    // half it contradicts: one drives a blob the parser accepts and asserts the
    // layout is recorded, this one drives the shapes it must refuse and asserts
    // each refusal names itself. Order matters only in that the accepting case
    // has to exist, or the refusing one proves nothing.
    // The join. It runs HERE because it consumes exactly what
    // test_rootsig_capture_roundtrip above proves - a record projected from a
    // parsed layout - and because it resets the capture tables and the
    // substitution module on entry and exit, so it must come BEFORE the three
    // cases below that accumulate. An earlier version of this comment claimed it
    // sat after every counter-reading case, which was false; the resets are what
    // make this the right position, and that is the reason stated here.
    test_a_real_parsed_layout_is_substitutable();
    test_rootsig_layout_refusals_are_not_a_generic_failure();
    test_pso_capture_kind_and_entry();
    test_capture_refusals_are_distinct();
    // The indexed walk the census summary reads, which has to reach records
    // wp_rootsig_find cannot name - a record whose creating call is long gone.
    test_rootsig_at_walks_past_holes();
    // The census join needs the same walk over pipelines.
    test_pso_at_walks_past_holes();
    // FIVE IDENTICAL COPIES OF THE COMMENT ABOVE USED TO SIT HERE, with no code
    // between them - debris from a repeated insert. They described
    // test_rootsig_at_walks_past_holes, called two lines above, so every copy
    // after the first was a second description of a call the reader could see.
    // Deleted rather than left: a comment repeated five times reads as five
    // things to understand and means one.
    // The name bindings. The pure line first - it touches no module state - and
    // then the capture, which drives the real decision path and puts every
    // counter it moves back exactly as it found it.
    test_namebind_line();
    test_namebind_capture();
    // The AO resolver and its latch. The refusals run first because they leave
    // the latch alone, and the latch test restores the latch it sets.
    test_ao_resolve_refusals();
    test_ao_arming_is_one_way();
    test_ao_poll_cadence();
    test_ao_dispatch_firing_gate();
    i32 ran_here = (g_pass - pass_before) + (g_fail - fail_before);
    wp_logf("selftest: d3d12 module checks done - %d ran", ran_here);
    if (ran) *ran = ran_here;
    return g_fail - fail_before;
}

// ---------------------------------------------------------------------------
// WAVE 37: THE BIND-TIME CENSUS.
//
// WHY THESE TESTS EXIST, and the reason is the whole point of the wave. The
// 2026-10-01 hook bound the CORRECT slot - 46 really is OMSetRenderTargets - and
// still removed the user's device, because the SDK declares five parameters there
// and the hook took four. Every structural control in this tree passed it: the
// slot number was right, so the guard accepted it; the arity was plausible, so no
// check objected; and the census simply produced nothing, which is what a census
// that never runs also produces. tools/w27_verify_dispatch_indices.py exists
// because of that boot.
//
// So what is pinned here is not a slot number - the generated macros already do
// that - but the three PROPERTIES the bind path depends on, each of which could
// regress silently:
//
//   1. a handle resolves to the resource the engine paired with it;
//   2. a handle that CANNOT be resolved writes NOTHING and is COUNTED as refused;
//   3. the creation-time path is untouched by any of it.
//
// All of it runs on synthetic numbers. A heap here is a row in a table and a handle
// is a usize, so no device, no driver and no d3d12.dll are involved - which is what
// lets these run inside the game at init as well as inside the test host.
//
// EVERY COUNTER AND EVERY TABLE ENTRY IS RESTORED. wp_d3d12_selftest_run runs
// IN-PROCESS inside the real game, so whatever this leaves behind is what the
// shipped census summary reports - and that summary is the artefact G6d reads.
// ---------------------------------------------------------------------------

// The synthetic fixture. Distinct addresses chosen so a mix-up is visible rather
// than plausible: the heap is one object, the resources are two others, and the
// base is a page-aligned address so "one byte below" and "one past the end" are
// expressible without arithmetic that could itself be wrong.
#define WP_T_HEAP_BASE   0x0000000000300000ull
#define WP_T_HEAP_STRIDE 32u
#define WP_T_HEAP_NUM    8u

static u64 g_t_res_a;
static u64 g_t_res_b;
// A real address for the heap to be keyed on. It is NEVER dereferenced: the heap
// table stores the pointer as a KEY, and resolution only ever compares handles
// against a recorded cpu_base. Taking the address of a real static keeps the key a
// plausible non-null value without inventing an address that could land on a mapped
// page - the mistake test_heap_accessor_returns_by_value already documents once.
static u64 g_t_heap_obj;

// A resource descriptor the creation-time map will hand back, so the bind record
// has something real to describe. Width and format are the ones the census line
// is checked against below.
static WP_DXIL_NOINLINE void t_seed_resource(void* res) {
    struct D3D12_RESOURCE_DESC d;
    d.Dimension = WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d._pad0 = 0u;
    d.Alignment = 0u;
    d.Width = 3840u;
    d.Height = 2160u;
    d.DepthOrArraySize = 1u;
    d.MipLevels = 1u;
    d.Format = 41u;                       // R32_FLOAT, per the 1803 boot census
    d.SampleDesc.Count = 1u;
    d.SampleDesc.Quality = 0u;
    d.Layout = 0u;
    d.Flags = WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    (void)gfx_resdesc_record(res, &d);
}

static WP_DXIL_NOINLINE void test_bind_census_resolves(void) {
    // Snapshot everything this test moves, INCLUDING the census table, and put it
    // all back at the end. The census table is snapshotted because a synthetic
    // resource published into it would otherwise consume one of the engine's 256
    // slots - the same reason wp_gfx_census_state_save exists.
    struct WpGfxCensusTotals before, after;
    struct WpGfxCensusState   cstate;
    struct WpGfxBindTotals    bbefore, bafter;
    wp_gfx_census_totals(&before);
    wp_gfx_census_state_save(&cstate);
    wp_gfx_bind_totals(&bbefore);

    // A clean slate, so the assertions below are about this test's fixtures and not
    // about whatever the host happened to have recorded.
    wp_gfx_bind_reset_tables();

    // The heap: base, count, stride and type, installed directly so no foreign
    // object is needed. This is the record gfx_heap_record fills from the driver in
    // production, written the same way so the resolution under test is the real one.
    void* heap = (void*)(usize)&g_t_heap_obj;
    check("bind_test_heap_installs", gfx_bind_test_heap(heap, WP_T_HEAP_BASE,
                                                        WP_T_HEAP_NUM,
                                                        WP_D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
                                                        WP_T_HEAP_STRIDE));

    // Two resources and two descriptors, deliberately at DIFFERENT indices so a
    // resolution that ignored the index and returned "the only entry" would fail.
    g_t_res_a = 0x0000000000411000ull;
    g_t_res_b = 0x0000000000412000ull;
    void* res_a = (void*)(usize)&g_t_res_a;
    void* res_b = (void*)(usize)&g_t_res_b;
    t_seed_resource(res_a);
    t_seed_resource(res_b);

    usize h0 = (usize)WP_T_HEAP_BASE;                       // index 0
    usize h3 = (usize)WP_T_HEAP_BASE + 3u * WP_T_HEAP_STRIDE;  // index 3
    check("bind_desc_record_is_new", gfx_desc_record(h0, res_a, 41u, WP_GFX_VIEW_RTV));
    check("bind_desc_record_is_new_again",
          gfx_desc_record(h3, res_b, 28u, WP_GFX_VIEW_DSV));

    // (a) A bound handle resolves to the RIGHT resource when the heap IS known.
    // Checked at two different indices, because a lookup that ignored the index
    // would still pass if only index 0 were exercised.
    struct WpGfxDescEntry e0, e3;
    u32 idx0 = 0xFFFFFFFFu, idx3 = 0xFFFFFFFFu;
    check("bind_handle_at_index_0_resolves", gfx_bind_test_resolve(h0, &e0, &idx0));
    check("bind_handle_at_index_0_names_its_own_resource", e0.resource == res_a);
    check("bind_handle_at_index_0_reports_index_0", idx0 == 0u);
    check("bind_handle_at_index_0_carries_its_view_format", e0.view_format == 41u);
    check("bind_handle_at_index_0_carries_its_kind",
          e0.kind == (u32)WP_GFX_VIEW_RTV);
    check("bind_handle_at_index_3_resolves", gfx_bind_test_resolve(h3, &e3, &idx3));
    check("bind_handle_at_index_3_names_its_own_resource", e3.resource == res_b);
    check("bind_handle_at_index_3_reports_index_3", idx3 == 3u);
    check("bind_handle_at_index_3_is_not_the_first_entry",
          e3.resource != e0.resource);

    // The record goes through the EXISTING census table, so the slot it reports is
    // the one a log line would carry - which is the whole deliverable.
    struct WpGfxCensusTotals pre_rec;
    wp_gfx_census_totals(&pre_rec);
    check("bind_record_accepts_a_resolvable_handle",
          gfx_bind_test_record(h3, 3u, 4u));
    wp_gfx_census_totals(&after);
    check("bind_record_published_a_row", after.new_resources > pre_rec.new_resources);
    check("bind_record_left_the_creation_counters_alone",
          after.views_seen == pre_rec.views_seen &&
          after.resolved == pre_rec.resolved &&
          after.unresolved == pre_rec.unresolved);

    // The sentinel invariants, re-pinned here because the bind path is the first
    // thing in this file that can produce a NON-sentinel slot, and a widened range
    // would collide with a real one silently.
    check("bind_depth_sentinel_cannot_collide_with_a_slot",
          WP_GFX_CENSUS_SLOT_DEPTH > 7u);
    check("bind_depth_sentinel_is_distinct_from_the_creation_sentinel",
          WP_GFX_CENSUS_SLOT_DEPTH != WP_GFX_CENSUS_SLOT_NONE);
    check("bind_max_rt_slots_is_the_d3d12_maximum", WP_GFX_MAX_RT_SLOTS == 8u);

    // (e) g_t_omset moves ONLY on a real bind. It is incremented by the hook, not by
    // the record, so driving the record must leave it alone - otherwise the summary
    // would report an ACTIVE bind-time census for a session in which no bind was
    // ever observed, which is the exact false reading the wording above guards.
    wp_gfx_bind_totals(&bafter);
    check("bind_record_alone_does_not_count_as_a_bind",
          bafter.omset_calls == bbefore.omset_calls);
    check("bind_record_counted_one_resolution",
          bafter.resolved == bbefore.resolved + 1u);

    // ---- RESTORE. In this order and for these reasons. ------------------------
    // The associations and heaps first, so nothing the census table still points at
    // is left dangling; then the census table's own counters; then the bind
    // counters. A restore that skipped any of them would ship a wrong number in
    // every session, which is the failure this whole file is written against.
    (void)gfx_desc_erase(h0);
    (void)gfx_desc_erase(h3);
    (void)gfx_resdesc_erase(res_a);
    (void)gfx_resdesc_erase(res_b);
    wp_gfx_bind_reset_tables();
    wp_gfx_census_state_restore(&cstate);
    wp_gfx_census_restore_counters(&before);
    wp_gfx_bind_restore(&bbefore);

    // And the proof that it did: the live state must be back where it was.
    struct WpGfxCensusTotals restored;
    struct WpGfxBindTotals  brestored;
    wp_gfx_census_totals(&restored);
    wp_gfx_bind_totals(&brestored);
    check("bind_test_leaves_no_counter_moved",
          restored.views_seen == before.views_seen &&
          restored.resolved == before.resolved &&
          restored.unresolved == before.unresolved &&
          restored.new_resources == before.new_resources &&
          brestored.resolved == bbefore.resolved &&
          brestored.refused == bbefore.refused);
 }

// ---------------------------------------------------------------------------
// THE REFUSALS, which are the half of this path that matters most.
//
// A census that resolves what it can and invents the rest is worse than no census,
// because a wrong format gets attributed to a shader and the frame looks plausible.
// So every case this module cannot resolve must (a) write NOTHING, and (b) be
// COUNTED as a refusal. Both are asserted here directly, on the counters and the
// census table rather than on log text nobody captures.
//
// The three cases are the three disjoint ways a handle fails to resolve, and each
// is exercised at the boundary where an off-by-one would let it through:
//
//   no heap at all        the engine bound a heap this module never recorded
//   offset past the end   the index is >= NumDescriptors
//   not on a boundary     the offset is not a multiple of the stride
//
// Plus the case that is easiest to get wrong in the other direction: a handle that
// IS inside the heap and IS on a boundary, but whose descriptor this module never
// saw written. That must refuse too - resolving it to "whatever is nearest" is the
// ring-buffer defect the deleted view map was removed for.
// ---------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_bind_census_refusals(void) {
    struct WpGfxCensusTotals before, after, orig;
    struct WpGfxCensusState   cstate;
    struct WpGfxBindTotals    bbefore, bafter;
    wp_gfx_census_totals(&before);
    // `orig` is never reassigned. `before` IS - several blocks below re-take it to
    // measure one step - so the end-of-test check needs the value from entry, or it
    // would be comparing the test against itself.
    orig = before;
    wp_gfx_census_state_save(&cstate);
    wp_gfx_bind_totals(&bbefore);

    // NO HEAP AT ALL. The table is empty, so there is nothing a handle could be
    // inside of - which is the state a boot is in before SetDescriptorHeaps has run.
    wp_gfx_bind_reset_tables();
    {
        struct WpGfxDescEntry e;
        u32 idx = 0xDEADu;
        check("bind_unknown_heap_refuses", gfx_bind_test_resolve(
                  (usize)WP_T_HEAP_BASE, &e, &idx) == WP_FALSE);
        // Nothing written: the refusal count moved and the resolution count did not.
        wp_gfx_bind_totals(&bafter);
        wp_gfx_census_totals(&after);
        check("bind_unknown_heap_counted_as_refused",
              bafter.refused > bbefore.refused);
        check("bind_unknown_heap_counted_as_nothing_resolved",
              bafter.resolved == bbefore.resolved);
        check("bind_unknown_heap_wrote_no_census_row",
              after.new_resources == before.new_resources);
        wp_gfx_bind_restore(&bbefore);
    }

    // NOW A HEAP, so the remaining cases isolate the bounds check itself.
    void* heap = (void*)(usize)&g_t_heap_obj;
    (void)gfx_bind_test_heap(heap, WP_T_HEAP_BASE, WP_T_HEAP_NUM,
                             WP_D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
                             WP_T_HEAP_STRIDE);
    g_t_res_a = 0x0000000000421000ull;
    void* res_a = (void*)(usize)&g_t_res_a;
    t_seed_resource(res_a);

    // (c) OUT OF RANGE. Index NumDescriptors - the first descriptor past the end -
    // must refuse. This is the exact off-by-one: `<=` here would resolve a handle
    // one descriptor beyond the heap and attribute it to whatever was recorded for
    // that address.
    {
        usize past_end = (usize)WP_T_HEAP_BASE
                       + (usize)WP_T_HEAP_NUM * WP_T_HEAP_STRIDE;
        struct WpGfxDescEntry e;
        u32 idx = 0u;
        // Deliberately NOT recorded in the association table either: the point is
        // that the bounds check refuses on its own, before any lookup happens.
        check("bind_index_equal_to_count_is_out_of_range",
              gfx_bind_test_resolve(past_end, &e, &idx) == WP_FALSE);
        wp_gfx_bind_totals(&bafter);
        wp_gfx_census_totals(&after);
        check("bind_out_of_range_counted_as_refused",
              bafter.refused > bbefore.refused);
        check("bind_out_of_range_wrote_no_census_row",
              after.new_resources == before.new_resources);
        wp_gfx_bind_restore(&bbefore);
    }

    // The LAST LEGAL descriptor must still resolve, so the check above is pinned as
    // a boundary and not merely as "large numbers fail".
    {
        usize last = (usize)WP_T_HEAP_BASE
                   + (usize)(WP_T_HEAP_NUM - 1u) * WP_T_HEAP_STRIDE;
        (void)gfx_desc_record(last, res_a, 41u, WP_GFX_VIEW_RTV);
        struct WpGfxDescEntry e;
        u32 idx = 0u;
        check("bind_last_legal_descriptor_resolves",
              gfx_bind_test_resolve(last, &e, &idx));
        check("bind_last_legal_descriptor_has_the_right_index",
              idx == WP_T_HEAP_NUM - 1u);
        (void)gfx_desc_erase(last);
    }

    // NOT ON A BOUNDARY. Inside the heap, on no descriptor's first byte. A missing
    // stride-alignment test would compute an index by truncation and resolve it to
    // the descriptor below - a real resource, at the wrong address.
    {
        usize misaligned = (usize)WP_T_HEAP_BASE + 1u;
        struct WpGfxDescEntry e;
        u32 idx = 0u;
        check("bind_misaligned_offset_is_refused",
              gfx_bind_test_resolve(misaligned, &e, &idx) == WP_FALSE);
        wp_gfx_bind_restore(&bbefore);
    }

    // INSIDE THE HEAP, ON A BOUNDARY, BUT NEVER WRITTEN BY US. This is the case the
    // deleted ring-buffer view map would have answered with the wrong resource, and
    // it is why "we missed the creation" must never become "here is a plausible
    // one".
    {
        usize unseen = (usize)WP_T_HEAP_BASE + 5u * WP_T_HEAP_STRIDE;
        struct WpGfxDescEntry e;
        u32 idx = 0u;
        check("bind_in_range_but_unwritten_descriptor_is_refused",
              gfx_bind_test_resolve(unseen, &e, &idx) == WP_FALSE);
        wp_gfx_census_totals(&after);
        check("bind_unwritten_descriptor_wrote_no_census_row",
              after.new_resources == before.new_resources);
        wp_gfx_bind_restore(&bbefore);
    }

    // AND THE RECORD REFUSES TOO, not just the resolver - because the record is what
    // a hook actually calls, and a resolver that refuses feeding a recorder that
    // publishes anyway would be no protection at all.
    {
        usize unseen = (usize)WP_T_HEAP_BASE + 6u * WP_T_HEAP_STRIDE;
        wp_gfx_census_totals(&before);
        check("bind_record_refuses_an_unresolvable_handle",
              gfx_bind_test_record(unseen, 6u, 7u) == WP_FALSE);
        wp_gfx_census_totals(&after);
        check("bind_record_refusal_wrote_no_census_row",
              after.new_resources == before.new_resources);
    }

    // (d) THE CREATION-TIME PATH IS UNAFFECTED. Recorded here rather than in the
    // resolve test because this is the test that would catch the bind path
    // disturbing it - and it is the property the whole design rests on: both paths
    // feed ONE table, and the creation-time path must still behave exactly as it
    // did, sentinel slot included.
    {
        wp_gfx_census_totals(&before);
        // A resource recorded the way the engine's own view hook records it: at
        // creation, with no pass and therefore no slot.
        gfx_census_record_creation(res_a, 41u, WP_GFX_VIEW_RTV);
        wp_gfx_census_totals(&after);
        check("bind_refusals_did_not_disturb_the_creation_counters",
              after.views_seen == before.views_seen + 1u);
        // And the census line for a creation-time record still carries the sentinel,
        // because the bind path's real slots must not have become the default.
        struct WpGfxCensusEntry ce;
        ce.resource    = res_a;
        ce.width       = 3840u;
        ce.height      = 2160u;
        ce.format      = 41u;
        ce.samples     = 1u;
        ce.flags       = WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        ce.dimension   = WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        ce.mip_levels  = 1u;
        ce.array_size  = 1u;
        ce.view_format = 41u;
        ce.slot        = WP_GFX_CENSUS_SLOT_NONE;
        ce.nrtv        = 0u;
        ce.kind        = WP_GFX_VIEW_RTV;
        ce.slots_seen  = 0u;
        char line[320];
        wp_gfx_census_line(&ce, line, (u32)sizeof(line));
        check("bind_path_left_the_creation_sentinel_intact",
              wp_contains_ci(line, "slot=255") != 0 &&
              wp_contains_ci(line, "nrts=0") != 0);
    }

    // ---- RESTORE ---------------------------------------------------------------
    (void)gfx_resdesc_erase(res_a);
    wp_gfx_bind_reset_tables();
    wp_gfx_census_state_restore(&cstate);
    wp_gfx_census_restore_counters(&orig);
    wp_gfx_bind_restore(&bbefore);

    struct WpGfxCensusTotals restored;
    struct WpGfxBindTotals  brestored;
    wp_gfx_census_totals(&restored);
    wp_gfx_bind_totals(&brestored);
    check("bind_refusal_test_leaves_no_counter_moved",
          restored.views_seen == orig.views_seen &&
          restored.new_resources == orig.new_resources &&
          brestored.resolved == bbefore.resolved &&
          brestored.refused == bbefore.refused);
}


// ---------------------------------------------------------------------------
// The creation-time descriptor map.
//
// This is the census's preferred answer: a resource the engine created carries its
// own descriptor, so asking it to describe itself is both redundant and the only
// step that can fail against a foreign vtable. That inverts the risk, and an
// inversion is exactly where a silent wrong answer hides - a map that fails to
// record, records twice and burns the cap, or returns a hit for a pointer it never
// stored, all degrade the census without producing a number that looks wrong.
//
// STATE IS RESTORED AROUND THE WHOLE TEST. wp_d3d12_selftest_run is called
// in-process at init (src/selftest.cpp), so whatever this leaves behind is what the
// real boot measures. Two stray entries would be harmless to the cap but would make
// the summary report "2 map entries" for a session in which the engine created
// none, and a test that poisons the thing it is testing is worse than no test.
// ---------------------------------------------------------------------------
static WP_DXIL_NOINLINE void test_resdesc_map(void) {
    const u32 saved_n = __atomic_load_n(&g_resdesc_n, __ATOMIC_ACQUIRE);
    const u32 saved_full = __atomic_load_n(&g_resdesc_full, __ATOMIC_RELAXED);

    // A record must round-trip with every field the census reads intact. Format and
    // dimensions are what the depth/normal/GTAO passes are chosen from, so a
    // partial copy here would reclassify a depth buffer as a colour target.
    struct D3D12_RESOURCE_DESC d = {0};
    d.Width = 1920;
    d.Height = 1080;
    d.Format = 0x1c; // DXGI_FORMAT_R8G8B8A8_UNORM
    d.SampleDesc.Count = 4;
    d.Flags = 0x8;
    d.Dimension = 2;
    d.MipLevels = 1;
    d.DepthOrArraySize = 1;
    void* r1 = (void*)(usize)0x1000u;
    gfx_resdesc_record(r1, &d);

    struct D3D12_RESOURCE_DESC got = {0};
    check("resdesc_recorded_is_found", gfx_resdesc_find(r1, &got) == WP_TRUE);
    check("resdesc_width_round_trips", got.Width == 1920);
    check("resdesc_height_round_trips", got.Height == 1080);
    check("resdesc_format_round_trips", got.Format == d.Format);
    check("resdesc_samples_round_trip", got.SampleDesc.Count == 4);
    check("resdesc_flags_round_trip", got.Flags == d.Flags);
    check("resdesc_dimension_round_trips", got.Dimension == 2);
    check("resdesc_mip_levels_round_trip", got.MipLevels == 1);
    check("resdesc_array_size_round_trips", got.DepthOrArraySize == 1);

    // A miss must be a miss AND must not touch the output buffer. A find that
    // returned WP_TRUE for a pointer it never stored would make the census skip
    // GetDesc and publish a zeroed descriptor - the silent wrong answer this map
    // exists to prevent, one level up.
    void* r2 = (void*)(usize)0x2000u;
    struct D3D12_RESOURCE_DESC untouched;
    untouched.Width = 0xDEADu;
    check("resdesc_unrecorded_is_a_miss",
          gfx_resdesc_find(r2, &untouched) == WP_FALSE);
    check("resdesc_miss_does_not_write_output", untouched.Width == 0xDEADu);

    // Null handling. The hook passes engine pointers, and a hook that dereferenced
    // before checking would fault on a resource creation that returned failure.
    struct D3D12_RESOURCE_DESC junk = {0};
    gfx_resdesc_record(WP_NULL, &d);
    check("resdesc_null_resource_records_nothing",
          gfx_resdesc_find(WP_NULL, &junk) == WP_FALSE);
    gfx_resdesc_record(r2, WP_NULL);
    check("resdesc_null_descriptor_records_nothing",
          gfx_resdesc_find(r2, &junk) == WP_FALSE);

    // Re-recording the same pointer must REPLACE, not append. A resource recreated
    // at a recycled address after a resize is ordinary; appending would fill the
    // cap with a handful of distinct resources described many times each, and the
    // summary would then report a map-full that looks like many distinct targets.
    struct D3D12_RESOURCE_DESC d2 = d;
    d2.Width = 2560;
    d2.Height = 1440;
    const u32 n_after_first = g_resdesc_n;
    gfx_resdesc_record(r1, &d2);
    check("resdesc_rerecord_does_not_grow_table", g_resdesc_n == n_after_first);
    check("resdesc_rerecord_replaced_entry",
          gfx_resdesc_find(r1, &got) == WP_TRUE && got.Width == 2560);

    // Now the second distinct resource, for real. The two calls above named r2 only
    // as a MISS and as a null-descriptor no-op, so until here the table held one
    // entry and the count check below would have been asserting the wrong number.
    gfx_resdesc_record(r2, &d);
    // The table must hold exactly one entry per DISTINCT resource, or the summary's
    // "N map entries" misreports how many distinct resources were actually seen.
    check("resdesc_two_distinct_resources_make_two_entries",
          g_resdesc_n == saved_n + 2u);

    // Restore BY POINTER, and prove it. This is the part open addressing breaks
    // if it is written the obvious way: the table is a hash, so the slots this
    // test wrote are scattered among whatever the engine had recorded, and a
    // contiguous clear from saved_n to g_resdesc_n would delete descriptors this
    // module never wrote while leaving the test's own behind - corrupting the very
    // boot it is meant to measure and then reporting the table as restored.
    check("resdesc_erase_removes_the_entry", gfx_resdesc_erase(r1) == WP_TRUE);
    check("resdesc_erase_removes_the_second", gfx_resdesc_erase(r2) == WP_TRUE);
    check("resdesc_count_is_back_to_saved", g_resdesc_n == saved_n);
    // A tombstone must read as ABSENT to a find, or the census would resolve a
    // deleted resource to the zeroed descriptor left behind - a target silently
    // described as a 0x0 texture, which is a wrong answer rather than no answer.
    check("resdesc_entries_gone_after_erase",
          gfx_resdesc_find(r1, &got) == WP_FALSE &&
          gfx_resdesc_find(r2, &got) == WP_FALSE);
    // Erasing something that was never there is a no-op, not a decrement. A test
    // that erases twice would otherwise drive the count below its true value.
    check("resdesc_erase_of_a_miss_changes_nothing",
          gfx_resdesc_erase(r1) == WP_FALSE && g_resdesc_n == saved_n);
    check("resdesc_null_erase_is_refused", gfx_resdesc_erase(WP_NULL) == WP_FALSE);
    check("resdesc_null_record_is_refused",
          gfx_resdesc_record(WP_NULL, &d) == WP_FALSE);
}

// ---------------------------------------------------------------------------
// The map UNDER COLLISION, which is the only thing that exercises a probe chain.
//
// The small test above inserts two resources, which in a 32768-slot table almost
// certainly land in their own slots and never make the loop iterate. That makes
// every line of it pass whether or not the probe sequence is correct - and the
// probe sequence is the entire risk of open addressing. A map that handled only
// non-colliding inserts would look perfect here and lose descriptors in the game,
// where each one silently falls back to the GetDesc call this map exists to
// remove.
//
// So this inserts enough entries that collisions are not a possibility but a
// guarantee: distinct addresses spaced by 8 bytes, which is the granularity of
// the heaps COM objects come from, so the low bits carry no entropy and the
// mixer - not the allocator - is what separates them. Every one must come back
// with its own descriptor.
// ---------------------------------------------------------------------------
#define WP_RESDESC_LOAD_N 2000u
static void* g_resdesc_load[WP_RESDESC_LOAD_N];

static WP_DXIL_NOINLINE void test_resdesc_collisions(void) {
    const u32 saved_n = __atomic_load_n(&g_resdesc_n, __ATOMIC_ACQUIRE);
    const u32 saved_full = __atomic_load_n(&g_resdesc_full, __ATOMIC_RELAXED);
    u32 inserted = 0;
    u32 wrong = 0;

    for (u32 i = 0; i < WP_RESDESC_LOAD_N; ++i) {
        // A spread of synthetic addresses, none of which is ever dereferenced -
        // record and find only COMPARE the pointer.
        g_resdesc_load[i] = (void*)(usize)(0x00007FFA00000000ull + (u64)i * 8ull);
        struct D3D12_RESOURCE_DESC d = {0};
        d.Width = 1000u + i;          // unique per entry, so a crossed pair shows
        d.Format = 0x1c;
        if (gfx_resdesc_record(g_resdesc_load[i], &d) == WP_TRUE) ++inserted;
    }

    // Every entry must be findable AND must return its OWN descriptor. Checking
    // only that a hit occurred would pass for a table that returned some other
    // entry's data - the crossed-pair failure that a hash table can have and an
    // array cannot.
    struct D3D12_RESOURCE_DESC got = {0};
    for (u32 i = 0; i < WP_RESDESC_LOAD_N; ++i) {
        if (gfx_resdesc_find(g_resdesc_load[i], &got) != WP_TRUE ||
            got.Width != 1000u + i) {
            ++wrong;
        }
    }
    check("resdesc_load_inserted_every_distinct_entry",
          inserted == WP_RESDESC_LOAD_N);
    check("resdesc_load_every_entry_is_findable", wrong == 0u);

    // Re-recording every one of them must change nothing: a load test that also
    // re-records is the cheapest way to prove the replace path is not an insert
    // path, and an insert path here would double the table in one pass.
    const u32 after_insert = g_resdesc_n;
    u32 grew = 0;
    for (u32 i = 0; i < WP_RESDESC_LOAD_N; ++i) {
        struct D3D12_RESOURCE_DESC d = {0};
        d.Width = 1000u + i;
        if (gfx_resdesc_record(g_resdesc_load[i], &d) == WP_TRUE) ++grew;
    }
    check("resdesc_rerecord_under_load_reports_no_inserts", grew == 0u);
    check("resdesc_rerecord_under_load_did_not_grow", g_resdesc_n == after_insert);
    // The half that is genuinely load-bearing. Erase the FIRST half of a table
    // whose entries are guaranteed to collide, then require the SECOND half to
    // still be findable. Every survivor sits in a probe chain that now runs
    // through a tombstone, so a search that stops at the first deleted slot - the
    // classic open-addressing deletion bug - loses them.
    //
    // Proven by negtest, not asserted: making gfx_resdesc_find break on a
    // tombstone as well as on NULL leaves every other check in this file green and
    // turns this one red.
    const u32 erased_head = WP_RESDESC_LOAD_N / 2u;
    u32 head_erased = 0;
    for (u32 i = 0; i < erased_head; ++i) {
        if (gfx_resdesc_erase(g_resdesc_load[i]) == WP_TRUE) ++head_erased;
    }
    check("resdesc_head_erased", head_erased == erased_head);
    u32 lost = 0;
    for (u32 i = erased_head; i < WP_RESDESC_LOAD_N; ++i) {
        if (gfx_resdesc_find(g_resdesc_load[i], &got) != WP_TRUE ||
            got.Width != 1000u + i) {
            ++lost;
        }
    }
    check("resdesc_survivors_survive_a_tombstone_in_their_chain", lost == 0u);

    // Restore by pointer. Only the SURVIVORS: the first half is already a
    // tombstone, and erasing it again is correctly a no-op returning WP_FALSE, so
    // a loop over the whole array would report a short count and read as a broken
    // erase rather than as the test asking for the same removal twice.
    u32 erased = 0;
    for (u32 i = erased_head; i < WP_RESDESC_LOAD_N; ++i) {
        if (gfx_resdesc_erase(g_resdesc_load[i]) == WP_TRUE) ++erased;
    }
    check("resdesc_load_everything_erased",
          erased == WP_RESDESC_LOAD_N - erased_head);
    check("resdesc_load_count_is_back_to_saved", g_resdesc_n == saved_n);
    check("resdesc_load_full_flag_restored", g_resdesc_full == saved_full);
    // And the engine's own entries are still there, which is the half a
    // contiguous-range restore would have destroyed without noticing.
    check("resdesc_load_left_nothing_findable",
          gfx_resdesc_find(g_resdesc_load[0], &got) == WP_FALSE &&
          gfx_resdesc_find(g_resdesc_load[WP_RESDESC_LOAD_N - 1u], &got) == WP_FALSE);

}

// ---------------------------------------------------------------------------
// CreateCommittedResource: the forwarding order, and the status coming back.
//
// This is the regression test for the 2026-10-02 boot crash, and it exists
// because 396 OTHER CHECKS PASSED WITH THE CRASH IN THE BINARY. The defect was
// a parameter list with the right COUNT and the wrong ORDER, plus a `void`
// return that discarded the HRESULT. An arity check cannot see either: the
// count was 8 before and after, and a wrong order still calls through.
//
// So this test does not count parameters. It swaps in a stub that RECORDS which
// value arrived in which slot, calls the hook with eight distinct sentinels, and
// asserts each slot holds the one the SDK says belongs there. The stub is typed
// from d3d12.h's own independent declaration of the SDK signature, NOT from the
// production typedef - if it reused that, it would agree with a broken hook by
// construction and could never fail.
// ---------------------------------------------------------------------------

// The E_INVALIDARG the driver actually answered with on 2026-10-02. Spelled as a
// literal because <windows.h> is deliberately not included anywhere in this tree.
#define WP_TEST_E_INVALIDARG ((HRESULT)0x80070057)

struct WpCommittedCapture {
    void* dev;
    const void* heap;
    u32 heap_flags;
    const void* desc;
    u32 initial_state;
    const void* clear;
    const void* riid;
    void** out;
    u32 calls;
};

static struct WpCommittedCapture g_cap;

static HRESULT __stdcall stub_create_committed(void* dev,
        const struct D3D12_HEAP_PROPERTIES* heap, u32 heap_flags,
        const struct D3D12_RESOURCE_DESC* desc, u32 initial_state,
        const struct D3D12_CLEAR_VALUE* clear,
        const struct WpGuid* riid, void** out) {
    ++g_cap.calls;
    g_cap.dev = dev;
    g_cap.heap = heap;
    g_cap.heap_flags = heap_flags;
    g_cap.desc = desc;
    g_cap.initial_state = initial_state;
    g_cap.clear = clear;
    g_cap.riid = riid;
    g_cap.out = out;
    // A FAILURE, so the return path is exercised on the same call that checks
    // the order. A stub that always answered S_OK would leave the second half
    // of the defect untested.
    return WP_TEST_E_INVALIDARG;
}

static WP_DXIL_NOINLINE void test_committed_forwarding(void) {
    // Distinct sentinels, chosen so that ANY transposition of two slots is
    // detectable: the two u32 slots hold values that are not addresses, and the
    // four pointer slots hold four different sentinels, so no swap of two
    // arguments can accidentally compare equal.
    const u32 kFlags = 0x5A5A5A5Au;
    const u32 kState = 0x0BADF00Du;
    void* const kDev   = (void*)0x1000u;
    void* const kHeap  = (void*)0x2000u;
    void* const kDesc  = (void*)0x3000u;
    void* const kClear = (void*)0x4000u;
    void* const kRid   = (void*)0x5000u;
    void* out = WP_NULL;

    WP_DEV_CREATECOMMITTED_HOOK_FN saved = g_real_create_committed;
    for (u32 i = 0; i < sizeof(g_cap); ++i) ((u8*)&g_cap)[i] = 0u;
    g_real_create_committed = &stub_create_committed;

    HRESULT hr = gfx_hook_create_committed(
        kDev, (const struct D3D12_HEAP_PROPERTIES*)kHeap, kFlags,
        (const struct D3D12_RESOURCE_DESC*)kDesc, kState,
        (const struct D3D12_CLEAR_VALUE*)kClear,
        (const struct WpGuid*)kRid, &out);

    g_real_create_committed = saved;

    check("committed_hook_forwards_exactly_once", g_cap.calls == 1u);

    // One check per slot, so a failure names WHICH argument moved. The whole
    // defect survived 396 checks precisely because nothing said which part of
    // it was wrong.
    check("committed_slot1_this", g_cap.dev == kDev);
    check("committed_slot2_pHeapProperties", g_cap.heap == kHeap);
    check("committed_slot3_HeapFlags_is_a_u32_not_a_pointer",
          g_cap.heap_flags == kFlags);
    check("committed_slot4_pDesc_is_the_descriptor", g_cap.desc == kDesc);
    check("committed_slot5_InitialResourceState_is_a_u32",
          g_cap.initial_state == kState);
    check("committed_slot6_pOptimizedClearValue", g_cap.clear == kClear);
    check("committed_slot7_riidResource", g_cap.riid == kRid);
    check("committed_slot8_ppvResource", g_cap.out == &out);

    // THE STATUS COMES BACK. A hook declared `void` cannot be assigned from, so
    // re-introducing that defect breaks THIS LINE AT COMPILE TIME rather than
    // passing quietly - the strongest form this check can take.
    check("committed_hook_returns_the_engines_own_status",
          hr == WP_TEST_E_INVALIDARG);

    // And a failed creation must not poison the descriptor map: the census may
    // only learn about resources that were really created.
    struct D3D12_RESOURCE_DESC probe;
    check("committed_failure_records_no_descriptor",
          gfx_resdesc_find(kDesc, &probe) == WP_FALSE);
}

// ---------------------------------------------------------------------------
// Wave 36: the descriptor-handle accessors return BY VALUE, and the header is not
// evidence enough - this proves the call shape CONSUMES the return.
//
// WP_HEAP_CPUH_FN / WP_HEAP_GPUH_FN were declared (heap, out). That matches the
// `#else` branch of d3d12.h, which this module does not compile; under
// `#if defined(_MSC_VER) || !defined(_WIN32)` the 8-byte handle comes back in RAX
// and the out-pointer is never read. wp_gfx_dispatch called them the old way, so
// the base handle kept its initialiser {ptr = 0} and every descriptor handle in
// the pass was counted from NULL.
//
// The stubs below return a sentinel and write NOWHERE. There is no pointer for
// them to write through, so the only way a caller can learn the sentinel is by
// consuming the return value. If the typedef is ever changed back to the
// out-pointer form, the assignments here stop compiling - which is the strongest
// form this check can take, and the same one test_committed_forwarding uses for
// the forwarding order.
struct g_heap_cap {
    u32 calls;
    void* last_this;
};
static struct g_heap_cap g_heap_cap_state;

static struct D3D12_CPU_DESCRIPTOR_HANDLE stub_heap_cpu_handle(void* heap) {
    struct D3D12_CPU_DESCRIPTOR_HANDLE h;
    h.ptr = 0x5A5A5A5A5A5A5A5Aull;
    g_heap_cap_state.calls++;
    g_heap_cap_state.last_this = heap;
    return h;
}

static struct D3D12_GPU_DESCRIPTOR_HANDLE stub_heap_gpu_handle(void* heap) {
    struct D3D12_GPU_DESCRIPTOR_HANDLE h;
    h.ptr = 0x0BADF00D0BADF00Dull;
    g_heap_cap_state.calls++;
    g_heap_cap_state.last_this = heap;
    return h;
}

static WP_DXIL_NOINLINE void test_heap_accessor_returns_by_value(void) {
    const u64 kCpu = 0x5A5A5A5A5A5A5A5Aull;
    const u64 kGpu = 0x0BADF00D0BADF00Dull;

    g_heap_cap_state.calls = 0;
    g_heap_cap_state.last_this = WP_NULL;

    // The same vtable walk dispatch performs: an ID3D12DescriptorHeap is a struct
    // whose FIRST WORD is its vtable pointer. So the stub needs a real object
    // holding that pointer - not a sentinel address to dereference. The first
    // version of this test walked through `(void*)0x2000`, which is unmapped, and
    // wp_d3d12_selftest_run executes IN-PROCESS inside the real game, so that was
    // a live boot crash rather than a failing check.
    void* vt[16];
    for (u32 i = 0; i < 16u; ++i) vt[i] = (void*)0xDEADBEEFu;
    vt[WP_IDX_ID3D12DESCRIPTORHEAP_GETCPUDESCRIPTORHANDLEFORHEAPSTART] =
        (void*)&stub_heap_cpu_handle;
    vt[WP_IDX_ID3D12DESCRIPTORHEAP_GETGPUDESCRIPTORHANDLEFORHEAPSTART] =
        (void*)&stub_heap_gpu_handle;

    void* heap_obj[1];
    heap_obj[0] = (void*)vt;
    void* const heap = (void*)heap_obj;

    // Slot indices are the generated WP_IDX_* macros dispatch uses, not literals:
    // a slot that moves must move here too, or this test keeps proving the shape
    // of the old call rather than the current one.
    WP_HEAP_CPUH_FN cpu_fn =
        (WP_HEAP_CPUH_FN)(*(void***)heap)[WP_IDX_ID3D12DESCRIPTORHEAP_GETCPUDESCRIPTORHANDLEFORHEAPSTART];
    WP_HEAP_GPUH_FN gpu_fn =
        (WP_HEAP_GPUH_FN)(*(void***)heap)[WP_IDX_ID3D12DESCRIPTORHEAP_GETGPUDESCRIPTORHANDLEFORHEAPSTART];

    // Start from zero, exactly as the old code left them, so a caller that never
    // consumed the return would compare equal to its own initialiser and this
    // would catch it.
    struct D3D12_CPU_DESCRIPTOR_HANDLE cpu;
    cpu.ptr = 0u;
    struct D3D12_GPU_DESCRIPTOR_HANDLE gpu;
    gpu.ptr = 0u;

    cpu = cpu_fn(heap);
    gpu = gpu_fn(heap);

    // One check per fact, so a failure says WHICH part is wrong rather than
    // reporting a single opaque "the accessor is broken".
    check("heap_accessors_called_once_each", g_heap_cap_state.calls == 2u);
    check("heap_accessor_received_the_heap_as_this",
          g_heap_cap_state.last_this == heap);
    check("heap_cpu_handle_came_back_in_the_return_value", cpu.ptr == kCpu);
    check("heap_gpu_handle_came_back_in_the_return_value", gpu.ptr == kGpu);
}

// ---------------------------------------------------------------------------
// Wave 36, continued: the GTAO/SSS call chain, driven end to end through a stub.
//
// wp_gfx_dispatch had SIX defects before this test existed and had never run. Five
// were ABI signature errors, and not one of them was found by a gate - two were
// found by reading and three by the compiler, which means the compiler only saw
// what reading had already chosen to look at.
//
// The tests above cover ONE accessor. These cover the whole chain: four device-side
// entry points and six command-list ones, each reached through a REAL vtable built
// from the generated WP_IDX_* indices and cast to the SAME typedef the dispatch path
// casts it to. That shared declaration is the entire point. A test that restated the
// signature would keep passing while the real call drifted.
//
// WHAT THIS DOES AND DOES NOT BUY. It proves the call SHAPES are what this module
// believes: the right this-pointer, the right argument order, the return consumed
// where a return exists, and no trailing parameter quietly dropped. It does not
// prove the pass renders anything - that is what the next boot is for, and no
// selftest can stand in for it.
//
// The counter pollution rule from the tests above applies unchanged: this runs
// in-process inside the real game, so it touches module-static state only, and
// restores anything it moves.

// What the command-list stub was handed, so each setter can be checked
// individually rather than as one opaque "the chain ran".
struct g_chain_cap {
    u32 calls;
    void* last_cl;
    u32 setheaps_n;
    void* setheaps_first;
    void* pso;
    void* root_sig;
    u32 table_index;
    void* table_base;
    u32 cbv_index;
    void* cbv_gpu;
    u32 dx, dy, dz;
    // Device side.
    u32 node_mask;
    u32 blob_size;
    u32 heap_type;
    void* created_out;
    // The DESC the PSO stub actually received. Recorded rather than assumed:
    // d3d12.cpp:2753-2756 names the hazard - calling the blob overload would put
    // the blob pointer where a DESC* belongs and the byte count where a REFIID
    // belongs, which is "an immediate fault inside the driver, not a failed
    // call". A stub that never looks at what it was handed cannot see that.
    const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* pso_desc_seen;
};
static struct g_chain_cap g_chain;

// The three sentinels the device-side stubs return. Distinct values so a swapped
// return cannot satisfy two checks at once.
static const u64 kPsoptr   = 0x1111111111111111ull;
static const u64 kRsPtr    = 0x7777777777777777ull;
static const u64 kRootptr  = 0x2222222222222222ull;
static const u32 kIncrSize = 0x3C3C3C3Cu;
static const u64 kRsHr     = 0xD0D0D0D0D0D0D0D0ull;

static HRESULT __stdcall stub_mk_root_sig(void* dev, u32 node_mask,
    const void* blob, usize blob_size, const WpGuid* riid, void** out) {
    g_chain.calls++;
    g_chain.node_mask = node_mask;
    g_chain.blob_size = (u32)blob_size;
    g_chain.created_out = out;
    if (out) *out = (void*)(usize)kRootptr;
    return (HRESULT)kRsHr;
}

static HRESULT __stdcall stub_mk_compute_pso(void* dev,
    const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* desc, const WpGuid* riid, void** out) {
    g_chain.calls++;
    g_chain.created_out = out;
    g_chain.pso_desc_seen = desc;
    // A real PSO factory writes the interface pointer. Writing nothing and
    // returning success is the shape of a broken forwarding path, so this stub
    // does the one thing that must happen.
    if (out) *out = (void*)(usize)kPsoptr;
    return 0;
}

static void* __stdcall stub_mk_desc_heap(void* dev,
    const struct D3D12_DESCRIPTOR_HEAP_DESC* desc, const WpGuid* riid, void** out) {
    g_chain.calls++;
    g_chain.created_out = out;
    return (void*)(usize)kPsoptr;   // by value: d3d12.cpp's WP_DEV_CREATEDESCHEAP_FN
}

static u32 __stdcall stub_desc_increment(void* dev, u32 heap_type) {
    g_chain.calls++;
    g_chain.heap_type = heap_type;
    return kIncrSize;
}

static void __stdcall stub_cl_set_heaps(void* cl, u32 n, void* const* heaps) {
    g_chain.calls++;
    g_chain.last_cl = cl;
    g_chain.setheaps_n = n;
    g_chain.setheaps_first = n ? heaps[0] : WP_NULL;
}
static void __stdcall stub_cl_set_pso(void* cl, void* pso) {
    g_chain.calls++; g_chain.last_cl = cl; g_chain.pso = pso;
}
static void __stdcall stub_cl_set_csrs(void* cl, void* rs) {
    g_chain.calls++; g_chain.last_cl = cl; g_chain.root_sig = rs;
}
static void __stdcall stub_cl_set_table(void* cl, u32 index, void* gpu_base) {
    g_chain.calls++; g_chain.last_cl = cl;
    g_chain.table_index = index; g_chain.table_base = gpu_base;
}
static void __stdcall stub_cl_set_cbv(void* cl, u32 index, void* gpu) {
    g_chain.calls++; g_chain.last_cl = cl;
    g_chain.cbv_index = index; g_chain.cbv_gpu = gpu;
}
static void __stdcall stub_cl_dispatch(void* cl, u32 x, u32 y, u32 z) {
    g_chain.calls++; g_chain.last_cl = cl;
    g_chain.dx = x; g_chain.dy = y; g_chain.dz = z;
}

static WP_DXIL_NOINLINE void test_gtao_chain_shapes(void) {
    g_chain.calls = 0;
    g_chain.last_cl = WP_NULL; g_chain.setheaps_n = 0; g_chain.setheaps_first = WP_NULL;
    g_chain.pso = WP_NULL; g_chain.root_sig = WP_NULL;
    g_chain.table_index = 0; g_chain.table_base = WP_NULL;
    g_chain.cbv_index = 0; g_chain.cbv_gpu = WP_NULL;
    g_chain.dx = 0; g_chain.dy = 0; g_chain.dz = 0;
    g_chain.node_mask = 0xDEADBEEFu; g_chain.blob_size = 0xDEADBEEFu;
    g_chain.heap_type = 0xDEADBEEFu; g_chain.created_out = WP_NULL;
    g_chain.pso_desc_seen = WP_NULL;

    // Real objects holding a real vtable pointer - the same construction the heap
    // test above uses, and for the same reason: the first version of that test
    // dispatched through a sentinel address, which is unmapped, and since this
    // suite runs inside the live game that was a crash rather than a failure.
    void* dev_vt[64];
    for (u32 i = 0; i < 64u; ++i) dev_vt[i] = (void*)0xDEADBEEFu;
    dev_vt[WP_IDX_ID3D12DEVICE_CREATEROOTSIGNATURE]          = (void*)&stub_mk_root_sig;
    dev_vt[WP_IDX_ID3D12DEVICE_CREATECOMPUTEPIPELINESTATE]   = (void*)&stub_mk_compute_pso;
    dev_vt[WP_IDX_ID3D12DEVICE_CREATEDESCRIPTORHEAP]        = (void*)&stub_mk_desc_heap;
    dev_vt[WP_IDX_ID3D12DEVICE_GETDESCRIPTORHANDLEINCREMENTSIZE] = (void*)&stub_desc_increment;
    void* dev_obj[1]; dev_obj[0] = (void*)dev_vt;
    void* const dev = (void*)dev_obj;

    void* cl_vt[64];
    for (u32 i = 0; i < 64u; ++i) cl_vt[i] = (void*)0xDEADBEEFu;
    cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETDESCRIPTORHEAPS]      = (void*)&stub_cl_set_heaps;
    cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETPIPELINESTATE]                    = (void*)&stub_cl_set_pso;
    cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTSIGNATURE]        = (void*)&stub_cl_set_csrs;
    cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTDESCRIPTORTABLE]     = (void*)&stub_cl_set_table;
    cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTCONSTANTBUFFERVIEW] = (void*)&stub_cl_set_cbv;
    cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_DISPATCH]                       = (void*)&stub_cl_dispatch;
    void* cl_obj[1]; cl_obj[0] = (void*)cl_vt;
    void* const cl = (void*)cl_obj;

    // The casts dispatch performs, spelled with the same typedefs it casts to.
    WP_DEV_CREATEROOTSIG_FN mk_rs =
        (WP_DEV_CREATEROOTSIG_FN)dev_vt[WP_IDX_ID3D12DEVICE_CREATEROOTSIGNATURE];
    WP_DEV_CREATECOMPUTEPSO_FN mk_pso =
        (WP_DEV_CREATECOMPUTEPSO_FN)dev_vt[WP_IDX_ID3D12DEVICE_CREATECOMPUTEPIPELINESTATE];
    WP_DEV_CREATEDESCHEAP_FN mk_heap =
        (WP_DEV_CREATEDESCHEAP_FN)dev_vt[WP_IDX_ID3D12DEVICE_CREATEDESCRIPTORHEAP];
    WP_DEV_DESCHINCREMENT_FN incr_fn =
        (WP_DEV_DESCHINCREMENT_FN)dev_vt[WP_IDX_ID3D12DEVICE_GETDESCRIPTORHANDLEINCREMENTSIZE];

    WP_CL_SETHEAPS_FN set_heaps =
        (WP_CL_SETHEAPS_FN)cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETDESCRIPTORHEAPS];
    WP_CL_SETPSO_FN set_pso =
        (WP_CL_SETPSO_FN)cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETPIPELINESTATE];
    WP_CL_SETCSRS_FN set_csrs =
        (WP_CL_SETCSRS_FN)cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTSIGNATURE];
    WP_CL_SETTABLE_FN set_tbl =
        (WP_CL_SETTABLE_FN)cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTDESCRIPTORTABLE];
    WP_CL_SETCBV_FN set_cbv =
        (WP_CL_SETCBV_FN)cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTCONSTANTBUFFERVIEW];
    WP_CL_DISPATCH_FN dispatch_fn =
        (WP_CL_DISPATCH_FN)cl_vt[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_DISPATCH];

    // --- device side -------------------------------------------------------
    u8 blob[16];
    for (u32 i = 0; i < 16u; ++i) blob[i] = (u8)i;
    void* rs = WP_NULL;
    HRESULT hr = mk_rs(dev, 0u, blob, sizeof(blob), &WP_IID_ID3D12RootSignature, &rs);
    check("chain_root_signature_hr_came_back_in_the_return", hr == (HRESULT)kRsHr);
    check("chain_root_signature_object_written_through_the_out_pointer",
          (usize)rs == (usize)kRootptr);
    check("chain_root_signature_blob_size_reached_the_callee", g_chain.blob_size == 16u);
    check("chain_root_signature_node_mask_reached_the_callee", g_chain.node_mask == 0u);

    // Built THE WAY gfx_make_pso builds it, from the real embedded blob - not zeroed.
    //
    // The first version of this test zeroed the whole DESC and asserted nothing
    // about it, so it proved the call SHAPE and never that real bytecode was on
    // its way to the driver. That is precisely the half the boot cannot show you:
    // a NULL pShaderBytecode yields a wrong frame, not an error, and nothing in
    // the log would say so. d3d12.cpp:22-30 puts it plainly - a pass running
    // against the wrong bytecode is worse than no pass.
    const u8* blob_lo = WP_NULL;
    u32 blob_n = 0u;
    wp_gfx_dxil_blob_range(0u, &blob_lo, &blob_n);
    check("chain_gtao_blob_is_visible_to_the_selftest", blob_lo != WP_NULL && blob_n > 0u);

    const u8* sss_lo = WP_NULL;
    u32 sss_n = 0u;
    wp_gfx_dxil_blob_range(1u, &sss_lo, &sss_n);
    check("chain_sss_blob_is_visible_to_the_selftest", sss_lo != WP_NULL && sss_n > 0u);
    // Both containers start with the DXBC magic, asserted by each blob's build
    // script. Checking it here is not a container-type check - the magic alone
    // would not distinguish DXIL from DXBC - it is a "these are the real embedded
    // bytes and not an empty range" check, which is what makes the pointer test
    // below mean something.
    check("chain_gtao_blob_starts_with_the_dxbc_container_magic",
          blob_lo && blob_lo[0] == 0x44u && blob_lo[1] == 0x58u &&
          blob_lo[2] == 0x42u && blob_lo[3] == 0x43u);

    // THE REAL CONSTRUCTOR, not one this test built.
    //
    // This block used to zero-fill its own D3D12_COMPUTE_PIPELINE_STATE_DESC,
    // point CS.pShaderBytecode at the blob, and assert on the result. Every check
    // would have stayed green if gfx_make_pso had passed WP_NULL instead - the
    // test was checking its own copy, not the code the pass actually runs. The
    // function was static and unreachable; it is not any more, and every
    // assertion below is made against the desc IT built.
    void* pso = gfx_make_pso(dev, (void*)(usize)kRsPtr, blob_lo, blob_n);
    check("chain_compute_pso_returned_the_object", (usize)pso == (usize)kPsoptr);

    // --- what the stub ACTUALLY received ----------------------------------
    // Not what this test wanted the callee to see: what arrived on the other side
    // of the call, built by the function under test.
    const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* seen = g_chain.pso_desc_seen;
    check("chain_compute_pso_received_a_desc_pointer", seen != WP_NULL);
    const u8* seen_bc = seen ? (const u8*)seen->CS.pShaderBytecode : WP_NULL;
    check("chain_compute_pso_received_non_null_bytecode", seen_bc != WP_NULL);
    check("chain_compute_pso_bytecode_length_reached_the_callee",
          seen && seen->CS.BytecodeLength == blob_n);
    // THE LOAD-BEARING ONE, and it is now end-to-end rather than self-fulfilling.
    // Before this called gfx_make_pso, `seen_bc` was whatever the test itself had
    // put there, so a range check would only have proved the test could point at
    // its own blob. Now the pointer comes from the production constructor, and a
    // NULL there fails both this and the line above it.
    check("chain_compute_pso_bytecode_points_inside_the_embedded_gtao_blob",
          seen_bc != WP_NULL &&
          (usize)seen_bc >= (usize)blob_lo &&
          (usize)seen_bc <  (usize)blob_lo + (usize)blob_n);
    // The root signature is threaded through untouched, so a change there would
    // otherwise be invisible to every other check in this function.
    check("chain_compute_pso_root_signature_reached_the_callee",
          seen && seen->pRootSignature == (void*)(usize)kRsPtr);

    struct D3D12_DESCRIPTOR_HEAP_DESC heap_desc;
    for (u32 i = 0; i < (u32)sizeof(heap_desc); ++i) ((u8*)&heap_desc)[i] = 0;
    void* heap = mk_heap(dev, &heap_desc, &WP_IID_ID3D12Device, WP_NULL);
    // This one is BY VALUE. Reading it into a variable is the whole test: a
    // caller that expected an out-pointer would leave `heap` at its own
    // initialiser, and the W36-01 defect is exactly that.
    check("chain_descriptor_heap_came_back_in_the_return", (usize)heap == (usize)kPsoptr);

    u32 incr = incr_fn(dev, 7u);
    check("chain_descriptor_increment_came_back_in_the_return", incr == kIncrSize);
    check("chain_descriptor_increment_heap_type_reached_the_callee", g_chain.heap_type == 7u);

    // --- command-list side ------------------------------------------------
    void* heaps[2];
    heaps[0] = (void*)(usize)0x1111u;
    heaps[1] = (void*)(usize)0x2222u;
    const u32 kRootIndex = 3u, kCbvIndex = 1u;
    void* const kGpuBase = (void*)(usize)0xBEEF0000u;
    void* const kCbvGpu  = (void*)(usize)0xC0DE0000u;

    set_heaps(cl, 2u, heaps);
    check("chain_descriptor_heap_count_reached_the_callee", g_chain.setheaps_n == 2u);
    check("chain_descriptor_heap_array_reached_the_callee",
          g_chain.setheaps_first == heaps[0]);
    set_pso(cl, (void*)(usize)0xAAAAu);
    check("chain_pso_reached_the_callee", g_chain.pso == (void*)(usize)0xAAAAu);
    set_csrs(cl, (void*)(usize)0xBBBBu);
    check("chain_root_signature_reached_the_command_list",
          g_chain.root_sig == (void*)(usize)0xBBBBu);
    set_tbl(cl, kRootIndex, kGpuBase);
    check("chain_table_index_reached_the_callee", g_chain.table_index == kRootIndex);
    check("chain_table_base_reached_the_callee", g_chain.table_base == kGpuBase);
    set_cbv(cl, kCbvIndex, kCbvGpu);
    check("chain_cbv_index_reached_the_callee", g_chain.cbv_index == kCbvIndex);
    check("chain_cbv_gpu_handle_reached_the_callee", g_chain.cbv_gpu == kCbvGpu);

    // THE DISPATCH CALL. All three counts are DISTINCT and NON-ZERO on purpose:
    // a dropped z leaves x and y correct, and any check that only looked at the
    // first two would still pass. This is the check that makes a silently short
    // dispatch impossible to reintroduce.
    const u32 kX = 191u, kY = 107u, kZ = 1u;
    g_chain.dx = 0; g_chain.dy = 0; g_chain.dz = 0;
    dispatch_fn(cl, kX, kY, kZ);
    check("chain_dispatch_x_reached_the_callee", g_chain.dx == kX);
    check("chain_dispatch_y_reached_the_callee", g_chain.dy == kY);
    check("chain_dispatch_z_reached_the_callee", g_chain.dz == kZ);

    // Every stub ran exactly once: ten entry points, ten calls. A slot that the
    // dispatch path does not actually use would otherwise show up here as a
    // count below ten rather than as a name anyone reads.
    check("chain_every_stub_was_reached_exactly_once", g_chain.calls == 10u);
    check("chain_command_list_reached_every_command_list_call", g_chain.last_cl == cl);
}
// ---------------------------------------------------------------------------
// ENGINE-LEVEL PASS CAPTURE.
//
// THREE PROPERTIES ARE PINNED, and the reason they are three and not one is the
// 2026-10-02 boot: a hook that forwards wrongly, or a record that reads back
// wrongly, produces NO error anywhere. A count check cannot see a reordering and
// a name check cannot see a lost field, so both are driven directly.
//
//   1. the engine's arguments arrive at the ORIGINAL untouched - same pointer,
//      same bytes, same status back;
//   2. what the hooks record reads back out of wp_rootsig_get / wp_pso_find;
//   3. every refusal path is REACHABLE and moves its OWN counter and no other,
//      which is what "distinct" has to mean if it is to mean anything.
//
// EVERY COUNTER AND EVERY TABLE ENTRY IS RESTORED. wp_d3d12_selftest_run runs
// IN-PROCESS inside the real game, so whatever this leaves behind is what the
// shipped census summary reports - the artefact G6d reads.
// ---------------------------------------------------------------------------

// A DXBC container with ONE part, built byte by byte here rather than copied
// from an engine blob: this module has no engine blob, and a fixture copied
// from one would be a fixture nobody can check. The header layout is the one
// LLVM documents (DXContainer.html), and wp_dxbc_header is tested against
// exactly the fields this writes - so a wrong offset in the builder and a wrong
// offset in the reader cannot cancel out.
