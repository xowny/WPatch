// WPatch - the engine's name->resource hook (rva 0x1b43fc0).
//
// The site documentation, the pinning contract, the per-call-site argument
// table and the log format are in nameres.h, beside the declarations they belong
// to. What follows is the code.
#include "patches.h"
#include "nameres.h"
// The log prefix and the MEMORY_BASIC_INFORMATION layout are the D3D12 module's,
// and reusing them is the point: a boot log's census has to be pickable out
// without knowing which module wrote it, and two spellings of
// MEMORY_BASIC_INFORMATION would be two places for the offsets to drift.
#include "../d3d12/d3d12.h"

// MSVC SEH: the file-level rule from patches.cpp applies here too - the
// __try/__except behind WP_BARRIER is a language extension clang only accepts
// for the MSVC target, and this pragma keeps -Wpedantic quiet about the tokens.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

#define WP_NR_STATUS "gfx-namebind"

const char* wp_nameres_status_name(void) {
    return WP_NR_STATUS;
}

// ---------------------------------------------------------------------------
// THE PIN. The fifteen prologue bytes, read from the shipped image and NOT
// derived from the ledger. Identical expected and replacement windows, so the
// compare IS the whole effect (the WP_OS_ERRNAME_EXPECTED discipline in
// oversight.cpp): a drifted build is refused here, before a single byte is
// written, and wp_patch_bytes logs the expected and found windows itself.
// ---------------------------------------------------------------------------
static const u8 WP_NR_PROLOGUE[15] = {
    0x48, 0x89, 0x5c, 0x24, 0x08,   // mov qword ptr [rsp + 0x08], rbx
    0x48, 0x89, 0x6c, 0x24, 0x10,   // mov qword ptr [rsp + 0x10], rbp
    0x48, 0x89, 0x74, 0x24, 0x18,   // mov qword ptr [rsp + 0x18], rsi
};

// The seven-argument signature. The ARITY is load-bearing rather than tidy: a hook
// that declared four arguments would hand the body whatever the stack happened to
// hold for the rest, and those three values are two of the three bindings.
//
// The ARITY AND THE ORDER ARE NOW MEASURED, not assumed. nameres.h documents the
// reading; `analysis/re/NR-CALLSITES.md` is the derivation. In short: arguments
// 1-4 arrive in rcx/rdx/r8/r9, and arguments 5/6/7 are written by the caller at
// ITS [rsp+0x20]/[0x28]/[0x30] and read here at [rsp+0x50]/[0x58]/[0x60] after the
// -0x28 prologue displacement. The 15-byte pin below proves the shipped bytes
// match; it never proved this, and the difference mattered - an unverified
// reading here was a game crash on the first boot that reached AO, not a
// cosmetic risk.
//
// `__stdcall` IS INERT ON X64 (the decorated and undecorated forms are
// byte-identical). It is kept because it states intent and would not be inert on
// x86; it changes no codegen on the target this build ships.
typedef void (__stdcall* WP_NR_ORIG)(void* out,
                                     const char* n0, void* r0,
                                     const char* n1, void* r1,
                                     const char* n2, void* r2);

static WP_NR_ORIG s_orig;

// ---------------------------------------------------------------------------
// STATE. One spinlock around the snapshot and the diff, taken OUTSIDE the
// hook's barrier so a fault inside the capture still releases it.
//
// WHY A LOCK AT ALL, when the four call sites are all inside one AO build
// function on the render thread. "All four call sites are in one function" is a
// STATIC observation; "only the render thread calls it" is not established
// anywhere, and the census module takes the same lock for the same reason (see
// its `g_census_lock` note: the bind hook runs on whatever thread submitted the
// pass, which is NOT guaranteed to be the one that created the view). Without it
// two threads can interleave a diff against a half-updated snapshot and emit a
// delta describing a table that never existed.
//
// WHY IT IS TAKEN OUTSIDE THE BARRIER, which is the part worth stating. A lock
// acquired inside a __try and not released when the handler runs is a deadlock
// on the render thread, and the symptom would be a hang rather than a crash, so
// nothing would point at the hook. Acquiring before and releasing after means
// every exit - normal, fault, no-original - reaches the unlock.
// ---------------------------------------------------------------------------
static volatile u32 s_lock;

static void wp_nr_lock(void) {
    while (__atomic_exchange_n(&s_lock, 1u, __ATOMIC_ACQUIRE)) {
        __builtin_ia32_pause();
    }
}
static void wp_nr_unlock(void) {
    __atomic_store_n(&s_lock, 0u, __ATOMIC_RELEASE);
}

static volatile u32 s_first_done;      // the initial table dump has been written
static volatile u32 s_rows_n;          // rows in the snapshot
static volatile u32 s_refuse_logged;   // refusal lines WRITTEN
static volatile u32 s_change_logged;   // binding lines WRITTEN
static volatile u32 s_beat_logged;     // heartbeat lines WRITTEN
static volatile u32 s_refuse_announced;
static volatile u32 s_change_announced;
static volatile u32 s_in_capture;      // set across the barrier; a fault leaves it set
static volatile u32 s_faults;

static struct {
    char name[WP_NR_NAME_MAX];
    void* res;
    u32   set;
    u32   pad;
} s_rows[WP_NR_ROWS];

static volatile struct WpNameResTotals s_tot;

// ---------------------------------------------------------------------------
// IS THIS NAME POINTER SAFE TO READ?
//
// Two tests, and the second is the one that matters:
//
//   * NULL. The single most likely value, and the only one that needs no memory
//     access to reject.
//   * VirtualQuery: is the region CONTAINING it committed, and neither
//     PAGE_NOACCESS nor PAGE_GUARD? This is KERNEL32, so the import allowlist
//     (KERNEL32 + USER32) is unchanged, and it answers about a wild pointer
//     rather than faulting - which is what makes it usable here at all.
//
// This is deliberately NOT the D3D12 slot guard (wp_gfx_ptr_exec_probe) and does
// not reuse its predicate: that one asks "is this EXECUTABLE code in an image",
// which is the right question for a COM vtable slot and exactly the wrong one for
// a string. Reusing it here would refuse every legitimate name and pass every
// executable page.
// ---------------------------------------------------------------------------
typedef enum {
    WP_NR_OK = 0,
    WP_NR_REFUSE_NULL,        // NULL, or present but empty
    WP_NR_REFUSE_UNREADABLE,  // the page cannot be read
    WP_NR_REFUSE_UNPRINTABLE  // a control/high byte, or no NUL within the cap
} WpNrRefusal;

static WpNrRefusal wp_nr_readable(const void* p, const char** why) {
    if (why) *why = "ok";
    if (!p) { if (why) *why = "the name pointer was NULL"; return WP_NR_REFUSE_NULL; }
    WpGfxMemoryBasicInformation mbi = {0};
    if (VirtualQuery(p, &mbi, sizeof(mbi)) != sizeof(mbi)) {
        if (why) *why = "VirtualQuery returned nothing for this address";
        return WP_NR_REFUSE_UNREADABLE;
    }
    if (mbi.State != WP_GFX_MEM_COMMIT) {
        if (why) *why = "the region containing it is not committed";
        return WP_NR_REFUSE_UNREADABLE;
    }
    // PAGE_NOACCESS (0x01) and PAGE_GUARD (0x100). The guard case matters more
    // than it looks: a guarded page raises STATUS_GUARD_PAGE_FAILURE on the FIRST
    // read, so reading it "to see" is itself the fault.
    //
    // MEM_IMAGE IS DELIBERATELY NOT REFUSED, and that is worth writing down
    // because the first version of this function DID refuse it and would have
    // rejected every name the engine binds. Three of the four call sites pass a
    // pointer into the game's OWN .rdata string pool ('InColor' at rva
    // 0x316f438, 'GBufferNormals' at 0x316f568, ...), and an image mapping is
    // exactly what those are. "Is it executable code" was the right question for
    // a COM vtable slot and the wrong one here; "is this readable" is the right
    // one, and MEM_IMAGE pages are readable.
    if (mbi.Protect & 0x01u) {
        if (why) *why = "the page is PAGE_NOACCESS";
        return WP_NR_REFUSE_UNREADABLE;
    }
    if (mbi.Protect & 0x100u) {
        if (why) *why = "the page is PAGE_GUARD, and reading it would fault";
        return WP_NR_REFUSE_UNREADABLE;
    }
    return WP_NR_OK;
}
// ---------------------------------------------------------------------------
// THE COPY.
//
// WHY PRINTABLE ASCII IS REQUIRED rather than merely NUL-terminated. The name
// goes into a log line a reader parses. A control byte splits a record across two
// lines in a way no reader can undo, and a byte >= 0x80 is not the ASCII the line
// claims to carry. The engine's own string pool is ASCII by construction (the
// pool at rva 0x316f438 holds 'InColor', 'GBufferNormals',
// 'OutLinearDepthTextureArray' and so on, in 0x20-byte slots), so this costs
// nothing real and refuses loudly rather than emitting a line that cannot be
// parsed. A DOUBLE QUOTE is deliberately ALLOWED: the line uses this tree's own
// `%S` conversion, which escapes it, and `namelen` gives the exact byte count for
// a parser that would rather not unescape.
static WpNrRefusal wp_nr_copy_name(const char* name, char* out, u32* len_out,
                                   const char** why) {
    if (len_out) *len_out = 0u;
    WpNrRefusal r = wp_nr_readable(name, why);
    if (r != WP_NR_OK) return r;
    // SINGLE-POINT DISARM, and the reason it is not three `out[0] = 0` lines.
    //
    // The caller tests "was this pair refused" with `got[i][0] == 0`, so `out` must
    // be untouched on every refusal path. Writing each byte into `out` the moment
    // it validates means a name legal for k bytes and bad at k+1 returns with k
    // validated bytes still there - and for {'A', 0x01, 0} that meant out[0]=='A'
    // with NO terminator, so the pair sailed through phase 2 as a perfectly good
    // name: a binding line for a name that does not exist, pairs_accepted counting
    // it, and an unterminated string reaching wp_streq_ci and the `%S` conversion,
    // which would read past the copy into indeterminate stack.
    //
    // The first fix armed each of the three return paths individually. That is the
    // shape that reopens the bug the moment a FOURTH refusal path is added and
    // forgets it - and no selftest covers a path nobody exercised, so the failure
    // would be invisible. Validating into a local and publishing on success makes
    // the invariant true BY CONSTRUCTION rather than by remembering: `out` cannot
    // be written until the whole name has passed.
    char tmp[WP_NR_NAME_MAX];
    u32 n = 0;
    for (;;) {
        if (n + 1u >= WP_NR_NAME_MAX) {
            if (why) *why = "no NUL within the name cap, so this is not a C string";
            return WP_NR_REFUSE_UNPRINTABLE;
        }
        unsigned char c = (unsigned char)name[n];
        if (c == 0u) break;
        if (c < 0x20u || c >= 0x7Fu) {
            if (why) *why = "the name carries a byte that is not printable ASCII";
            return WP_NR_REFUSE_UNPRINTABLE;
        }
        tmp[n] = (char)c;
        ++n;
    }
    tmp[n] = 0;
    if (n == 0u) {
        // An empty name is a legal pointer and an unusable binding: the engine
        // would hash it to crc32c("") and store it, and a reader keying on the
        // name would see a row it cannot name. Refused rather than logged.
        if (why) *why = "the name is present but empty";
        return WP_NR_REFUSE_NULL;
    }
    wp_strcpy_z(out, WP_NR_NAME_MAX, tmp);
    if (len_out) *len_out = n;
    return WP_NR_OK;
}

// THE LINE. One function, so the selftest and the hook are looking at the same
// bytes - the wp_gfx_census_line arrangement, and the reason a parser written
// against one boot log keeps working against the next.
//
// `prev` is pre-formatted rather than passed as a pointer, because `(none)` is a
// STRING and a pointer field cannot carry one: `(void*)"(none)"` would print the
// literal's ADDRESS under %p, which is the kind of line that looks like data and
// is not.
// ---------------------------------------------------------------------------
#define WP_NR_NONE "(none)"

u32 wp_nameres_pair_line(const struct WpNameResPair* p, char* out, u32 out_n) {
    if (!out || out_n == 0) return 0;
    out[0] = 0;
    if (!p) {
        wp_format(out, out_n, "%snamebind res=(null) state=(no pair to describe)",
                  WP_GFX_LOG_TAG);
        return wp_strlen(out);
    }
    char prev[32];
    if (p->prev) wp_format(prev, sizeof(prev), "%p", p->prev);
    else         wp_strcpy_z(prev, sizeof(prev), WP_NR_NONE);
    wp_format(out, out_n,
        "%snamebind res=%p name=%S namelen=%u idx=%u state=%s prev=%s",
        WP_GFX_LOG_TAG,
        p->res,
        p->name,
        (u32)p->name_len,
        (u32)p->idx,
        p->state ? p->state : "?",
        prev);
    return wp_strlen(out);
}

// The refusal line, and the throttle that governs it.
//
// THE COUNT IS ALWAYS MOVED; ONLY THE WRITING IS CAPPED. That split is the whole
// design (WP_GFX_REFUSE_LOG_MAX's note, and the bind-time census's `reported`
// field): a reader who counts refusal lines must never be told those lines ARE
// the count, because that is exactly what the 2026-10-01 census summary did -
// printing "0 slot-guard refusal(s)" directly beneath 614,607 lines each of
// which said the guard had refused. So the totals carry the truth and the cap
// governs the bytes.
static void wp_nr_log_refusal(u32 idx, const char* name, void* res,
                              const char* why) {
    u32 written = __atomic_add_fetch(&s_refuse_logged, 1u, __ATOMIC_RELAXED);
    if (written <= WP_NR_REFUSE_LOG_MAX) {
        wp_logf("%snamebind REFUSED - pair %u (name=%p, res=%p): %s. The name was "
                "NOT read for this pair and nothing was logged for it, so this "
                "binding is absent from this log rather than guessed at.",
                WP_GFX_LOG_TAG, (u32)idx, name, res, why);
    } else if (written == WP_NR_REFUSE_LOG_MAX + 1u &&
               __atomic_exchange_n(&s_refuse_announced, 1u, __ATOMIC_ACQ_REL) == 0u) {
        wp_logf("%snamebind: further refusals are NOT logged - this was occurrence "
                "%u of %u, and every later one carries a pointer and a cause that "
                "cannot differ from the ones above. They are still COUNTED: read "
                "dropped_null / dropped_unreadable / dropped_unprintable in the "
                "heartbeat line for the true totals.", WP_GFX_LOG_TAG,
                (u32)written, (u32)WP_NR_REFUSE_LOG_MAX);
    }
}

// One (name, resource) line, and the throttle that governs it. Same split, same
// reason; the bound is larger only because a genuine binding change is rarer
// than a refusal and is the actual deliverable.
static void wp_nr_log_pair(const struct WpNameResPair* p) {
    u32 written = __atomic_add_fetch(&s_change_logged, 1u, __ATOMIC_RELAXED);
    if (written > WP_NR_CHANGE_LOG_MAX) {
        if (written == WP_NR_CHANGE_LOG_MAX + 1u &&
            __atomic_exchange_n(&s_change_announced, 1u, __ATOMIC_ACQ_REL) == 0u) {
            wp_logf("%snamebind: further binding lines are NOT logged - this was "
                    "line %u of %u. The table is rebuilt on every AO pass build, so "
                    "a target that is reallocated changes every pointer on every "
                    "frame after it, and repeating that at frame rate is the 74 MB "
                    "defect. The COUNTS are not capped: pairs_changed / pairs_added "
                    "/ pairs_removed in the heartbeat line are the true totals, and "
                    "they say the table moved even when the lines do not.",
                    WP_GFX_LOG_TAG, (u32)written, (u32)WP_NR_CHANGE_LOG_MAX);
        }
        return;
    }
    char line[512];
    u32 n = wp_nameres_pair_line(p, line, (u32)sizeof(line));
    if (n > 0u) wp_logf("%s", line);
}

// The heartbeat: every counter, on one line, every WP_NR_HEARTBEAT_EVERY calls
// and once on the very first call.
//
// WHY IT EXISTS. The diff-not-dump policy means a session in which the binding
// table never changes writes almost nothing - and a log that says nothing is
// indistinguishable from a hook that never fired, which is the failure this whole
// module is trying not to ship. The heartbeat is what tells a reader which of
// those two happened, and it carries the refused/accepted counts beside the call
// count so the numbers on one line reconcile with each other.
static void wp_nr_heartbeat(void) {
    __atomic_add_fetch(&s_beat_logged, 1u, __ATOMIC_RELAXED);
    wp_logf("%snamebind heartbeat calls=%u pairs=%u accepted=%u steady=%u "
            "changed=%u added=%u removed=%u | dropped: null=%u unreadable=%u "
            "unprintable=%u no_orig=%u | rows=%u/%u table_full=%u | lines written: "
            "bindings=%u refused=%u heartbeats=%u | capture faults=%u",
            WP_GFX_LOG_TAG,
            (u32)s_tot.calls, (u32)s_tot.pairs_offered,
            (u32)s_tot.pairs_accepted, (u32)s_tot.pairs_steady,
            (u32)s_tot.pairs_changed, (u32)s_tot.pairs_added,
            (u32)s_tot.pairs_removed,
            (u32)s_tot.dropped_null, (u32)s_tot.dropped_unreadable,
            (u32)s_tot.dropped_unprintable, (u32)s_tot.dropped_no_orig,
            (u32)s_rows_n, (u32)WP_NR_ROWS, (u32)s_tot.table_full,
            (u32)s_change_logged, (u32)s_refuse_logged, (u32)s_beat_logged,
            (u32)s_faults);
}

// ---------------------------------------------------------------------------
// THE SNAPSHOT. One row per name the previous call carried, looked up by exact
// string. A linear probe over sixteen rows is the right size: the engine's own
// table holds ten records, and a hash would add a second place for a key to be
// wrong without making the lookup meaningfully faster at this scale.
//
// The comparison is CASE INSENSITIVE and deliberately so. The engine lowercases
// every byte before hashing it (`lea eax,[rdx+0x20] / cmova ecx,edx`), so
// 'InColor' and 'incolor' are the SAME key in the engine's table and would share
// one record. Keying this snapshot case-sensitively would therefore report a
// binding as changed every time the engine's spelling changed case, for a table
// the engine considers unchanged.
// ---------------------------------------------------------------------------
static i32 wp_nr_find(const char* name) {
    u32 n = __atomic_load_n(&s_rows_n, __ATOMIC_ACQUIRE);
    if (n > WP_NR_ROWS) n = WP_NR_ROWS;
    for (u32 i = 0; i < n; ++i) {
        if (s_rows[i].set && wp_streq_ci(s_rows[i].name, name) != 0)
            return (i32)i;
    }
    return -1;
}

// Scratch for the "is this name still carried?" sweep. File scope rather than a
// `static` local so it is visibly module state under the lock, not a hidden
// global, and so the capture's own frame stays small.
static char s_live[WP_NR_PAIRS][WP_NR_NAME_MAX];

// ---------------------------------------------------------------------------
// THE CAPTURE.
//
// Runs inside the hook's barrier, because it dereferences memory this module does
// not own - the engine's name pointers - on the game's own threads. A fault here
// is caught, counted, and the original still runs; see the hook.
//
// The shape is DIFF-NOT-DUMP, and the reason is stated rather than assumed: the
// table is REBUILT on every AO pass build, so dumping it every time writes the
// same rows thousands of times a session. What a reader needs is the first table
// (so the whole binding set is on the record once) and every subsequent CHANGE
// (so a reader can see the table move). A pair that is captured and unchanged is
// counted and not written - that is the case that would otherwise be the bulk of
// the log.
// ---------------------------------------------------------------------------
static u32 wp_nr_capture(void* out, const char* n0, void* r0,
                          const char* n1, void* r1,
                          const char* n2, void* r2) {
    (void)out;   // The out table is the ENGINE's. Reading it back would be a
                 // second, independent claim about the same bindings made from
                 // the engine's own output rather than from its arguments - a
                 // claim this module has no way to cross-check, and the exact
                 // shape of error this project has paid for. The arguments are
                 // the provenance; the arguments are what gets logged.
    const char* names[WP_NR_PAIRS] = { n0, n1, n2 };
    void*       ress[WP_NR_PAIRS] = { r0, r1, r2 };
    char        got[WP_NR_PAIRS][WP_NR_NAME_MAX];
    u32         got_len[WP_NR_PAIRS];

    // Explicitly zeroed, because a refused pair leaves its slot untouched and the
    // later phases use got[i][0] == 0 to mean "this pair was refused". Reading an
    // indeterminate local for that test would make the whole diff depend on stack
    // garbage - which is a bug that passes when the stack happens to be zero.
    for (u32 i = 0; i < WP_NR_PAIRS; ++i) {
        got[i][0] = 0;
        got_len[i] = 0u;
    }

    __atomic_add_fetch(&s_tot.calls, 1u, __ATOMIC_RELAXED);
    __atomic_add_fetch(&s_tot.pairs_offered, WP_NR_PAIRS, __ATOMIC_RELAXED);

    const u32 first_call = (__atomic_load_n(&s_first_done, __ATOMIC_ACQUIRE) == 0u);

    // ---- phase 1: decide what is capturable, before touching the snapshot ----
    for (u32 i = 0; i < WP_NR_PAIRS; ++i) {
        const char* why = "ok";
        WpNrRefusal code = wp_nr_copy_name(names[i], got[i], &got_len[i], &why);
        if (code == WP_NR_OK) continue;
        switch (code) {
            case WP_NR_REFUSE_NULL:
                __atomic_add_fetch(&s_tot.dropped_null, 1u, __ATOMIC_RELAXED); break;
            case WP_NR_REFUSE_UNREADABLE:
                __atomic_add_fetch(&s_tot.dropped_unreadable, 1u, __ATOMIC_RELAXED); break;
            default:
                __atomic_add_fetch(&s_tot.dropped_unprintable, 1u, __ATOMIC_RELAXED); break;
        }
        wp_nr_log_refusal(i, names[i], ress[i], why);
    }

    // ---- phase 2: diff against the previous call, log only what moved --------
    for (u32 i = 0; i < WP_NR_PAIRS; ++i) {
        if (got[i][0] == 0) continue;              // refused in phase 1
        struct WpNameResPair pr;
        pr.name     = got[i];
        pr.res      = ress[i];
        pr.name_len = got_len[i];
        pr.idx      = i;
        pr.prev     = WP_NULL;
        if (first_call) {
            pr.state = "first";
        } else {
            i32 slot = wp_nr_find(got[i]);
            if (slot < 0) {
                pr.state = "added";
                __atomic_add_fetch(&s_tot.pairs_added, 1u, __ATOMIC_RELAXED);
            } else if (s_rows[slot].res != ress[i]) {
                pr.state = "changed";
                pr.prev  = s_rows[slot].res;
                __atomic_add_fetch(&s_tot.pairs_changed, 1u, __ATOMIC_RELAXED);
            } else {
                pr.state = "steady";
                __atomic_add_fetch(&s_tot.pairs_steady, 1u, __ATOMIC_RELAXED);
                continue;                          // the 74 MB case: no line
            }
        }
        __atomic_add_fetch(&s_tot.pairs_accepted, 1u, __ATOMIC_RELAXED);
        wp_nr_log_pair(&pr);
    }

    // ---- phase 3: names the PREVIOUS call carried and this one did not -------
    // A name that disappears is as much a finding as one that appears: it is how
    // a reader sees the engine stop binding a target. Checked BEFORE the snapshot
    // is rewritten, so the sweep is against the previous call's set.
    for (u32 i = 0; i < WP_NR_PAIRS; ++i)
        wp_strcpy_z(s_live[i], WP_NR_NAME_MAX, got[i]);
    for (u32 s = 0; s < (u32)__atomic_load_n(&s_rows_n, __ATOMIC_ACQUIRE); ++s) {
        if (s >= WP_NR_ROWS || !s_rows[s].set) continue;
        BOOL still = WP_FALSE;
        for (u32 i = 0; i < WP_NR_PAIRS; ++i) {
            if (s_live[i][0] != 0 && wp_streq_ci(s_live[i], s_rows[s].name) != 0) {
                still = WP_TRUE;
                break;
            }
        }
        if (still) continue;
        struct WpNameResPair pr;
        pr.name     = s_rows[s].name;
        pr.res      = WP_NULL;
        pr.name_len = (u32)wp_strlen(s_rows[s].name);
        pr.idx      = WP_NR_PAIRS;   // not from a pair of THIS call
        pr.state    = "removed";
        pr.prev     = s_rows[s].res;
        __atomic_add_fetch(&s_tot.pairs_removed, 1u, __ATOMIC_RELAXED);
        wp_nr_log_pair(&pr);
    }

    // ---- phase 4: replace the snapshot with what this call actually carried --
    //
    // BUILT DENSELY AND COPIED WHOLESALE, not updated in place, and the reason is
    // a bug this shape hides. An in-place update leaves the surviving rows at
    // whatever indices they happened to occupy while `n` counts only the ones
    // written fresh, so the array can end up with rows at indices 2 and 5 and a
    // count of 1. Every later lookup then scans only [0, n), misses those rows,
    // and reports a name that never stopped being bound as "removed" and then
    // "added" on the following call - a reader would be told the engine
    // unbound and rebound a target that it held the whole time. Nine string
    // comparisons per call is not a cost worth optimising away.
    //
    // A REFUSED PAIR IS NOT CARRIED FORWARD, and that is the other half: keeping
    // the previous value would make a refused pair indistinguishable from an
    // unchanged one, and the next diff would report "steady" for a binding this
    // module never managed to read.
    struct { char name[WP_NR_NAME_MAX]; void* res; } next[WP_NR_PAIRS];
    u32 nn = 0u;
    for (u32 i = 0; i < WP_NR_PAIRS; ++i) {
        if (got[i][0] == 0) continue;
        BOOL dup = WP_FALSE;
        for (u32 k = 0; k < nn; ++k) {
            if (wp_streq_ci(next[k].name, got[i]) == 0) continue;
            // The same name twice in ONE call: the engine would hash both to the
            // same key and keep the last, so the last value is the one that
            // survives - and saying so beats counting one of them.
            next[k].res = ress[i];
            dup = WP_TRUE;
            break;
        }
        if (dup) continue;
        if (nn >= WP_NR_ROWS) {
            // Say so. A table that quietly stops accepting makes a later name
            // look like one the engine never bound, which reads as a census gap
            // rather than as a bound this module hit.
            __atomic_add_fetch(&s_tot.table_full, 1u, __ATOMIC_RELAXED);
            continue;
        }
        wp_strcpy_z(next[nn].name, WP_NR_NAME_MAX, got[i]);
        next[nn].res = ress[i];
        ++nn;
    }
    for (u32 k = 0; k < nn; ++k) {
        wp_strcpy_z(s_rows[k].name, WP_NR_NAME_MAX, next[k].name);
        s_rows[k].res = next[k].res;
        s_rows[k].set = 1u;
        s_rows[k].pad = 0u;
    }
    // Clear the tail rather than leaving stale rows behind it. The count already
    // excludes them; clearing them means a bug in the count above can only ever
    // UNDER-report a binding, never resurrect one the engine has let go of.
    for (u32 k = nn; k < WP_NR_ROWS; ++k) s_rows[k].set = 0u;
    __atomic_store_n(&s_rows_n, nn, __ATOMIC_RELEASE);
    __atomic_store_n(&s_first_done, 1u, __ATOMIC_RELEASE);

    if (first_call || (s_tot.calls % WP_NR_HEARTBEAT_EVERY) == 0u) {
        wp_nr_heartbeat();
    }

    u32 accepted = 0u;
    for (u32 i = 0; i < WP_NR_PAIRS; ++i) if (got[i][0] != 0) ++accepted;
    return accepted;
}

// ---------------------------------------------------------------------------
// THE HOOK.
//
// FORWARDING IS NOT OPTIONAL. The engine calls this function to BUILD its binding
// table; a hook that observed and returned would leave `out` as whatever was on
// the stack, and every AO pass built afterwards would read it. So the original
// runs on every path, including the fault path.
//
// THE NULL-ORIGINAL WINDOW. wp_detour_at arms the hook and then publishes the
// trampoline through *trampoline_out as its last act, so there is a window in
// which the engine can reach this hook with nothing to forward to. It is two
// adjacent instructions on the init thread and no AO pass exists yet, but it is
// counted and logged once rather than assumed empty: an uncounted window is a gap
// that reads exactly like a binding this module never saw.
// ---------------------------------------------------------------------------
static void __stdcall wp_nr_hook(void* out,
                                 const char* n0, void* r0,
                                 const char* n1, void* r1,
                                 const char* n2, void* r2) {
    wp_nr_lock();
    // Armed across the barrier so a fault is COUNTED here rather than only in
    // log.cpp's global. wp_hook_faulted counts every hook in the image and cannot
    // say which one, and "the capture faulted" is a different fact from "some
    // hook faulted" - the first means a name pointer was wrong, the second means
    // nothing in particular. Safe under the lock: no other thread is in here.
    __atomic_store_n(&s_in_capture, 1u, __ATOMIC_RELAXED);
    WP_BARRIER_BEGIN
        wp_nr_capture(out, n0, r0, n1, r1, n2, r2);
    WP_BARRIER_END
    if (__atomic_exchange_n(&s_in_capture, 0u, __ATOMIC_RELAXED) != 0u) {
        __atomic_add_fetch(&s_faults, 1u, __ATOMIC_RELAXED);
        wp_nr_log_refusal(0u, WP_NULL, WP_NULL,
                          "the capture raised an exception and was abandoned; the "
                          "binding table for this call was NOT diffed");
    }
    wp_nr_unlock();

    WP_NR_ORIG orig = s_orig;
    if (orig) {
        orig(out, n0, r0, n1, r1, n2, r2);
        return;
    }
    __atomic_add_fetch(&s_tot.dropped_no_orig, 1u, __ATOMIC_RELAXED);
    if (__atomic_add_fetch(&s_refuse_logged, 1u, __ATOMIC_RELAXED) <=
        WP_NR_REFUSE_LOG_MAX) {
        wp_logf("%snamebind: a build call arrived before the trampoline was "
                "published, so it could NOT be forwarded and the engine's own "
                "binding table was not built for this one call. Two adjacent "
                "instructions on the init thread; counted in dropped_no_orig.",
                WP_GFX_LOG_TAG);
    }
}

BOOL wp_nameres_install(const WpConfig* cfg) {
    // The gate. Diagnostics, not a game-side patch key, for the reason gfx.h
    // states: a permanent INI key would add a patchkeys.h row, a shipped value
    // column, a WPatch.ini contract edit and a contract fixture, all of which
    // exist to be deleted when the real suppression patch lands. Diagnostics
    // already means "collect data", and a census of engine-declared NAMES is data
    // collection. This module writes nothing the engine did not write and reads no
    // D3D12 object at all.
    if (!cfg || !cfg->diagnostics) {
        wp_status_set(WP_NR_STATUS, WP_ST_OFF, "Diagnostics=0");
        return WP_FALSE;
    }

    // Assertion 0: the RVA is inside the image that is actually loaded. This runs
    // BEFORE anything at the address is read, because reading an RVA past the end
    // of a different build's image is not a check that fails - it is the crash.
    u8* base = wp_host_base();
    u32 ts = 0, sum = 0, img = 0;
    if (!base || !wp_host_identity(&ts, &sum, &img) || img == 0u ||
        WP_NR_HOOK_RVA + (u32)sizeof(WP_NR_PROLOGUE) > img) {
        wp_status_set(WP_NR_STATUS, WP_ST_FAILED,
                      "rva 0x1b43fc0 is past the loaded host image");
        wp_logf("%snamebind REFUSED - rva 0x%x + %u bytes is past the loaded host "
                "image (%u bytes). This is not the build the site was read from; "
                "nothing was read at that address and nothing was patched.",
                WP_GFX_LOG_TAG, (u32)WP_NR_HOOK_RVA,
                (u32)sizeof(WP_NR_PROLOGUE), (u32)img);
        return WP_FALSE;
    }

    // Assertion 1: the prologue bytes. Identical expected and replacement
    // windows, so the compare IS the whole effect and a drifted build is refused
    // before a byte is written.
    if (!wp_patch_bytes(WP_NR_HOOK_RVA, WP_NR_PROLOGUE,
                        (u32)sizeof(WP_NR_PROLOGUE),
                        WP_NR_PROLOGUE, (u32)sizeof(WP_NR_PROLOGUE))) {
        wp_status_set(WP_NR_STATUS, WP_ST_FAILED,
                      "prologue bytes drifted at rva 0x1b43fc0");
        wp_logf("%snamebind REFUSED - the 15 bytes at rva 0x%x are not the "
                "prologue this hook was written against (see the patch: line "
                "above for expected and found). The detour was not attempted.",
                WP_GFX_LOG_TAG, (u32)WP_NR_HOOK_RVA);
        return WP_FALSE;
    }

    void* tramp = WP_NULL;
    if (!wp_patch_detour(WP_NR_HOOK_RVA, (void*)&wp_nr_hook, &tramp)) {
        wp_status_set(WP_NR_STATUS, WP_ST_FAILED,
                      "detour refused at rva 0x1b43fc0");
        wp_logf("%snamebind REFUSED - the detour engine declined the prologue at "
                "rva 0x%x (see the detour: line above). The binding table is "
                "unobserved this session; nothing was left half-patched.",
                WP_GFX_LOG_TAG, (u32)WP_NR_HOOK_RVA);
        return WP_FALSE;
    }
    s_orig = (WP_NR_ORIG)tramp;

    wp_status_set(WP_NR_STATUS, WP_ST_INSTALLED,
                  "AO build hook live; name->resource bindings logged on change");
    wp_logf("%snamebind installed - head detour at rva 0x%x (FUN_141b43fc0, "
            "tramp=%p) against the shipped image sha256 "
            "5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4. "
            "Every call this function receives carries three (name, resource) "
            "pairs. The first call writes the whole table; every call after it "
            "writes only what CHANGED, plus one heartbeat line per %u calls. The "
            "names are the engine's own, verbatim: site 0x1adca2f binds "
            "'GBufferNormals', 'LinearDepthTextureArray' and "
            "'OutAOBeforeBlurTexture'; the other three sites bind 'InColor', "
            "'LinearDepthTexture' and 'OutColor'. Join them against the 'gfx: rtv "
            "res=' lines of the same boot BY RESOURCE POINTER - the two address "
            "formats are identical on purpose, so one parser reads both.",
            WP_GFX_LOG_TAG, (u32)WP_NR_HOOK_RVA, tramp,
            (u32)WP_NR_HEARTBEAT_EVERY);
    return WP_TRUE;
}

// ---------------------------------------------------------------------------
// READ-OUTS. Thin on purpose: the selftest drives the capture directly and then
// compares these, so a change to the counters cannot quietly change the meaning
// of a check that already passed.
// ---------------------------------------------------------------------------
void wp_nameres_totals(struct WpNameResTotals* out) {
    if (!out) return;
    // Reload rather than copy: the fields are written with relaxed atomic adds
    // from inside the lock, and a struct read while another thread is adding to
    // it is a struct of mixed generations, not a stale number.
    struct WpNameResTotals t;
    t.calls               = __atomic_load_n(&s_tot.calls, __ATOMIC_RELAXED);
    t.pairs_offered       = __atomic_load_n(&s_tot.pairs_offered, __ATOMIC_RELAXED);
    t.pairs_accepted      = __atomic_load_n(&s_tot.pairs_accepted, __ATOMIC_RELAXED);
    t.pairs_steady        = __atomic_load_n(&s_tot.pairs_steady, __ATOMIC_RELAXED);
    t.pairs_changed       = __atomic_load_n(&s_tot.pairs_changed, __ATOMIC_RELAXED);
    t.pairs_added         = __atomic_load_n(&s_tot.pairs_added, __ATOMIC_RELAXED);
    t.pairs_removed       = __atomic_load_n(&s_tot.pairs_removed, __ATOMIC_RELAXED);
    t.dropped_null        = __atomic_load_n(&s_tot.dropped_null, __ATOMIC_RELAXED);
    t.dropped_unreadable  = __atomic_load_n(&s_tot.dropped_unreadable, __ATOMIC_RELAXED);
    t.dropped_unprintable = __atomic_load_n(&s_tot.dropped_unprintable, __ATOMIC_RELAXED);
    t.refuse_lines        = __atomic_load_n(&s_refuse_logged, __ATOMIC_RELAXED);
    t.pair_lines          = __atomic_load_n(&s_change_logged, __ATOMIC_RELAXED);
    t.heartbeat_lines     = __atomic_load_n(&s_beat_logged, __ATOMIC_RELAXED);
    t.table_full          = __atomic_load_n(&s_tot.table_full, __ATOMIC_RELAXED);
    t.dropped_no_orig     = __atomic_load_n(&s_tot.dropped_no_orig, __ATOMIC_RELAXED);
    t.faults              = __atomic_load_n(&s_faults, __ATOMIC_RELAXED);
    *out = t;
}

void wp_nameres_state_save(struct WpNameResState* out) {
    if (!out) return;
    wp_nr_lock();
    wp_nameres_totals(&out->t);
    u32 n = __atomic_load_n(&s_rows_n, __ATOMIC_ACQUIRE);
    if (n > WP_NR_ROWS) n = WP_NR_ROWS;
    out->n = n;
    out->first_done = __atomic_load_n(&s_first_done, __ATOMIC_ACQUIRE);
    out->refuse_announced = __atomic_load_n(&s_refuse_announced, __ATOMIC_ACQUIRE);
    out->change_announced = __atomic_load_n(&s_change_announced, __ATOMIC_ACQUIRE);
    for (u32 i = 0; i < WP_NR_ROWS; ++i) {
        wp_strcpy_z(out->rows[i].name, WP_NR_NAME_MAX, s_rows[i].name);
        out->rows[i].res = s_rows[i].res;
        out->rows[i].set = s_rows[i].set;
        out->rows[i].pad = 0u;
    }
    wp_nr_unlock();
}

void wp_nameres_state_restore(const struct WpNameResState* in) {
    if (!in) return;
    wp_nr_lock();
    s_tot.calls               = in->t.calls;
    s_tot.pairs_offered       = in->t.pairs_offered;
    s_tot.pairs_accepted      = in->t.pairs_accepted;
    s_tot.pairs_steady        = in->t.pairs_steady;
    s_tot.pairs_changed       = in->t.pairs_changed;
    s_tot.pairs_added         = in->t.pairs_added;
    s_tot.pairs_removed       = in->t.pairs_removed;
    s_tot.dropped_null        = in->t.dropped_null;
    s_tot.dropped_unreadable  = in->t.dropped_unreadable;
    s_tot.dropped_unprintable = in->t.dropped_unprintable;
    s_tot.table_full          = in->t.table_full;
    s_tot.dropped_no_orig     = in->t.dropped_no_orig;
    s_tot.faults              = in->t.faults;
    s_rows_n     = in->n;
    s_first_done = in->first_done;
    for (u32 i = 0; i < WP_NR_ROWS; ++i) {
        wp_strcpy_z(s_rows[i].name, WP_NR_NAME_MAX, in->rows[i].name);
        s_rows[i].res = in->rows[i].res;
        s_rows[i].set = in->rows[i].set;
        s_rows[i].pad = 0u;
    }
    // The throttle counters are part of the observable state too: a test that
    // moved a refusal past the cap and did not restore it would ship a session
    // whose refusals stop being written at a number other than the declared one.
    s_refuse_logged   = in->t.refuse_lines;
    s_change_logged   = in->t.pair_lines;
    s_beat_logged     = in->t.heartbeat_lines;
    s_refuse_announced = in->refuse_announced;
    s_change_announced = in->change_announced;
    wp_nr_unlock();
}

// ---------------------------------------------------------------------------
// THE LIVE-BINDING LOOKUP. See nameres.h for why the plugin needs this and why
// it reads the snapshot rather than the log.
//
// THE LOCK IS TAKEN, and that is the whole reason this is a separate function
// rather than a look at s_rows from the caller: s_rows is rebuilt wholesale by
// wp_nr_capture on every engine call, on whatever thread that call arrived on,
// so reading it unlocked is a torn read - a name from one call and a resource
// from another, which is a pairing the engine never made. wp_nr_find is the same
// comparison wp_nr_capture uses for its own diff, so the answer here and the
// diff in the log can never be computed against different rules.
//
// NO BARRIER, and for the same reason wp_nameres_test_record has none: the only
// memory this touches is this module's own BSS under its own lock. A barrier
// here would add an exception handler to a path that cannot fault, and
// tools/check_seh.py counts barriers per function.
//
// wp_nr_find's result is used rather than re-walking the rows, so a name that is
// present but not `set` - a cleared tail slot - is a miss here exactly as it is
// in the diff. That is what makes a `removed` line unable to arm anything: by the
// time such a line is written the row is already gone from the live snapshot,
// and this reports the absence rather than the history.
BOOL wp_nameres_lookup(const char* name, void** out_res) {
    if (out_res) *out_res = WP_NULL;
    if (!name || !out_res) return WP_FALSE;
    wp_nr_lock();
    i32 slot = wp_nr_find(name);
    void* res = (slot >= 0) ? s_rows[slot].res : WP_NULL;
    wp_nr_unlock();
    if (!res) return WP_FALSE;
    *out_res = res;
    return WP_TRUE;
}


// ---------------------------------------------------------------------------
// TEST-ONLY. The capture half, on arguments the caller owns, with the lock and
// without the original.
//
// No barrier here, and the reason is that these arguments are ordinary mapped
// storage: a barrier would add a handler to the objects for a path that cannot
// fault, and tools/check_seh.py counts barriers per function. The PRODUCTION path
// is the one that needs it, because that is the one that dereferences the
// engine's memory.
// ---------------------------------------------------------------------------
u32 wp_nameres_test_record(const char* n0, void* r0,
                           const char* n1, void* r1,
                           const char* n2, void* r2) {
    u32 got = 0;
    wp_nr_lock();
    got = wp_nr_capture(WP_NULL, n0, r0, n1, r1, n2, r2);
    wp_nr_unlock();
    return got;
}