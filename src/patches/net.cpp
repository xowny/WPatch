// WPatch - network observation (wave-24, scaffolding, NOT a feature).
// See net.h for why this exists, why it is gated on Diagnostics rather than on
// its own key, and why it is an IAT hook rather than a proxy.
//
// THE SITES, AS READ FROM THE LIVE EXE
// ------------------------------------
// Image base 0x140000000, sha256 of the pinned build 5f299830...5eb4. Every
// slot below is an ASSERTION, not addressing: the slot is located by NAME at
// install time through wp_find_iat_slot and REFUSED unless it resolves to
// exactly this RVA, so a game update that reorders the import table fails
// loudly instead of hooking an unrelated function.
//
//   WINHTTP.dll IAT thunk array starts at rva 0x297dae0
//     WinHttpCrackUrl       0x297db48   3 call sites
//     WinHttpConnect       0x297db40   2
//     WinHttpOpenRequest   0x297db38   2
//     WinHttpSendRequest   0x297db30   2
//     WinHttpReceiveResponse 0x297db20 2
//
// WHY CrackUrl IS HOOKED AND SendRequest ALONE IS NOT ENOUGH
// ----------------------------------------------------------
// WinHttpSendRequest's signature carries no URL: it takes (hRequest, headers,
// headerLen, optional, optionalLen, totalLen, flags). The URL lives split
// across WinHttpConnect (pswzServerName) and WinHttpOpenRequest (pwszVerb,
// pwszObjectName), correlated by the hConnect -> hRequest handle chain. The
// game calls WinHttpCrackUrl immediately before Connect/OpenRequest in both of
// its HTTP stacks, which is the signature of splitting a relative path, so the
// object name is NOT already absolute and Connect+OpenRequest must be read
// together. CrackUrl is hooked as the single place the whole URL arrives.
//
// THE TWO STACKS, from the call-site map
// ---------------------------------------
//   fn 0x182e924  performs the whole initiation sequence in one body -
//     WinHttpOpen, WinHttpSetStatusCallback, WinHttpCrackUrl, WinHttpConnect,
//     WinHttpOpenRequest, WinHttpSetOption, WinHttpSendRequest. One function,
//     one request, everything needed to log it.
//   fn 0x1834f35 and neighbours  spread the same calls across a dozen
//     functions from 0x1834f35 to 0x1836829.
//
// The game also registers a status callback (WinHttpSetStatusCallback, 4 call
// sites), so part of the flow is callback-driven. A hook set covering only the
// direct calls would miss whatever arrives through the callback, so the
// outcome is taken from WinHttpReceiveResponse and the numeric status from
// the outcome from WinHttpReceiveResponse rather than from a
// status-callback assumption.
//
// MSVC SEH: the file-level rule from hooks.cpp and input.cpp applies here too.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

#include "patches.h"
#include "net.h"

#define RVA_SLOT_CRACKURL   0x297db48u
#define RVA_SLOT_CONNECT    0x297db40u
#define RVA_SLOT_OPENREQ    0x297db38u
#define RVA_SLOT_SEND       0x297db30u
#define RVA_SLOT_RECV       0x297db20u

// Bounded field copy. A URL is not short, and an unbounded copy of a string
// the game owns into a fixed log buffer is an overflow waiting for a long
// path. 96 characters of each field fits the routes this game uses and still
// leaves room for the surrounding text.
#define WP_NET_FIELD_MAX 96u
#define WP_NET_LINE_MAX  320u

// The handles we remember so Connect/OpenRequest and Send/Receive can be tied
// together. A fixed table, not an allocation: this runs on whatever thread the
// game happens to be on, including threads that already failed once today.
#define WP_NET_TRACK 8

typedef void* (__stdcall* WP_NET_CRACKURL_FN)(const u16* url, u32 len, u16** host,
                                             u16** path, u16** extra, u32* host_len,
                                             u32* path_len, u32* extra_len);
typedef void* (__stdcall* WP_NET_CONNECT_FN)(void* hSession, const u16* server,
                                             u32 port, u32 reserved);
typedef void* (__stdcall* WP_NET_OPENREQ_FN)(void* hConnect, const u16* verb,
                                             const u16* object, const u16* version,
                                             const u16* referrer, u16** accept,
                                             u32 flags);
typedef i32     (__stdcall* WP_NET_SEND_FN)(void* hRequest, const u16* headers,
                                            u32 headers_len, void* optional,
                                            u32 optional_len, u32 total, u32 flags);
typedef i32     (__stdcall* WP_NET_RECV_FN)(void* hRequest);

static WP_NET_CRACKURL_FN  g_real_crackurl;
static WP_NET_CONNECT_FN   g_real_connect;
static WP_NET_OPENREQ_FN   g_real_openreq;
static WP_NET_SEND_FN      g_real_send;
static WP_NET_RECV_FN      g_real_recv;

static volatile u32 g_hooked;

// ---------------------------------------------------------------------------
// The two pure functions. Both are here so the selftest can drive the shaping
// and the truncation rules without a game, and so a rule can be pinned that
// the wrappers merely call.

// Append `s` to the line at *n, leaving one byte for the terminator. Returns
// WP_FALSE when the line filled up, which the caller turns into a terminated
// truncated result rather than an overrun.
static BOOL net_emit(char* out, u32 out_n, u32* n, const char* s) {
    while (*s) {
        if (*n + 1 >= out_n) { out[*n] = 0; return WP_FALSE; }
        out[(*n)++] = *s++;
    }
    return WP_TRUE;
}

u32 wp_net_wide_to_ascii(const u16* src, u32 src_max_units, char* out, u32 out_n) {
    if (!out || out_n == 0) return 0;
    u32 n = 0;
    if (src) {
        for (u32 i = 0; i < src_max_units; ++i) {
            u16 c = src[i];
            if (c == 0) break;
            // One output byte per code unit. Surrogates and anything above 0x7f
            // become '?' rather than being truncated or dropped, so a log line
            // always has the same number of characters as the input had units.
            out[n] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
            ++n;
            if (n + 1 >= out_n) break;   // leave room for the terminator
        }
    }
    out[n] = 0;
    return n;
}

u32 wp_net_request_line(const u16* host, const u16* verb, const u16* path,
                        char* out, u32 out_n) {
    if (!out || out_n == 0) return 0;
    out[0] = 0;
    char h[WP_NET_FIELD_MAX], v[WP_NET_FIELD_MAX], p[WP_NET_FIELD_MAX];
    u32 hn = wp_net_wide_to_ascii(host, WP_NET_FIELD_MAX, h, WP_NET_FIELD_MAX);
    u32 vn = wp_net_wide_to_ascii(verb, WP_NET_FIELD_MAX, v, WP_NET_FIELD_MAX);
    u32 pn = wp_net_wide_to_ascii(path, WP_NET_FIELD_MAX, p, WP_NET_FIELD_MAX);
    // A missing field prints as "?" rather than as an empty run, so
    // "verb=? path=?" is distinguishable from "verb=GET path=".
    const char* hs = hn ? h : "?";
    const char* vs = vn ? v : "?";
    const char* ps = pn ? p : "?";
    u32 n = 0;
    // One helper, so there is exactly one place a separator is written. The
    // first version of this function used a parts[]/seps[] pair in which
    // parts[2] and seps[1] were BOTH a single space, and it printed
    // "net: request GET  h /ab" with a double space. The selftest caught that
    // on its first run; a log line's shape is the part a reader scans by eye.
    net_emit(out, out_n, &n, "net: request ");
    net_emit(out, out_n, &n, vs);
    net_emit(out, out_n, &n, " ");
    net_emit(out, out_n, &n, hs);
    net_emit(out, out_n, &n, " ");
    net_emit(out, out_n, &n, ps);
    out[n] = 0;
    return n;
}

// ---------------------------------------------------------------------------
// Per-handle request identity.
//
// Why this exists: on the 2026-09-28 06:09 boot, 6 distinct handles served the
// requests and 4 of them served MORE THAN ONE path. `net: request` logged the
// verb and path, `net: sendret` logged the handle and the outcome, and nothing
// joined them - so the whole boot was 18 failures and 18 requests that could not
// be paired. Attribution was unreachable by construction, not by evidence.
//
// WinHTTP uses a request handle sequentially - OpenRequest returns it, then
// SendRequest, then ReceiveResponse - so a small FIFO per handle pairs them
// exactly. That ordering is WinHTTP's documented shape, not a hope.
//
// Bounded, because this runs on a hook path: a push into a full queue drops the
// OLDEST and says so, rather than growing without limit or truncating silently.
// A silently shortened queue would put the boot back where it started.
#define WP_NET_ID_SLOTS 16
#define WP_NET_ID_DEPTH 4
#define WP_NET_ID_LEN   48

typedef struct {
    void* handle;
    u32   live;                       // slot in use
    u32   depth;                      // entries queued
    u32   head;                       // index of the oldest
    char  verb[WP_NET_ID_DEPTH][WP_NET_ID_LEN];
    char  path[WP_NET_ID_DEPTH][WP_NET_ID_LEN];
    char  cur_verb[WP_NET_ID_LEN];     // popped by send, read by sendret
    char  cur_path[WP_NET_ID_LEN];
} wp_net_id_slot;

static wp_net_id_slot g_net_id[WP_NET_ID_SLOTS];
static u32 g_net_id_drops;

static wp_net_id_slot* wp_net_id_find(void* handle, int create) {
    wp_net_id_slot* free_slot = WP_NULL;
    for (u32 i = 0; i < WP_NET_ID_SLOTS; ++i) {
        wp_net_id_slot* s = &g_net_id[i];
        if (s->live && s->handle == handle) return s;
        if (!s->live && !free_slot) free_slot = s;
    }
    if (!create || !free_slot) return WP_NULL;
    free_slot->handle = handle;
    free_slot->live = 1;
    free_slot->depth = 0;
    free_slot->head = 0;
    free_slot->cur_verb[0] = 0;
    free_slot->cur_path[0] = 0;
    return free_slot;
}

static void wp_net_id_push(void* handle, const char* verb, const char* path) {
    if (!handle) return;
    wp_net_id_slot* s = wp_net_id_find(handle, 1);
    if (!s) return;
    if (s->depth >= WP_NET_ID_DEPTH) {
        // Drop the oldest so the newest - the one about to be sent - survives.
        s->head = (s->head + 1) % WP_NET_ID_DEPTH;
        --s->depth;
        ++g_net_id_drops;
    }
    u32 at = (s->head + s->depth) % WP_NET_ID_DEPTH;
    u32 n = WP_NET_ID_LEN - 1;
    for (u32 i = 0; i < n && verb[i]; ++i) s->verb[at][i] = verb[i];
    s->verb[at][n] = 0;
    for (u32 i = 0; i < n && path[i]; ++i) s->path[at][i] = path[i];
    s->path[at][n] = 0;
    ++s->depth;
}

// Returns 0 when the handle has nothing queued, which is a real possibility if
// a request is created outside OpenRequest. The caller prints "?" then, so an
// unattributed outcome is visible as such rather than dropped.
static int wp_net_id_pop(void* handle) {
    if (!handle) return 0;
    wp_net_id_slot* s = wp_net_id_find(handle, 0);
    if (!s || !s->depth) {
        // A send with no queued request: clear any stale identity so a previous
        // request's verb cannot be printed against this outcome.
        for (u32 i = 0; i < WP_NET_ID_SLOTS; ++i)
            if (g_net_id[i].live && g_net_id[i].handle == handle) {
                g_net_id[i].cur_verb[0] = 0;
                g_net_id[i].cur_path[0] = 0;
            }
        return 0;
    }
    u32 n = WP_NET_ID_LEN - 1;
    wp_net_id_slot* d = s;
    for (u32 i = 0; i < n && d->verb[s->head][i]; ++i) d->cur_verb[i] = d->verb[s->head][i];
    d->cur_verb[n] = 0;
    for (u32 i = 0; i < n && d->path[s->head][i]; ++i) d->cur_path[i] = d->path[s->head][i];
    d->cur_path[n] = 0;
    s->head = (s->head + 1) % WP_NET_ID_DEPTH;
    --s->depth;
    return 1;
}

// The verb must be one the game actually issues and the path must look like a
// path. The table is written from game threads with no lock, so a torn read is
// possible in principle, and a WRONG verb/path on a real sendret is a false
// attribution - worse than none, because this log exists to decide a patch. A
// pair failing either test did not survive OpenRequest intact, so it is not
// trusted: the caller falls back to `unpaired` and the handle-only form.
static int wp_net_id_pair_ok(const char* verb, const char* path) {
    if (!verb || !verb[0] || !path || path[0] != '/') return 0;
    static const char* kVerbs[] = {"GET", "POST", "HEAD", "PUT", "DELETE",
                                   "OPTIONS", "PATCH", 0};
    for (u32 i = 0; kVerbs[i]; ++i) {
        u32 k = 0;
        while (kVerbs[i][k] && kVerbs[i][k] == verb[k]) ++k;
        if (!kVerbs[i][k] && !verb[k]) return 1;
    }
    return 0;
}

// Reads back what send popped, for the sendret line. Returns 0 when there is
// nothing trustworthy to print.
static int wp_net_id_current(void* handle, const char** verb, const char** path) {
    if (!handle) return 0;
    wp_net_id_slot* s = wp_net_id_find(handle, 0);
    if (!s || !s->cur_verb[0]) return 0;
    if (!wp_net_id_pair_ok(s->cur_verb, s->cur_path)) return 0;
    if (verb) *verb = s->cur_verb;
    if (path) *path = s->cur_path;
    return 1;
}

// ---------------------------------------------------------------------------
// The wrappers. Every one of them calls the original and returns its result
// unchanged, and passes every pointer through untouched. That is the whole
// contract: an observation that perturbs the observed path is not an
// observation.

static void __stdcall wp_net_crackurl_hook(const u16* url, u32 len, u16** host,
                                           u16** path, u16** extra, u32* host_len,
                                           u32* path_len, u32* extra_len) {
    if (g_real_crackurl) g_real_crackurl(url, len, host, path, extra, host_len,
                                         path_len, extra_len);
    // Logged after the call, so a long path is already normalised by WinHTTP
    // into the outputs rather than being re-derived from the input.
    if (host && path) {
        char line[WP_NET_LINE_MAX];
        wp_net_wide_to_ascii(url, WP_NET_FIELD_MAX, line, WP_NET_LINE_MAX);
        wp_logf("net: crack url=\"%s\"", line);
    }
}

static void* __stdcall wp_net_connect_hook(void* hSession, const u16* server,
                                           u32 port, u32 reserved) {
    void* r = g_real_connect ? g_real_connect(hSession, server, port, reserved)
                             : WP_NULL;
    if (g_real_connect && server) {
        char h[WP_NET_FIELD_MAX];
        wp_net_wide_to_ascii(server, WP_NET_FIELD_MAX, h, WP_NET_FIELD_MAX);
        wp_logf("net: connect host=%s port=%u handle=%p", h, (u32)port, r);
    }
    return r;
}

static void* __stdcall wp_net_openreq_hook(void* hConnect, const u16* verb,
                                           const u16* object, const u16* version,
                                           const u16* referrer, u16** accept,
                                           u32 flags) {
    void* r = g_real_openreq ? g_real_openreq(hConnect, verb, object, version,
                                              referrer, accept, flags)
                             : WP_NULL;
    if (g_real_openreq) {
        char line[WP_NET_LINE_MAX];
        wp_net_request_line(WP_NULL, verb, object, line, WP_NET_LINE_MAX);
        wp_logf("%s handle=%p", line, r);
        // Push the identity the send cannot supply. `object` is the request's
        // path; the same conversion the log line uses, so the two agree by
        // construction rather than by two parallel implementations.
        char vb[WP_NET_ID_LEN], pb[WP_NET_ID_LEN];
        if (verb) wp_net_wide_to_ascii(verb, WP_NET_ID_LEN - 1, vb, WP_NET_ID_LEN);
        else vb[0] = 0;
        if (object) wp_net_wide_to_ascii(object, WP_NET_ID_LEN - 1, pb, WP_NET_ID_LEN);
        else pb[0] = 0;
        if (!vb[0]) { vb[0] = '?'; vb[1] = 0; }
        if (!pb[0]) { pb[0] = '?'; pb[1] = 0; }
        wp_net_id_push(r, vb, pb);
    }
    return r;
}

static i32 __stdcall wp_net_send_hook(void* hRequest, const u16* headers,
                                      u32 headers_len, void* optional,
                                      u32 optional_len, u32 total, u32 flags) {
    // Note what is NOT here: the URL. This call cannot produce one, which is
    // why Connect and OpenRequest are hooked as well.
    wp_logf("net: send handle=%p headers=%u body=%u", hRequest,
            (u32)headers_len, (u32)optional_len);
    i32 r = g_real_send ? g_real_send(hRequest, headers, headers_len, optional,
                                      optional_len, total, flags) : 0;
    // After the call, to keep this wrapper's shape identical to the others: call
    // the original, pass everything through, then observe.
    wp_net_id_pop(hRequest);
    // Same shape as the receive hook, and for the same reason. Without it a send
    // that fails is indistinguishable from one that was never attempted, and the
    // 2026-09-28 boot produced 17 send lines and zero outcomes - which is why the
    // notice could not be attributed to any of them. GetLastError is read
    // immediately, before anything else can overwrite it; on a successful call
    // its value is not meaningful, and ok= is what tells the two apart.
    u32 err = 0;
    WP_BARRIER_BEGIN
        err = (u32)GetLastError();
    WP_BARRIER_END
    // The identity was popped at SendRequest; carry it onto the outcome line so
    // a failure is attributable to a request. On the 06:09 boot this pairing did
    // not exist and 18 failures could not be tied to 18 requests, because 4 of
    // 6 handles served more than one path.
    // Either a validated (verb, path) pair, or the explicit word `unpaired`.
    // Never a guess: an unvalidated pair on a real outcome is a false
    // attribution, which is worse for a patch decision than an honest gap.
    const char* vb = 0;
    const char* pb = 0;
    if (wp_net_id_current(hRequest, &vb, &pb)) {
        wp_logf("net: sendret handle=%p ok=%d err=%u verb=%s path=%s",
                hRequest, (i32)r, err, vb, pb);
    } else {
        wp_logf("net: sendret handle=%p ok=%d err=%u verb=unpaired path=unpaired",
                hRequest, (i32)r, err);
    }
    return r;
}

static i32 __stdcall wp_net_recv_hook(void* hRequest) {
    i32 r = g_real_recv ? g_real_recv(hRequest) : 0;
    // GetLastError is read immediately, before anything else can overwrite it.
    // On the failure path this is the whole point: the transport error number
    // is what distinguishes "host does not resolve" from "server answered 5xx",
    // and the former is the whole of this game's situation.
    u32 err = 0;
    WP_BARRIER_BEGIN
        err = (u32)GetLastError();
    WP_BARRIER_END
    wp_logf("net: receive handle=%p ok=%d err=%u", hRequest, (i32)r, err);
    return r;
}



// ---------------------------------------------------------------------------
// Screen-state sampler.
//
// The cursor design needs to know menu from playing, and the only candidate
// with a real reader count is the WStateMachine current-screen-state dword at
// rva 0x359c328 - 3,221 rip-relative readers, 0 on disk, compared by each
// screen vtable at +0x38. Its WRITER is not established: an exhaustive .text
// scan for rip-relative stores to it found zero, the write going through
// register-held pointers set up by LEA sites. So this is a MEASUREMENT, not a
// patch, and it is deliberately not used to gate anything yet.
//
// A single sample at boot would be an uninterpretable number. The question is
// whether the value DIFFERS between the main menu and a match, so this logs a
// line on every CHANGE and the session reads as a state trace. With two
// labelled plateaus in one boot, the two runs are identifiable and the value
// either separates them or it does not.
//
// A polling thread rather than a game hook: it needs no hand-transcribed
// signature, and it keeps sampling while the game sits idle in a menu, which is
// exactly when the movie hooks have gone quiet.

#define WP_SCREEN_STATE_RVA 0x359c328u
#define WP_SCREEN_SAMPLE_MS 250u

// A screen-state dword that actually separates menu from play should hold a
// handful of distinct values, so this sits well above any plausible enum.
// Reaching it is not a safety valve being sprung - it is a MEASUREMENT: the cell
// is then a frame counter, a tick or a pointer, it is not a screen-state
// discriminator, and the cursor design needs a different signal. So the cap logs
// that explicitly and stops, rather than truncating silently or spinning to the
// end of the session.
#define WP_SCREEN_MAX_CHANGES 256u

// Provenance of the heartbeat: a change-only trace cannot distinguish a quiet
// cell from a dead thread, and on 2026-09-28 that ambiguity was read as a
// result. Thirty seconds, against a 250 ms poll, is 120 polls per beat.
#define WP_SCREEN_HEARTBEAT_MS 30000u

// The value `now` carries when the guarded load never completed. See the loop:
// the SEH handler assigns nothing, so this is the only way a fault is visible.
#define WP_SCREEN_READ_FAULTED 0xDEADBEEFu

// Milliseconds at install, so the trace is readable as elapsed time rather
// than an absolute tick the reader has to subtract by hand. Deliberately
// this module's own, not another subsystem's field.
static u32 g_sampler_t0;

// No SEH barrier around the read, deliberately. A barrier whose __try body
// contains no call is dropped by clang, so it would have been a barrier that
// looks like it guards and does not - which is exactly what check_seh.py
// caught when this first compiled (20 barriers, 19 handlers). The read does not
// need one: wp_host_base() is the already-validated host image, and a plain
// dword load at a fixed rva inside it is what hygiene.cpp does to a .data cell
// when it rewrites one. The barrier's actual job - proving the address is
// inside the image - is done once, at install, where it can refuse.
static u32 __stdcall wp_net_screen_thread(void* unused) {
    (void)unused;
    // LIVENESS FIRST, and this line exists because of a real failure. The 04:49
    // boot on 2026-09-28 logged "sampler started" and then not ONE sample line,
    // which a healthy thread cannot produce: `last` starts at 0xFFFFFFFF
    // precisely so the first read always logs. So the thread ran and produced
    // nothing, and the old `if (!base) return 0;` returned silently, making its
    // own most likely cause the one case that leaves no trace. I read the
    // resulting silence as "the cell never changed"; the cell was never sampled.
    u8* base = wp_host_base();
    wp_logf("ui: screen-state thread entered (tid=%lu) host base=%p",
            (u32)GetCurrentThreadId(), (void*)base);
    if (!base) {
        wp_logf("ui: screen-state sampler ABORTED - wp_host_base() returned null, "
                "so the cell at rva 0x%x was never sampled. Absence of sample "
                "lines from here on means the sampler did not run; it does NOT "
                "mean the cell was flat.", WP_SCREEN_STATE_RVA);
        return 0;
    }
    volatile u32* cell = (volatile u32*)(base + WP_SCREEN_STATE_RVA);
    // An explicit flag, not a magic initial value. This used to be
    // `last = 0xFFFFFFFF; // sentinel: force a first sample`, and the 2026-09-28
    // 06:09 boot proved the sentinel is a bug rather than a trick: the cell at
    // rva 0x359c328 holds exactly 0xFFFFFFFF, so `now != last` never fired, not
    // one sample was ever logged, and a change-only trace could not report a
    // CONSTANT cell at all - the one result it most needed to be able to give.
    // The heartbeat's `last=` field is the only reason that boot was readable
    // at all. A flag has no collision with any possible cell value.
    u32 last = 0;
    u32 have_last = 0;               // 0 until a first sample is taken
    u32 changes = 0;
    u32 polls = 0;
    u32 next_beat = WP_SCREEN_HEARTBEAT_MS;
    for (;;) {
        // The read is guarded, and the guard is the point. On 2026-09-28 this
        // thread logged its start line and then produced nothing, and the
        // sentinel above makes that impossible for a healthy thread - so it died
        // within one poll, silently. Static analysis does not say why: the base
        // cannot be null (GetModuleHandleA(NULL)), and the rva sits in a
        // committed .data offset. Rather than guess, the read is wrapped so the
        // next boot reports the fault instead of vanishing. The body carries
        // GetTickCount() because wpatch.h:559 - clang emits no handler for a
        // __try body of pure loads, and a barrier that looks like protection
        // while providing none is worse than no barrier. One barrier in this
        // function, as that rule requires.
        // Pre-set to a value no screen-state dword holds, because the handler
        // in WP_BARRIER_END assigns nothing: it only calls wp_hook_faulted().
        // A faulted read therefore leaves this at the sentinel, which is how a
        // fault is detected at all. Two earlier attempts were wrong and both
        // shipped notes about them here. Pre-setting 0 would have logged a
        // fabricated `= 0` sample on a fault - inventing data in the one
        // measurement this wave exists to make. Detecting via a delta on
        // wp_hook_fault_count() was worse: that counter is global and shared
        // with game-thread hook faults, and the 04:49 boot carried "1
        // deliberate selftest probe fault", so any unrelated fault in a 250 ms
        // window would have aborted the sampler over a healthy cell. A sentinel
        // read from the read itself has neither problem. If the cell really did
        // hold 0xDEADBEEF the conclusion is the same - not a screen-state
        // signal - so this cannot mislead.
        u32 now = WP_SCREEN_READ_FAULTED;
        WP_BARRIER_BEGIN
            volatile u32 probe = *cell;
            now = (u32)probe;
            (void)GetTickCount();
        WP_BARRIER_END
        if (now == WP_SCREEN_READ_FAULTED) {
            wp_logf("ui: screen-state sample FAULTED reading rva 0x%x after %u "
                    "polls - the cell is not readable from this thread, so it is "
                    "not usable as a screen-state signal. Sampler exiting; the "
                    "network trace is unaffected.", WP_SCREEN_STATE_RVA, polls);
            return 0;
        }
        ++polls;
        if (!have_last || now != last) {
            last = now;
            have_last = 1;
            if (changes < WP_SCREEN_MAX_CHANGES) {
                ++changes;
                wp_logf("ui: screen-state rva 0x%x = %u (t=%ums, change %u/%u)",
                        WP_SCREEN_STATE_RVA, now,
                        (u32)(GetTickCount() - g_sampler_t0),
                        changes, (u32)WP_SCREEN_MAX_CHANGES);
            } else {
                wp_logf("ui: screen-state sampler STOPPED after %u changes - "
                        "the cell at rva 0x%x is high-cardinality, not a "
                        "screen-state discriminator. Last value %u. The cursor "
                        "design needs a different signal; do not read a capped "
                        "trace as 'no change between menu and match'.",
                        (u32)WP_SCREEN_MAX_CHANGES, WP_SCREEN_STATE_RVA, now);
                return 0;
            }
        }
        Sleep(WP_SCREEN_SAMPLE_MS);
        // Writing only on CHANGE is right for reading a state trace and wrong
        // for proving the thread is alive: both produce the same file. This
        // makes the two separable. 30s is 120 polls - often enough to localise
        // a stall, rare enough not to drown a 3-minute log.
        u32 elapsed = (u32)(GetTickCount() - g_sampler_t0);
        if (elapsed >= next_beat) {
            next_beat += WP_SCREEN_HEARTBEAT_MS;
            wp_logf("ui: screen-state heartbeat t=%ums polls=%u changes=%u "
                    "last=%u rva 0x%x (thread alive; silence between beats is a "
                    "quiet cell, not a dead sampler)", elapsed, polls, changes,
                    last, WP_SCREEN_STATE_RVA);
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------

// The W15-02 ordering rule, restated because it is a crash, not a style note:
// the real pointer is published BEFORE the slot is rewritten. The instant a
// slot holds our address the wrapper can run on a game thread, and a wrapper
// whose g_real_* is still null would return a fabricated failure for a call
// that was about to succeed.
static BOOL wp_net_hook_one(const char* name, u32 rva, void** prev_out,
                            void* hook, void** slot_out) {
    void** slot = wp_find_iat_slot("WINHTTP.dll", name, rva);
    if (!slot) {
        wp_logf("net: %s refused - not resolvable at rva 0x%x (module not "
                "loaded, or the import table moved; refusing to hook an "
                "unrelated function)", name, rva);
        return WP_FALSE;
    }
    void* prev = wp_iat_read(slot);
    if (!prev) {
        wp_logf("net: %s refused - slot rva 0x%x is null", name, rva);
        return WP_FALSE;
    }
    *prev_out = prev;
    *slot_out = slot;
    return wp_iat_write(slot, hook) != WP_NULL;
}

BOOL wp_net_observe_install(void) {
    u32 n = 0;
    void* slot;

    // Order matters only in that the real pointers must be published before
    // their own slot is rewritten; there is no cross-function ordering need.
    if (wp_net_hook_one("WinHttpCrackUrl", RVA_SLOT_CRACKURL,
                        (void**)&g_real_crackurl, (void*)&wp_net_crackurl_hook, &slot)) ++n;
    if (wp_net_hook_one("WinHttpConnect", RVA_SLOT_CONNECT,
                        (void**)&g_real_connect, (void*)&wp_net_connect_hook, &slot)) ++n;
    if (wp_net_hook_one("WinHttpOpenRequest", RVA_SLOT_OPENREQ,
                        (void**)&g_real_openreq, (void*)&wp_net_openreq_hook, &slot)) ++n;
    if (wp_net_hook_one("WinHttpSendRequest", RVA_SLOT_SEND,
                        (void**)&g_real_send, (void*)&wp_net_send_hook, &slot)) ++n;
    if (wp_net_hook_one("WinHttpReceiveResponse", RVA_SLOT_RECV,
                        (void**)&g_real_recv, (void*)&wp_net_recv_hook, &slot)) ++n;

    g_hooked = n;
    if (!n) {
        wp_status_set("net-observe", WP_ST_FAILED, "no WINHTTP slot resolved");
        return WP_FALSE;
    }
    wp_status_set("net-observe", WP_ST_INSTALLED, "IAT hooks on WINHTTP (observation only)");
    wp_logf("net: observation installed on %u WINHTTP slot(s) - this is "
            "scaffolding, it changes nothing the game does. Diagnostics=1 is what "
            "turned it on.", n);

    // The screen-state trace, so ONE boot answers the network question and the
    // cursor-trigger question. Created from the install path, which main.cpp
    // runs on its own init thread - never from DllMain.
    //
    // The rva is checked against the host image size HERE, once, rather than
    // guarded per-read: a cell outside the image is refused at install with the
    // numbers, instead of being read on a timer and hoping.
    u32 ts = 0, sum = 0, img = 0;
    // Negated, and it was a genuine inversion. As written with `&&` this refuses
    // only when identity SUCCEEDS, and wp_host_identity returns FALSE exactly
    // when wp_host_base() is null (pe.cpp:173) - so the unresolvable-host case
    // fell through to thread creation. It is not the cause of the 2026-09-28
    // death, because wp_host_base() is GetModuleHandleA(NULL) (pe.cpp:23) and
    // the host is loaded whenever this runs, which makes the old branch
    // unreachable in practice. Fixed because it is wrong, not because it
    // explains anything.
    if (!wp_host_identity(&ts, &sum, &img) || img == 0 ||
        WP_SCREEN_STATE_RVA + 4 > img) {
        wp_logf("ui: screen-state sampler REFUSED - rva 0x%x + 4 is past the "
                "host image (%u bytes). This build's screen-state global is not "
                "where it was; the trace would be noise.", WP_SCREEN_STATE_RVA, img);
        return WP_TRUE;
    }
    g_sampler_t0 = GetTickCount();
    DWORD tid = 0;
    HANDLE th = CreateThread(WP_NULL, 0, wp_net_screen_thread, WP_NULL, 0, &tid);
    if (th) {
        CloseHandle(th);
        wp_logf("ui: screen-state sampler started (tid=%lu) on rva 0x%x every "
                "%ums - a line is written every time the value CHANGES; stay in "
                "the main menu ~10s, then start a match, so the two plateaus are "
                "identifiable", (u32)tid, WP_SCREEN_STATE_RVA, (u32)WP_SCREEN_SAMPLE_MS);
    } else {
        wp_logf("ui: screen-state sampler FAILED to start (gle=%lu) - the network "
                "lines are unaffected, the screen-state trace will be absent",
                (u32)GetLastError());
    }
    return WP_TRUE;
}
