// WPatch - the hooks.
//
// WHAT IS HOOKED AND WHY
//
// All Bink usage in WWE2K23_x64.exe sits in one contiguous band of code at
// 0x1c90300..0x1c91500, and every Bink call there is `call qword ptr [rip+disp]`
// landing on a bink2w64.dll IAT slot. That makes IAT hooking exact rather than
// approximate: the game has no other path to these functions.
//
// The frame pump is at 0x1c91255. Reduced to its essentials it reads:
//
//     rbx = movies[i]
//     if (rbx->state != 1) continue
//     if (BinkWait(rbx->bink) == 1) continue      ; not ready -> do nothing
//     if (!BinkDoFrameAsyncWait(...)) continue
//     if (BinkShouldSkip(rbx->bink)) {            ; decoder is behind
//   A:    BinkNextFrame(rbx->bink)
//         BinkDoFrameAsyncMulti(...)
//         BinkDoFrameAsyncWait(..., -1)
//         if (BinkShouldSkip(rbx->bink)) goto A   ; the game's own catch-up loop
//     } else {
//   B:    BinkNextFrame(rbx->bink)
//     }
//
// So `BinkWait` returning 0 means "the frame is ready, decode it now", and
// `BinkShouldSkip` returning non-zero keeps the catch-up loop turning. Those two
// are the levers. Returning a constant from BinkShouldSkip alone would spin loop
// A forever, so every forced return here is bounded by the movie's own end, a
// budget on forced advances, a per-pump-tick quota, and a wall-clock cap.
//
// THE END OF THE MOVIE IS THE LIBRARY'S OWN TEST, NOT A BUDGET
// BinkShouldSkip in bink2w64.dll returns 0 by itself once `[bink+0xc] + 2 >= [bink+8]`
// (0x38d3-0x38dc), i.e. within two frames of the film's end, and the catch-up loop
// leaves on that zero. An earlier revision of this file overrode that zero with a
// forced 1 until the frame budget was spent, so the loop kept decoding a film that had
// already finished - 3600 forced advances on a movie whose own end was long past, with
// every one of them re-decoding the last frame. Two separate defects came out of that:
// the wasted decodes, and the 2026-09-12 05:15 boot's frozen picture, because the whole
// budget ran inside ONE pump call and nothing is presented until the pump returns.
// Forcing now stops where the library says the film stops, and the budget is only a
// backstop. See WP_SKIP_END_MARGIN and WP_SKIP_PER_TICK.
//
// THE OPEN IS ALWAYS THE REAL ONE (wave-18, 2026-09-15)
// B6 (2026-09-14) failed matched opens on purpose and returned NULL, on the
// strength of the audit's "failing the open is provably safe": vt[0x10] at
// 0x1c909a0 null-tests its rdx argument before the prologue and bare-rets at
// 0x141c90a7e, so the IMMEDIATE open-failure path is indeed null-safe. That
// proof covered only the immediate path. The 2026-09-15 09:35 boot crashed
// 22.6s after the deliberate NULL: the game's open-fail sequence latches
// obj+0x58 = -1 and stores handle = NULL without completing the state machine
// (executor early-exits on the NULL handle), and the movie manager's update
// dispatcher (0x141c8b460, vtable slot @0x143178af8 - an 11-handler table,
// no direct callers anywhere) later hands the object to its substate-3 reset
// handler (0x141c8b050), which zeroes the state triad and dereferences the
// NULL handle slot unguarded (0x1c8b0e6/ea, READ at 0x4; WER dump
// WWE2K23_x64.exe.34640.dmp; runtime==disk at the fault region). B6 is
// removed: the fast-forward is the budget-force path below, which opens every
// movie for real and drives the game's own catch-up loop - and matches the
// documented INI contract ("played as fast as the game can decode them").
#include "wpatch.h"

// This file is the only place in the project that uses MSVC SEH, which is the
// only mechanism that can contain a fault inside a hook body and hand control
// back to the game. clang supports it on the msvc target but flags it as an
// extension; that is precisely the intent, so the warning is silenced here and
// nowhere else. The warning was never the safety net anyway - the real one is
// selftest's seh_barrier_catches_fault, which trips an actual fault and fails
// the build if control does not come back.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

// IAT slot RVAs established by static analysis of the pinned executable. These
// are ASSERTIONS, not addressing: the slot is always located by walking the host
// import table and looking the name up, and the resolved address must equal the
// value below or the hook is refused. tools/verify_sites.py re-derives every one
// of them from the shipped exe so the two cannot drift apart.
#define RVA_BINK_OPEN        0x297e298u
#define RVA_BINK_WAIT        0x297e278u
#define RVA_BINK_NEXTFRAME   0x297e280u
#define RVA_BINK_SHOULD_SKIP 0x297e250u
#define RVA_BINK_CLOSE       0x297e270u

// RVA_LOADIMAGE_A 0x297d948u is GONE (wave-22, 2026-09-27) along with the
// whole splash-suppression hook that asserted it. It was USER32.dll's
// LoadImageA IAT slot in the game's import table, and the hook it armed
// existed for one purpose: return NULL for a load of "splash.bmp" so the
// boot splash never appeared. Removed because the thing it suppressed is
// not there to suppress - splash.bmp is not shipped in the game directory,
// so the retail build already fails that load and LoadImageA already
// returns NULL. The hook reproduced shipped behaviour exactly, at the cost
// of an IAT detour and a filesystem probe that could only ever fail.
// Nothing in the Bink band below used this slot, and no other slot did.

typedef void* (__stdcall* fn_BinkOpen)(const char* name, u32 flags);
typedef i32   (__stdcall* fn_BinkWait)(void* bink);
typedef void  (__stdcall* fn_BinkNextFrame)(void* bink);
typedef i32   (__stdcall* fn_BinkShouldSkip)(void* bink);
typedef void  (__stdcall* fn_BinkClose)(void* bink);
static fn_BinkOpen         g_real_BinkOpen       = WP_NULL;
static fn_BinkWait         g_real_BinkWait       = WP_NULL;
static fn_BinkNextFrame    g_real_BinkNextFrame  = WP_NULL;
static fn_BinkShouldSkip   g_real_BinkShouldSkip = WP_NULL;
static fn_BinkClose        g_real_BinkClose      = WP_NULL;

// g_real_LoadImageA is GONE (wave-22, 2026-09-27) with the splash hook. It
// held the real USER32!LoadImageA so hook_LoadImageA could forward every
// call it did not suppress; with the suppression removed there was no
// call left to forward.

static WpMovieCfg   g_movie_cfg;
static u32          g_boot_ms = 0;
static WpMovieSlot  g_slots[WP_MAX_MOVIES];
static i32          g_installed = 0;

// g_skip_splash is GONE (wave-22, 2026-09-27). It mirrored the INI key
// SkipSplashScreen into the hook layer, and the only thing it ever gated
// was the splash suppression below. Its compiled default was 0 and the
// shipped file set it to 1, so every boot installed the hook - to suppress
// a file the game does not ship.
// The B5 state probe walks the game's manager array on every movie close, which is
// work the log does not need when Diagnostics=0. This mirrors the config's
// Diagnostics key (set in wp_movies_configure) so the walk can be skipped entirely
// instead of merely muted by wp_diagf's own gate.
static i32          g_diag_on = 0;
// Session totals. The slot table is reused, so it describes only what is open
// now; these describe the whole run. See the note on WpMovieTotals in wpatch.h.
static WpMovieTotals g_totals;
static u32          g_unmatched_opens = 0;

// ------------------------------------------------------------------ slot table
void wp_movie_reset(void) {
    // The WHOLE struct, not a hand-picked list of fields. The list this replaced
    // missed `frame_live` - the same class of omission wp_movie_begin had, twice
    // over - and a field no line names is a field that survives into whatever the
    // slot holds next. See the note on the reset in wp_movie_begin.
    for (u32 i = 0; i < WP_MAX_MOVIES; ++i) g_slots[i] = WpMovieSlot{};
    g_totals.opens = g_totals.matched = g_totals.advances = g_totals.forced = 0;
    g_unmatched_opens = 0;
}

void wp_movies_session_totals(WpMovieTotals* out) {
    if (out) *out = g_totals;
}

void wp_movie_note_advance(WpMovieSlot* s) {
    ++g_totals.advances;
    if (s) s->advances++;
}

void wp_movie_note_forced(WpMovieSlot* s) {
    ++g_totals.forced;
    if (s) s->forced++;
}

WpMovieSlot* wp_movie_slot_for(void* handle, i32 create) {
    if (!handle) return WP_NULL;
    for (u32 i = 0; i < WP_MAX_MOVIES; ++i) {
        if (g_slots[i].handle == handle && !g_slots[i].closed) return &g_slots[i];
    }
    if (!create) return WP_NULL;
    for (u32 i = 0; i < WP_MAX_MOVIES; ++i) {
        if (!g_slots[i].handle || g_slots[i].closed) return &g_slots[i];
    }
    // Table full: fail open. Not fast-forwarding is always safe; guessing a slot
    // is not.
    return WP_NULL;
}

// ------------------------------------------------------------------ decisions
u32 wp_movie_budget(i32 in_window, i32 window_seconds) {
    (void)window_seconds;
    // THE BUDGET IS A CEILING, NOT A TARGET - and the film's own end is what
    // normally stops the fast-forward.
    //
    // The pump this fast-forward drives (game rva 0x1c912d1 for the entry test and
    // 0x1c91380 for the loop-back) leaves its catch-up loop ONLY when BinkShouldSkip
    // returns 0, and hook_BinkShouldSkip below returns 1 for as long as
    // wp_movie_should_force() is true. That predicate is not just `forced < budget`:
    // it also returns false on wp_movie_at_end(), the library's own end test. So a
    // matched film runs until min(its own end, the budget), and for every film
    // observed the first of those two is the one that arrives. An earlier version
    // of this comment said a matched movie "always reaches forced == budget and the
    // loop cannot end any earlier, however short the movie is" - that was true
    // before the end test existed and is now exactly backwards, since the shorter
    // the film the sooner its own end stops it and the less the budget can bind.
    //
    // The budget is still the number of frames the plugin will decode on the game's
    // own thread, and at the measured 0.95-1.65 ms per forced advance it is still
    // the wall-clock cost of the feature. The 2026-09-12 04:15 boot priced that:
    // 20000 advances cost the first startup movie 19078 ms, against 5953 ms for the
    // 3600 it replaced, and pushed the second movie from t=18593 ms to t=31078 ms.
    // That measurement is why the number is back at 3600. The raise to 20000 had
    // been justified by "the first startup movie needed 3601 advances", read off a
    // close line saying advances=3601 against budget=3600 - but advances is
    // forced + 1, the extra one contributed by the loop's own exit path, in both
    // boots. The number was our own bound read back to us, so the premise for 20000
    // never existed and its cost was 13 seconds of startup.
    //
    // So what the budget decides is the case worth deciding: a film LONGER than the
    // budget. Getting past a long film quickly is the whole point of the feature,
    // and a film long enough to spend 3600 advances is one whose full decode is
    // worth declining. Cutting a film SHORT of its end is the opposite and is the
    // 2026-09-27 defect - the fight films were matched, cut, and never released,
    // and a movie slot the game still believes is playing is a black screen on
    // entering a match. An earlier version of this comment called that "the intended
    // outcome"; it is the failure mode, and the end test exists to prevent it.
    //
    // Out-of-window is 6000: those are films past the startup window, where the same
    // cost applies and the user has waited long enough to notice it.
    //
    // WHAT THE IN-WINDOW BUDGET ACTUALLY DOES - measured, so this answers "does a
    // smaller in-window budget break the skip?" without needing a new boot. The
    // longest film measured - the 3373-frame MENU BACKGROUND, see the note at
    // WP_MOVIE_MIN_SKIP_FRAMES for which film is which - opens inside the startup
    // window, so it takes the 3600 branch. 3373 < 3600, so that film's OWN end is
    // reached before the budget is spent: the budget never truncates it, and
    // 3600 - 3373 = 227 frames of headroom is how much. That is what makes the
    // feature work under the deployed IntroWindowSeconds=90 - the window selects
    // the branch, and on the longest film the branch is there for, the branch is
    // larger than the film.
    //
    // The films that are NOT matched take the same 3600 branch when they open
    // early - the billboards at 300, the loading screen at 228, the entrance
    // cutscenes at 103-272, and the 451-frame clip that is the longest of them -
    // and for them the budget is irrelevant rather than sufficient:
    // wp_movie_should_force returns WP_FALSE on `!s->matched` before
    // `s->forced >= s->budget` is ever reached, so the number is never consulted.
    return in_window ? 3600u : 6000u;
}

// The threshold, and the measurement behind it.
//
// WHICH FILM IS WHICH, because this file - and the shipped INI, and the selftest
// check names - had these two the wrong way round for a whole wave, and the
// inversion is what let the threshold look safe when it was not:
//
//   3373 frames   KB2j....-.  - the MENU BACKGROUND. Opens twice in one boot
//                              (t=28109ms, and again at t=105421ms) and runs for
//                              61 seconds.
//    832 frames   WWE_Signature_open.bk2 - the INTRO. Opens once, at t=10375ms,
//                              right after boot.
//    451 frames   KB2j.UZ - the longest clip that must keep playing.
//    300 frames   Movies/titantron/ent_*.bk2, the arena billboards
//    228 frames   Load_Screen_Log..., the loading screen
//    103-272      nine entrance cutscenes
//
// So the two lengths the threshold has to separate are the 832-frame INTRO, which
// must be skipped, and the 451-frame clip, which must not. The admissible band is
// (451, 832].
//
// THE MEASUREMENT. Taken from the `end=` field on every `movie: close` line across
// all 24 archived boots under analysis/boots/ - close lines, because they carry the
// name and the length together, and an open line alone does not say how long the film
// turned out to be. The distinct lengths observed are:
//
//   41 47 48 103 106 151 154 161 162 181 220 228 234 240 241 243 247 249 250
//   253 255 266 269 270 272 296 299 300 451 832 3373
//
// That distribution is what fixes the answer, and the reason is worth stating: 451
// and 832 are the ONLY two values anywhere between 300 and 3373. Every other film
// in the game is 300 frames or shorter, or is one of those two. So any threshold in
// (451, 832) separates "skip the intro" from "play the user's own videos" with
// room on both sides, and a threshold outside that band cannot.
//
// 600 sits in the middle: 149 frames of margin below - the longest clip that must
// keep playing is 451 - and 232 above, since the shortest film that must be skipped
// is 832. Those margins are not decoration. They are the cost of a future film
// landing in the gap, and they are why the previous value was wrong rather than
// merely different: 2000 sits ABOVE 832, so it did not skip the intro at all. The
// 2026-09-27 16:56 boot played WWE_Signature_open.bk2 in real time - 525 frames in
// 17562ms, 29.9 fps - while the plugin was busy fast-forwarding the menu
// background. 2000 was in an empty gap, but on the wrong side of the wrong film.
//
// THE LIMIT, STATED: the rule is "long film" rather than "the film named X", and
// 24 boots is a sample rather than a proof. If WWE ships a cutscene longer than 600
// frames it will be skipped; if it ships one between 452 and 831 frames, nothing
// will be. There is no evidence of either, and the alternative - a three-second
// timing margin that silently skipped the user's own cutscenes - has already been
// observed failing. Both band edges are pinned in the selftest as FILMS (451 must
// not match, 832 must), so a future edit to this constant cannot quietly move one
// of them. If a long cutscene does appear, this constant is the one line to change.
#define WP_MOVIE_MIN_SKIP_FRAMES 600u

BOOL wp_movie_matches(const WpMovieCfg* cfg, const char* name, u32 frame_end) {
    if (!cfg) return WP_FALSE;
    if (!cfg->skip_intro_movies) return WP_FALSE;
    // An explicit name list is exhaustive: naming a film is saying "this one and
    // no other", so when a list is present it decides alone.
    if (cfg->name_list && cfg->name_list[0]) {
        if (!name || !name[0]) return WP_FALSE;
        return wp_name_list_matches(cfg->name_list, name) ? WP_TRUE : WP_FALSE;
    }
    // No list: length decides. The window is gone from this path on purpose - it
    // matched every film the game played in its first N seconds, which is how the
    // entrance cutscenes were skipped and never closed. See the header note.
    if (frame_end >= WP_MOVIE_MIN_SKIP_FRAMES) return WP_TRUE;
    return WP_FALSE;
}

BOOL wp_movie_should_force(const WpMovieSlot* s, u32 now_ms) {
    if (!s) return WP_FALSE;
    if (!s->handle || s->closed) return WP_FALSE;
    if (!s->matched) return WP_FALSE;
    if (s->forced >= s->budget) return WP_FALSE;                 // budget spent
    if (s->frame_stall >= WP_SKIP_STALL_LIMIT) return WP_FALSE;  // counter stopped moving
    if (wp_movie_at_end(s)) return WP_FALSE;                     // the library's own end test
    if (s->skip_tick >= WP_SKIP_PER_TICK) return WP_FALSE;       // this tick's quota is spent
    if ((i32)(now_ms - s->opened_ms) >= (i32)WP_FORCE_MAX_MS) return WP_FALSE;  // wall cap
    return WP_TRUE;
}

BOOL wp_movie_at_end(const WpMovieSlot* s) {
    if (!s || !s->frame_seen) return WP_FALSE;
    // frame_end == 0 is treated as "not known" rather than as "the movie is over", because
    // a zero here means the field was not what this plugin thinks it is. Falling back to the
    // budget keeps the fast-forward working in that case and leaves the mistake visible in
    // the log as `end=0` on every line, instead of turning it into a feature that silently
    // does nothing.
    if (s->frame_end <= WP_SKIP_END_MARGIN) return WP_FALSE;
    return (s->frame_num + WP_SKIP_END_MARGIN) >= s->frame_end;
}

// THE TOTAL-SKIP LATCH IS GONE, AND NOTHING REPLACED IT.
//
// This is where `wp_movie_should_declare_finished` lived: a predicate asking "is
// this matched movie at its own end?", and a hook answering the game's BinkWait
// with a forced 1 when it said yes - so the PLUGIN decided the film was over,
// and the pump's `if (BinkWait(bink) == 1) continue` dropped the movie from the
// pump entirely on every tick after that.
//
// WHY GONE RATHER THAN NARROWED. The wave-19 form was already the narrowest one
// that could exist: `matched && !closed && frame_num > 0 && wp_movie_at_end`. The
// only thing it could do is fire AT the end, and firing at the end is the defect.
// The 09-12 07:50 reference and the 2026-09-27 18:35 boot agree on every number
// describing the film - 817 forced advances, frame 831 of 832 - and differ only
// in WHO ended it: the reference let the game's own BinkWait report the end and
// closed `at-last-frame`, the 18:35 build had the plugin announce it first and
// closed `total-skipped`. Nothing composited changed, so the last decoded frame
// stayed up for the rest of the session - the frozen intro, the frozen menu
// background. And it is a hold the game itself would not have produced: at 831 of
// 832 the library's next signal IS the end, so the plugin only ever pre-empted
// it, by one or two frames.
//
// WHAT IT WAS FOR, and why nothing needs it now. It exists to make SKIPPING work,
// when skipping meant abandoning a movie (B6, the NULL-return open, wave 14). B6
// is removed: the plugin no longer abandons films, it FAST-FORWARDS them through
// the game's own catch-up loop, and forcing alone is what makes a film fast. The
// 18:35 boot's numbers are the proof the latch contributed nothing - 817 forced
// advances in 8000 ms against 22140 ms unforced in the reference, 2.8x faster,
// with the latch in the path. Forcing stops where the library stops
// (wp_movie_should_force declines on wp_movie_at_end, and the catch-up loop leaves
// on the real 0 there) and the game closes the film. There is no residual work
// for a terminal signal to do, so there is nothing to narrow it to.
//
// The 2026-09-26 black screen - films matched by the startup WINDOW, total-skipped,
// never released - was about WHAT gets matched, not about this latch. That is the
// length threshold's job (600, band (451, 832]) and wp_movie_matches no longer
// reads the window at all. Nothing here was an abort-a-film mechanism; it was a
// stop-early mechanism, and the film it stopped was always one the game was about
// to end by itself.

BOOL wp_movie_should_release(const WpMovieSlot* s, u32 now_ms) {
    if (!s) return WP_FALSE;
    if (!s->handle || s->closed) return WP_FALSE;
    if (!s->matched) return WP_FALSE;
    // When the budget or the wall cap is what ended the fast-forward, the real return value is
    // the correct one and the loop's own exit is the right exit.
    if (s->forced >= s->budget) return WP_FALSE;
    if ((i32)(now_ms - s->opened_ms) >= (i32)WP_FORCE_MAX_MS) return WP_FALSE;
    // The movie being at its own end is NOT one of these, and that is the correction this
    // release makes. There the library's real value is already 0, so forcing anything - even a
    // 0 - would be the hook talking over a signal that is already correct. The old hook forced
    // a 1 there, which kept the catch-up loop turning past the end of the film until the frame
    // budget was spent; that is where the wasted decodes and the 12-second rush came from.
    // Only the two bounds that the loop would otherwise wait out are released.
    return (s->skip_tick >= WP_SKIP_PER_TICK) || (s->frame_stall >= WP_SKIP_STALL_LIMIT);
}

void wp_movie_note_tick(WpMovieSlot* s) {
    if (s) s->skip_tick = 0;
}

void wp_movie_note_frame(WpMovieSlot* s, u32 frame_num) {
    if (!s) return;
    if (s->frame_seen && frame_num == s->frame_num) {
        // Same number as last time. Only a counter that has been seen to move can be said to
        // have stopped, so `frame_live` gates the whole rule: see the note on the field.
        if (s->frame_live && s->frame_stall < 0xFFFFFFFFu) s->frame_stall++;
    } else {
        s->frame_stall = 0;
        if (s->frame_seen) s->frame_live = 1;
    }
    s->frame_num = frame_num;
    s->frame_seen = 1;
}

// ---------------------------------------------------------------- burst timing
// See the note on the burst fields in wpatch.h for what these are for and why they change
// no decision. The short version: the aggregate counters cannot tell time spent decoding
// from time spent waiting for the game to come back, and those two imply different fixes.
void wp_movie_note_poll(WpMovieSlot* s) {
    if (s && s->waits_since_burst < 0xFFFFFFFFu) s->waits_since_burst++;
}

BOOL wp_movie_burst_note(WpMovieSlot* s, u32 now_ms, i32 forced, WpBurst* out) {
    if (!s) return WP_FALSE;
    if (forced) {
        if (!s->burst_open) {
            // The first forced advance of a run. `burst_polls` is taken here rather than
            // read at the end, because the count that matters is how many times the game
            // came back DURING THE GAP - and from here on the counter describes the run.
            s->burst_open = 1;
            s->burst_start_ms = now_ms;
            s->burst_frames = 0;
            s->burst_polls = s->waits_since_burst;
            s->waits_since_burst = 0;
        }
        s->burst_frames++;
        return WP_FALSE;
    }

    if (!s->burst_open) return WP_FALSE;

    // The run ended: the hook declined to force, so the catch-up loop left.
    //
    // `since` is measured from the previous run's END, not from its start, so `dur + since`
    // accounts for the whole movie without overlap. For the first run there is no previous
    // end and the reference is the movie's open, which makes the first `since` the delay
    // between BinkOpen and the first advance the plugin forced.
    //
    // An open run is never flushed from the diagnostics dump: that dump runs on the monitor
    // thread while the game's render thread may be mid-run, so writing these fields from
    // there would corrupt the bookkeeping it was trying to report. A session killed inside a
    // run therefore loses that one run's line, and it is the only line that can be lost.
    u32 ref = s->burst_last_end ? s->burst_last_end : s->opened_ms;
    s->burst_index++;
    if (out) {
        out->index = s->burst_index;
        out->frames = s->burst_frames;
        out->dur_ms = now_ms - s->burst_start_ms;
        out->since_ms = s->burst_start_ms - ref;
        out->polls = s->burst_polls;
        out->end_ms = now_ms;
        // The cap is announced on the first run it suppresses and never again, so a
        // truncated log says so in one line instead of staying silent about it.
        out->log = (s->burst_logged < WP_BURST_LOG_MAX) ? 1 : 0;
        out->first_suppressed = (!out->log && s->burst_logged == WP_BURST_LOG_MAX) ? 1 : 0;
    }
    s->burst_logged++;
    s->burst_last_end = now_ms;
    s->burst_open = 0;
    return WP_TRUE;
}

WpMovieSlot* wp_movie_begin(void* handle, const char* name, u32 now_ms, u32 frame_end) {
    // Counted here, before the slot lookup, so an open that cannot be tracked
    // (table full) still appears in the session totals. An open that happened and
    // was not counted is how a log comes to under-report a session.
    ++g_totals.opens;
    WpMovieSlot* s = wp_movie_slot_for(handle, WP_TRUE);
    if (!s) return WP_NULL;
    // THE WHOLE SLOT, BEFORE ANYTHING IS STAGED IN IT.
    //
    // wp_movie_slot_for hands a closed slot to the next open, first-fit by index, so
    // every field this movie does not write is residue from whatever the slot held
    // before - normally the movie that just closed in it. The previous version named
    // 28 of the struct's fields and missed two, both printed on the close line:
    // `force_polls`, and `total_skipped` (since removed - see the tombstone above
    // wp_movie_should_declare_finished; while it existed, a slot inheriting it made
    // four `forced=0` closes in the 16:56 boot claim `total-skipped` for films the
    // plugin never touched).
    //
    // `force_polls` is incremented in the same branch as `forced`, so on a clean slot
    // the two are always equal; its residue is what made the 2026-09-27 16:56 boot
    // print `polls=128` on a movie that forced nothing. 128 is not a cap and never
    // was - nothing bounds that field, and the 00:39 and 04:41 boots reach 192 on the
    // same two-movie slot. It is a running sum across every movie that ever occupied
    // the slot, which is exactly why it has to be a function of THIS movie.
    //
    // The invariant this line buys: every field a close line or a slot line prints is
    // a function of the movie currently in the slot. It is a whole-struct reset rather
    // than two more field names because a hand-picked list is what missed two fields
    // once already, and a field added to WpMovieSlot later would be missed the same
    // way - by not being named.
    //
    // Nothing is staged before this line, and that is what makes the reset safe: the
    // function takes only handle, name, now_ms and frame_end, and writes none of them
    // until here. The session total is counted above the slot lookup on purpose - an
    // open that could not be tracked still happened - and it lives in g_totals, not in
    // the slot, so the reset cannot touch it.
    *s = WpMovieSlot{};
    s->handle = handle;
    // The N of the `movie: open #N` line this slot belongs to, so a burst line can name its
    // open exactly rather than by a movie name that may be opened more than once.
    s->open_no = g_totals.opens;
    // Sanitised here rather than at the log call, because the slot dump and the
    // name-list matcher both read this field, and a memory-backed open would
    // otherwise leave binary in all three. The return value is kept rather than
    // discarded: it is the byte-level half of the memory=/binary= pair, and the
    // only thing in the log that can contradict the flags-based reading of bit 26.
    // The name is a buffer, so the reset above is what terminates it: the previous
    // version relied on wp_strcpy_name to leave a shorter name's tail harmless, which
    // it does, but a name that is not written at all is now impossible rather than
    // merely unlikely.
    s->binary_name = wp_strcpy_name(s->name, WP_NAME_MAX, name) ? 0 : 1;
    s->opened_ms = now_ms;
    // burst_last_end is zero from the reset above, so the first run's `since` is
    // measured from this movie's open rather than from the end of a run belonging to
    // whatever the slot held before - which is the same reason the reset is here and
    // not a list.
    u32 elapsed = now_ms - g_boot_ms;
    s->in_window = ((g_movie_cfg.intro_window_seconds > 0) &&
                    (elapsed < (u32)g_movie_cfg.intro_window_seconds * 1000u)) ? 1 : 0;
    // The movie's end frame, read by the caller while the handle is certainly live. It is what
    // the end test in wp_movie_should_force is measured against, and a bound that is only
    // known after the first forced advance is not a bound - so it is taken at open rather than
    // lazily in the pump. See WP_BINK_END_OFF.
    //
    // Stored BEFORE the match, because the match now reads it. The previous
    // ordering computed `matched` first and stored the count afterwards, which was
    // correct when matching used the name and the window and would have been a
    // read-of-uninitialised-value the moment it did not.
    s->frame_end = frame_end;
    s->matched = wp_movie_matches(&g_movie_cfg, s->name, s->frame_end) ? 1 : 0;
    if (s->matched) ++g_totals.matched;
    s->budget = wp_movie_budget(s->in_window, g_movie_cfg.intro_window_seconds);
    return s;
}

void wp_movie_end(void* handle) {
    WpMovieSlot* s = wp_movie_slot_for(handle, WP_FALSE);
    if (s) { s->closed = 1; s->handle = WP_NULL; }
}

// ------------------------------------------------------------------- the hooks
// Bit 26 of the BinkOpen flags changes what the first argument IS. The game's own
// code at 0x1c90596 decides it:
//
//     0x1c90593  mov edx, [rbx+0x68]     ; the movie object's flags
//     0x1c90596  bt  edx, 0x1a           ; bit 26 set?
//     0x1c9059a  jae 0x141c905a2         ; no  -> normal path
//     0x1c9059c  mov rcx, [rbx+0x60]     ; yes -> rcx is a raw POINTER
//     0x1c905a0  jmp 0x141c905d5         ;      and goes straight to the call
//     0x1c905a2  ...                     ; normal path: rcx = rbx+0x78, a name buffer
//     0x1c905d5  call [bink2w64.dll!BinkOpen]
//
// So with that bit set the movie is loaded from memory and the argument points at
// the file image - a real boot logged `KB2j\xf4\x01\x19\x0a-\x0d`, which is the
// Bink 2 file magic. A memory-backed open therefore arrives with no usable name,
// so a name list CANNOT be the primary selector for the intro - which is why the
// selector is LENGTH (WP_MOVIE_MIN_SKIP_FRAMES) and the startup time window is no
// longer a match input at all. A configured SkipMovieNames is still honoured, and
// when one is present it decides alone and exhaustively: it is the override for a
// user who would rather name films explicitly than skip every long one.
#define WP_BINK_OPEN_MEMORY 0x4000000u

static void* __stdcall hook_BinkOpen(const char* name, u32 flags) {
    void* h = WP_NULL;
    WP_BARRIER_BEGIN
        i32 from_memory = (flags & WP_BINK_OPEN_MEMORY) ? 1 : 0;
        u32 now = GetTickCount();
        // The open is always the real one (see the header note): the
        // fast-forward happens in the pump against the handle this returns,
        // so a matched movie is opened, tracked as matched, and driven
        // forward - never failed on purpose.
        h = g_real_BinkOpen ? g_real_BinkOpen(name, flags) : WP_NULL;
        if (h) {
            // Read the movie's end frame here, where the handle is one the library just
            // returned. The read is passed into wp_movie_begin rather than done inside it so
            // that function stays pure - see the note on its declaration.
            u32 end_frame = *(volatile u32*)((u8*)h + WP_BINK_END_OFF);
            WpMovieSlot* s = wp_movie_begin(h, name, now, end_frame);
            // Counted when the slot could not be created too: the open still
            // happened, and "opens != matched + not matched" is exactly the kind of
            // arithmetic that makes a summary line untrustworthy.
            if (!s || !s->matched) ++g_unmatched_opens;
            // end= is here, not only on the close line, because the close line is
            // exactly what a wedged film never produces. A film that opens, matches
            // and is never closed - the black screen - otherwise leaves no record of
            // the frame count the match was decided on, which is the second time this
            // session a failure's deciding value was absent from the log. With it here
            // the threshold is auditable from the open line alone.
            wp_logf("movie: open #%u name=%S flags=0x%x memory=%d binary=%d handle=%p "
                    "matched=%d window=%d end=%u budget=%u t=%ums",
                    g_totals.opens, s ? s->name : "<slot table full>", flags,
                    from_memory, s ? s->binary_name : -1, h,
                    s ? s->matched : 0, s ? s->in_window : 0,
                    s ? s->frame_end : 0u, s ? s->budget : 0u,
                    now - g_boot_ms);
        } else {
            // Sanitised before logging even on the failure path: this is the one
            // place a raw argument could still reach the log as binary.
            char shown[WP_NAME_MAX];
            i32 binary = wp_strcpy_name(shown, sizeof(shown), name) ? 0 : 1;
            wp_logf("movie: open FAILED name=%S flags=0x%x memory=%d binary=%d t=%ums",
                    shown, flags, from_memory, binary, now - g_boot_ms);
        }
    WP_BARRIER_END
    return h;
}

// Hot path: counted, never logged. BinkWait runs on every pump tick, so a log
// line here would turn a two-second movie into tens of thousands of lines.
static i32 __stdcall hook_BinkWait(void* bink) {
    i32 r = 0;
    WP_BARRIER_BEGIN
        r = g_real_BinkWait ? g_real_BinkWait(bink) : 0;
        WpMovieSlot* s = wp_movie_slot_for(bink, WP_FALSE);
        if (s) {
            s->waits++;
            // The pump reaches BinkWait once per tick per movie (0x1c9129e) and reaches it
            // BEFORE the catch-up loop, so this is the tick boundary the per-tick quota is
            // measured against. See WP_SKIP_PER_TICK.
            wp_movie_note_tick(s);
            // A BinkWait call is by definition outside a burst - the catch-up loop does not
            // call it - so counting it here is what makes `polls` on a burst line the number
            // of times the game came back and the fast-forward did not run.
            wp_movie_note_poll(s);
            // THE ONE FORCED RETURN LEFT IN THIS HOOK IS A ZERO, AND THAT IS THE POINT.
            //
            // BinkWait returns 0 while a frame is ready and non-zero once the movie is
            // finished - the same convention the forced 0 relies on. Two measurements pin
            // it rather than assuming it: forcing 0 produced 57015 advances across the
            // 2026-09-26 boot, so 0 cannot mean finished; and whenever forcing stopped,
            // the real value passed through and the films closed. So this hook may tell
            // the game a frame is ready, and it may never tell the game a film is over.
            //
            // The other half used to be here. A total-skip branch forced a 1 out of
            // BinkWait once the fast-forward declared the movie finished, and because
            // the pump reads `if (BinkWait(bink) == 1) continue` that did not merely end
            // the film - it removed the movie from the pump, permanently, holding its
            // last composited frame for the rest of the session. Both the wave-18 form
            // (`frame_num > 0`, which the fast-forward's own first advance satisfies) and
            // the wave-19 form (`wp_movie_at_end`, one or two frames short of the end)
            // froze a frame; the second one froze it at 831 of 832, having beaten the
            // game to a signal the game was about to give itself. See the tombstone above
            // wp_movie_should_declare_finished for why there is nothing to narrow.
            //
            // What is guaranteed here now, in both directions. A matched movie that is
            // still fast-forwardable gets 0, and the per-tick quota is re-armed above by
            // wp_movie_note_tick so the rush resumes across as many bursts as the film
            // needs. A matched movie that is NOT fast-forwardable - at its own end, past
            // its budget, past the wall cap, stalled, or between this tick's quota and
            // the next - gets the library's OWN value, unmodified, and the game closes
            // the film. The plugin has no path that ends a film on its own account, so
            // the close reason it logs is the library's, `at-last-frame`.
            if (wp_movie_should_force(s, GetTickCount())) {
                // 0 means "the frame is ready". The game then decodes and advances
                // immediately instead of idling until the next presentation time.
                r = 0;
            }
        }
    WP_BARRIER_END
    return r;
}

static void __stdcall hook_BinkNextFrame(void* bink) {
    WP_BARRIER_BEGIN
        WpMovieSlot* s = wp_movie_slot_for(bink, WP_FALSE);
        if (s) wp_movie_note_advance(s);
        if (g_real_BinkNextFrame) g_real_BinkNextFrame(bink);
        if (s) {
            // Read the movie's own frame counter, so the end of the movie can be recognised
            // instead of decoded past. Read here, after the real call, because this is where
            // the counter moves. Gated on the fast-forward actually running, both to keep the
            // read off the normal playback path and to bound the exposure: if the offset were
            // wrong the barrier would report it, and the gate stops that repeating per frame
            // for the whole session.
            if (s->matched && !s->closed && s->forced < s->budget &&
                s->frame_stall < WP_SKIP_STALL_LIMIT) {
                wp_movie_note_frame(s, *(volatile u32*)((u8*)bink + WP_BINK_FRAME_OFF));
            }
        }
    WP_BARRIER_END
}

// Hot path: counted, never logged. This is the only forced return that consumes
// the advance budget, because this is the return that drives the catch-up loop.
static i32 __stdcall hook_BinkShouldSkip(void* bink) {
    i32 r = 0;
    WP_BARRIER_BEGIN
        r = g_real_BinkShouldSkip ? g_real_BinkShouldSkip(bink) : 0;
        WpMovieSlot* s = wp_movie_slot_for(bink, WP_FALSE);
        if (s) {
            s->skips++;
            u32 now = GetTickCount();
            i32 force = wp_movie_should_force(s, now) ? 1 : 0;
            if (force) {
                // Consuming the budget is what bounds the loop, so the count and
                // the decision live together; the session total moves with it.
                wp_movie_note_forced(s);
                s->force_polls++;
                s->skip_tick++;
                r = 1;           // keep the game's catch-up loop advancing frames
            } else if (wp_movie_should_release(s, now)) {
                // A forced zero, not the real value. The loop leaves only on a zero and the
                // real BinkShouldSkip is 1 for as long as the decoder is behind, which is
                // precisely the state this feature creates - so falling back to it would keep
                // the loop turning and re-create the stall the quota exists to prevent.
                r = 0;
            }
            // Timed AFTER the decision, and reading nothing the decision reads, so this
            // cannot change which branch ran. A run is closed by exactly the call that
            // declined to force - which includes the release above, the one call whose whole
            // purpose is to let the loop leave.
            WpBurst burst = { 0, 0, 0, 0, 0, 0, 0, 0 };
            if (wp_movie_burst_note(s, now, force, &burst)) {
                if (burst.log) {
                    wp_logf("burst #%u open=%u name=%S frames=%u dur=%ums since=%ums "
                            "polls=%u t=%ums",
                            burst.index, s->open_no, s->name, burst.frames, burst.dur_ms,
                            burst.since_ms, burst.polls, burst.end_ms - g_boot_ms);
                } else if (burst.first_suppressed) {
                    wp_logf("burst: further runs for name=%S are not logged (per-movie cap "
                            "%u); the counters on the close and slot lines still count them",
                            s->name, WP_BURST_LOG_MAX);
                }
            }
        }
    WP_BARRIER_END
    return r;
}

// What ended the fast-forward, as a machine-readable suffix on the close line. These cases
// were indistinguishable in the log before, and they mean very different things: a spent
// budget is the plugin's own bound, `at-last-frame` is the movie having genuinely finished,
// and the wall-clock cap firing means the 30 s safety net had to end it. Empty when the
// movie was never forced, which keeps the pre-existing shape of the line for untouched
// movies.
//
// `at-last-frame` covers two tests, because both answer the same question and a reader does
// not need them told apart: wp_movie_at_end, which is the library's own end condition, and
// the frame-stall backstop, which fires if the counter stopped moving short of it. Both mean
// the film is over and the fast-forward stopped for that reason rather than for one of the
// plugin's two bounds.
//
// The wall cap leaves no slot field - wp_movie_should_force tests the wall clock directly -
// so `dur_ms` (the same quantity measured at close) is the observable: the cap reason is
// emitted only when the movie actually ran past WP_FORCE_MAX_MS. What used to be the
// catch-all under that name is ` still-under-budget`: the movie closed mid-force, under
// budget and not at its end, which is the black-hold tail shape the B5 probe exists to
// explain (audit P2-1; the old label hid it behind the cap's name).
const char* wp_movie_stop_reason(const WpMovieSlot* s, u32 dur_ms) {
    // `total-skipped` used to be the first line of this function, above the `forced == 0`
    // early-out, because a movie the plugin declared finished before any ShouldSkip
    // return was forced has forced == 0 by definition. It is gone with the latch, and
    // that is the point rather than a loss: the label described the plugin telling the
    // game a film was over, and the plugin no longer has that power, so there is no
    // situation left for the label to name. The four remaining reasons plus the empty
    // one are all statements about a bound or about the library's own end, which is
    // what a reader of this line can act on.
    //
    // The precedence is otherwise unchanged and still deliberate: `forced == 0` is
    // consulted before any bound, because the wall cap and the budget bound FORCING and
    // an untouched movie that outlives either of them must not be reported as stopped
    // by it.
    if (!s || s->forced == 0) return "";
    if (wp_movie_at_end(s) || s->frame_stall >= WP_SKIP_STALL_LIMIT) return " at-last-frame";
    if (s->forced >= s->budget) return " budget-exhausted";
    if (dur_ms >= WP_FORCE_MAX_MS) return " wall-capped";
    return " still-under-budget";
}

// B5: offsets for the close-time state probe, from the audit's read of the game's
// movie manager (final-report.md P0-2). The manager is reached through a global
// pointer at RVA 0x36cea20; the array and count live at +0x48/+0x50 off the manager,
// each element carries its Bink handle at +0x10, and the movie object behind the
// handle holds the fields the probe reports. WP_ prefix, not RVA_: verify_sites.py
// resolves every RVA_* define against the exe, and these are probe data, not hook
// sites.
#define WP_MGR_GLOBAL_RVA    0x36cea20u
#define WP_MGR_ARRAY_OFF     0x48u
#define WP_MGR_COUNT_OFF     0x50u
#define WP_ELEM_HANDLE_OFF   0x10u
#define WP_ELEM_STATE_OFF    0x48u
#define WP_ELEM_SUBSTATE_OFF 0x4cu
#define WP_ELEM_LATCH_OFF    0x58u
#define WP_ELEM_STATUS_OFF   0x18u
#define WP_ELEM_NOTREADY_OFF 0x20u
#define WP_PROBE_MAX_ELEMS   64u

static void __stdcall hook_BinkClose(void* bink) {
    WP_BARRIER_BEGIN
        WpMovieSlot* s = wp_movie_slot_for(bink, WP_FALSE);
        if (s) {
            u32 dur = GetTickCount() - s->opened_ms;
            // Re-read while the handle is still live - the real BinkClose runs after this. The
            // movie's own end frame is what says how long the film actually is, so logging it
            // lets a boot settle what our constant budget never could. Re-read here rather than
            // trusting the value taken at open, because a memory-backed movie can have its
            // header parsed late; the open-time value is what the end test ran against, and
            // this is the same field one last time.
            s->frame_end = *(volatile u32*)((u8*)bink + WP_BINK_END_OFF);
            wp_logf("movie: close name=%S advances=%u waits=%u skips=%u forced=%u "
                    "polls=%u dur=%ums frame=%u end=%u stall=%u%s",
                    s->name, s->advances, s->waits, s->skips, s->forced,
                    s->force_polls, dur,
                    s->frame_num, s->frame_end, s->frame_stall,
                    wp_movie_stop_reason(s, dur));
            // B5: the black-hold state probe (Diagnostics=1 only). Walks the game's
            // movie-manager array and logs the state of the object being closed, so a
            // wedged close line can say WHICH state held the screen black instead of
            // leaving the reader to guess between the manager's states. All reads are
            // inside the barrier, and nothing here changes behaviour. The status and
            // not-ready fields are logged because `state` alone cannot say which path
            // put the object there (audit P0-2 action 1, P0-2c).
            if (g_diag_on) {
                u8** mgr_slot = (u8**)(wp_host_base() + WP_MGR_GLOBAL_RVA);
                u8* mgr = *mgr_slot;
                if (!mgr) {
                    wp_diagf("probe: close mgr null");
                } else {
                    u8** arr = *(u8***)(mgr + WP_MGR_ARRAY_OFF);
                    u32 cnt = *(volatile u32*)(mgr + WP_MGR_COUNT_OFF);
                    // Defensive: the audit found the count small, but a corrupt or
                    // re-purposed manager could hand the walk a huge number. Clamp
                    // the walk and log the raw count so the clamp is visible.
                    u32 walk = cnt > WP_PROBE_MAX_ELEMS ? WP_PROBE_MAX_ELEMS : cnt;
                    i32 found = 0;
                    if (arr) for (u32 i = 0; i < walk; ++i) {
                        u8* elem = arr[i];
                        if (!elem) continue;
                        if (*(void**)(elem + WP_ELEM_HANDLE_OFF) == bink) {
                            wp_diagf("probe: close elem=%u count=%u state=%u "
                                     "substate=%u latch=%u status=0x%x notready=%u",
                                     i, cnt,
                                     *(volatile u32*)(elem + WP_ELEM_STATE_OFF),
                                     *(volatile u32*)(elem + WP_ELEM_SUBSTATE_OFF),
                                     *(volatile u32*)(elem + WP_ELEM_LATCH_OFF),
                                     *(volatile u32*)(elem + WP_ELEM_STATUS_OFF),
                                     *(volatile u32*)(elem + WP_ELEM_NOTREADY_OFF));
                            found = 1;
                            break;
                        }
                    }
                    if (!found) wp_diagf("probe: close elem not found (count=%u)", cnt);
                }
            }
            s->closed = 1;
            s->handle = WP_NULL;
        }
        if (g_real_BinkClose) g_real_BinkClose(bink);
    WP_BARRIER_END
}
// hook_LoadImageA is GONE (wave-22, 2026-09-27). It was an IAT detour on
// USER32!LoadImageA that answered NULL to any load whose name contained
// "splash.bmp" and forwarded everything else to the real LoadImageA; the
// "splash skip" status row and the `splash: suppressed load of %S` line are
// gone with it. Removed because splash.bmp is not shipped in the game
// directory, so the retail build already fails that load and already
// returns NULL: the hook reproduced shipped behaviour and paid an IAT
// detour plus a filesystem probe that could only fail for it. No other
// caller of LoadImageA was ever inspected by it, and none is affected by
// its absence - nothing in this file hooks USER32 any more.

// ------------------------------------------------------------------ installing
struct WpHookSpec {
    const char* module;
    const char* func;
    u32         expected_rva;
    void*       replacement;
    void**      real_slot;
    const char* label;
};

static BOOL install_one(const WpHookSpec* spec) {
    void** slot = wp_find_iat_slot(spec->module, spec->func, spec->expected_rva);
    if (!slot) {
        wp_logf("hook: %s FAILED - %s!%s not resolvable at rva 0x%x "
                "(module not loaded, or the import table moved - refusing to hook)",
                spec->label, spec->module, spec->func, spec->expected_rva);
        return WP_FALSE;
    }
    void* prev = wp_iat_read(slot);
    if (!prev) {
        wp_logf("hook: %s FAILED - slot 0x%x for %s!%s is null",
                spec->label, spec->expected_rva, spec->module, spec->func);
        return WP_FALSE;
    }
    if (wp_iat_write(slot, spec->replacement) == WP_NULL) {
        wp_logf("hook: %s FAILED - could not write slot 0x%x (%s!%s)",
                spec->label, spec->expected_rva, spec->module, spec->func);
        return WP_FALSE;
    }
    *spec->real_slot = prev;
    wp_logf("hook: %s installed slot=0x%x real=%p -> %p (%s!%s)",
            spec->label, spec->expected_rva, prev, spec->replacement,
            spec->module, spec->func);
    return WP_TRUE;
}

static BOOL wait_for_module(const char* module, u32 timeout_ms) {
    u32 waited = 0;
    while (waited < timeout_ms) {
        u8* base = WP_NULL;
        usize size = 0;
        if (wp_module_range(module, &base, &size)) return WP_TRUE;
        Sleep(20);
        waited += 20;
    }
    return WP_FALSE;
}

void wp_movies_configure(const WpConfig* c, u32 boot_ms) {
    g_boot_ms = boot_ms;
    g_movie_cfg.skip_intro_movies = c ? c->skip_intro_movies : 0;
    g_movie_cfg.intro_window_seconds = c ? c->intro_window_seconds : 0;
    g_movie_cfg.name_list = c ? c->skip_movie_names : WP_NULL;
    g_diag_on = c ? c->diagnostics : 0;
    wp_movie_reset();
}

i32 wp_movies_installed(void) { return g_installed; }

i32 wp_movies_install(void) {
    i32 n = 0;

    // Every hook body below runs inside WP_BARRIER, so the language-specific
    // handler the .xdata tables point at has to be resolved before the first
    // slot is written. Doing it here rather than only in DllMain means a hook
    // can never go live ahead of the barrier that is supposed to contain it.
    wp_seh_init();
    if (!wp_seh_ready()) {
        wp_status_set("exception barrier", WP_ST_FAILED,
                      "__C_specific_handler did not resolve; refusing to install");
        wp_logf("hook: FAILED to resolve the exception handler - the hook bodies "
                "would run unprotected, so no hook was installed");
        return 0;
    }
    wp_status_set("exception barrier", WP_ST_INSTALLED, "__C_specific_handler resolved");

    // Every movie hook needs bink2w64.dll resident. It is a static import of the
    // game, but the loader is not obliged to have finished with it by the time
    // this plugin's DllMain runs, so wait for it rather than assume.
    if (!wait_for_module("bink2w64.dll", 20000)) {
        wp_status_set("movie fast-forward", WP_ST_FAILED,
                      "bink2w64.dll never became resident within 20s");
        wp_logf("hook: bink2w64.dll never loaded - movie hooks not installed");
        return 0;
    }

    // THE EARLY RETURN, AND WHAT WAVE-22 DID TO IT. This read
    //
    //     if (!g_movie_cfg.skip_intro_movies && !g_skip_splash) {
    //
    // i.e. "neither the movie fast-forward nor the splash suppression wants
    // anything, so install nothing". Two keys, one shared bail-out, and the
    // splash key was the only reason a user could reach the installer with
    // SkipIntroMovies=0 and still get hooks. With the splash gone that second
    // operand names nothing that exists, so the condition is now
    //
    //     if (!g_movie_cfg.skip_intro_movies) {
    //
    // and that is the SAME DECISION on the new key set, not a narrower one:
    // with SkipSplashScreen gone the installer has exactly one reason to run,
    // and the truth of `!skip_intro_movies` alone is the whole of it. The
    // failure the brief warns about would be dropping the leading `!` or the
    // operand, turning this into an unconditional bail-out - which is why it
    // is written here rather than left implicit. The `splash skip` status row
    // that shared this bail-out is gone with the key; the fast-forward row is
    // the only thing left to report off.
    if (!g_movie_cfg.skip_intro_movies) {
        wp_status_set("movie fast-forward", WP_ST_OFF, "SkipIntroMovies=0");
        return 0;
    }

    if (g_movie_cfg.skip_intro_movies) {
        const WpHookSpec specs[5] = {
            { "bink2w64.dll", "BinkOpen",        RVA_BINK_OPEN,
              (void*)&hook_BinkOpen,        (void**)&g_real_BinkOpen,        "BinkOpen" },
            { "bink2w64.dll", "BinkWait",        RVA_BINK_WAIT,
              (void*)&hook_BinkWait,        (void**)&g_real_BinkWait,        "BinkWait" },
            { "bink2w64.dll", "BinkNextFrame",   RVA_BINK_NEXTFRAME,
              (void*)&hook_BinkNextFrame,   (void**)&g_real_BinkNextFrame,   "BinkNextFrame" },
            { "bink2w64.dll", "BinkShouldSkip",  RVA_BINK_SHOULD_SKIP,
              (void*)&hook_BinkShouldSkip,  (void**)&g_real_BinkShouldSkip,  "BinkShouldSkip" },
            { "bink2w64.dll", "BinkClose",       RVA_BINK_CLOSE,
              (void*)&hook_BinkClose,       (void**)&g_real_BinkClose,       "BinkClose" },
        };
        i32 ok = 0;
        for (i32 i = 0; i < 5; ++i) if (install_one(&specs[i])) ++ok;
        if (ok == 5) {
            wp_status_set("movie fast-forward", WP_ST_INSTALLED, "5/5 hooks");
            n += 5;
        } else {
            // A partial install is reported as a failure, not as success with a
            // note. Half a hook set can advance a movie without pacing it.
            wp_status_set("movie fast-forward", WP_ST_FAILED, "partial hook set");
            wp_logf("hook: movie fast-forward INCOMPLETE - %d of 5 installed; "
                    "behaviour is undefined and this build should not be used", ok);
        }
    }

    // The splash branch and the `splash skip` OFF row that used to follow are
    // GONE (wave-22, 2026-09-27), and so is the OFF arm of the fast-forward
    // `if` above: the early return already took every SkipIntroMovies=0 boot,
    // so that else could no longer be reached and holding a second, never-taken
    // report of the same condition would be a lie a log reader could not tell
    // from a live one. The 5 Bink hooks are now the whole of this function's
    // work, and `n` is either 5 or 0.

    g_installed = n;
    return n;
}

void wp_movies_dump_slots(void) {
    u32 open = 0, matched = 0, forced_total = 0, advance_total = 0;
    for (u32 i = 0; i < WP_MAX_MOVIES; ++i) {
        const WpMovieSlot* s = &g_slots[i];
        if (!s->handle && !s->name[0] && !s->closed) continue;
        if (!s->closed) ++open;
        if (s->matched) ++matched;
        forced_total += s->forced;
        advance_total += s->advances;
        wp_logf("slot[%u] name=%S advances=%u waits=%u skips=%u forced=%u/%u matched=%d "
                "window=%d closed=%d frame=%u end=%u stall=%u",
                i, s->name, s->advances, s->waits, s->skips, s->forced, s->budget,
                s->matched, s->in_window, s->closed,
                s->frame_num, s->frame_end, s->frame_stall);
    }
    // Two different facts, printed separately on purpose.
    //
    // The slot line describes the table, and a closed movie frees its slot for
    // reuse - so after a second movie opens, the first movie's counters are gone
    // from it. The session line describes the run and cannot be erased by reuse.
    // Printing only the first is how a session in which two movies were each
    // fast-forwarded 3600 frames came to be reported as one movie and 3601
    // advances. Both are correct statements; only one of them answers "what did
    // this run do".
    wp_logf("slots (live table): %u open, %u matched, %u advances, %u forced "
            "(budget %u per movie)",
            open, matched, advance_total, forced_total,
            wp_movie_budget(1, g_movie_cfg.intro_window_seconds));
    wp_logf("session: %u movie(s) opened, %u fast-forwarded, %u advances, "
            "%u forced advances, %u not matched",
            g_totals.opens, g_totals.matched, g_totals.advances, g_totals.forced,
            g_unmatched_opens);
}
