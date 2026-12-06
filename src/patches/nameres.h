// WPatch - the engine's name->resource hook (rva 0x1b43fc0).
//
// WHAT THIS IS, AND WHY IT EXISTS
// ===============================
//
// The G-buffer role map cannot name the normals target. `analysis/re/gbuffer-roles/
// REPORT.md` section 4 lists NINE distinct resources that are all 3840x2160
// R11G11B10_FLOAT, and section 9 lists `GBufferNormals` as UNRESOLVED because of them.
// Nine full-resolution targets of one format are indistinguishable to a format
// rule, and the bind-time census cannot separate them either: a D3D12
// render-target SLOT number carries no role (RT0 is not the albedo by
// definition, it is whatever the pipeline state object says). So the two
// measurements already in hand - formats and slots - are both exhausted.
//
// The remaining measurement is a NAME, and the engine supplies one at build
// time. FUN_141b43fc0 is the binding-table builder, byte-verified at
// `analysis/re/NAME-TO-RESOURCE.md:94-96`:
//
//   void build(void* out, const char* nameA, void* resA,
//                              const char* nameB, void* resB,
//                              const char* nameC, void* resC)
//
// It is handed name/resource PAIRS, so every invocation yields
// (name -> resource) by PROVENANCE rather than by reading a shared global at
// some later moment. That distinction is the whole argument for hooking it:
// `NAME-TO-RESOURCE.md` section 20 closes with "Use hook 0x1b43fc0 ... This is a
// provenance argument; it stands whether or not a hazard exists, and should not
// be justified by one."
//
// ---------------------------------------------------------------------------
// THE SITE, re-read from WWE2K23_x64.exe (sha256
// 5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4,
// 60,611,944 bytes, image base 0x140000000) rather than taken from the ledger.
// ---------------------------------------------------------------------------
//
// RVA 0x1b43fc0, .pdata-bounded 0x1b43fc0..0x1b4416c (428 bytes). Its first
// fifteen bytes - which are also the whole stolen window, since the detour
// engine takes >= 12 bytes and stops at an instruction boundary and there is no
// RIP-relative operand and no branch here:
//
//   1b43fc0  48 89 5c 24 08   mov qword ptr [rsp + 0x08], rbx
//   1b43fc5  48 89 6c 24 10   mov qword ptr [rsp + 0x10], rbp
//   1b43fca  48 89 74 24 18   mov qword ptr [rsp + 0x18], rsi
//
// The signature above is not taken on trust either; it is what the body does
// with each argument, and the body separates names from values unambiguously:
//
//   name A = rdx   hashed at 0x1b44030 (crc32 r10d, cl)   ; value A = r8  stored raw at out+0x08
//   name B = r9    hashed at 0x1b44090                     ; value B = arg5 stored raw at out+0x20
//   name C = arg6  hashed at 0x1b44100                     ; value C = arg7 stored raw at out+0x38
//
// (`arg5/6/7` are read at 0x1b440b8 / 0x1b440c4 / 0x1b44128, i.e. [rsp+0x50],
// [rsp+0x58] and [rsp+0x60] AFTER the prologue's `push rdi; sub rsp, 0x20`, which
// is [entry_rsp + 0x28], [entry_rsp + 0x30] and [entry_rsp + 0x38] - the Win64
// fifth, sixth and seventh argument slots, which the callers write at their own
// [rsp + 0x20], [rsp + 0x28] and [rsp + 0x30].)
//
// THAT PARENTHESIS WAS AN INFERENCE AND IS NOW A MEASUREMENT. It was the one
// load-bearing claim in this file that the 15-byte prologue pin could NOT support:
// the pin proves the shipped bytes match, and says nothing about how seven
// arguments arrive, so a wrong reading here meant the first real AO pass reading
// `nameA` from garbage. `analysis/re/NR-CALLSITES.md` disassembled all four call
// sites and measured it from the bytes:
//
//   * the four call sites are rva 0x1adca2f, 0x1adcb27, 0x1adcbe4, 0x1adcca5, all
//     inside 0x1adc75d..0x1adcd51, found by a whole-.text rel32 byte scan rather
//     than a windowed decode - a windowed decode can stop on an undecodable byte
//     and report truncation as absence.
//   * arguments 1-4 arrive in rcx/rdx/r8/r9 as declared. Arguments 5/6/7 are
//     written by the caller at ITS [rsp+0x20], [rsp+0x28] and [rsp+0x30]; the
//     prologue's `push rdi; sub rsp, 0x20` moves the frame by -0x28, so they are
//     read at [rsp+0x50]/[0x58]/[0x60] = entry+0x28/+0x30/+0x38, which is exactly
//     where Win64 places stack arguments five, six and seven. Measured total
//     displacement -0x28; the three reads are at the RVAs quoted above.
//   * `__stdcall` in the typedef is INERT on x64 - the decorated and undecorated
//     forms compile byte-identically here - so it documents intent without
//     changing codegen. It is kept because on x86 it would not be inert.
//
// So the declared signature is correct as written, and the crash-on-first-AO-pass
// hazard this file used to carry is retired by measurement rather than by argument.
// What is STILL unverified is narrower and is named in PREBOOT-CHECKLIST.md: the
// resource POINTERS those call sites evaluate to at runtime, which no static
// reading can produce. Each record is 0x18 bytes
// { u32 hash; u32 pad; u64 value } at out+0x00 / +0x18 / +0x30; the table holds
// ten of them.
//
// The hash is CRC-32C over the LOWERCASED name (`sub r8b,0x41 / cmp r8b,0x19 /
// lea eax,[rdx+0x20] / cmova ecx,edx`, then `crc32`, init 0xFFFFFFFF, final NOT).
// This module does NOT compute it: the point of the hook is that the NAME is
// already in hand at the call, so hashing it here would add a second,
// hand-rolled copy of the engine's algorithm and a place for the two to
// disagree. The name is logged verbatim, as ASCII, exactly as the engine passed
// it.
//
// WHICH OF THE FOUR CALL SITES SUPPLIES EACH LOGGED FIELD, so a reader can tell
// which binding a line came from without guessing. All four are inside the one
// AO build function 0x1adc75d..0x1adcd51; `idx` is the pair and the call site is
// the one that carries that name:
//
//   site 0x1adca2f  idx 0 name "GBufferNormals"         (rdx, set 0x1adc9fd -> rva 0x316f568)
//                            value = *(rva 0x36BD5D0) + 0x28  (mov r8,[r8+0x28] @0x1adc9d7)
//                   idx 1 name "LinearDepthTextureArray" (r9,  set 0x1adc9b5 -> rva 0x316f578)
//                            value = node + idx*0x70 + 0x128
//                   idx 2 name "OutAOBeforeBlurTexture"  ([rsp+0x28], set 0x1adca1d -> rva 0x316f590)
//                            value = node + idx*0x70 + 0x128 ([rsp+0x30], set 0x1adca25)
//
//   site 0x1adcb27  idx 0 name "InColor"                (rdx, 0x1adcb0f -> rva 0x316f438)
//                            value = node + idx*0x70 + 0x128
//                   idx 1 name "LinearDepthTexture"      (r9,  0x1adcb20 -> rva 0x316f5b8)
//                            value = [*(rva 0x36BD5D0) + idx*8 + 0x18]  (0x1adcac9)
//                   idx 2 name "OutColor"                ([rsp+0x28], 0x1adcb03 -> rva 0x316f5e8)
//                            value = node + idx*0x70 + 0x128
//
//   site 0x1adcbe4  idx 0/1/2 as above for "InColor" / "LinearDepthTexture" /
//                   "OutColor"; idx 1's value is [*(rva 0x36BD5D0) + idx*8 + 0x18]
//                   @0x1adcb90 and idx 2's is *(that + 0x10) @0x1adcb9e.
//
//   site 0x1adcca5  same three names; idx 1's value is [*(rva 0x36BD5D0) +
//                   idx*8 + 0x18] @0x1adcc63 and idx 2's is *(that + 0x10)
//                   @0x1adcc68.
//
// NOTE WHAT THAT TABLE SAYS AND DOES NOT. Only ONE site binds `GBufferNormals`,
// and it is the one whose value is the `+0x28` field this whole ledger is about;
// that is the line `tools/gfx_role_map.py` needs to promote a `cand-hdr-or-normals`
// entry. It does NOT follow that the other three sites' values are D3D12
// resources - two of the three node-side values are 0x70-byte records inside the
// AO node, and the +0x28 field's own layout is still `[INFERENCE]` per
// NAME-TO-RESOURCE.md section 17. The hook logs what the engine passed, and the join
// against the census is done by resource pointer; a value that matches no census
// resource says so rather than being explained away.
//
// ---------------------------------------------------------------------------
// WHAT HAPPENS IF THE PIN FAILS
// ==============================
//
// wp_nameres_install refuses in three distinct cases, each with its own status
// row and its own log line, and in every case the outcome is the same: no
// detour, no patch, no partial state, and the game runs exactly as shipped.
//
//   1. The host image's SizeOfImage does not reach 0x1b43fc0 + 15. REFUSED
//      before anything is read. (This is the net.cpp discipline: an RVA past the
//      end of a different build's image is a wild address, and reading it to
//      find out is how a "check" becomes the crash.)
//   2. The fifteen prologue bytes above are not present. REFUSED by
//      wp_patch_bytes, which logs the expected and found windows. A build that
//      reordered or recompiled this function is exactly the case where hooking
//      it would attach to the wrong code.
//   3. wp_patch_detour declines the prologue (undecodable, RIP-relative, or
//      branchy - it cannot happen with the window above, and the refusal is
//      still handled rather than assumed away).
//
// There is NO fallback and no "try the next address". A wrong attachment here
// would read six arguments the caller never set and log them as engine
// bindings, which is precisely the failure this project has already paid for
// once: a plausible wrong answer in a log nobody can cross-check.
// ---------------------------------------------------------------------------
#ifndef WPATCH_PATCHES_NAMERES_H
#define WPATCH_PATCHES_NAMERES_H
#include "../wpatch.h"

// The hooked function. An ASSERTION, not addressing: it is the half of the
// image the whole module is pinned to, and wp_nameres_install compares the
// bytes at it before writing anything.
#define WP_NR_HOOK_RVA 0x1b43fc0u

// Pairs per call. Fixed by the byte-verified signature - three (name, resource)
// pairs after the out pointer - and named rather than looped over so the log and
// the selftest both refer to pair A/B/C by the same word the ledger does.
#define WP_NR_PAIRS 3u

// Longest name this module will accept, INCLUDING the terminator. The engine's
// own string pool holds fixed 0x20-byte slots and its longest observed member is
// 'OutLinearDepthTextureArray' (24), so 64 is over double the longest real name
// and still small enough that a name buffer is not the thing that overflows a
// log line. A longer name is REFUSED, not truncated: a truncated name logs a
// binding under a name the engine does not use, and that is a wrong answer that
// looks like a right one.
#define WP_NR_NAME_MAX 64u

// Rows in the previous-table snapshot used for the diff. The engine's own table
// holds ten 0x18-byte records, so sixteen covers every binding one call can
// produce with room for a duplicate to coexist rather than evict. Bounded
// because it is BSS and because a reader needs the total to be knowable.
#define WP_NR_ROWS 16u

// Refusal lines written per session. The COUNT is always moved; only the
// writing is capped, which is the WP_GFX_REFUSE_LOG_MAX rule: a name pointer is
// shared by every caller, so a persistent refusal repeats verbatim and burying
// every other line in the file is the 74 MB defect the GetDesc refusal throttle
// exists to prevent. Eight is not a tuning knob - it is "enough to see whether
// more than one pointer or more than one cause is in play", which is the only
// thing a later line could add over the first.
#define WP_NR_REFUSE_LOG_MAX 8u

// Binding lines written per session. Same split, same reason; the bound is
// larger only because a genuine binding change is rarer than a refusal and is
// the actual deliverable. The cap exists because the table is rebuilt on every
// AO pass build: a target that is reallocated (a resolution change, a device
// reset) changes every pointer at once, on every frame after, and at 60 Hz that
// is ~180 lines a second. Both totals keep counting; only the writing stops,
// and the stop is announced exactly once.
#define WP_NR_CHANGE_LOG_MAX 512u

// One heartbeat line per this many hook calls, carrying every counter. Without
// it a reader cannot reconcile "N calls happened" against the handful of
// binding lines, and a diff-only log whose table never changed says nothing at
// all - which reads identically to a hook that never fired.
#define WP_NR_HEARTBEAT_EVERY 256u

// One (name, resource) pair, exactly as the engine handed it over. `name` points
// into the caller's memory and stays valid only for the duration of the capture;
// `name_len` is the measured length taken while it was, because the formatter
// runs after the copy and cannot honestly re-derive it from a pointer the engine
// may have freed.
struct WpNameResPair {
    const char* name;   // verbatim ASCII, NUL-terminated, never re-cased
    void*       res;    // the value the engine paired with it, logged as-is
    u32         name_len;
    u32         idx;    // 0 = pair A, 1 = pair B, 2 = pair C, 3 = not from a pair of THIS call
    const char* state;  // first | added | changed | steady | removed
    void*       prev;   // what this name held on the PREVIOUS call, or NULL
};

// The one (name -> resource) line, as a pure function so the selftest can pin
// the exact bytes a reader parses with no game anywhere. `out` is always
// terminated when out_n > 0; the return is bytes written excluding that
// terminator, and 0 when out_n is 0.
//
// FORMAT, and the contract with tools/gfx_role_map.py:
//
//   gfx: namebind res=<%p> name=<%S> namelen=<u> idx=<u> state=<s> prev=<%p|(none)>
//
//   * The `gfx: ` prefix is WP_GFX_LOG_TAG, the same prefix every other
//     D3D12-module line carries, because a boot log's census has to be pickable
//     out without knowing which module wrote it.
//   * `res=%p` is the SAME format the census line uses, so the resource is
//     spelled as the same 16-hex-digit lowercase pointer wp_gfx_census_line
//     emits (log.cpp's `%p` is `0x` + 16 lowercase hex digits). That is the join
//     key: a role map already keying on `res=` from `gfx: rtv res=` can key on
//     it here with no new address format, and the same `0x[0-9a-f]{16}`
//     expression - gfx_role_map.py's HEAP_RE - finds both.
//   * `name=%S` is this tree's own quoted-and-escaped string conversion, already
//     used by eleven other call sites (wpatch.h:171-175). It is what guarantees
//     the field is a single token whatever the name contains; a bare `%s` would
//     let a name with a space split the line in a way no reader can undo.
//     `namelen` is the MEASURED length, so a parser that wants to avoid
//     unescaping has an exact byte count to read.
//   * The line begins `gfx: namebind res=`, which is deliberately NOT `gfx: rtv
//     res=` or `gfx: dsv res=`. That is not cosmetic: gfx_role_map.py's
//     parse_census treats any line beginning like a census line but not matching
//     its CENSUS_RE as a CONTRACT BREAK and exits non-zero rather than
//     under-counting silently (REPORT.md section 10, the fourth refusal row). A binding
//     line that started `gfx: rtv res=` would fail the role map outright, so
//     `namebind_line_is_not_an_rtv_census_line` and
//     `namebind_no_state_looks_like_a_census_line` are the selftests that keep
//     this true, and they are the first checks to go red if it ever stops being
//     true.
//   * `prev=(none)` for a name the previous call did not carry. The literal is
//     the same trick wp_gfx_census_line uses for `entry=(null)`: a
//     distinguishable token beats a sentinel integer that a real value could one
//     day match.
u32 wp_nameres_pair_line(const struct WpNameResPair* p, char* out, u32 out_n);

// Every counter, as one struct so a reader gets the totals from the same place
// the per-call detail comes from rather than from two unrelated accounts.
// Mirrors WpGfxCensusTotals for the reason that struct exists.
struct WpNameResTotals {
    u32 calls;               // hook invocations observed
    u32 pairs_offered;       // WP_NR_PAIRS * calls: arguments the engine handed over
    u32 pairs_accepted;      // of those, a readable printable non-empty name
    u32 pairs_steady;        // captured, and the name held the same resource
    u32 pairs_changed;       // captured, and the resource differs from last call
    u32 pairs_added;         // captured, and the name was not in the last call
    u32 pairs_removed;       // in the last call's table, absent from this one
    u32 dropped_null;        // the name pointer itself was NULL or empty
    u32 dropped_unreadable;  // VirtualQuery says the page cannot be read
    u32 dropped_unprintable; // a control/high byte, or no NUL within the cap
    u32 refuse_lines;        // refusal lines actually WRITTEN (capped)
    u32 pair_lines;          // first/added/changed/removed lines WRITTEN (capped)
    u32 heartbeat_lines;     // heartbeat lines WRITTEN
    u32 table_full;          // a name arrived with every row already occupied
    u32 dropped_no_orig;     // calls that arrived before the trampoline published
    u32 faults;              // capture faults caught by the hook's barrier
};
void wp_nameres_totals(struct WpNameResTotals* out);

// The whole observable state, for the selftest. wp_d3d12_selftest_run runs
// IN-PROCESS inside the real game, so whatever a test leaves behind is what a
// real session's log reports; a test that moves a counter and does not restore it
// ships a wrong count in every boot. The selftest therefore brackets its calls
// with save/restore rather than resetting and hoping.
struct WpNameResState {
    struct WpNameResTotals t;
    struct {
        char name[WP_NR_NAME_MAX];
        void* res;
        u32   set;
        u32   pad;
    } rows[WP_NR_ROWS];
    u32 n;
    u32 first_done;
    // The two "the throttle is now capped" one-shot flags. Carried because a test
    // that drove past a cap and did not put them back would let the NEXT real
    // session skip an announcement it owed a reader - a silent one-line omission
    // in the only place the cap is ever explained.
    u32 refuse_announced;
    u32 change_announced;
};
void wp_nameres_state_save(struct WpNameResState* out);
void wp_nameres_state_restore(const struct WpNameResState* in);

// ---------------------------------------------------------------------------
// THE LIVE-BINDING LOOKUP.
//
// WHAT THIS EXISTS FOR. Everything else in this module PRODUCES evidence - log
// lines, counters, a snapshot - and a boot log is not available to code running
// inside the game. The AO arming path (d3d12.h, WP_GFX_AO_*) needs the opposite
// direction: given a name the engine used, what resource is bound to it RIGHT
// NOW. Without this the only place that join exists is tools/gfx_role_map.py,
// which is an OFFLINE tool - the plugin cannot read a Python tool's output, so
// the two could not be joined in-process and the dispatch would stay unfired
// forever behind a fact that was sitting in memory the whole time.
//
// WHY IT IS A LOOKUP AND NOT A PARSE. It reads the snapshot this module
// already keeps, under the lock it already takes. It does not re-derive a CRC,
// does not re-read the engine's table, and does not consult a baked-in table of
// names against addresses: the answer is whatever the engine last handed this
// module in the arguments of rva 0x1b43fc0.
//
// A `removed` NAME LOOKS MISSING HERE, AND THAT IS THE POINT. The snapshot is
// replaced wholesale on every call with exactly the names that call carried
// (wp_nr_capture phase 4), and a name the engine let go of is not carried
// forward. So a lookup after a `removed` line returns WP_FALSE even though the
// line was written and even though `prev` on that line names the resource it
// used to hold. That is the correct answer for a question about the present:
// the binding is gone. tools/gfx_role_map.py reaches the same conclusion by a
// different route - it deletes the resource from `live` on a removed line - so
// the in-process resolver and the offline tool cannot disagree about what a
// removed line means.
//
// A REFUSED PAIR IS ALSO INVISIBLE HERE, for the same structural reason: a pair
// this module could not read was never written into the snapshot, so it is
// neither a binding nor a removal. It is counted in dropped_null /
// dropped_unreadable / dropped_unprintable instead.
//
// NOT A LOG PARSER. The line format this module writes has a consumer outside
// this repository (tools/gfx_role_map.py) and is pinned by wp_nameres_pair_line
// and the namebind_* selftests. Reading the SNAPSHOT rather than the text means
// a change to either format cannot silently break the arming path, and cannot
// make it disagree with the tool that reads the same grammar.
//
// Case-insensitive, matching wp_nr_find and the engine's own CRC-32C-over-the-
// lowercased-name: a lookup that was case-SENSITIVE would report a binding the
// engine plainly holds as absent, and the arming path would refuse a working
// pass.
//
// Returns WP_FALSE for a NULL name or a NULL out-pointer rather than writing
// anything, so a caller cannot be handed a resource pointer it never asked to
// have overwritten.
BOOL wp_nameres_lookup(const char* name, void** out_res);

// Installs the hook when cfg->diagnostics is on. WP_TRUE when the detour went
// in; WP_FALSE on any refusal, each of which has already logged the reason and
// written its own status row. Never patches anything on refusal, and never
// called from a DllMain path.
BOOL wp_nameres_install(const WpConfig* cfg);

// The status name this installer writes under wp_status_set, exposed so the
// selftest can assert the string a boot log would carry rather than retyping it.
const char* wp_nameres_status_name(void);

// TEST-ONLY: runs the capture half of the hook on arguments the caller owns,
// without the original and without a detour. The arguments are the same six the
// engine passes, in the same order, so a test drives the real decision path -
// readability, printability, the diff, the throttle - rather than a
// reimplementation of it. Returns the number of pairs accepted, so a test can
// assert on the RETURN rather than inferring it from log text nobody captures.
u32 wp_nameres_test_record(const char* n0, void* r0,
                           const char* n1, void* r1,
                           const char* n2, void* r2);

#endif // WPATCH_PATCHES_NAMERES_H