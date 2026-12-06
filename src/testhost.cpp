// WPatch - selftest host.
//
// A console binary that links the same objects as the plugin (minus DllMain) and
// runs the selftest suite. It exists so the pure logic can be exercised on every
// build without launching the game, which is the only way a regression in the
// INI parser or the fast-forward decision gets caught before a live boot.
#include "wpatch.h"
#include "d3d12/d3d12.h"

int main(void) {
    // Before anything that uses WP_BARRIER, including the selftest's own probe.
    wp_seh_init();

    // A distinct file name on purpose. The plugin writes WPatch.log next to the
    // game executable, and a host log sharing that name is a log that could be
    // archived as boot evidence by mistake. Nothing in the tooling would accept
    // it - it has no boot banner and no `self: build id=` line - but the name
    // should not invite the error in the first place.
    if (!wp_log_open("WPatch.testhost.log")) return 99;
    // No build stamp from the clock: see the note in main.cpp. The selftest host
    // links with /Brepro too, so this value is stable for a given source tree.
    u32 ts = 0, sum = 0, img = 0;
    wp_logf("testhost: WPatch selftest host");
    // This is the HOST's own image, not the plugin. wp_self_identity() resolves
    // the module it is called from, and in this binary that is testhost.exe.
    // The plugin reports its own id separately, as `self: build id=...`, once it
    // loads in the game - and that `self:` line is the only thing that ties a
    // boot log to an artifact. So this line deliberately says "identity" and not
    // "build id": two lines carrying the same token is exactly what a loose grep,
    // or a tired reader, would collapse into one wrong conclusion.
    if (wp_self_identity(&ts, &sum, &img)) {
        wp_logf("testhost: host image identity ts=0x%x checksum=0x%x image_size=0x%x",
                ts, sum, img);
    }
    wp_logf("testhost: exception handler resolved: %s",
            wp_seh_ready() ? "yes" : "NO - the barrier would not catch anything");

    i32 ran = 0;
    // The census concurrency stress is opted IN here, and only here. It
    // publishes synthetic entries into the live census table, which is safe in
    // this process precisely because no real device is being observed: there is
    // no render target this host could fail to describe. The in-game host
    // deliberately leaves the flag unset - see the comment in main.cpp.
    wp_gfx_census_allow_stress(1);
    i32 failed = wp_selftest_run(&ran);
    wp_logf("testhost: %d check(s) ran, %d failed", ran, failed);
    wp_logf("testhost: deliberate probe faults: %u (excluded from the fault count)",
            wp_fault_probe_count());

    // The census totals line, emitted here so every build produces it.
    // wp_gfx_census_dump() is what acceptance gate G6d reads - it is the
    // summary of the whole census, and the "OMSetRenderTargets=SUSPENDED"
    // wording in it is the evidence that the bind-time hook is deliberately
    // not installed. It used to be called only from DLL_PROCESS_DETACH in
    // src/main.cpp, and testhost.exe links the plugin objects MINUS main.cpp
    // and has its own main: that branch had therefore never executed in any
    // build, in any boot, on any machine. A reporting path that only runs at
    // process shutdown cannot be checked by a build, and an unchecked report
    // is a report whose wording can rot unnoticed. Calling it here, before
    // wp_log_close(), means the line is exercised on every single build.
    wp_gfx_census_dump();

    wp_log_close();

    // ExitProcess. This binary is linked /ENTRY:main and imports KERNEL32.dll
    // alone, so calling ExitProcess is the defined way to terminate a
    // freestanding entry point. It does not return, so there is no fallthrough
    // path and no compiler warning about a missing return.
    //
    // WHAT THIS IS NOT. An earlier version of this comment blamed `return` for the
    // STATUS_ACCESS_VIOLATION this host kept dying with, and claimed the return
    // landed in the loader's undefined return address. BOTH CLAIMS ARE REFUTED.
    // Adding ExitProcess changed nothing on its own - the fault was already in
    // flight by then. Bisecting the exit code with temporary ExitProcess probes
    // put the fault inside wp_gfx_census_dump: a wp_logf call carrying eight
    // format specifiers and seven arguments, whose unfilled trailing %s was read
    // as a pointer. See ledger W36-02. What survives from the old comment is only
    // the part that was always true and is still load-bearing: build.sh accounts
    // on the log, so a crash here cannot falsify a result - it can only hide one,
    // by truncating whatever came after it.
    //
    // The exit code is real: 0 on a clean run, the failure count otherwise. It
    // used to be echoed and discarded, which is exactly why W36-02 survived: the
    // suite looked green in the log and the process still came back dead.
    ExitProcess((DWORD)failed);
}
