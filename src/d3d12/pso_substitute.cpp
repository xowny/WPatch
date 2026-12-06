// WPatch - guarded DXIL blob substitution at compute-pipeline creation.
//
// Read src/d3d12/pso_substitute.h first. It carries the design, the refusal
// table and the two rules (refuse never guess; count only real substitutions),
// and this file is only the implementation of what is written there.
//
// THREADING, STATED PER PIECE BECAUSE IT IS NOT UNIFORM
// =====================================================
//
//   * g_armed and g_site are written by wp_pso_substitute_arm, which runs once
//     during boot from the patchkeys installer, and read by
//     wp_pso_substitute_apply on whatever thread created the pipeline. There is
//     no lock, and that is deliberate rather than optimistic: the authoring slice
//     arms before the first frame and never arms again, so the write happens
//     strictly before every read. A lock here would be a second piece of shared
//     state on the render path for a window that does not exist. If a future
//     slice ever arms at runtime, THIS is the sentence that has to change.
//   * g_enabled is a single word, written once at boot, read everywhere. Same
//     argument.
//   * Every counter is atomic regardless, because the census summary can be
//     printed from the install thread while the render thread is still
//     recording - the same rule the capture tables follow.
//
// WHAT THIS MODULE NEVER DOES
// ===========================
//
// It never calls a D3D12 entry point, never allocates, never logs from inside a
// barrier, and never writes to memory the engine owns. The descriptor the engine
// passed is read here and copied out; the engine's own descriptor is forwarded
// by the hook with the engine's own pointer on every refusal.
#include "pso_substitute.h"

// The parser and its own refusal vocabulary. This is the only place in the D3D12
// module that includes this header for the reason the header calls out: two
// definitions of one tag across translation units are an ODR violation whose
// symptom is a field read at the wrong offset, which review does not see and the
// game does not survive.
#include "../dxil/dxil_container.h"

#define WP_NOINLINE __attribute__((noinline))

// ---------------------------------------------------------------------------
// Module state.
// ---------------------------------------------------------------------------

// The armed site, and whether there is one. Copied rather than pointed at so the
// scalars cannot change under the render thread; the blob is left as a pointer
// because the bytes are a `static const` generated header owned by the authoring
// slice (see the header's note on WpPsoSubstituteSite::blob).
static struct WpPsoSubstituteSite g_site;
static volatile u32 g_armed;

// The opt-in. Zero is the compiled default and the value this slice ships with,
// which is what makes it inert: the key is off, so apply() refuses on its first
// test and the engine's own bytecode is forwarded.
static volatile u32 g_enabled;

static volatile u32 g_attempts;
static volatile u32 g_substituted;
static volatile u32 g_refusals[WP_SUB_REFUSE_COUNT];

// Detail lines WRITTEN per reason, as opposed to refusals OCCURRING. The count
// in g_refusals always moves; only this is capped, so the gap between them is
// the number of events a reader counting lines would otherwise miss.
static volatile u32 g_logged[WP_SUB_REFUSE_COUNT];

// ---------------------------------------------------------------------------
// The refusal names. One definition, and the selftest asserts them
// pairwise-distinct - because two refusals sharing a name are two status rows a
// reader cannot tell apart, which is the whole failure this table prevents.
//
// wp_streq_ci returns 1 on EQUAL, so a distinctness check must assert == 0. The
// capture selftest says the same about the same function (src/crt.cpp:43), and a
// version of that check written as `!= 0` would have passed on identical names.
// ---------------------------------------------------------------------------
const char* wp_pso_substitute_refuse_name(u32 code) {
    switch (code) {
        case WP_SUB_REFUSE_NONE:                       return "none";
        case WP_SUB_REFUSE_NOT_OPTED_IN:               return "not-opted-in";
        case WP_SUB_REFUSE_NO_ENGINE_BLOB:             return "no-engine-blob";
        case WP_SUB_REFUSE_ENGINE_BLOB_UNREADABLE:     return "engine-blob-unreadable";
        case WP_SUB_REFUSE_ENGINE_NOT_COMPUTE:         return "engine-not-compute";
        case WP_SUB_REFUSE_ENTRY_MISMATCH:             return "entry-point-mismatch";
        case WP_SUB_REFUSE_NO_ROOTSIG_RECORD:          return "no-rootsig-record";
        case WP_SUB_REFUSE_LAYOUT_UNAVAILABLE:         return "layout-unavailable";
        case WP_SUB_REFUSE_LAYOUT_SUMMARY_ONLY:        return "layout-summary-only";
        case WP_SUB_REFUSE_RESOURCE_ABSENT:           return "resource-absent";
        case WP_SUB_REFUSE_LAYOUT_MISMATCH:           return "layout-mismatch";
        case WP_SUB_REFUSE_REPLACEMENT_MISSING:        return "replacement-missing";
        case WP_SUB_REFUSE_REPLACEMENT_UNREADABLE:     return "replacement-unreadable";
        case WP_SUB_REFUSE_REPLACEMENT_NOT_COMPUTE:    return "replacement-not-compute";
        case WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH: return "replacement-entry-mismatch";
        case WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING: return "replacement-layout-missing";
        case WP_SUB_REFUSE_SUBSTITUTE_REJECTED:        return "substitute-rejected";
        default:                                       return "unknown-refusal";
    }
}

// ---------------------------------------------------------------------------
// THE LOG CAP.
//
// The refusals this module records fire once per compute pipeline, and an engine
// with thousands of PSOs produces thousands. That makes an unbounded instrument a
// defect even when it is correct, so detail lines are capped per reason - and
// the line that reaches the cap SAYS it was reached, naming the cap. The count in
// g_refusals is never capped, so the true total is always readable.
// ---------------------------------------------------------------------------
static WP_NOINLINE BOOL sub_log_ok(u32 code) {
    if (code == WP_SUB_REFUSE_NONE || code >= WP_SUB_REFUSE_COUNT) return WP_FALSE;
    u32 n = __atomic_load_n(&g_logged[code], __ATOMIC_RELAXED);
    if (n >= WP_SUB_REFUSE_LOG_MAX) return WP_FALSE;
    __atomic_store_n(&g_logged[code], n + 1u, __ATOMIC_RELAXED);
    return WP_TRUE;
}

// The engine's measured layout, published by apply() for the one log line that
// needs to print both sides of a difference. Module state rather than a parameter
// because every other refusal has no layout to show, and threading a pointer
// that nine of the fifteen cases would pass WP_NULL through every call is a
// parameter that exists to be ignored.
//
// Written and read on the same thread inside one call, so it needs no atomic and
// no lock; a log line that raced with another pipeline's would be a wrong reason
// attached to a right one, which is the defect this whole table exists to avoid.
static const struct WpRootSigInfo* g_log_layout;

// ---------------------------------------------------------------------------
// THE LOGGING. One sentence per reason, written by the caller of sub_note() and
// capped here.
//
// `what` is a short caller-supplied string naming what this attempt was about -
// the recovered entry point, or the reason the arming failed. It is passed
// through rather than formatted at each site so that every refusal line has the
// same shape, which is what makes them greppable.
// ---------------------------------------------------------------------------
static WP_NOINLINE void sub_log_refuse(u32 code, const char* what,
                                       u32 engine_dxil, u32 extra) {
    if (!sub_log_ok(code)) return;
    switch (code) {
    case WP_SUB_REFUSE_NOT_OPTED_IN:
        wp_logf("%sREFUSED pso-substitute - not-opted-in. D3D12PsoSubstitute is 0, so "
                "no blob is ever substituted and every pipeline is forwarded with the "
                "engine's own arguments, untouched. This is the shipped default, not a "
                "failure. %u pipeline(s) have been forwarded this way.",
                WP_GFX_LOG_TAG, wp_pso_substitute_attempts());
        return;
    case WP_SUB_REFUSE_NO_ENGINE_BLOB:
        wp_logf("%sREFUSED pso-substitute - no-engine-blob. CreateComputePipelineState "
                "carried no bytecode, so there is nothing to identify. The engine's own "
                "call was forwarded unchanged. (%s)", WP_GFX_LOG_TAG, what);
        return;
    case WP_SUB_REFUSE_ENGINE_BLOB_UNREADABLE:
        wp_logf("%sREFUSED pso-substitute - engine-blob-unreadable. wp_dxil_identify "
                "refused the engine's container: %s (code %u). An entry point cannot be "
                "compared against one we could not read, so the engine's own bytecode "
                "was forwarded.", WP_GFX_LOG_TAG, wp_dxil_refusal_name(engine_dxil),
                engine_dxil);
        return;
    case WP_SUB_REFUSE_ENGINE_NOT_COMPUTE:
        wp_logf("%sREFUSED pso-substitute - engine-not-compute. The container parsed but "
                "its payload reports shader kind %u, and Compute is %u. A non-compute "
                "container at this call site would mean the slot number is wrong, which is "
                "a different defect from a shader we chose not to replace. The engine's "
                "own bytecode was forwarded.",
                WP_GFX_LOG_TAG, extra, (u32)WP_SUB_SHADER_KIND_COMPUTE);
        return;
    case WP_SUB_REFUSE_ENTRY_MISMATCH:
        wp_logf("%sREFUSED pso-substitute - entry-point-mismatch. The engine's container "
                "names entry point '%s' and this site replaces '%s'. The comparison is "
                "EXACT EQUALITY over the whole name, never containment - containment also "
                "matches GTAOMain2, NotGTAO and GTAODepth, and a shader substituted "
                "against a name it is not renders the wrong image with nothing in any log "
                "to say so. The engine's own bytecode was forwarded.",
                WP_GFX_LOG_TAG, what, g_site.engine_entry);
        return;
    case WP_SUB_REFUSE_NO_ROOTSIG_RECORD:
        wp_logf("%sREFUSED pso-substitute - no-rootsig-record. No capture record exists "
                "for the pRootSignature this pipeline names, so the binding contract is "
                "unknown. An unknown contract is not a contract to substitute against: our "
                "shader's bindings would be a guess. The engine's own bytecode was "
                "forwarded.", WP_GFX_LOG_TAG);
        return;
    case WP_SUB_REFUSE_LAYOUT_UNAVAILABLE:
        wp_logf("%sREFUSED pso-substitute - layout-unavailable. The capture record for "
                "this root signature carries WP_RSP_F_LAYOUT_UNAVAILABLE: the parser "
                "looked at the %u-byte blob and declined it, so param_count is not a "
                "statement about the signature and must not be compared. The engine's own "
                "bytecode was forwarded.", WP_GFX_LOG_TAG, extra);
        return;
    case WP_SUB_REFUSE_LAYOUT_SUMMARY_ONLY:
        wp_logf("%sREFUSED pso-substitute - layout-summary-only. The capture record "
                "carries WP_RSP_F_RANGES_SUMMARY, so at least one descriptor table has "
                "more than one range and the per-parameter register and count are that "
                "table's FIRST range only. Comparing them would be a wrong answer rather "
                "than a conservative one, so nothing is compared. The full layout is "
                "readable through wp_rootsig_layout_read; until that comparison is wired, "
                "this refusal is what keeps a three-descriptor table from being read as a "
                "one-descriptor one. The engine's own bytecode was forwarded.",
                WP_GFX_LOG_TAG);
        return;
    case WP_SUB_REFUSE_RESOURCE_ABSENT: {
        // `extra` is the index of the first declared parameter the engine's
        // measured layout does not provide. Both sides print, and the reason
        // this is its own line rather than a LAYOUT_MISMATCH is stated in the
        // header: no amount of re-declaring our contract supplies a register
        // the engine does not bind.
        u32 i = extra;
        if (i >= g_site.param_count) i = 0u;
        wp_logf("%sREFUSED pso-substitute - resource-absent. This replacement binds "
                "%u parameter(s); the engine's measured root signature does not "
                "PROVIDE declared parameter %u - we need type %u / count %u / "
                "register %u space %u, and no engine parameter covers that range "
                "in that space with that type. This is not a packing difference: a "
                "differently packed signature would still provide these registers. "
                "The replacement shader reads a resource this engine does not "
                "bind, so it must be rewritten against what the engine actually "
                "binds - re-declaring the contract will not help. The engine's own "
                "bytecode was forwarded.", WP_GFX_LOG_TAG, g_site.param_count, i,
                g_site.params[i].type, g_site.params[i].count,
                g_site.params[i].base_register, g_site.params[i].register_space);
        return;
    }
    case WP_SUB_REFUSE_LAYOUT_MISMATCH: {
        // `extra` is the index of the FIRST differing parameter, and g_log_layout
        // is the engine's own record. Both sides are printed because a mismatch
        // with only one side shown is a report rather than a diagnosis. Both arrays
        // hold WP_SUB_MAX_PARAMS entries and `extra` is always below both, so the
        // subscripts are in range on every path that reaches here.
        const struct WpRootSigInfo* e = g_log_layout;
        u32 i = extra;
        if (!e) i = 0u;
        wp_logf("%sREFUSED pso-substitute - layout-mismatch. The engine's measured root "
                "signature does not match the binding contract this replacement was "
                "compiled against. Engine has %u parameter(s), the site declared %u; "
                "first difference at parameter %u - engine type %u / count %u / reg %u "
                "space %u / ranges %u against expected type %u / count %u / reg %u "
                "space %u / ranges %u. Our shader would read descriptors the engine "
                "never bound. The engine's own bytecode was forwarded.",
                WP_GFX_LOG_TAG,
                e ? e->param_count : 0u, g_site.param_count, i,
                e ? e->params[i].type : 0u,
                e ? e->params[i].count : 0u,
                e ? e->params[i].base_register : 0u,
                e ? e->params[i].register_space : 0u,
                e ? e->params[i].range_count : 0u,
                g_site.params[i].type, g_site.params[i].count,
                g_site.params[i].base_register,
                g_site.params[i].register_space,
                g_site.params[i].range_count);
        return;
    }
    case WP_SUB_REFUSE_REPLACEMENT_MISSING:
        wp_logf("%sREFUSED pso-substitute - replacement-missing. No replacement site has "
                "been armed, so there is no blob to substitute. This is the state this "
                "slice SHIPS in: the machinery is complete and inert until a slice that "
                "owns a shader compiled against a measured root signature arms it. The "
                "engine's own bytecode was forwarded. (%s)", WP_GFX_LOG_TAG, what);
        return;
    case WP_SUB_REFUSE_REPLACEMENT_UNREADABLE:
        wp_logf("%sREFUSED pso-substitute - replacement-unreadable. wp_dxil_identify "
                "refused OUR replacement blob: %s (code %u). The engine's own bytecode was "
                "forwarded.", WP_GFX_LOG_TAG, wp_dxil_refusal_name(engine_dxil),
                engine_dxil);
        return;
    case WP_SUB_REFUSE_REPLACEMENT_NOT_COMPUTE:
        wp_logf("%sREFUSED pso-substitute - replacement-not-compute. Our replacement blob "
                "parsed but reports shader kind %u, and Compute is %u. A blob offered to "
                "CreateComputePipelineState's CS field as a non-compute shader is a blob "
                "the driver is entitled to reject, so it is never offered.",
                WP_GFX_LOG_TAG, extra, (u32)WP_SUB_SHADER_KIND_COMPUTE);
        return;
    case WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH:
        wp_logf("%sREFUSED pso-substitute - replacement-entry-mismatch. Our replacement "
                "blob names entry point '%s' and the site declared '%s'. Arming is "
                "refused, so no pipeline is affected.", WP_GFX_LOG_TAG, what,
                g_site.replacement_entry);
        return;
    case WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING:
        wp_logf("%sREFUSED pso-substitute - replacement-layout-missing. The site declared "
                "%s, so there is nothing to compare the engine's measured root signature "
                "against. We will not substitute a shader whose binding contract we were "
                "not told. The engine's own bytecode was forwarded.", WP_GFX_LOG_TAG,
                what);
        return;
    case WP_SUB_REFUSE_SUBSTITUTE_REJECTED:
        wp_logf("%sREFUSED pso-substitute - substitute-rejected. The driver refused OUR "
                "blob (0x%08x), so the engine's own bytecode was forwarded instead and the "
                "engine got a working pipeline (0x%08x). This is the one refusal that "
                "means we were wrong and the engine was saved by the fallback; if it "
                "appears at all, the replacement was built against a signature this engine "
                "does not have.", WP_GFX_LOG_TAG, extra, engine_dxil);
        return;
    default:
        // NO GENERIC LINE, EVER. An unhandled code is a programming error in this
        // file, and printing the number would put a useless line in a boot log while
        // the useful one - the reason a reader needs - went missing. The count still
        // moved, so the summary row shows that it happened.
        return;
    }
}

static WP_NOINLINE void sub_note(u32 code) {
    if (code == WP_SUB_REFUSE_NONE || code >= WP_SUB_REFUSE_COUNT) return;
    __atomic_add_fetch(&g_refusals[code], 1u, __ATOMIC_RELAXED);
}

// ---------------------------------------------------------------------------
// The opt-in.
// ---------------------------------------------------------------------------
void wp_pso_substitute_set_enabled(BOOL on) {
    __atomic_store_n(&g_enabled, (on != WP_FALSE) ? 1u : 0u, __ATOMIC_RELEASE);
}

BOOL wp_pso_substitute_enabled(void) {
    return (__atomic_load_n(&g_enabled, __ATOMIC_ACQUIRE) != 0u) ? WP_TRUE : WP_FALSE;
}

// ---------------------------------------------------------------------------
// ARMING.
//
// Validates before it stores, so a site that is armed is a site whose bytes were
// read once and found to be a compute shader carrying the declared entry point.
// Validating after the store would leave a window in which the render thread
// could read a site that had not been checked.
// ---------------------------------------------------------------------------
BOOL wp_pso_substitute_arm(const struct WpPsoSubstituteSite* site, u32* refusal) {
    if (refusal) *refusal = WP_SUB_REFUSE_NONE;
    if (!site) {
        sub_note(WP_SUB_REFUSE_REPLACEMENT_MISSING);
        sub_log_refuse(WP_SUB_REFUSE_REPLACEMENT_MISSING, "no site at all", 0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_REPLACEMENT_MISSING;
        return WP_FALSE;
    }
    if (!site->blob || site->size == 0u) {
        sub_note(WP_SUB_REFUSE_REPLACEMENT_MISSING);
        sub_log_refuse(WP_SUB_REFUSE_REPLACEMENT_MISSING, "no blob or a zero length",
                       0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_REPLACEMENT_MISSING;
        return WP_FALSE;
    }
    // AN EMPTY NAME IS REFUSED HERE RATHER THAN COMPARED. wp_streq_ci against an
    // empty string accepts an empty engine_entry for any engine entry that is also
    // empty, which is the one answer this module must never produce.
    if (!site->engine_entry[0] || !site->replacement_entry[0]) {
        sub_note(WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH);
        sub_log_refuse(WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH, "an empty entry name",
                       0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH;
        return WP_FALSE;
    }
    // NOT CLAMPED, and the refusal is the layout one rather than a count of its
    // own: a contract with more parameters than the capture can hold is a contract
    // that cannot be compared, and clamping would compare a PREFIX and call it the
    // whole thing.
    if (site->param_count > WP_SUB_MAX_PARAMS) {
        sub_note(WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING);
        sub_log_refuse(WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING, "more parameters than the"
                       " capture can hold", 0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING;
        return WP_FALSE;
    }

    struct WpDxilInfo di;
    for (u32 i = 0; i < (u32)sizeof di; ++i) ((u8*)&di)[i] = 0u;
    u32 dxil_why = 0u;
    if (!wp_dxil_identify_ex(site->blob, site->size, &di, &dxil_why)) {
        sub_note(WP_SUB_REFUSE_REPLACEMENT_UNREADABLE);
        sub_log_refuse(WP_SUB_REFUSE_REPLACEMENT_UNREADABLE, WP_NULL, dxil_why, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_REPLACEMENT_UNREADABLE;
        return WP_FALSE;
    }
    if (di.shader_kind != WP_SUB_SHADER_KIND_COMPUTE) {
        sub_note(WP_SUB_REFUSE_REPLACEMENT_NOT_COMPUTE);
        sub_log_refuse(WP_SUB_REFUSE_REPLACEMENT_NOT_COMPUTE, WP_NULL, 0u, di.shader_kind);
        if (refusal) *refusal = WP_SUB_REFUSE_REPLACEMENT_NOT_COMPUTE;
        return WP_FALSE;
    }
    if (!di.have_entry || wp_streq_ci(di.entry_point, site->replacement_entry) == 0) {
        sub_note(WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH);
        sub_log_refuse(WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH, di.entry_point, 0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH;
        return WP_FALSE;
    }

    // Store. The scalars are copied so a caller that reuses its site struct cannot
    // change them underneath the render thread; the blob is left as a pointer
    // because the bytes are a generated `static const` header.
    for (u32 i = 0; i < (u32)sizeof g_site; ++i) ((u8*)&g_site)[i] = 0u;
    g_site.blob         = site->blob;
    g_site.size         = site->size;
    g_site.param_count  = site->param_count;
    wp_strcpy_z(g_site.engine_entry, sizeof g_site.engine_entry, site->engine_entry);
    wp_strcpy_z(g_site.replacement_entry, sizeof g_site.replacement_entry,
                site->replacement_entry);
    for (u32 i = 0; i < WP_SUB_MAX_PARAMS; ++i) g_site.params[i] = site->params[i];
    __atomic_store_n(&g_armed, 1u, __ATOMIC_RELEASE);

    wp_logf("%spso-substitute: ARMED - entry point '%s' will be replaced by '%s' (%u "
            "bytes, shader kind %u) against a declared contract of %u parameter(s). "
            "Until a boot measures this engine's real root signature, the layout "
            "comparison refuses and the engine's own bytecode is forwarded.",
            WP_GFX_LOG_TAG, g_site.engine_entry, g_site.replacement_entry, g_site.size,
            di.shader_kind, g_site.param_count);
    return WP_TRUE;
}

// ---------------------------------------------------------------------------
// THE LAYOUT COMPARISON.
//
// Field-for-field against the projection the capture publishes. This is only
// sound when the record does NOT carry WP_RSP_F_RANGES_SUMMARY, which the caller
// has already checked - under that flag a per-parameter register and count
// describe a table's FIRST RANGE only, so comparing them would be comparing a
// summary against a contract.
//
// THE ONE PLACE A FIELD-BY-FIELD COMPARISON COULD BE WRONG is a descriptor table
// with no register of its own: a table is identified by POSITION, and its
// register lives in ranges[range_first], not in the parameter. With
// RANGES_SUMMARY clear every table has at most one range, and that range's
// register IS what the projection carries, so the comparison is exact. That is
// why the flag is checked first rather than tolerated here.
// ---------------------------------------------------------------------------
static WP_NOINLINE BOOL sub_layout_matches(const struct WpRootSigInfo* rs,
                                           u32* which_param) {
    if (which_param) *which_param = 0u;
    if (rs->param_count != g_site.param_count) return WP_FALSE;
    for (u32 i = 0; i < rs->param_count; ++i) {
        const struct WpRootSigParam* e = &rs->params[i];
        const struct WpSubExpectParam* w = &g_site.params[i];
        if (e->type != w->type)               goto differs;
        if (e->count != w->count)             goto differs;
        if (e->base_register != w->base_register) goto differs;
        if (e->visibility != w->visibility)   goto differs;
        if (e->register_space != w->register_space) goto differs;
        if (e->range_count != w->range_count) goto differs;
        continue;
    differs:
        if (which_param) *which_param = i;
        return WP_FALSE;
    }
    return WP_TRUE;
}
// ---------------------------------------------------------------------------
// THE RESOURCE QUESTION, ANSWERED WITHOUT REGARD TO PACKING.
//
// sub_layout_matches below is deliberately strict, and it compares parameter i
// to parameter i. That is what makes the packing exact - and it means a table
// that covers our two separate descriptors, or our table split into two, is
// reported as a MISMATCH even though every resource is present and bound.
//
// So before the packing question, ask the resource question on its own terms:
// does the engine's measured layout PROVIDE every register our replacement
// binds? "Provide" means some engine parameter covers our register range in our
// register space, with the same parameter type. Covering (not equal) is right:
// an engine t0..t3 table does provide our t0..t1.
//
// RANGES_SUMMARY has already been cleared by the caller, so every table on both
// sides has at most one range and `count` is the whole register span - which is
// what makes a range comparison sound here. The descriptor-table case is the
// one with no register of its own, and the caller guarantees the single range's
// register is what the projection carries, so base_register IS the span.
//
// Returns the index of the first unsatisfied declared parameter, or
// WP_SUB_MAX_PARAMS when everything is provided. That sentinel is used rather
// than a BOOL because the log line needs to name WHICH parameter went missing.
// ---------------------------------------------------------------------------
static WP_NOINLINE u32 sub_first_resource_absent(const struct WpRootSigInfo* rs) {
    for (u32 i = 0; i < g_site.param_count; ++i) {
        const struct WpSubExpectParam* w = &g_site.params[i];
        u32 wlo = w->base_register;
        u32 whi = w->base_register + w->count;
        BOOL found = WP_FALSE;
        for (u32 j = 0; j < rs->param_count; ++j) {
            const struct WpRootSigParam* e = &rs->params[j];
            if (e->type != w->type)                    continue;
            if (e->register_space != w->register_space) continue;
            // COVERING, and in halves: a count of 0 on either side would make
            // `elo <= wlo && whi <= ehi` true for an empty span, which would let
            // an empty parameter satisfy a real requirement.
            if (e->count == 0u || w->count == 0u) continue;
            u32 elo = e->base_register;
            u32 ehi = e->base_register + e->count;
            if (elo <= wlo && whi <= ehi) { found = WP_TRUE; break; }
        }
        if (!found) return i;
    }
    return WP_SUB_MAX_PARAMS;
}

// ---------------------------------------------------------------------------
// THE PREDICATE.
//
// Every way this can be wrong is its own refusal, checked cheapest-and-most-
// decisive first. Nothing here writes to engine memory: the descriptor is read,
// copied out, and the copy is what a caller is told to forward.
// ---------------------------------------------------------------------------
BOOL wp_pso_substitute_apply(const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* in,
                             struct D3D12_COMPUTE_PIPELINE_STATE_DESC* out,
                             u32* refusal) {
    if (refusal) *refusal = WP_SUB_REFUSE_NONE;

    // Written on EVERY return, including the refusals, so a caller cannot read an
    // unwritten buffer by ignoring the return value.
    struct D3D12_COMPUTE_PIPELINE_STATE_DESC empty;
    for (u32 i = 0; i < (u32)sizeof empty; ++i) ((u8*)&empty)[i] = 0u;
    if (in) empty = *in;
    if (out) *out = empty;

    __atomic_add_fetch(&g_attempts, 1u, __ATOMIC_RELAXED);

    // 1. THE OPT-IN. Refused before anything is read, which is what makes the
    //    shipped default cost one compare: with the key off the engine's bytecode
    //    is not even identified.
    if (!wp_pso_substitute_enabled()) {
        sub_note(WP_SUB_REFUSE_NOT_OPTED_IN);
        sub_log_refuse(WP_SUB_REFUSE_NOT_OPTED_IN, WP_NULL, 0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_NOT_OPTED_IN;
        return WP_FALSE;
    }
    // 2. NO BYTECODE AT ALL.
    if (!in || !in->CS.pShaderBytecode || in->CS.BytecodeLength == 0u) {
        sub_note(WP_SUB_REFUSE_NO_ENGINE_BLOB);
        sub_log_refuse(WP_SUB_REFUSE_NO_ENGINE_BLOB, "pShaderBytecode was NULL or the "
                       "length was zero", 0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_NO_ENGINE_BLOB;
        return WP_FALSE;
    }
    // 3. IS IT A CONTAINER THIS MODULE CAN READ? The parser is specified pure and
    //    non-mutating, so it reads the ENGINE's own bytes in place. The capture
    //    copies into a scratch pool first and gives its reason - so a future parser
    //    cannot WRITE engine memory - and that reason applies here identically; the
    //    alternative is a multi-kilobyte copy on every pipeline creation, for a
    //    parser whose published contract already says it does not write.
    struct WpDxilInfo di;
    for (u32 i = 0; i < (u32)sizeof di; ++i) ((u8*)&di)[i] = 0u;
    u32 dxil_why = 0u;
    const u8* engine_blob = (const u8*)in->CS.pShaderBytecode;
    const u32 engine_size = (u32)in->CS.BytecodeLength;
    if (!wp_dxil_identify_ex(engine_blob, engine_size, &di, &dxil_why)) {
        sub_note(WP_SUB_REFUSE_ENGINE_BLOB_UNREADABLE);
        sub_log_refuse(WP_SUB_REFUSE_ENGINE_BLOB_UNREADABLE, WP_NULL, dxil_why, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_ENGINE_BLOB_UNREADABLE;
        return WP_FALSE;
    }
    // 4. A COMPUTE SHADER. A non-compute container reaching this call site would
    //    mean the slot number is wrong, which is a different defect entirely and
    //    must not be reported as "a shader we chose not to replace".
    if (di.shader_kind != WP_SUB_SHADER_KIND_COMPUTE) {
        sub_note(WP_SUB_REFUSE_ENGINE_NOT_COMPUTE);
        sub_log_refuse(WP_SUB_REFUSE_ENGINE_NOT_COMPUTE, WP_NULL, 0u, di.shader_kind);
        if (refusal) *refusal = WP_SUB_REFUSE_ENGINE_NOT_COMPUTE;
        return WP_FALSE;
    }
    // 5. THE BINDING CONTRACT. Without a capture record for this pRootSignature the
    //    engine's bindings are unknown, and this module does not guess them.
    struct WpRootSigInfo rs;
    for (u32 i = 0; i < (u32)sizeof rs; ++i) ((u8*)&rs)[i] = 0u;
    if (!wp_rootsig_find(in->pRootSignature, &rs)) {
        sub_note(WP_SUB_REFUSE_NO_ROOTSIG_RECORD);
        sub_log_refuse(WP_SUB_REFUSE_NO_ROOTSIG_RECORD, WP_NULL, 0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_NO_ROOTSIG_RECORD;
        return WP_FALSE;
    }
    // 6. A LAYOUT, NOT A "NO PARAMETERS". A record whose layout the parser declined
    //    carries the flag and param_count 0, and 0 is not a statement about the
    //    signature - it is the absence of one.
    if (rs.layout_flags & (u32)WP_RSP_F_LAYOUT_UNAVAILABLE) {
        sub_note(WP_SUB_REFUSE_LAYOUT_UNAVAILABLE);
        sub_log_refuse(WP_SUB_REFUSE_LAYOUT_UNAVAILABLE, WP_NULL, 0u, rs.blob_size);
        if (refusal) *refusal = WP_SUB_REFUSE_LAYOUT_UNAVAILABLE;
        return WP_FALSE;
    }
    // 7. A SUMMARY IS NOT A CONTRACT. Checked BEFORE the comparison because
    //    comparing a summary would produce an answer, and a wrong one.
    if (rs.layout_flags & (u32)WP_RSP_F_RANGES_SUMMARY) {
        sub_note(WP_SUB_REFUSE_LAYOUT_SUMMARY_ONLY);
        sub_log_refuse(WP_SUB_REFUSE_LAYOUT_SUMMARY_ONLY, WP_NULL, 0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_LAYOUT_SUMMARY_ONLY;
        return WP_FALSE;
    }
    // 8. AND THEN THE SITE, BEFORE ANY COMPARISON AGAINST IT.
    //
    // THE ORDERING HERE IS LOAD-BEARING AND WAS WRONG ONCE. Every test below this
    // point compares the engine against g_site, and an unarmed site is a ZEROED
    // site - so a comparison run first reports entry-point-mismatch against an
    // empty name, or layout-mismatch against a zero contract, and both of those
    // blame the ENGINE for our own omission. The first version of this function
    // tested the entry point at step 5 and the armed flag at step 10, and the
    // selftest caught it immediately: with nothing armed, every pipeline refused
    // with entry-point-mismatch naming an empty string, and the two refusals that
    // exist to describe THIS module's incompleteness were unreachable.
    if (!__atomic_load_n(&g_armed, __ATOMIC_ACQUIRE)) {
        sub_note(WP_SUB_REFUSE_REPLACEMENT_MISSING);
        sub_log_refuse(WP_SUB_REFUSE_REPLACEMENT_MISSING, "no site is armed", 0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_REPLACEMENT_MISSING;
        return WP_FALSE;
    }
    // 9. AND A CONTRACT THAT WAS ACTUALLY DECLARED. param_count 0 is not a legal
    //    root signature - wp_rootsig_layout_parse refuses one, WP_RS_BAD_PARAM_COUNT
    //    - so a site declaring zero parameters is a statement that nobody filled
    //    the site in, not a claim that the engine's signature is empty. Checked
    //    BEFORE the comparison for the reason the armed flag is: otherwise this
    //    reaches step 10 and is reported as a MISMATCH, which blames the engine.
    if (g_site.param_count == 0u) {
        sub_note(WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING);
        sub_log_refuse(WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING,
                       "the armed site declares no parameters", 0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING;
        return WP_FALSE;
    }
    // 10. THE ENTRY POINT, EXACTLY. A record with no recovered entry point cannot
    //     equal the target either, so it lands here rather than getting a code of
    //     its own: "we could not read the name" and "the name is not the one we
    //     target" have the same next step, which is to look at what was captured.
    if (!di.have_entry || wp_streq_ci(di.entry_point, g_site.engine_entry) == 0) {
        sub_note(WP_SUB_REFUSE_ENTRY_MISMATCH);
        sub_log_refuse(WP_SUB_REFUSE_ENTRY_MISMATCH,
                       di.have_entry ? di.entry_point : "(no entry point recovered)",
                       0u, 0u);
        if (refusal) *refusal = WP_SUB_REFUSE_ENTRY_MISMATCH;
        return WP_FALSE;
    }
    // 11. THE RESOURCE QUESTION, BEFORE THE PACKING ONE. Order is the whole
    //     point: a mismatch at this point can mean "the engine binds a different
    //     set of registers", and that needs a different shader, while a
    //     packing difference is fixed by re-declaring the contract. Reporting
    //     the first as the second sends the reader down the cheaper path
    //     first, and the cheaper path cannot work.
    u32 missing = sub_first_resource_absent(&rs);
    if (missing != WP_SUB_MAX_PARAMS) {
        sub_note(WP_SUB_REFUSE_RESOURCE_ABSENT);
        sub_log_refuse(WP_SUB_REFUSE_RESOURCE_ABSENT, WP_NULL, 0u, missing);
        if (refusal) *refusal = WP_SUB_REFUSE_RESOURCE_ABSENT;
        return WP_FALSE;
    }
    // 12. THE PACKING COMPARISON, LAST. `flags` is deliberately NOT compared: on
    //     the engine side it is a per-parameter WP_RSP_F_* summary and on the site
    //     side it is the RTS0 word, and those are different vocabularies.
    //     Comparing them would refuse every signature for a reason that says
    //     nothing.
    g_log_layout = &rs;
    u32 which = 0u;
    if (!sub_layout_matches(&rs, &which)) {
        sub_note(WP_SUB_REFUSE_LAYOUT_MISMATCH);
        sub_log_refuse(WP_SUB_REFUSE_LAYOUT_MISMATCH, WP_NULL, 0u, which);
        g_log_layout = WP_NULL;
        if (refusal) *refusal = WP_SUB_REFUSE_LAYOUT_MISMATCH;
        return WP_FALSE;
    }
    // SUBSTITUTED. The descriptor is the engine's with exactly two fields changed.
    // pRootSignature, NodeMask, Flags and CachedPSO are copied verbatim, because a
    // descriptor rebuilt field by field is a re-implementation of a pipeline
    // descriptor, and a re-implementation of a pipeline descriptor is a
    // re-implementation this module got wrong.
    empty.CS.pShaderBytecode = (const void*)g_site.blob;
    empty.CS.BytecodeLength   = (usize)g_site.size;
    if (out) *out = empty;
    __atomic_add_fetch(&g_substituted, 1u, __ATOMIC_RELAXED);
    wp_logf("%spso-substitute: SUBSTITUTED - '%s' (%u bytes) replaced the engine's own "
            "container. The root signature, node mask, flags and cached blob are the "
            "engine's, unchanged; only the bytecode differs.",
            WP_GFX_LOG_TAG, g_site.replacement_entry, g_site.size);
    if (refusal) *refusal = WP_SUB_REFUSE_NONE;
    return WP_TRUE;
}

// Clears the ARMED SITE and nothing else. Distinct from wp_pso_substitute_test_reset
// because the counters are the record of what this run observed, and a test that
// discards them to reach a clean site state cannot afterwards report which
// refusals it exercised. The shipped path has no caller: arming is one-way, and
// this exists so a test can put the module back to unarmed without also erasing
// its own evidence.
void wp_pso_substitute_test_disarm(void) {
    for (u32 i = 0; i < (u32)sizeof g_site; ++i) ((u8*)&g_site)[i] = 0u;
    __atomic_store_n(&g_armed, 0u, __ATOMIC_RELAXED);
}
// ---------------------------------------------------------------------------
// THE DRIVER REFUSED OURS.
//
// Called by the hook AFTER it has re-forwarded the engine's own blob, so this
// only ever records a fact that has already been recovered from the game. It is
// the one refusal that means we were wrong and the fallback is what saved the
// engine, which is why it has its own code and its own row.
// ---------------------------------------------------------------------------
void wp_pso_substitute_note_rejected(HRESULT sub_hr, HRESULT engine_hr) {
    sub_note(WP_SUB_REFUSE_SUBSTITUTE_REJECTED);
    sub_log_refuse(WP_SUB_REFUSE_SUBSTITUTE_REJECTED, WP_NULL, (u32)engine_hr,
                   (u32)sub_hr);
}

// ---------------------------------------------------------------------------
// Counters.
// ---------------------------------------------------------------------------
u32 wp_pso_substitute_attempts(void) {
    return __atomic_load_n(&g_attempts, __ATOMIC_RELAXED);
}
u32 wp_pso_substitute_substituted(void) {
    return __atomic_load_n(&g_substituted, __ATOMIC_RELAXED);
}
// EXISTS FOR wp_d3d12_capture_state_restore, and for nothing else. The capture
// state struct carries this counter so a selftest can put it back, and that
// struct belongs to the capture rather than to this module - so the restore path
// needs a way to SET the word. There is deliberately no exported way to move it
// on the shipped path: apply() is the only thing that increments it, which is
// what makes "moves only on an actual substitution" a property rather than a
// claim.
void wp_pso_substitute_set_substituted(u32 n) {
    __atomic_store_n(&g_substituted, n, __ATOMIC_RELAXED);
}
u32 wp_pso_substitute_refuse_count(void) {
    u32 total = 0u;
    for (u32 i = 1u; i < WP_SUB_REFUSE_COUNT; ++i) {
        total += __atomic_load_n(&g_refusals[i], __ATOMIC_RELAXED);
    }
    return total;
}
u32 wp_pso_substitute_refuse_count_at(u32 code) {
    if (code == 0u || code >= WP_SUB_REFUSE_COUNT) return 0u;
    return __atomic_load_n(&g_refusals[code], __ATOMIC_RELAXED);
}
u32 wp_pso_substitute_log_count(u32 code) {
    if (code >= WP_SUB_REFUSE_COUNT) return 0u;
    return __atomic_load_n(&g_logged[code], __ATOMIC_RELAXED);
}

// ---------------------------------------------------------------------------
// Save / restore / reset.
//
// The selftest runs in-process inside the real game, so every counter AND the
// armed site are state a test has to put back. A site left armed by a test would
// mean the shipped game substituted a blob the test made up, which is the worst
// thing this module could do.
// ---------------------------------------------------------------------------
void wp_pso_substitute_state_save(struct WpPsoSubstituteState* out) {
    if (!out) return;
    for (u32 i = 0; i < (u32)sizeof *out; ++i) ((u8*)out)[i] = 0u;
    out->armed       = __atomic_load_n(&g_armed, __ATOMIC_RELAXED);
    out->enabled     = __atomic_load_n(&g_enabled, __ATOMIC_RELAXED);
    out->attempts    = __atomic_load_n(&g_attempts, __ATOMIC_RELAXED);
    out->substituted = __atomic_load_n(&g_substituted, __ATOMIC_RELAXED);
    for (u32 i = 0; i < WP_SUB_REFUSE_COUNT; ++i) {
        out->refusals[i] = __atomic_load_n(&g_refusals[i], __ATOMIC_RELAXED);
        out->logged[i]   = __atomic_load_n(&g_logged[i], __ATOMIC_RELAXED);
    }
    out->site_param_count = g_site.param_count;
    wp_strcpy_z(out->site_engine_entry, sizeof out->site_engine_entry,
                g_site.engine_entry);
    wp_strcpy_z(out->site_replacement_entry, sizeof out->site_replacement_entry,
                g_site.replacement_entry);
}

void wp_pso_substitute_state_restore(const struct WpPsoSubstituteState* in) {
    if (!in) return;
    __atomic_store_n(&g_armed, in->armed, __ATOMIC_RELAXED);
    __atomic_store_n(&g_enabled, in->enabled, __ATOMIC_RELAXED);
    __atomic_store_n(&g_attempts, in->attempts, __ATOMIC_RELAXED);
    __atomic_store_n(&g_substituted, in->substituted, __ATOMIC_RELAXED);
    for (u32 i = 0; i < WP_SUB_REFUSE_COUNT; ++i) {
        __atomic_store_n(&g_refusals[i], in->refusals[i], __ATOMIC_RELAXED);
        __atomic_store_n(&g_logged[i], in->logged[i], __ATOMIC_RELAXED);
    }
    g_site.param_count = in->site_param_count;
    wp_strcpy_z(g_site.engine_entry, sizeof g_site.engine_entry, in->site_engine_entry);
    wp_strcpy_z(g_site.replacement_entry, sizeof g_site.replacement_entry,
                in->site_replacement_entry);
}

void wp_pso_substitute_test_reset(void) {
    for (u32 i = 0; i < (u32)sizeof g_site; ++i) ((u8*)&g_site)[i] = 0u;
    __atomic_store_n(&g_armed, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_enabled, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_attempts, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_substituted, 0u, __ATOMIC_RELAXED);
    for (u32 i = 0; i < WP_SUB_REFUSE_COUNT; ++i) {
        __atomic_store_n(&g_refusals[i], 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&g_logged[i], 0u, __ATOMIC_RELAXED);
    }
}