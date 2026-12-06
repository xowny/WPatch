// WPatch - memory-batch patch modules (VERIFIED_SITES.md sections E2, E1,
// D1). Three fixes in one file:
//
//   E2 E2_MOVESDB - moves-DB slab init: drop the redundant per-slab ctor
//      loop, keep the surviving full-region memsets (4x5B NOP).
//   E1 E1_TSPE    - 'Tspe' event-object leak: ctor head detour with gate
//      prediction; cache plus deleting-dtor free, bounded to one dropped
//      object per event entity.
//   D1 D1_OODLE   - Oodle-package lock narrowing: wrapper head detour,
//      caller-gated release/re-acquire of the package critical section
//      around the pure OodleLZ_Decompress call.
//
// All addresses, byte expectations and behavioral proofs come from
// VERIFIED_SITES.md; see the per-section comments for the site reasoning.
#include "patches.h"
#include "memory.h"

// MSVC SEH: the file-level rule from patches.cpp applies here too - the
// __try/__except behind WP_BARRIER is a language extension clang only
// accepts for the MSVC target, and this pragma keeps -Wpedantic quiet
// about the tokens.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

// --------------------------------------------------------------------- E2 ---
// Moves-DB redundant ctor-loop drop - E2_MOVESDB (VERIFIED_SITES E2, audit
// id MA-02).
//
// FUN_141634940 initializes the moves database: two slab families, 30 slabs
// x 0x18b0 = 0x2e4a0 bytes and 28 slabs x 0x18b0 = 0x2b340 bytes, each
// allocated up front and then initialized per-slab. The raw instruction
// order - which FLIPS the original audit assumption (VERIFIED_SITES E2
// (c)) - is:
//
//   alloc whole region
//     -> per-slab loop: ctor FUN_1406bff30 + sub-init FUN_1402eaeb0
//     -> FULL-REGION MEMSET LAST (calls @0x141634a95 / 0x141634ba1)
//
// The ctor writes NON-ZERO constants (0xffffffff @+0xc/+0x14/+0x1c/+0x290,
// 0x32323232 @+0x1ba, *param=4, 0xffff0000 @0x24, DAT_14359c328 defaults)
// and FUN_1402eaeb0 clears slab+0x2c8 plus 3x32B vector ctors @+0x156c -
// and the final full-region memset ERASES ALL OF IT. So the memset is the
// surviving pass that produces the observable final state, and the ctor
// loop is pure redundant work: the final memory is all-zero either way, by
// construction, because every one of the four calls writes only inside the
// slab region its family's memset covers.
//
// We therefore NOP the four ctor-loop CALL sites (5-byte direct rel32
// each, no RIP-relative operands anywhere near them - VERIFIED_SITES E2
// (f)) and NEVER touch the memsets at rva 0x1634a95 / 0x1634ba1: those are
// the pass that must keep running. NOPing a memset instead would leave the
// garbage non-zero ctor values in place - a semantics change, which is
// why the original "drop the memset" idea was rejected.
//
// The four sites are independent; a refusal on one does not roll back the
// others (each NOP is idempotent and boot-only, and a partial install with
// a FAILED status is diagnosable from the log - no rollback machinery is
// warranted for four straight-line NOPs).

typedef struct {
    u32         rva;
    u8          expected[5];
    const char* name;
} WpMeE2Site;

// Verified against the shipped exe (VERIFIED_SITES E2 (b)):
//   a: family-1 ctor      call -> FUN_1406bff30
//   b: family-1 sub-init  call -> FUN_1402eaeb0
//   c: family-2 ctor      call -> FUN_1406bff30
//   d: family-2 sub-init  call -> FUN_1402eaeb0
static const WpMeE2Site WP_ME_E2_SITES[4] = {
    { 0x1634a69u, { 0xe8, 0xc2, 0xb4, 0x08, 0xff }, "a" },
    { 0x1634a75u, { 0xe8, 0x36, 0x64, 0xcb, 0xfe }, "b" },
    { 0x1634b75u, { 0xe8, 0xb6, 0xb3, 0x08, 0xff }, "c" },
    { 0x1634b81u, { 0xe8, 0x2a, 0x63, 0xcb, 0xfe }, "d" },
};

BOOL wp_patch_e2_install(const WpConfig* cfg) {
    if (!cfg || !cfg->fix_moves_init) {
        wp_status_set("E2_movesdb", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    u32 ok = 0;
    u32 failed_mask = 0;
    for (u32 i = 0; i < (u32)(sizeof(WP_ME_E2_SITES) / sizeof(WP_ME_E2_SITES[0])); ++i) {
        const WpMeE2Site* s = &WP_ME_E2_SITES[i];
        if (wp_patch_nop(s->rva, s->expected, 5, 5)) {
            ++ok;
        } else {
            failed_mask |= (1u << i);
            wp_logf("patch: E2_MOVESDB site %s refused (rva 0x%x) - bytes drifted",
                    s->name, s->rva);
        }
    }
    if (ok == 4) {
        wp_status_set("E2_movesdb", WP_ST_INSTALLED,
                      "4 ctor-loop calls NOPed; memset survives");
        wp_logf("patch: E2_MOVESDB installed - ctor-loop calls NOPed at rva "
                "0x1634a69/0x1634a75/0x1634b75/0x1634b81; memsets at "
                "0x1634a95/0x1634ba1 untouched (surviving pass)");
        return WP_TRUE;
    }
    const char* detail = "multiple ctor-loop sites drifted (see log)";
    if (failed_mask == 1u << 0)      detail = "site a (rva 0x1634a69) drifted";
    else if (failed_mask == 1u << 1) detail = "site b (rva 0x1634a75) drifted";
    else if (failed_mask == 1u << 2) detail = "site c (rva 0x1634b75) drifted";
    else if (failed_mask == 1u << 3) detail = "site d (rva 0x1634b81) drifted";
    wp_status_set("E2_movesdb", WP_ST_FAILED, detail);
    return WP_FALSE;
}

// --------------------------------------------------------------------- E1 ---
// 'Tspe' event-object leak fix - E1_TSPE (VERIFIED_SITES E1, audit MA-01).
//
// The leak. Three sites, all the same shape: pool-alloc a 0xc0 'Tspe'
// object (FUN_140271e50), TEST RAX/JE skip, ctor CALL FUN_1409e4190(obj,
// ent), then a gate:
//
//   A: FUN_14078f4b0  alloc @0x14078fd7f  ctor @0x14078fd94  gate @0x14078fda3
//   B: FUN_14078f4b0  alloc @0x14078ff48  ctor @0x14078ff5d  gate @0x14078ff6c
//   C: FUN_1409e4350  alloc @0x1409e4760  ctor @0x1409e4775  gate @0x1409e4784
//
// The gate (identical at all three) reads fields of the ent handed to the
// ctor (VERIFIED_SITES E1 (c)):
//
//   MOV RCX,[ent+0x4dd8]          ; the listener
//   TEST RCX,RCX / JE skip-vcall  ; no listener -> skip
//   CMP dword [ent+0x4e08],0
//   JNE skip-vcall                ; torn down  -> skip
//   vcall listener->vt[2](obj)    ; slot 2 = +0x10, FUN_141c72de0
//
// When the gate fails, the freshly built object is simply never stored -
// there is no free path anywhere in these functions. FUN_14078f4b0 is the
// recurring match-event dispatcher (28 callers, two alloc+ctor blocks per
// pass) and FUN_1409e4350 runs a 64-slot swap-partner scan; both are
// per-match, per-event cadence, so dropped objects accumulate without
// bound. Corpus-wide the ctor has exactly these three callers.
//
// Engine constraint: head detours only - the alloc+gate flow at the sites
// cannot be restructured, so the fix lives on the ctor FUN_1409e4190
// itself (RVA 0x9e4190; its 15-byte prologue is register/stack-only and
// relocation-free, VERIFIED_SITES E1 (f)).
//
// Why NOT plain Path 1 (cache + reuse on any re-request): the gate-pass
// vcall hands the object to listener code that RETAINS it - FUN_141c72de0
// inserts the object into a doubly-linked list (*(prev+0x48)=obj;
// *(obj+0x40)=prev). An object handed out on a PASSING gate is
// game-retained; treating it as private cache would be the retention
// hazard. Path 1 is dead; the gate must be predicted.
//
// The amended gate-prediction variant (this implementation):
//   1. ALWAYS run the real ctor first: the ent side effects
//      (ent+0x1aad=1, ent+0x1489=1) must happen on every request, pass or
//      drop, and the object must be genuinely constructed. The ctor
//      returns obj, so the trampoline result is the fresh object.
//   2. Read the two gate fields on the ent: predicted PASS =
//      listener != NULL && torn == 0. The prediction is exact - the site's
//      gate read is ~10 instructions after this hook returns with ZERO
//      calls in between, and no cross-thread writer of either field
//      exists (proof (b) below).
//   3. Predicted PASS: return the fresh object, touch nothing. The site
//      hands it to the retaining listener - stock behavior.
//   4. Predicted FAIL: the site will DROP the fresh object (proof (d):
//      the post-gate code never reads the object pointer). On the first
//      drop for an ent, cache (ent -> fresh) and return it. On a
//      re-request for an already-cached ent, free the FRESH object via
//      the deleting dtor and return the CACHED pointer, keeping the cache
//      entry (it is the pointer previously handed out; freeing it would be
//      the retention hazard). Net: one dropped object per distinct ent,
//      then steady state - allocation growth stops.
//
// Proofs (corpus + exe, VERIFIED_SITES E1 and this batch's confirmations):
// (a) Free primitive: the deleting dtor is vtable 0x142e24f78 slot 4
//     (+0x20) = FUN_1409e4220 (exe-verified). Called as vt[4](obj, 1) it
//     restores the vtable, clears ent+0x1aad, unhooks the listener,
//     destructs, and returns the 0xc0 block to the gameplay pool (slot-2
//     free via the pool resolver, 0xdd poison fill in FUN_14028f550).
//     ent+0x1aad has ZERO readers corpus-wide - only the ctor writes 1
//     (@0x1409e41ee) and this dtor writes 0 (@0x1409e4249) - so freeing a
//     freshly built object merely reverts the ctor's own inert flag write.
// (b) Prediction freshness: exactly 5 corpus writers of [x+0x4dd8]
//     (@0x140582bdd, 0x1405836fe, 0x14058374b, 0x1405837ed, 0x1409fdfd7,
//     0x1411ae058 - six stores across five functions) and 3 ent-family
//     writers of [x+0x4e08] (@0x140582fb9=EDI, 0x14058370e=0,
//     0x140583792=1); every writer sits in main-thread gameplay vtable
//     dispatch, none in the game's 10 CreateThread thread roots. The 8
//     other [x+0x4e08] writers touch a different struct family (they
//     never co-reference the ent-signature offsets 0x4dd8/0x27dc/0x1660/
//     0x4df8/0x1aad/0x4db8). The gate CAN legitimately pass later for the
//     same ent - FUN_1405836e0 re-creates the listener and zeroes
//     [ent+0x4e08], FUN_140583780 tears it down - which the PASS branch
//     handles by always using a fresh object there.
// (c) Substitution channel: all three sites consume the ctor's RAX return
//     directly (A: MOV RDX,RAX @0x14078fd99; B: MOV RDX,RAX @0x14078ff62;
//     C: MOV R12,RAX @0x1409e477a). The [RSP+0x30] spill slots are
//     alloc-spill writes that are never read back - there is no stack-slot
//     reload that could bypass the substituted return value.
// (d) Drop-path isolation: after a failed gate none of the three sites
//     reads the object pointer again (byte-array ops, unrelated calls,
//     XMM math, reloads of other values; the R12 uses in FUN_1409e4350
//     are all accounted for). The dropped object is provably private -
//     which is what makes both the free-on-re-request and the eviction
//     free below safe.
//
// The cache: 32 slots, zero-initialized .bss, linear probe by ent, never
// stores ent==NULL. Single-writer: the ctor is reached only from the three
// sites, all main-thread gameplay dispatch (proof (b)), so the cache needs
// no lock of its own. On a full cache, round-robin evict: the evicted
// object is a dropped, never-retained object (proof (d)), safe to free
// before its slot is reused.
//
// Latent upstream bug at site C, recorded verbatim from VERIFIED_SITES E1
// (d), deliberately NOT fixed here: "at site C (0x1409e4350) the vcall arg
// on the alloc-fail path is R12 - `XOR R12D,R12D` @0x1409e44b6 then `POP
// R12` @0x1409e45c3 restores garbage - while sites A/B pass RAX (=0,
// defined). Report upstream; not WPatch's scope."
//
// Fault posture: one barrier wraps the whole body; a fault anywhere runs
// wp_hook_faulted and returns with the cache untouched - worst case is
// the game's original leak behavior. No wp_logf in this hot hook (it runs
// per match event); the rare reuse path gets one diag-gated line.

#define WP_ME_E1_CTOR_RVA      0x9e4190u   // FUN_1409e4190 ('Tspe' ctor)
#define WP_ME_E1_VTABLE_RVA    0x2e24f78u  // PTR_FUN_142e24f78 ('Tspe' vtable)
#define WP_ME_E1_OFF_LISTENER  0x4dd8u     // [ent+0x4dd8] gate: listener ptr
#define WP_ME_E1_OFF_TORN      0x4e08u     // [ent+0x4e08] gate: teardown flag
#define WP_ME_E1_SLOTS         32u

typedef struct {
    void* ent;   // the gate entity this slot caches a dropped object for
    void* obj;   // a 'Tspe' object the site DROPPED (gate failed): private
} WpMeE1Slot;

static WpMeE1Slot s_e1_slots[WP_ME_E1_SLOTS];
static u32 s_e1_evict_next;
static void* (__stdcall* wp_me_e1_orig)(void* obj, void* ent);

// Free a private (dropped, never game-retained) 'Tspe' object through its
// deleting dtor. Identity-check the vtable first: it is the strongest
// available proof that the block really is a ctor-produced 'Tspe' (nothing
// on the drop path rewrites it, proof (d)). On mismatch, leak the one
// object rather than call a foreign dtor - a bounded leak beats a
// corrupting free. Runs inside the caller's barrier.
static void wp_me_e1_free(void* obj) {
    if (!obj) return;
    void** vt = *(void***)obj;
    if (vt != (void**)(wp_host_base() + WP_ME_E1_VTABLE_RVA)) return;
    ((void (__stdcall*)(void*, u64))vt[4])(obj, (u64)1);
}

static void* __stdcall wp_me_e1_hook(void* obj, void* ent) {
    // Transient guard: between arming the detour and the installer's orig
    // assignment there is a small window where the hook is reachable
    // without a trampoline. There is then no way to run the real ctor
    // (calling the detoured address would recurse into this hook), so the
    // least-harm exit is to return the raw object untouched - no gate
    // prediction, no cache writes, no frees, cache stays pristine.
    if (!wp_me_e1_orig) return obj;
    // Result-variable-after-barrier: nothing inside the __try returns.
    void* r = obj;
    WP_BARRIER_BEGIN
        // Step 1: ALWAYS run the real ctor - ent side effects must happen
        // on every request, and the object must be genuinely constructed.
        // The ctor returns obj, so the trampoline result is the fresh one.
        void* fresh = wp_me_e1_orig(obj, ent);
        r = fresh;
        if (ent && fresh) {
            // Step 2: predict the site's gate (exact - see proof (b)).
            void* listener = *(void**)((u8*)ent + WP_ME_E1_OFF_LISTENER);
            u32 torn = *(u32*)((u8*)ent + WP_ME_E1_OFF_TORN);
            if (!listener || torn) {
                // Predicted FAIL: the site will drop `fresh` (proof (d)).
                WpMeE1Slot* hit = WP_NULL;
                WpMeE1Slot* slot = WP_NULL;
                for (u32 i = 0; i < WP_ME_E1_SLOTS; ++i) {
                    if (s_e1_slots[i].ent == ent) { hit = &s_e1_slots[i]; break; }
                    if (!slot && !s_e1_slots[i].ent) slot = &s_e1_slots[i];
                }
                if (hit) {
                    // Re-request for a cached ent: free the fresh object,
                    // hand back the cached one, KEEP the entry (it is the
                    // pointer previously handed out via RAX; freeing it
                    // would be the retention hazard).
                    wp_me_e1_free(fresh);
                    r = hit->obj;
                    wp_diagf("E1_TSPE reuse %p (freed fresh %p)", r, fresh);
                } else {
                    // First drop for this ent: remember it and hand it out.
                    if (!slot) {
                        // Cache full: round-robin evict. The evicted object
                        // is dropped/private (proof (d)) - safe to free.
                        slot = &s_e1_slots[s_e1_evict_next];
                        s_e1_evict_next += 1;
                        if (s_e1_evict_next >= WP_ME_E1_SLOTS) s_e1_evict_next = 0;
                        wp_me_e1_free(slot->obj);
                    }
                    slot->ent = ent;
                    slot->obj = fresh;
                }
            }
            // else predicted PASS: the site hands `fresh` to the retaining
            // listener (FUN_141c72de0 linked-list insert). Do NOT touch the
            // cache - a cached object must never be freed or reused across
            // a passing gate. This branch is exactly why Path 1 died.
        }
    WP_BARRIER_END
    return r;
}

BOOL wp_patch_e1_install(const WpConfig* cfg) {
    if (!cfg || !cfg->fix_event_leak) {
        wp_status_set("E1_tspe", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    void* tramp = WP_NULL;
    if (!wp_patch_detour(WP_ME_E1_CTOR_RVA, (void*)&wp_me_e1_hook, &tramp)) {
        wp_status_set("E1_tspe", WP_ST_FAILED,
                      "ctor head detour refused (rva 0x9e4190) - bytes drifted");
        return WP_FALSE;
    }
    wp_me_e1_orig = (void* (__stdcall*)(void*, void*))tramp;
    wp_status_set("E1_tspe", WP_ST_INSTALLED, "cache+free fix");
    wp_logf("patch: E1_TSPE installed - ctor detour at rva 0x9e4190, "
            "gate-prediction drop cache (32 slots), deleting-dtor free");
    return WP_TRUE;
}

// --------------------------------------------------------------------- D1 ---
// Oodle decompress lock narrowing - D1_OODLE (VERIFIED_SITES D1, audit id
// UIL-03).
//
// FUN_140de7cf0 (package cache fill) holds the wide critical section
// DAT_14389b958 (pointer cell DAT_14389b950) across its whole body -
// including its call to FUN_140278af0 @0x140de7f36, which is a pure
// wrapper: exactly OodleLZ_Decompress(src, src_len, dst, dst_len, 1, 0,
// 0, 0, 0, 0, 0, 0, 0, 3) and nothing else (corpus-confirmed; sole callee
// OodleLZ_Decompress, sole caller FUN_140de7cf0). The engine only does
// head detours, so the lock split is expressed on the WRAPPER (RVA
// 0x278af0): release the CS around the decompress and re-acquire before
// returning - but ONLY for the one caller that holds the lock, gated by
// return address == 0x140de7f3b (the instruction after the CALL; the next
// bytes there are the TEST RSI,RSI, exe-verified).
//
// Why the split is sound (VERIFIED_SITES D1 (d)/(f)):
//   * The INC/DEC counter pairing ([0x14389b980]: INC @0x140de7d2a before
//     the protected body, DEC @0x140de7f5e before the leave window) stays
//     OUTSIDE our split window - the counter transitions remain under the
//     lock, as the original code intends.
//   * The genuinely shared mutable state under the wide lock is only the
//     hash-cache table DAT_1435d48b0; the allocator FUN_140294760 takes
//     its OWN CS (DAT_1436d5bd0), so allocation stays thread-safe without
//     the wide lock. OodleLZ_Decompress is pure.
//   * The 13 sibling functions sharing DAT_14389b958 stay consistent
//     because the lock OBJECT is untouched - we only release/re-acquire
//     it around a pure call, from inside one of its legitimate holders.
//
// Windows left in place (the caller's own; both run outside our window):
//   enter @0x140de7d1d `48 8b 0d 2c 3c ab 02  ff 15 36 54 b9 01`
//   leave  @0x140de7f64 `48 8b 0d e5 39 ab 02  ff 15 df 51 b9 01`
//     (preceded by the DEC @0x140de7f5e). Our re-enter restores the
//     "caller holds the lock once" invariant so the caller's own DEC+Leave
//     balances after we return.
//
// Fault posture: a fault inside the window is caught by the barrier
// (wp_hook_faulted fires); the fallback then re-enters the CS if it was
// left and runs the decompress unguarded. Every exit is lock-balanced
// (fault before our Leave -> nothing to re-enter; fault after our Leave ->
// re-enter). The caller DISCARDS the wrapper's return value entirely - it
// keeps using RSI, the pre-alloc source, everywhere after the call - so a
// zero/stale fallback return is inert. Worst case is the original
// fully-locked behavior. No logging in this hot hook.
//
// EnterCriticalSection/LeaveCriticalSection are not on wpatch.h's declared
// surface: per the new-WinAPI rule they are resolved through
// GetProcAddress at install time (the wp_flush_icache pattern from
// patches.cpp), never as new imports.

#define WP_ME_D1_WRAPPER_RVA     0x278af0u   // FUN_140278af0 (pure wrapper)
#define WP_ME_D1_CALLER_RET_RVA 0xde7f3bu    // RA of the gated call site
#define WP_ME_D1_CS_CELL_RVA     0x389b950u   // DAT_14389b950: CS pointer cell
#define WP_ME_D1_LOG_EVERY 64u
static u32 s_d1_calls;


static i64 (__stdcall* wp_me_d1_orig)(void* src, u32 src_len, void* dst, u32 dst_len);
static void (__stdcall* wp_me_enter_cs)(void* cs);
static void (__stdcall* wp_me_leave_cs)(void* cs);
// --------------------------------------------------------- D1 plaintext dump -
// Diagnostics for the Big Show roster work (section 53). The wrapper's
// dst/dst_len ARE the decompressed bytes the game is about to consume, so
// dumping them here yields a decoded .jsfb with no codec, no Oodle family
// support, and no inferred record layout - the layout becomes a measurement.
//
// Three bounds, because this hook is on the game's hot decompress path:
//   * default OFF (DumpDecodedOodle=0), so nothing changes for a normal boot
//   * a size floor, so the hundreds of small per-asset streams are skipped
//     and only table-sized payloads are captured
//   * a hard file-count cap, so a long session cannot fill the disk
//
// The write happens OUTSIDE the barrier, after the lock is re-acquired, so a
// slow disk can never be observed inside the critical-section window.
#define WP_ME_D1_DUMP_MIN   65536u   // skip per-asset streams
#define WP_ME_D1_DUMP_MAX   512u     // hard cap on ORDINARY files per session

// A WANTED table payload is dumped REGARDLESS of both the cap and the size
// floor. The cap exists so a long session cannot fill the disk, and the floor
// exists so the hundreds of small per-asset streams are skipped, but this boot
// exists to produce specific files and bakedfile00 alone carries 4005 .mdl rows
// plus 17,499 .jsfb. A plain cap or floor can be exhausted, or fall below the
// target, and the failure is SILENT: a missing dump file is indistinguishable
// from a hook that never fired.
//
// The floor was the live instance of that. It is 65536, and 18 of these 66
// wanted payloads are SMALLER than it - including the two tables whose names
// say they are the character registry:
//     Roster/PlayerDefaultRoster.jsfb              612 B
//     UI/Projects/2K21_CHARACTER_SELECT/EntryOrder.jsfb  9040 B
// Both would have been dropped without a trace, and the boot is the scarce
// resource. So the wanted set bypasses the floor, not just the cap.
//
// These are the decompressed lengths measured off the shipped row tables
// (every Roster/*.jsfb and every 2K21_CHARACTER_SELECT/*.jsfb in bakedfile00
// and bakedfile60), so a hit is exact rather than a guess - and the equality is
// on a value the game itself supplies as dst_len, not on anything inferred
// here. 0 is absent: a row with no usize is stored, not decompressed, so the
// game never passes it here. bakedfile60 holds the same tables at different
// sizes (they are two patch revisions, 5,802 of 19,074 shared paths differ),
// so both revisions are listed rather than one.
static const u32 WP_ME_D1_WANT_DST[] = {
    316u, 320u, 612u, 640u, 664u, 816u,
    4112u, 8688u, 9040u, 23684u, 23940u, 25788u,
    29256u, 31200u, 64792u, 66688u, 111032u, 147352u,
    150016u, 153976u, 158176u, 245576u, 350944u, 357488u,
    375224u, 407000u, 458648u, 554936u, 564472u, 672160u,
    798288u, 798680u, 810912u, 811304u, 962704u, 991272u,
    1005808u, 1021688u, 1022232u, 1037352u, 1037896u, 1099152u,
    1245216u, 1246112u, 1263920u, 1264816u, 1346536u, 1347480u,
    1347936u, 1366648u, 1367584u, 1367984u, 1368048u, 1388424u,
    1400976u, 1521336u, 1542416u, 1542920u, 1751840u, 1754392u,
    1777488u, 1780032u, 1801856u, 1828080u, 2355248u, 2405560u,
};
#define WP_ME_D1_WANT_N ((u32)(sizeof(WP_ME_D1_WANT_DST) / sizeof(WP_ME_D1_WANT_DST[0])))

static BOOL     s_d1_dump;
static u32      s_d1_dump_n;    // filename index: monotonic, NOT capped
static u32      s_d1_dump_ord;  // ORDINARY payloads - this is what the cap bounds
static BOOL     s_d1_dump_capped;   // truncation announced exactly once
static BOOL     s_d1_dump_ioerr;    // first failed create/write, announced once
// A capped call log, so ONE boot answers the question the dump cannot: does
// a wanted table actually arrive through this wrapper, and if not, which caller
// and what size. Without it, "no files" is ambiguous between the flag never
// arming, the table not coming through this path, and the decompress never
// happening at all -- three causes, one symptom, and a second user-owned boot
// to tell them apart. Note the floor is no longer one of the candidate causes
// for a WANTED size, because wanted payloads bypass it. Defined after the
// constants and the s_d1_dump it reads.
static void wp_me_d1_logcall(u32 src_len, u32 dst_len, BOOL gated) {
    if (!s_d1_dump) return;
    s_d1_calls += 1;
    if ((s_d1_calls % WP_ME_D1_LOG_EVERY) == 0 ||
        dst_len >= WP_ME_D1_DUMP_MIN) {
        wp_logf("D1_OODLE call #%u src=%u dst=%u gated=%d",
                s_d1_calls, src_len, dst_len, gated ? 1 : 0);
    }
}

static BOOL wp_me_d1_wanted(u32 dst_len) {
    for (u32 i = 0; i < WP_ME_D1_WANT_N; ++i) {
        if (WP_ME_D1_WANT_DST[i] == dst_len) return WP_TRUE;
    }
    return WP_FALSE;
}

// src_len and want_len are carried so a dump is IDENTIFIABLE, not merely
// present. want_len is the dst_len the game itself passed down - the value the
// wanted set is defined against, since the wanted set was measured off the
// container's usize column - and dst_len is the decoder's own return. They are
// normally equal; matching on EITHER means a decoder that returns something
// other than the declared length still cannot slip past the wanted test.
//
// Why this is load-bearing rather than tidier: dst_len alone does not identify
// a dump. 2K23's Roster/PlayerDefaultRoster.jsfb is 612 B and the first16 bytes
// cannot help either, because no 2K23 row can be decoded offline to learn what
// its head should be. So a 612-byte dump would arrive indistinguishable from
// every other 612-byte payload and the boot would not resolve which file is the
// registry. The pair (src_len, dst_len) IS the row's (size-24, usize), and both
// columns are known for every wanted row, so it identifies each dump exactly.
// Both are logged on the dump line, alongside the filename.
static void wp_me_d1_dump(const void* dst, u32 dst_len, u32 src_len, u32 want_len) {
    if (!s_d1_dump || !dst) return;
    // The wanted set is resolved BEFORE the floor, and bypasses it. Testing the
    // floor first is the bug this replaces: it silently discarded every wanted
    // payload under 65536 B, which is 18 of 66 and includes both candidate
    // character registries.
    const BOOL wanted = wp_me_d1_wanted(dst_len) || wp_me_d1_wanted(want_len);
    if (!wanted && dst_len < WP_ME_D1_DUMP_MIN) return;
    if (!wanted && s_d1_dump_ord >= WP_ME_D1_DUMP_MAX) {
        // Announce truncation exactly once. A dump set that just stops
        // is the failure mode this whole diagnostic exists to avoid.
        if (!s_d1_dump_capped) {
            s_d1_dump_capped = WP_TRUE;
            wp_logf("D1_OODLE dump: ordinary cap %u reached - payloads >=%u B that are NOT in the %u-entry wanted set are now SKIPPED. All %u wanted sizes still dump regardless of size or cap.",
                    WP_ME_D1_DUMP_MAX, WP_ME_D1_DUMP_MIN,
                    WP_ME_D1_WANT_N, WP_ME_D1_WANT_N);
        }
        return;
    }
    // wp_host_dir + wp_join_path, NOT a bare relative name: a Steam launch
    // does not guarantee the process CWD is the install dir, and a file the
    // user cannot locate is indistinguishable from a hook that did not fire.
    // There is no snprintf on this project's surface (it avoids the CRT), so
    // the index digits are written by hand; WP_ME_D1_DUMP_MAX is 512, so
    // form. It is VARIABLE width because a fixed 3-digit form wraps at
    // n >= 1000 and would then reopen wp_oodle_000.bin, overwriting dump 0.
    // The index is deliberately NOT the capped counter: wanted payloads
    // bypass the cap, so they can push it past any number the cap
    // implies. Worst case 9 + 10 + 4 + 1 = 24 bytes into leaf[32].
    char dir[512];
    char leaf[32];
    char name[640];
    const char* pre = "wp_oodle_";
    const char* suf = ".bin";
    u32 k = 0;
    while (*pre) leaf[k++] = *pre++;
    u32 n = s_d1_dump_n;
    char num[12];
    u32 nn = n, nd = 0;
    do { num[nd++] = (char)('0' + (nn % 10u)); nn /= 10u; } while (nn);
    while (nd) leaf[k++] = num[--nd];
    while (*suf) leaf[k++] = *suf++;
    leaf[k] = 0;
    if (!wp_host_dir(dir, sizeof(dir))) { dir[0] = '.'; dir[1] = 0; }
    if (!wp_join_path(name, sizeof(name), dir, leaf)) {
        // A path that cannot be built is a missing dump, which is the one
        // outcome this diagnostic exists to make visible.
        if (!s_d1_dump_ioerr) {
            s_d1_dump_ioerr = WP_TRUE;
            wp_logf("D1_OODLE dump: FAILED to build a path for leaf %s - this payload was NOT captured.", leaf);
        }
        return;
    }
    HANDLE h = CreateFileA(name, WP_GENERIC_WRITE, WP_FILE_SHARE_READ,
                           WP_NULL, WP_CREATE_ALWAYS, 0, WP_NULL);
    if (h == WP_INVALID_HANDLE) {
        if (!s_d1_dump_ioerr) {
            s_d1_dump_ioerr = WP_TRUE;
            wp_logf("D1_OODLE dump: CreateFileA refused %s (win32 %u) - this payload was NOT captured.", name, (unsigned)GetLastError());
        }
        return;
    }
    DWORD wrote = 0;
    BOOL wrote_ok = WriteFile(h, dst, dst_len, &wrote, WP_NULL) != WP_FALSE;
    CloseHandle(h);
    s_d1_dump_n += 1;
    if (!wanted) s_d1_dump_ord += 1;
    // A short write is worse than no file: it looks like a successful
    // capture of a smaller payload. Say so explicitly.
    if (!wrote_ok || wrote != dst_len) {
        if (!s_d1_dump_ioerr) {
            s_d1_dump_ioerr = WP_TRUE;
            wp_logf("D1_OODLE dump: SHORT WRITE on %s - %u of %u bytes. Treat this file as TRUNCATED.", name, (unsigned)wrote, (unsigned)dst_len);
        }
        return;
    }
    // src/dst is the row's (size-24, usize) and is what identifies this file;
    // first16 is a secondary hint only, because no 2K23 row can be decoded
    // offline to know what its head ought to be.
    wp_logf("D1_OODLE dump: %s  src=%u dst=%u declared_dst=%u  %u bytes  (first16 %02x%02x%02x%02x "
            "%02x%02x%02x%02x %02x%02x%02x%02x %02x%02x%02x%02x)",
            name, src_len, dst_len, want_len, wrote,
            ((const u8*)dst)[0], ((const u8*)dst)[1], ((const u8*)dst)[2],
            ((const u8*)dst)[3], ((const u8*)dst)[4], ((const u8*)dst)[5],
            ((const u8*)dst)[6], ((const u8*)dst)[7], ((const u8*)dst)[8],
            ((const u8*)dst)[9], ((const u8*)dst)[10], ((const u8*)dst)[11],
            ((const u8*)dst)[12], ((const u8*)dst)[13], ((const u8*)dst)[14],
            ((const u8*)dst)[15]);
}

static i64 __stdcall wp_me_d1_hook(void* src, u32 src_len, void* dst, u32 dst_len) {
    // Caller gate FIRST: only the FUN_140de7cf0 call site (return address
    // 0x140de7f3b) runs under the lock. Every other caller gets the plain
    // trampoline - original behavior, no lock manipulation. The orig
    // pointer is assigned by the installer immediately after arming the
    // detour, so the null return below only guards an unreachable
    // transient (and the caller discards the return value anyway).
    void* ra = __builtin_return_address(0);
    if (!wp_me_d1_orig) return 0;
    if (ra != (void*)(wp_host_base() + WP_ME_D1_CALLER_RET_RVA) ||
        !wp_me_enter_cs || !wp_me_leave_cs) {
        wp_me_d1_logcall(src_len, dst_len, WP_FALSE);
        i64 passthrough = wp_me_d1_orig(src, src_len, dst, dst_len);
        // The roster may not arrive through the package-cache caller, so the
        // dump is armed on BOTH paths. Widen-and-log beats a caller filter
        // that silently captures nothing.
        if (passthrough > 0) {
            wp_me_d1_dump(dst, (u32)passthrough, src_len, dst_len);
        }
        return passthrough;
    }
    wp_me_d1_logcall(src_len, dst_len, WP_TRUE);
    i64 r = 0;
    BOOL left = WP_FALSE;
    BOOL ok = WP_FALSE;
    WP_BARRIER_BEGIN
        void* cs = *(void**)(wp_host_base() + WP_ME_D1_CS_CELL_RVA);
        wp_me_leave_cs(cs);
        left = WP_TRUE;
        r = wp_me_d1_orig(src, src_len, dst, dst_len);
        wp_me_enter_cs(cs);
        left = WP_FALSE;
        ok = WP_TRUE;
    WP_BARRIER_END
    if (!ok) {
        // Fault inside the window: restore the caller's held-lock invariant
        // (if we had left it), then run the decompress unguarded - worst
        // case the original fully-locked behavior. The caller's own
        // DEC+Leave tail still runs after our return either way.
        if (left) wp_me_enter_cs(*(void**)(wp_host_base() + WP_ME_D1_CS_CELL_RVA));
        r = wp_me_d1_orig(src, src_len, dst, dst_len);
    }
    // After the barrier, so the lock is already re-balanced and a slow disk
    // can never be observed inside the critical-section window.
    if (r > 0) wp_me_d1_dump(dst, (u32)r, src_len, dst_len);
    return r;
}

BOOL wp_patch_d1_install(const WpConfig* cfg) {
    if (!cfg || !cfg->parallel_asset_decompress) {
        wp_status_set("D1_oodle", WP_ST_OFF, "key=0");
        return WP_FALSE;
    }
    // New-WinAPI rule: GetProcAddress, not a new import (patches.cpp
    // wp_flush_icache pattern). Refuse rather than install a hook that
    // cannot manage the lock.
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    void* enter = WP_NULL;
    void* leave = WP_NULL;
    if (k32) {
        enter = (void*)GetProcAddress(k32, "EnterCriticalSection");
        leave = (void*)GetProcAddress(k32, "LeaveCriticalSection");
    }
    if (!enter || !leave) {
        wp_status_set("D1_oodle", WP_ST_FAILED,
                      "EnterCriticalSection/LeaveCriticalSection unresolved");
        return WP_FALSE;
    }
    s_d1_dump = (cfg->dump_decoded_oodle != 0) ? WP_TRUE : WP_FALSE;
    if (s_d1_dump) {
        wp_logf("patch: D1_OODLE plaintext dump ARMED (DumpDecodedOodle=1) - "
                "table-sized payloads (>=%u B) go to wp_oodle_%%03u.bin, "
                "max %u ORDINARY per session (the filename index is uncapped and variable-width); the %u-entry wanted size set bypasses BOTH the floor and the cap, and every create/short-write failure is logged", WP_ME_D1_DUMP_MIN,
                WP_ME_D1_DUMP_MAX,
                WP_ME_D1_WANT_N);
    }
    void* tramp = WP_NULL;
    if (!wp_patch_detour(WP_ME_D1_WRAPPER_RVA, (void*)&wp_me_d1_hook, &tramp)) {
        wp_status_set("D1_oodle", WP_ST_FAILED,
                      "wrapper head detour refused (rva 0x278af0) - bytes drifted");
        return WP_FALSE;
    }
    // Order: orig first, then the primitives. Between arming and these
    // adjacent stores the hook is reachable but routes every call to the
    // plain passthrough branch, so the transient is original behavior.
    wp_me_d1_orig = (i64 (__stdcall*)(void*, u32, void*, u32))tramp;
    wp_me_enter_cs = (void (__stdcall*)(void*))enter;
    wp_me_leave_cs = (void (__stdcall*)(void*))leave;
    wp_status_set("D1_oodle", WP_ST_INSTALLED,
                  "lock released around Oodle decompress (caller-gated)");
    wp_logf("patch: D1_OODLE installed - wrapper detour at rva 0x278af0, "
            "CS released around OodleLZ_Decompress for caller rva 0xde7cf0 only");
    return WP_TRUE;
}
