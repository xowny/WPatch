// WPatch - guarded DXIL blob substitution at compute-pipeline creation.
//
// WHAT THIS IS
// ============
//
// The LumaFramework/ShenLong shape: at the moment the engine creates a compute
// pipeline, replace the engine's own DXIL with ours, so the AO pass is a real
// engine-level shader rather than a 2D ReShade approximation. The replacement
// happens inside gfx_hook_create_compute_pso, which is installed from
// gfx_patch_device inside D3D12CreateDevice - that ordering is deliberate.
// research/re/04-shader-bytecode-injection.md names "the PSO may already exist
// before your hook installs" as the blocker for this route, and hooking during
// device creation is what removes it.
//
// STATE OF THIS SLICE: INERT, AND IT SAYS SO
// ============================================
//
// Nobody arms it. wp_pso_substitute_arm is called by the slice that authors the
// replacement shader, which does not exist yet, and until it does every call
// refuses with WP_SUB_REFUSE_REPLACEMENT_MISSING and the engine's own bytecode
// is forwarded untouched. That is the intended state, not a stub: the machinery
// is complete and every path through it is exercised by the selftest, and the
// only thing missing is a shader that was compiled against a root signature no
// boot has measured yet.
//
// DO NOT AUTHOR THE SHADER AGAINST THE ORACLE FIXTURE
// ====================================================
//
// tools/rootsig_oracle.cpp produces a root signature whose layout WE chose, so
// that a reader of the layout parser could be checked without a game. It is not
// the engine's signature, and writing a replacement shader against it would be
// exactly the fabrication this module exists to prevent: the substitution
// compares the layout it is handed against the one a boot measured, and a
// shader built for the fixture would then match nothing and refuse - correctly.
//
// THE ONE RULE THIS MODULE EXISTS TO ENFORCE
// ==========================================
//
// Refuse, never guess. The engine must never be able to fail because of us, so
// every way substitution can be wrong is a DISTINCT refusal with its own log
// line, and every refusal forwards the engine's own arguments untouched. There
// is no generic "substitution failed", because a generic line cannot say which
// of fifteen things went wrong and each one has a different next step.
//
// TWO MORE RULES, BOTH TAKEN FROM THE CAPTURE
// ============================================
//
//   * The counter only moves on an ACTUAL substitution. wp_pso_substitute_count
//     is what the census summary prints, and a reader who trusts it deserves a
//     check that it can be wrong.
//   * A log cap is named when it is reached. A writer that quietly logs fewer
//     events than it observed is a failure class this project has paid for
//     repeatedly - the count always moves, only the writing is capped.
#ifndef WPATCH_D3D12_PSO_SUBSTITUTE_H
#define WPATCH_D3D12_PSO_SUBSTITUTE_H

#include "d3d12.h"

#ifdef __cplusplus
extern "C" {
#endif

// The maximum number of root parameters a replacement site may declare. Matches
// WP_ROOTSIG_MAX_PARAMS deliberately: a site declaring more parameters than the
// capture can hold is a site whose contract cannot be compared, and refusing it
// at arm time is better than comparing a prefix of it.
#define WP_SUB_MAX_PARAMS 16u

// D3D12_SHADER_KIND_COMPUTE, named here so the comparison reads as the one it
// is. The value is the SDK's; d3d12.h pins it for the census in the same way.
#define WP_SUB_SHADER_KIND_COMPUTE 5u

// Detail lines written per refusal reason. The COUNT always moves; only the
// writing is capped, and the cap is named in the line that says it was reached.
#define WP_SUB_REFUSE_LOG_MAX 4u

// EVERY REFUSAL GETS ITS OWN CODE AND ITS OWN NAME. There is no generic
// "failed": a refusal loses one feature, and a generic line cannot say which.
// wp_pso_substitute_refuse_name is pure, never returns NULL, and the selftest
// asserts the names pairwise-distinct.
//
// ORDER IS THE ORDER THEY ARE TESTED IN, and the numbers are the check order
// so a reader can see the cheap decisive tests first.
enum {
    WP_SUB_REFUSE_NONE = 0,

    // THE OPT-IN. The key is not set, so this module is inert and every
    // pipeline is forwarded exactly as the engine built it. This is the common
    // case and it is counted, not silent: a boot whose log says nothing about
    // substitution is a boot whose log cannot say whether the feature ran.
    WP_SUB_REFUSE_NOT_OPTED_IN,

    // The engine's descriptor carried no bytecode at all: pShaderBytecode was
    // NULL or BytecodeLength was zero. A different fault from an unreadable
    // container, and a different next step.
    WP_SUB_REFUSE_NO_ENGINE_BLOB,

    // wp_dxil_identify_ex refused the engine's container. Its own refusal code
    // is printed in this line, because "did not parse" on its own is not
    // actionable and the parser already knows which piece of evidence was
    // missing.
    WP_SUB_REFUSE_ENGINE_BLOB_UNREADABLE,

    // The container parsed and the payload says it is not a compute shader.
    WP_SUB_REFUSE_ENGINE_NOT_COMPUTE,

    // The recovered entry point is not the one this site replaces. EXACT
    // EQUALITY over the whole NUL-terminated name, never containment: "GTAO"
    // as a substring also matches "GTAOMain2", "NotGTAO" and "GTAODepth", and a
    // shader substituted against a name it is not renders the wrong image with
    // nothing in any log to say so. Safe as exact equality only because
    // wp_dxil_identify refuses any recovered name that is not a pure C
    // identifier, so a decorated form never arrives to be compared at all.
    WP_SUB_REFUSE_ENTRY_MISMATCH,

    // No capture record for this descriptor's pRootSignature. Without it the
    // binding contract is unknown, and an unknown contract is not a contract we
    // substitute against.
    WP_SUB_REFUSE_NO_ROOTSIG_RECORD,

    // The record exists but its parameter layout is unavailable - the parser
    // looked and declined, and the record says so rather than reporting zero
    // parameters.
    WP_SUB_REFUSE_LAYOUT_UNAVAILABLE,

    // The record carries WP_RSP_F_RANGES_SUMMARY: at least one descriptor table
    // has more than one range, so the per-parameter register and count are that
    // table's FIRST range only. A field-by-field comparison here would be a
    // wrong answer rather than a conservative one, so this refuses instead of
    // guessing. The full layout is readable through wp_rootsig_layout_read; the
    // next slice wires that, and this refusal is what it will replace.
    WP_SUB_REFUSE_LAYOUT_SUMMARY_ONLY,

    // THE ENGINE'S LAYOUT DOES NOT PROVIDE SOMETHING THIS REPLACEMENT BINDS.
    //
    // A RESOURCE question, not a LAYOUT one, and deliberately a separate code.
    // LAYOUT_MISMATCH says "these two descriptions differ", which has two very
    // different next steps hiding inside it:
    //
    //   * the engine binds everything we need and merely packs it differently
    //     (a t0..t1 table where we declared two separate descriptors, or the
    //     reverse). The fix is to re-declare our contract - no new shader, no
    //     new research.
    //   * the engine never binds, say, u1 at all. No re-declaring fixes that;
    //     the replacement shader has to change, because it reads a resource the
    //     engine does not have.
    //
    // Reporting both as "layout-mismatch" means the reader cannot tell a
    // ten-minute fix from a redesign, which is exactly what this module's rule
    // - every wrongness is a DISTINCT refusal with a different next step - is
    // for. Checked BEFORE the packing comparison, so it answers the resource
    // question on its own terms and the mismatch line stays about packing.
    WP_SUB_REFUSE_RESOURCE_ABSENT,
    WP_SUB_REFUSE_LAYOUT_MISMATCH,

    // No site has been armed. This is the state this slice SHIPS in.
    WP_SUB_REFUSE_REPLACEMENT_MISSING,

    // A site was armed and its replacement blob did not parse.
    WP_SUB_REFUSE_REPLACEMENT_UNREADABLE,

    // The armed replacement parsed and the payload says it is not compute.
    WP_SUB_REFUSE_REPLACEMENT_NOT_COMPUTE,

    // The armed replacement's own recovered entry point is not the one the site
    // declared. The arming was wrong, and it is refused at arm time.
    WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH,

    // The site declared no layout, so there is nothing to compare the engine's
    // measured one against. We will not substitute a shader whose binding
    // contract we were not told.
    WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING,

    // We tried, and the driver REFUSED our substitute. The engine's own blob
    // was then forwarded instead and the engine got a working pipeline. This is
    // the one refusal that means "we were wrong and the engine is fine", and it
    // is counted separately from the others precisely because it is the only one
    // where the engine would have been broken had the fallback not been there.
    WP_SUB_REFUSE_SUBSTITUTE_REJECTED,

    WP_SUB_REFUSE_COUNT
};

// Stable text for a refusal, for the log line and the census summary row. Never
// returns NULL; an out-of-range code names itself rather than claiming a reason.
const char* wp_pso_substitute_refuse_name(u32 code);

// One parameter of the binding contract a replacement site was compiled
// against. Field-for-field with struct WpRootSigParam, which is the projection
// the capture publishes - see src/d3d12/d3d12.h for why a record carrying
// WP_RSP_F_RANGES_SUMMARY cannot be compared this way.
struct WpSubExpectParam {
    u32 type;
    u32 count;
    u32 base_register;
    u32 visibility;
    u32 flags;
    u32 register_space;
    u32 range_count;
};

// The site a replacement slice arms: our bytecode, the engine entry point we
// are replacing, the entry point our bytecode declares, and the binding
// contract both were compiled against.
//
// The blob is a POINTER, not a copy. The authoring slice owns the bytes and they
// are `static const` generated headers, so the bytes outlive this module by
// construction. Copying them here would mean a second multi-kilobyte array and
// a second thing to keep in step with the build script that emits them.
struct WpPsoSubstituteSite {
    const u8* blob;
    u32       size;
    char      engine_entry[64];        // the engine's entry point, exactly
    char      replacement_entry[64];   // our entry point, exactly
    u32       param_count;
    struct WpSubExpectParam params[WP_SUB_MAX_PARAMS];
};

// THE OPT-IN. Called by the patchkeys.h installer, and ONLY when the key is on -
// the dispatch ladder in src/patches.cpp is `if (cfg->field) installer(cfg)`, so
// a key that is 0 never reaches this function at all. The setter therefore
// takes the value rather than reading it, so a caller that wants to disarm can.
void wp_pso_substitute_set_enabled(BOOL on);
BOOL wp_pso_substitute_enabled(void);

// Arm a site. Copies the site's scalars and its expected layout into this
// module and keeps the blob pointer; validates the replacement before it
// stores anything, so a site that is armed is a site whose bytes were read once
// and found to be a compute shader with the declared entry point.
//
// One site. A second arm replaces the first, and says so in the log: two armed
// sites would mean two answers to "which blob is ours", and picking one of them
// silently is a guess.
//
// REFUSES, into the same table every other refusal uses, so the census summary
// has one row for "the replacement is wrong" whether it was noticed at arming or
// at the pipeline:
//   WP_SUB_REFUSE_REPLACEMENT_UNREADABLE / _NOT_COMPUTE / _ENTRY_MISMATCH
//   WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING
BOOL wp_pso_substitute_arm(const struct WpPsoSubstituteSite* site, u32* refusal);

// THE PREDICATE. Pure with respect to the device: it reads the engine's
// descriptor, the capture tables and the armed site, and writes at most one
// descriptor and one refusal code. It calls no D3D12 entry point, so the
// selftest drives every branch of it with no GPU, no driver and no d3d12.dll.
//
// `in` is never written to. On WP_TRUE, `out` holds a copy of `in` with ONLY
// CS.pShaderBytecode and CS.BytecodeLength changed - the root signature, node
// mask, flags and cached blob are the engine's, because a descriptor rebuilt
// field by field is a re-implementation of a pipeline descriptor, and a
// re-implementation of a pipeline descriptor is one this module got wrong.
//
// On WP_FALSE, `out` is still written (a copy of `in`) so a caller cannot read
// an unwritten buffer, and `*refusal` names the cause.
BOOL wp_pso_substitute_apply(const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* in,
                             struct D3D12_COMPUTE_PIPELINE_STATE_DESC* out,
                             u32* refusal);

// Called by the hook when the driver refused our substitute, after it has
// re-forwarded the engine's own blob. `sub_hr` is the status our substitute
// produced; `engine_hr` is what the engine's own call then returned.
void wp_pso_substitute_note_rejected(HRESULT sub_hr, HRESULT engine_hr);

// ---- counters ---------------------------------------------------------------
// ATTEMPTS: every apply() call that reached the predicate, refused or not.
// SUBSTITUTED: pipelines actually created from our bytecode. This is the same
// number wp_pso_substitute_count() reports - that function is the shared
// interface's name for it and lives in src/d3d12/d3d12.cpp, which forwards here.
u32 wp_pso_substitute_attempts(void);
u32 wp_pso_substitute_substituted(void);
// Puts the word back, and exists for exactly one caller:
// wp_d3d12_capture_state_restore, whose struct carries this counter because the
// selftest has to be able to restore it. There is deliberately NO exported way to
// move it on the shipped path - apply() is the only thing that increments it -
// which is what makes "moves only on an actual substitution" a property of this
// module rather than a claim in a comment.
void wp_pso_substitute_set_substituted(u32 n);
u32 wp_pso_substitute_refuse_count(void);
// Clears the armed site and LEAVES THE COUNTERS ALONE. A test that needs an
// unarmed module but still wants to report which refusals it exercised uses this
// rather than wp_pso_substitute_test_reset, which would discard the very
// counters that answer that question. No caller on the shipped path.
void wp_pso_substitute_test_disarm(void);
u32 wp_pso_substitute_refuse_count_at(u32 code);
// Detail lines written-or-eligible per refusal reason. Exposed so the cap
// arithmetic is OBSERVABLE: a cap a test cannot read is a cap that can be wrong
// silently.
u32 wp_pso_substitute_log_count(u32 code);

// The whole observable state, for the selftest. This module's checks run
// IN-PROCESS inside the real game, so whatever a test leaves behind is what the
// shipped census summary reports - a test that poisons the thing it tests is
// worse than no test. Every field the module holds is in here, including the
// armed site and the armed flag.
struct WpPsoSubstituteState {
    u32 armed;
    u32 enabled;
    u32 attempts;
    u32 substituted;
    u32 refusals[WP_SUB_REFUSE_COUNT];
    u32 logged[WP_SUB_REFUSE_COUNT];
    u32 site_param_count;
    char site_engine_entry[64];
    char site_replacement_entry[64];
};
void wp_pso_substitute_state_save(struct WpPsoSubstituteState* out);
void wp_pso_substitute_state_restore(const struct WpPsoSubstituteState* in);

// Back to the state this slice SHIPS in: not armed, opt-in untouched at its
// compiled default of 0, every counter zero. Unlike wp_pso_substitute_arm there
// is deliberately no way to reach this from the shipped path - the arming is
// one-way once a slice that owns a shader has made it, and a disarmed-by-a-
// stray-call module is a feature that turns itself off. Named for the selftest
// it exists for.
void wp_pso_substitute_test_reset(void);

// The module's checks, in the shape wp_d3d12_selftest_run uses: *ran is set to
// the TOTAL number of checks and the return value is the number that FAILED.
i32 wp_pso_substitute_selftest_run(i32* ran);

#ifdef __cplusplus
}
#endif

#endif // WPATCH_D3D12_PSO_SUBSTITUTE_H