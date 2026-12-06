// WPatch - logging and patch status.
//
// Every line is flushed as it is written. The retired project lost a boot's worth
// of evidence more than once because a buffered log was never flushed when the
// process died, and because a patch that was simply never reached looked
// identical to a patch that was deliberately switched off.
#include "wpatch.h"

typedef __builtin_va_list va_list;
#define va_start(v, l) __builtin_va_start(v, l)
#define va_end(v)      __builtin_va_end(v)
#define va_arg(v, t)   __builtin_va_arg(v, t)

static HANDLE g_log = WP_INVALID_HANDLE;
static i32    g_diag = 0;
static volatile i32 g_lock = 0;

static void lock_acquire(void) {
    while (__atomic_exchange_n(&g_lock, 1, __ATOMIC_ACQUIRE)) { /* spin */ }
}
static void lock_release(void) {
    __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE);
}

BOOL wp_log_is_open(void) { return g_log != WP_INVALID_HANDLE ? WP_TRUE : WP_FALSE; }
void wp_set_diagnostics(i32 on) { g_diag = on ? 1 : 0; }

BOOL wp_log_open(const char* path) {
    if (g_log != WP_INVALID_HANDLE) return WP_TRUE;
    if (!path || !path[0]) return WP_FALSE;
    // kCREATE_ALWAYS: a fresh log per launch, so a log always describes exactly
    // one boot and cannot be mistaken for a mixture of two.
    g_log = CreateFileA(path, WP_GENERIC_WRITE, WP_FILE_SHARE_READ, WP_NULL,
                        WP_CREATE_ALWAYS, 0, WP_NULL);
    return g_log != WP_INVALID_HANDLE ? WP_TRUE : WP_FALSE;
}

void wp_log_close(void) {
    if (g_log != WP_INVALID_HANDLE) {
        CloseHandle(g_log);
        g_log = WP_INVALID_HANDLE;
    }
}

// ---------------------------------------------------------------- formatter
static usize emit(char* out, usize cap, usize at, char c) {
    if (at + 1 < cap) out[at] = c;
    return at + 1;
}

static usize emit_str(char* out, usize cap, usize at, const char* s) {
    if (!s) s = "(null)";
    for (usize i = 0; s[i]; ++i) at = emit(out, cap, at, s[i]);
    return at;
}

static usize emit_hex(char* out, usize cap, usize at, u64 v, i32 digits) {
    static const char* D = "0123456789abcdef";
    char tmp[17];
    i32 n = 0;
    if (v == 0) { tmp[n++] = '0'; }
    while (v && n < 17) { tmp[n++] = D[v & 0xF]; v >>= 4; }
    while (n < digits && n < 17) tmp[n++] = '0';
    while (n > 0) at = emit(out, cap, at, tmp[--n]);
    return at;
}

static usize emit_dec(char* out, usize cap, usize at, i64 v) {
    char tmp[24];
    i32 n = 0;
    u64 mag;
    if (v < 0) { at = emit(out, cap, at, '-'); mag = (u64)(-(v + 1)) + 1ull; }
    else mag = (u64)v;
    if (mag == 0) tmp[n++] = '0';
    while (mag) { tmp[n++] = (char)('0' + (mag % 10)); mag /= 10; }
    while (n > 0) at = emit(out, cap, at, tmp[--n]);
    return at;
}

// Supported: %s %d %i %u %x %X %p %llu %lld %% and %S (quoted, escaped string).
// Width is honoured for %x %X %u: zero-padded when written with a leading 0
// ("%02x", which patches.cpp's byte-drift refusal line uses), space-padded
// otherwise. Width is NOT applied to %s %S %d %i or %p - no call site uses it
// there, and saying so here is better than silently differing from printf.
static usize wp_vformat(char* out, usize cap, const char* fmt, va_list ap) {
    usize at = 0;
    for (usize i = 0; fmt[i]; ++i) {
        if (fmt[i] != '%') { at = emit(out, cap, at, fmt[i]); continue; }
        ++i;
        // Field width. Until wave 16 this did not exist, so every "%02x" in a
        // format string printed ITSELF - including patches.cpp's byte-drift
        // refusal line, whose entire purpose is to name the bytes that moved.
        i32 width = 0;
        i32 zero = 0;
        if (fmt[i] == '0') { zero = 1; ++i; }
        while (fmt[i] >= '0' && fmt[i] <= '9') {
            width = width * 10 + (fmt[i] - '0');
            if (width > 32) width = 32;   // bounded: this writes into a fixed buffer
            ++i;
        }
        i32 lng = 0;
        while (fmt[i] == 'l') { ++lng; ++i; }
        char c = fmt[i];
        switch (c) {
        case 's': at = emit_str(out, cap, at, va_arg(ap, const char*)); break;
        case 'S': {
            at = emit(out, cap, at, '"');
            const char* s = va_arg(ap, const char*);
            if (!s) s = "(null)";
            for (usize k = 0; s[k]; ++k) {
                char ch = s[k];
                if (ch == '"' || ch == '\\') at = emit(out, cap, at, '\\');
                if (ch >= 32 && ch < 127) at = emit(out, cap, at, ch);
                else {
                    at = emit(out, cap, at, '\\'); at = emit(out, cap, at, 'x');
                    at = emit_hex(out, cap, at, (u8)ch, 2);
                }
            }
            at = emit(out, cap, at, '"');
            break;
        }
        case 'd': case 'i':
            at = emit_dec(out, cap, at, lng ? va_arg(ap, i64) : (i64)va_arg(ap, i32)); break;
        case 'u': {
            i64 v = lng ? (i64)va_arg(ap, u64) : (i64)(u32)va_arg(ap, u32);
            if (width > 0) {
                i32 have = (i32)emit_dec(WP_NULL, 0, 0, v);
                while (have < width) { at = emit(out, cap, at, zero ? '0' : ' '); ++have; }
            }
            at = emit_dec(out, cap, at, v);
            break;
        }
        case 'x': case 'X': {
            u64 v = lng ? va_arg(ap, u64) : (u64)(u32)va_arg(ap, u32);
            // Measure with a ZERO-CAPACITY emit: the emit helpers never touch the
            // buffer when cap is 0, so padding needs no second formatter and no
            // temporary string.
            if (width > 0 && !zero) {
                i32 have = (i32)emit_hex(WP_NULL, 0, 0, v, 0);
                while (have < width) { at = emit(out, cap, at, ' '); ++have; }
            }
            at = emit_hex(out, cap, at, v, zero ? width : 0);
            break;
        }
        case 'p':
            at = emit(out, cap, at, '0'); at = emit(out, cap, at, 'x');
            at = emit_hex(out, cap, at, (u64)(usize)va_arg(ap, void*), 16); break;
        case '%': at = emit(out, cap, at, '%'); break;
        default:
            at = emit(out, cap, at, '%'); at = emit(out, cap, at, c); break;
        }
    }
    if (cap) out[at < cap ? at : cap - 1] = 0;
    return at;
}

static void write_line(const char* line, usize n) {
    if (g_log == WP_INVALID_HANDLE) return;
    DWORD wrote = 0;
    WriteFile(g_log, line, (DWORD)n, &wrote, WP_NULL);
    static const char nl[2] = { '\r', '\n' };
    WriteFile(g_log, nl, 2, &wrote, WP_NULL);
}

void wp_logf(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    usize n = wp_vformat(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n >= sizeof(buf)) n = sizeof(buf) - 1;
    lock_acquire();
    write_line(buf, n);
    lock_release();
}

void wp_diagf(const char* fmt, ...) {
    if (!g_diag) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    usize n = wp_vformat(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n >= sizeof(buf)) n = sizeof(buf) - 1;
    lock_acquire();
    write_line(buf, n);
    lock_release();
}

usize wp_format(char* out, usize cap, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    usize n = wp_vformat(out, cap, fmt, ap);
    va_end(ap);
    return n;
}

// ------------------------------------------------------------ hook faults
static volatile i32 g_faults = 0;
static volatile i32 g_fault_reported = 0;
// Armed only while the selftest trips a fault on purpose, and scoped to the thread
// that armed it. A plain global flag absorbs any real hook fault that lands inside
// the probe window, and that window is reachable in a real session: the in-game
// selftest runs on the main thread while the game's own threads are still pumping
// frames through the hooks. Kept separate from g_faults so the session's real fault
// count stays a number that can be read at face value.
static volatile DWORD g_probe_tid = 0;
static volatile i32 g_probe_faults = 0;

void wp_fault_probe_begin(void) { __atomic_store_n(&g_probe_tid, GetCurrentThreadId(), __ATOMIC_RELEASE); }
void wp_fault_probe_end(void)   { __atomic_store_n(&g_probe_tid, 0, __ATOMIC_RELEASE); }
u32 wp_fault_probe_count(void)  { return (u32)__atomic_load_n(&g_probe_faults, __ATOMIC_RELAXED); }

void wp_hook_faulted(const char* file, i32 line) {
    DWORD armed = __atomic_load_n(&g_probe_tid, __ATOMIC_ACQUIRE);
    if (armed && armed == GetCurrentThreadId()) {
        __atomic_add_fetch(&g_probe_faults, 1, __ATOMIC_RELAXED);
        return;
    }
    __atomic_add_fetch(&g_faults, 1, __ATOMIC_RELAXED);
    // Report the first fault immediately, then stay quiet: a faulting hook can be
    // called tens of thousands of times per second and a log per fault would
    // itself become the failure. The count is reported at shutdown.
    if (__atomic_exchange_n(&g_fault_reported, 1, __ATOMIC_ACQ_REL) == 0) {
        // The file comes from the barrier that caught the fault. This used to say
        // "log.cpp" unconditionally while the line number came from whichever file
        // held the barrier, so a fault in a hook was reported against a file that
        // does not contain it.
        wp_logf("FAULT: a hook body raised an exception (first at %s:%d); "
                "the game was protected and the hook returned a safe value",
                file ? file : "(unknown)", line);
    }
}

u32 wp_hook_fault_count(void) { return (u32)__atomic_load_n(&g_faults, __ATOMIC_RELAXED); }

// ------------------------------------------------------------ patch status
struct WpStatusEntry { const char* what; WpStatus st; const char* detail; };
static WpStatusEntry g_status[24];
static u32 g_status_n = 0;

void wp_status_set(const char* what, WpStatus st, const char* detail) {
    lock_acquire();
    for (u32 i = 0; i < g_status_n; ++i) {
        if (g_status[i].what == what) {
            g_status[i].st = st; g_status[i].detail = detail;
            lock_release();
            return;
        }
    }
    if (g_status_n < 24) {
        g_status[g_status_n].what = what;
        g_status[g_status_n].st = st;
        g_status[g_status_n].detail = detail;
        g_status_n++;
    }
    lock_release();
}

static const char* status_word(WpStatus st) {
    switch (st) {
    case WP_ST_INSTALLED: return "installed";
    case WP_ST_OFF:       return "off";
    case WP_ST_FAILED:    return "FAILED";
    default:              return "NOT-TRIED";
    }
}

void wp_status_dump(void) {
    u32 installed = 0, off = 0, failed = 0, not_tried = 0;
    for (u32 i = 0; i < g_status_n; ++i) {
        const char* d = g_status[i].detail ? g_status[i].detail : "";
        wp_logf("status: %s = %s %s", g_status[i].what, status_word(g_status[i].st), d);
        switch (g_status[i].st) {
        case WP_ST_INSTALLED: ++installed; break;
        case WP_ST_OFF:       ++off;       break;
        case WP_ST_FAILED:    ++failed;    break;
        default:              ++not_tried; break;
        }
    }
    wp_logf("status totals: %u installed, %u off, %u failed, %u NOT-TRIED",
            installed, off, failed, not_tried);
    if (not_tried) {
        // A patch that never reached its install block is a defect, not a
        // configuration choice. Say so where it cannot be missed.
        wp_logf("status WARNING: %u patch(es) were never reached - that is a defect, "
                "not a setting", not_tried);
    }
}
