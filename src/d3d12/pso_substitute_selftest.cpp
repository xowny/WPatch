// WPatch - selftests for the guarded DXIL blob substitution.
//
// WHAT IS TESTABLE WITHOUT A DEVICE, AND WHY THESE CHECKS
// =======================================================
//
// Everything here. wp_pso_substitute_apply calls no D3D12 entry point, so every
// branch of the predicate is driven here with no GPU, no driver and no
// d3d12.dll loaded. That is a property of the design rather than luck: the
// predicate reads the capture tables, which this file publishes synthetic rows
// into, and decides. The only part that cannot be driven here is the driver's own
// verdict on our substitute, which is why WP_SUB_REFUSE_SUBSTITUTE_REJECTED is
// reached through the hook's own call.
//
// The failure class these checks exist for is the one that costs a PROCESS. A
// predicate that substitutes on a wrong-but-plausible fact renders the wrong
// image, and a predicate that substitutes when the engine asked for something
// else entirely hands the driver a descriptor it is entitled to reject. Both
// look identical from inside a boot nobody reads, so the guard is exercised here
// against constructed facts where each refusal has to be REACHED and move ITS OWN
// counter and no other.
//
// SAME CONTRACT AS THE SIBLING MODULES
// =====================================
//
// *ran is the TOTAL number of checks and the return value is the number that
// FAILED, so build.sh's "summary == logged PASS lines" accounting stays exact.
// That is why this is a module of its own rather than a handful of additions to
// selftest.cpp: the totals have to be summable from outside.
//
// STATE DISCIPLINE, WHICH COST THIS FILE TWO REWRITES TO GET RIGHT
// ================================================================
//
//   * The runner resets the module ONCE, at the top. Every test after that
//     ACCUMULATES, and a test that needs an unarmed module calls
//     wp_pso_substitute_test_disarm rather than the full reset. Resetting inside
//     each test is what a test wants and is exactly what destroys the
//     reachability summary at the bottom: a reset discards the record of
//     everything that ran before it, so the summary reported all fifteen
//     reasons UNREACHABLE on a run where fourteen had demonstrably just fired.
//   * The ONE exception is the log-cap test, which must start from zero to assert
//     an exact count - so it resets, and it runs LAST, after the summary has read
//     what it needs.
//   * The runner resets again on the way out. These checks run IN-PROCESS inside
//     the real game, so a counter or an ARMED SITE left behind becomes what the
//     shipped census summary reports - and an armed site left behind would mean
//     the shipped game substituted a blob this file made up.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

#include "pso_substitute.h"
#include "../generated/wp_gtao_dxil.h"

static i32 g_pass;
static i32 g_fail;

// WHY EVERY HELPER HERE IS noinline. This image is freestanding: it has no CRT
// and therefore no __chkstk, and clang emits a call to __chkstk as soon as ONE
// function's frame passes 4096 bytes - the symptom is a LINK error naming an
// intrinsic, not the function that grew. Every helper is called exactly once from
// the runner, so clang inlines them all and their frames SUM.
#define WP_SUBT_NOINLINE __attribute__((noinline))

static WP_SUBT_NOINLINE void check(const char* name, BOOL ok) {
    if (ok) { ++g_pass; wp_logf("selftest PASS %s", name); }
    else    { ++g_fail; wp_logf("selftest FAIL %s", name); }
}

// The size the file-scope fixture below is declared with, checked against the
// generated header by the FIRST thing the runner does. A generated array that
// changed length would otherwise make every copy below a buffer overflow that
// might still pass.
#define WP_SUBT_GTAO 8564u

// A mutable copy of the REAL blob, so the "this is not a compute shader" and "this
// does not parse" checks damage actual DXIL rather than a hand-typed array that
// agrees with itself. The file already depends on this blob being real: the entry
// point GTAOMain is the identity the predicate compares.
static u8 g_blob[WP_SUBT_GTAO];

// The engine's entry point as this build's own blob reports it, and the name a
// site would claim to replace. Spelled as literals because the whole point of
// one of the checks below is that the comparison is EXACT: a substring rule would
// pass "GTAO", and that is the defect being pinned.
// Both names are the ONE the generated header emits beside the blob it names.
// They were string literals here, which is a second copy of a fact dxc decided:
// rename the entry and every case in this file would refuse with an
// ENTRY_MISMATCH that names the name and not the cause.
#define T_ENGINE_ENTRY  wp_gtao_dxil_entry
#define T_OUR_ENTRY     wp_gtao_dxil_entry

static WP_SUBT_NOINLINE void t_copy_blob(void) {
    for (u32 i = 0; i < WP_SUBT_GTAO; ++i) {
        g_blob[i] = (i < wp_gtao_dxil_size) ? wp_gtao_dxil[i] : (u8)0;
    }
}

// The DXBC part table walk. Written out here rather than shared because
// dxil_selftest.cpp's copy is static to that file, and a test that re-derives the
// number it is testing is free to drift from the thing it verifies.
//
// IT RETURNS PAST THE EIGHT-BYTE PART HEADER, and that + 8u is the whole reason
// this function is spelled out. The first version returned `blob + off`, so
// "payload + 0x02" - which is the DXIL ProgramVersion's shader-kind byte - landed
// on the part SIZE's high half instead. Every check that used it then saw the
// parser refuse with no-DXIL-part, which reads as "this blob has no DXIL in it"
// and is nothing of the kind. dxil_selftest.cpp's find_part gets this right; the
// entire difference is the + 8u.
static WP_SUBT_NOINLINE const u8* t_find_part(const u8* blob, u32 size,
                                              const char* fourcc, u32* part_size) {
    if (part_size) *part_size = 0u;
    if (!blob || size < 0x24u) return WP_NULL;
    u32 count = (u32)blob[0x1C] | ((u32)blob[0x1D] << 8) |
                ((u32)blob[0x1E] << 16) | ((u32)blob[0x1F] << 24);
    if (count == 0u || count > 32u) return WP_NULL;
    for (u32 i = 0; i < count; ++i) {
        u32 at = 0x20u + i * 4u;
        if (at + 4u > size) return WP_NULL;
        u32 off = (u32)blob[at] | ((u32)blob[at + 1u] << 8) |
                  ((u32)blob[at + 2u] << 16) | ((u32)blob[at + 3u] << 24);
        if (off + 8u > size) return WP_NULL;
        if (blob[off] == (u8)fourcc[0] && blob[off + 1u] == (u8)fourcc[1] &&
            blob[off + 2u] == (u8)fourcc[2] && blob[off + 3u] == (u8)fourcc[3]) {
            if (part_size) {
                *part_size = (u32)blob[off + 4u] | ((u32)blob[off + 5u] << 8) |
                             ((u32)blob[off + 6u] << 16) | ((u32)blob[off + 7u] << 24);
            }
            return blob + off + 8u;
        }
    }
    return WP_NULL;
}

// Byte-for-byte descriptor compare. Used to prove the two things a substitution
// must never do: change a field it did not mean to, and write to the engine's own
// descriptor.
static WP_SUBT_NOINLINE BOOL t_desc_same(const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* a,
                                         const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* b) {
    const u8* x = (const u8*)a;
    const u8* y = (const u8*)b;
    for (u32 i = 0; i < (u32)sizeof *a; ++i) {
        if (x[i] != y[i]) return WP_FALSE;
    }
    return WP_TRUE;
}

// The engine's descriptor as a hook would have snapshotted it. Deliberately full of
// values a substitution has no business touching - a cached blob pointer, a
// non-default node mask, non-zero flags - because a check that only proves "the
// bytecode changed" would pass on an implementation that also quietly zeroed them.
static WP_SUBT_NOINLINE void t_engine_desc(struct D3D12_COMPUTE_PIPELINE_STATE_DESC* d,
                                           void* rs) {
    for (u32 i = 0; i < (u32)sizeof *d; ++i) ((u8*)d)[i] = 0u;
    d->pRootSignature = rs;
    d->CS.pShaderBytecode        = (const void*)wp_gtao_dxil;
    d->CS.BytecodeLength         = (usize)wp_gtao_dxil_size;
    d->NodeMask                 = 3u;
    d->_pad0                    = 0u;
    d->CachedPSO.pCachedBlob    = (const void*)(usize)0x00C0FFEEu;
    d->CachedPSO.CachedBlobSizeInBytes = 128u;
    d->Flags = 0x3u;
}

// A capture record with a layout, so the comparison has something to compare
// against. Two parameters chosen to differ from each other in register AND
// register space, because two signatures that differ only in register space bind
// t7 in space 0 and t7 in space 1, which are different resources - so a
// comparison that ignored register_space would be wrong rather than merely loose.
static WP_SUBT_NOINLINE void t_layout_record(struct WpRootSigInfo* r, u32 flags) {
    for (u32 i = 0; i < (u32)sizeof *r; ++i) ((u8*)r)[i] = 0u;
    r->param_count  = 2u;
    r->layout_flags = flags;
    r->blob_size    = 216u;
    r->part_count   = 3u;
    r->version_major = 1u;
    r->version_minor = 1u;
    r->params[0].type = WP_D3D12_ROOT_PARAMETER_TYPE_CBV;
    r->params[0].count = 1u;
    r->params[0].base_register = 0u;
    r->params[0].visibility = WP_D3D12_SHADER_VISIBILITY_ALL;
    r->params[0].register_space = 0u;
    r->params[0].range_count = 0u;
    r->params[1].type = WP_D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    r->params[1].count = 1u;
    r->params[1].base_register = 1u;
    r->params[1].visibility = WP_D3D12_SHADER_VISIBILITY_ALL;
    r->params[1].register_space = 0u;
    r->params[1].range_count = 1u;
}

// The site a replacement slice would arm. `param_count` 0 is a legal argument to
// this helper and means "somebody did not fill this in" - one of the checks below
// is exactly that case.
static WP_SUBT_NOINLINE void t_site(struct WpPsoSubstituteSite* s, const char* engine_entry,
                                    u32 param_count) {
    for (u32 i = 0; i < (u32)sizeof *s; ++i) ((u8*)s)[i] = 0u;
    s->blob   = wp_gtao_dxil;
    s->size   = wp_gtao_dxil_size;
    s->param_count = param_count;
    wp_strcpy_z(s->engine_entry, sizeof s->engine_entry, engine_entry);
    wp_strcpy_z(s->replacement_entry, sizeof s->replacement_entry, T_OUR_ENTRY);
    // The engine record's shape, so the comparison has something to agree with.
    s->params[0].type = WP_D3D12_ROOT_PARAMETER_TYPE_CBV;
    s->params[0].count = 1u;
    s->params[0].base_register = 0u;
    s->params[0].visibility = WP_D3D12_SHADER_VISIBILITY_ALL;
    s->params[0].register_space = 0u;
    s->params[0].range_count = 0u;
    s->params[1].type = WP_D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    s->params[1].count = 1u;
    s->params[1].base_register = 1u;
    s->params[1].visibility = WP_D3D12_SHADER_VISIBILITY_ALL;
    s->params[1].register_space = 0u;
    s->params[1].range_count = 1u;
}

// Synthetic root-signature identities. Never dereferenced: wp_rootsig_find keys on
// the POINTER the capture was handed, which is exactly the identity the engine
// itself uses, so a synthetic address is a complete substitute for a real one and
// keeps this file from touching a COM object.
static void* const T_RS = (void*)(usize)0x00007FF600000001ull;
static void* const T_RS_UNRECORDED = (void*)(usize)0x00007FF600000009ull;

// ---------------------------------------------------------------------------
// THE NAMES. A refusal that cannot be named is a refusal a reader cannot act on,
// and two refusals sharing a name are two status rows that cannot be told apart.
//
// wp_streq_ci is BOOLEAN and returns 1 when the strings are EQUAL, so a
// distinctness check must assert == 0. Written the other way round this check
// would pass on two identical names - the exact inversion the capture selftest
// warns about at src/d3d12/d3d12_selftest.cpp:3779.
// ---------------------------------------------------------------------------
static WP_SUBT_NOINLINE void test_refusal_names(void) {
    for (u32 i = 1u; i < WP_SUB_REFUSE_COUNT; ++i) {
        const char* a = wp_pso_substitute_refuse_name(i);
        check("subst_refusal_names_a_reason", a[0] != 0);
        for (u32 j = i + 1u; j < WP_SUB_REFUSE_COUNT; ++j) {
            check("subst_refusal_names_are_pairwise_distinct",
                  wp_streq_ci(a, wp_pso_substitute_refuse_name(j)) == 0);
        }
    }
    // An out-of-range code names ITSELF rather than claiming a reason, and neither
    // boundary borrows another boundary's name. A summary row that printed
    // "unknown-refusal" for a code this module can emit would be indistinguishable
    // from a code it cannot.
    check("subst_refusal_out_of_range_names_itself",
          wp_streq_ci(wp_pso_substitute_refuse_name(WP_SUB_REFUSE_COUNT),
                      "unknown-refusal") == 1);
    check("subst_refusal_the_highest_code_names_itself",
          wp_streq_ci(wp_pso_substitute_refuse_name(0xFFFFFFFFu),
                      "unknown-refusal") == 1);
    check("subst_refusal_none_is_named_none",
          wp_streq_ci(wp_pso_substitute_refuse_name(0u), "none") == 1);
}

// ---------------------------------------------------------------------------
// THE SHIPPED STATE. This slice arms nothing, so a boot that has never been told to
// must leave every counter at zero and refuse rather than substitute.
//
// It runs IMMEDIATELY after the runner's single reset, because that is the only
// moment at which "nothing has happened yet" is a statement about the module
// rather than about the previous test.
// ---------------------------------------------------------------------------
static WP_SUBT_NOINLINE void test_ships_inert(void) {
    check("subst_ships_with_the_opt_in_off",
          wp_pso_substitute_enabled() == WP_FALSE);
    check("subst_ships_with_no_refusal_recorded",
          wp_pso_substitute_refuse_count() == 0u);
    check("subst_ships_with_nothing_substituted",
          wp_pso_substitute_substituted() == 0u);
    check("subst_ships_with_no_attempts",
          wp_pso_substitute_attempts() == 0u);
}

// ---------------------------------------------------------------------------
// THE OPT-OUT PATH. The engine's descriptor must come out the other side
// bit-identical, and the input must not have been written to - because the hook
// forwards the ENGINE'S OWN POINTER, not the copy this function fills in.
// ---------------------------------------------------------------------------
static WP_SUBT_NOINLINE void test_opt_out_forwards_untouched(void) {
    struct D3D12_COMPUTE_PIPELINE_STATE_DESC in, out, pristine;
    u32 why = 0xFFFFFFFFu;
    t_engine_desc(&in, T_RS);
    pristine = in;

    check("subst_opt_out_refuses_not_opted_in",
          wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_NOT_OPTED_IN);
    check("subst_opt_out_counts_the_attempt",
          wp_pso_substitute_attempts() == 1u);
    check("subst_opt_out_does_not_substitute",
          wp_pso_substitute_substituted() == 0u);
    check("subst_opt_out_forwards_the_engine_descriptor_untouched",
          t_desc_same(&out, &pristine));
    check("subst_opt_out_never_writes_to_the_engines_descriptor",
          t_desc_same(&in, &pristine));
    // And the count, which is what makes an inert module observable rather than
    // merely quiet.
    check("subst_opt_out_is_counted_by_reason",
          wp_pso_substitute_refuse_count_at(WP_SUB_REFUSE_NOT_OPTED_IN) == 1u);
}

// ---------------------------------------------------------------------------
// THE ENGINE-SIDE REFUSALS. Each is driven by breaking exactly ONE fact, and each
// has to be REACHED - a refusal path that is never taken is a path that can be
// wrong without anything noticing.
//
// ACCUMULATES: no reset here, because this file's reachability summary reads these
// counts. The module is unarmed and the opt-in is on when this is entered.
// ---------------------------------------------------------------------------
static WP_SUBT_NOINLINE void test_engine_side_refusals(void) {
    struct D3D12_COMPUTE_PIPELINE_STATE_DESC in, out;
    struct WpRootSigInfo rec;
    u32 why = 0xFFFFFFFFu;

    wp_pso_substitute_set_enabled(WP_TRUE);

    // 1. NO BYTECODE. Two spellings of one fault, both checked because the hook can
    //    hand over either.
    t_engine_desc(&in, T_RS);
    in.CS.pShaderBytecode = WP_NULL;
    check("subst_refuses_a_null_bytecode_pointer",
          wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_NO_ENGINE_BLOB);
    t_engine_desc(&in, T_RS);
    in.CS.BytecodeLength = 0u;
    check("subst_refuses_a_zero_bytecode_length",
          wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_NO_ENGINE_BLOB);

    // 2. NOT A CONTAINER. Bad magic, and a buffer shorter than the header - two
    //    different parser refusals under one reason, because the parser's OWN code
    //    is printed in the log line and is the actionable part.
    t_copy_blob();
    g_blob[0] = (u8)'Q';
    t_engine_desc(&in, T_RS);
    in.CS.pShaderBytecode = (const void*)g_blob;
    in.CS.BytecodeLength   = (usize)wp_gtao_dxil_size;
    check("subst_refuses_a_blob_that_is_not_a_container",
          wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_ENGINE_BLOB_UNREADABLE);
    t_copy_blob();
    t_engine_desc(&in, T_RS);
    in.CS.pShaderBytecode = (const void*)g_blob;
    in.CS.BytecodeLength   = 31u;
    check("subst_refuses_a_truncated_blob",
          wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_ENGINE_BLOB_UNREADABLE);

    // 3. NOT COMPUTE. The shader-kind word lives at DXIL payload + 0x02, which is
    //    where the dxil selftest pins it; 0x00 is D3D12_SHADER_KIND_PIXEL. A
    //    non-compute container reaching a CreateComputePipelineState call site means
    //    the SLOT NUMBER is wrong, and reporting that as "a shader we chose not to
    //    replace" would send the reader to the wrong file.
    {
        u32 part_size = 0u;
        const u8* payload = t_find_part(wp_gtao_dxil, wp_gtao_dxil_size, "DXIL",
                                        &part_size);
        check("subst_test_can_locate_the_dxil_part",
              (payload != WP_NULL) && part_size > 24u);
        if (payload != WP_NULL) {
            t_copy_blob();
            g_blob[(u32)(payload - wp_gtao_dxil) + 2u] = 0x00u;
            g_blob[(u32)(payload - wp_gtao_dxil) + 3u] = 0x00u;
            t_engine_desc(&in, T_RS);
            in.CS.pShaderBytecode = (const void*)g_blob;
            in.CS.BytecodeLength   = (usize)wp_gtao_dxil_size;
            check("subst_refuses_a_container_that_is_not_compute",
                  wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
                  why == (u32)WP_SUB_REFUSE_ENGINE_NOT_COMPUTE);
        }
    }
    // Back to the real bytes, so the checks after this one are testing the fixture
    // rather than a residue of the mutation above.
    t_copy_blob();

    // 4. A ROOT SIGNATURE WE NEVER CAPTURED.
    t_engine_desc(&in, T_RS_UNRECORDED);
    check("subst_refuses_when_no_root_signature_record_exists",
          wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_NO_ROOTSIG_RECORD);

    // 5. THE ENTRY POINT, AND THE WORD "EXACTLY". Both checks use the same blob.
    //    The second is the one that matters: "GTAO" IS a substring of "GTAOMain",
    //    so a containment rule would pass it and substitute against a name the site
    //    never declared.
    {
        struct WpPsoSubstituteSite site;
        u32 armed = 0u;
        t_site(&site, "NotTheShaderWeWant", 2u);
        armed = wp_pso_substitute_arm(&site, &why);
        check("subst_arming_a_well_formed_site_succeeds", armed == WP_TRUE);
        t_engine_desc(&in, T_RS);
        t_layout_record(&rec, 0u);
        wp_rootsig_record(&rec, T_RS);
        check("subst_refuses_a_shader_it_does_not_target",
              wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
              why == (u32)WP_SUB_REFUSE_ENTRY_MISMATCH);

        t_site(&site, "GTAO", 2u);
        armed = wp_pso_substitute_arm(&site, &why);
        check("subst_arming_a_prefix_site_succeeds_as_a_site", armed == WP_TRUE);
        check("subst_entry_point_match_is_exact_and_not_containment",
              wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
              why == (u32)WP_SUB_REFUSE_ENTRY_MISMATCH);
    }

    // 6. THE LAYOUT, in its three distinct shapes.
    {
        struct WpPsoSubstituteSite site;
        t_site(&site, T_ENGINE_ENTRY, 2u);
        wp_pso_substitute_arm(&site, &why);

        // A record whose layout the parser declined: param_count 0 and the flag
        // set. Zero is the ABSENCE of a layout, not a signature with no parameters,
        // and comparing it would refuse a shader for a reason that says the
        // engine's signature is empty.
        t_layout_record(&rec, (u32)WP_RSP_F_LAYOUT_UNAVAILABLE);
        rec.param_count = 0u;
        wp_rootsig_record(&rec, T_RS);
        t_engine_desc(&in, T_RS);
        check("subst_refuses_a_layout_that_is_unavailable",
              wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
              why == (u32)WP_SUB_REFUSE_LAYOUT_UNAVAILABLE);

        // A multi-range table. The per-parameter register and count are that
        // table's FIRST range, so a field-by-field comparison here would produce a
        // confidently wrong answer rather than a cautious refusal.
        t_layout_record(&rec, (u32)WP_RSP_F_RANGES_SUMMARY);
        wp_rootsig_record(&rec, T_RS);
        t_engine_desc(&in, T_RS);
        check("subst_refuses_a_layout_that_is_only_a_summary",
              wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
              why == (u32)WP_SUB_REFUSE_LAYOUT_SUMMARY_ONLY);

        // A difference in REGISTER SPACE is a difference in RESOURCES, not in
        // packing: t7 in space 0 and t7 in space 2 are different resources, so
        // the engine does not bind the register this replacement reads. This is
        // therefore a RESOURCE_ABSENT, and it is the case that shows why the
        // split exists - reported as a layout-mismatch it would read as "repack
        // the contract", which cannot work here.
        t_layout_record(&rec, 0u);
        rec.params[1].register_space = 2u;
        wp_rootsig_record(&rec, T_RS);
        t_engine_desc(&in, T_RS);
        check("subst_refuses_a_resource_the_engine_binds_in_another_space",
              wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
              why == (u32)WP_SUB_REFUSE_RESOURCE_ABSENT);

        // A shorter parameter list means the engine declares fewer resources, so
        // one of ours is simply not there.
        t_layout_record(&rec, 0u);
        rec.param_count = 1u;
        wp_rootsig_record(&rec, T_RS);
        t_engine_desc(&in, T_RS);
        check("subst_refuses_a_layout_with_a_different_parameter_count",
              wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
              why == (u32)WP_SUB_REFUSE_RESOURCE_ABSENT);

        // AND THE PACKING CASE, which is what LAYOUT_MISMATCH is for. The engine
        // binds a t0..t1 table where the site declared t1 on its own. Every
        // register this replacement reads IS provided - [0,2) covers [1,2) - so
        // this passes the resource question and fails the packing one. Without
        // this case the packing refusal would be unreachable, and an unreachable
        // refusal is a census row that can never move.
        t_layout_record(&rec, 0u);
        rec.params[1].base_register = 0u;
        rec.params[1].count = 2u;
        wp_rootsig_record(&rec, T_RS);
        t_engine_desc(&in, T_RS);
        check("subst_refuses_a_layout_that_is_only_packed_differently",
              wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
              why == (u32)WP_SUB_REFUSE_LAYOUT_MISMATCH);

        // And the covering direction: an engine table that is WIDER than what the
        // site declared also provides it. t0..t3 covers our t1, so this is a
        // packing difference rather than a missing resource - which is the claim
        // the containment check makes, pinned in the direction a strict equality
        // test would have gotten backwards.
        t_layout_record(&rec, 0u);
        rec.params[1].base_register = 0u;
        rec.params[1].count = 4u;
        wp_rootsig_record(&rec, T_RS);
        t_engine_desc(&in, T_RS);
        check("subst_a_wider_engine_table_still_provides_the_resource",
              wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
              why == (u32)WP_SUB_REFUSE_LAYOUT_MISMATCH);

        // A count of ZERO on the engine's side must never satisfy a real
        // requirement. An empty span covers an empty span under `elo <= wlo &&
        // whi <= ehi`, so without this guard a zero-count parameter would make
        // any resource look provided.
        t_layout_record(&rec, 0u);
        rec.params[1].count = 0u;
        wp_rootsig_record(&rec, T_RS);
        t_engine_desc(&in, T_RS);
        check("subst_an_empty_engine_parameter_provides_nothing",
              wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
              why == (u32)WP_SUB_REFUSE_RESOURCE_ABSENT);
    }

    // 7. AN ARMED SITE THAT WAS NEVER TOLD ITS CONTRACT. param_count 0 is not a
    //    legal root signature - the parser refuses one - so it is a statement that
    //    nobody filled the site in, not a claim that the engine's signature is
    //    empty. Checked BEFORE the comparison in the predicate precisely so it is
    //    not reported as a MISMATCH, which would blame the engine.
    {
        struct WpPsoSubstituteSite site;
        t_site(&site, T_ENGINE_ENTRY, 0u);
        wp_pso_substitute_arm(&site, &why);
        t_layout_record(&rec, 0u);
        wp_rootsig_record(&rec, T_RS);
        t_engine_desc(&in, T_RS);
        check("subst_refuses_an_armed_site_that_declared_no_layout",
              wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
              why == (u32)WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING);
    }

    // 8. AND THE STATE THIS SLIDE SHIPS IN.
    //
    // DISARM, NOT RESET. A reset would discard the counts of every refusal above,
    // which is the record this file's reachability summary reads at the end - see
    // test_every_refusal_was_reached. Only the armed site has to go, and the opt-in
    // stays on, because the refusal under test is reached PAST the opt-in.
    wp_pso_substitute_test_disarm();
    t_engine_desc(&in, T_RS);
    t_layout_record(&rec, 0u);
    wp_rootsig_record(&rec, T_RS);
    check("subst_refuses_when_no_replacement_is_armed",
          wp_pso_substitute_apply(&in, &out, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_REPLACEMENT_MISSING);
}

// ---------------------------------------------------------------------------
// THE ARMING REFUSALS. A site is validated BEFORE it is stored, so an armed site is
// one whose bytes have already been read and found to be a compute shader carrying
// the declared entry point.
//
// ACCUMULATES, and is entered unarmed.
// ---------------------------------------------------------------------------
static WP_SUBT_NOINLINE void test_arming_refusals(void) {
    struct WpPsoSubstituteSite site;
    u32 why = 0xFFFFFFFFu;
    u32 armed_before = wp_pso_substitute_refuse_count();

    check("subst_arming_refuses_a_null_site",
          wp_pso_substitute_arm(WP_NULL, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_REPLACEMENT_MISSING);

    t_site(&site, T_ENGINE_ENTRY, 2u);
    site.blob = WP_NULL;
    check("subst_arming_refuses_a_site_with_no_blob",
          wp_pso_substitute_arm(&site, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_REPLACEMENT_MISSING);

    // An empty name would satisfy wp_streq_ci against any other empty name, which is
    // the one answer this module must never produce, so it is refused rather than
    // compared.
    t_site(&site, T_ENGINE_ENTRY, 2u);
    site.engine_entry[0] = 0;
    check("subst_arming_refuses_an_empty_entry_name",
          wp_pso_substitute_arm(&site, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH);

    t_copy_blob();
    g_blob[0] = (u8)'Q';
    t_site(&site, T_ENGINE_ENTRY, 2u);
    site.blob = g_blob;
    check("subst_arming_refuses_an_unreadable_replacement",
          wp_pso_substitute_arm(&site, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_REPLACEMENT_UNREADABLE);

    {
        u32 part_size = 0u;
        const u8* payload = t_find_part(wp_gtao_dxil, wp_gtao_dxil_size, "DXIL",
                                        &part_size);
        if (payload != WP_NULL) {
            t_copy_blob();
            g_blob[(u32)(payload - wp_gtao_dxil) + 2u] = 0x00u;
            g_blob[(u32)(payload - wp_gtao_dxil) + 3u] = 0x00u;
            t_site(&site, T_ENGINE_ENTRY, 2u);
            site.blob = g_blob;
            check("subst_arming_refuses_a_non_compute_replacement",
                  wp_pso_substitute_arm(&site, &why) == WP_FALSE &&
                  why == (u32)WP_SUB_REFUSE_REPLACEMENT_NOT_COMPUTE);
        }
    }

    t_copy_blob();
    t_site(&site, T_ENGINE_ENTRY, 2u);
    wp_strcpy_z(site.replacement_entry, sizeof site.replacement_entry, "SomeOtherMain");
    check("subst_arming_refuses_a_replacement_whose_entry_does_not_match",
          wp_pso_substitute_arm(&site, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_REPLACEMENT_ENTRY_MISMATCH);

    // NOT CLAMPED. A contract with more parameters than the capture can hold cannot
    // be compared, and clamping would compare a PREFIX and call it the whole thing.
    t_site(&site, T_ENGINE_ENTRY, WP_SUB_MAX_PARAMS + 1u);
    check("subst_arming_refuses_more_parameters_than_the_capture_can_hold",
          wp_pso_substitute_arm(&site, &why) == WP_FALSE &&
          why == (u32)WP_SUB_REFUSE_REPLACEMENT_LAYOUT_MISSING);

    // Every arming refusal moved the table. Asserted as a whole rather than
    // per-check because the per-check assertions above already pin the code, and
    // this pins that the ARMING path and the APPLY path share one table - which is
    // what lets the census summary carry one row for "the replacement is wrong"
    // whether it was noticed at arming or at the pipeline.
    check("subst_arming_failures_are_counted_in_the_same_table",
          wp_pso_substitute_refuse_count() > armed_before);
}

// ---------------------------------------------------------------------------
// THE SUCCESS, AND THE TWO THINGS IT MUST NOT DO.
//
// This is the only place a substitution happens, so it is where the counter the
// census summary prints gets exercised - and where the two properties that make
// substitution survivable are pinned: only the bytecode changes, and the engine's
// own descriptor is never written.
//
// ACCUMULATES; the substituted count is read as a DELTA.
// ---------------------------------------------------------------------------
static WP_SUBT_NOINLINE void test_substitutes_when_everything_agrees(void) {
    struct WpPsoSubstituteSite site;
    struct WpRootSigInfo rec;
    struct D3D12_COMPUTE_PIPELINE_STATE_DESC in, out, pristine;
    u32 why = 0xFFFFFFFFu;
    u32 before = wp_pso_substitute_substituted();

    t_site(&site, T_ENGINE_ENTRY, 2u);
    check("subst_arming_the_success_site_succeeds",
          wp_pso_substitute_arm(&site, &why) == WP_TRUE);
    t_layout_record(&rec, 0u);
    wp_rootsig_record(&rec, T_RS);

    t_engine_desc(&in, T_RS);
    pristine = in;
    check("subst_substitutes_when_every_fact_agrees",
          wp_pso_substitute_apply(&in, &out, &why) == WP_TRUE &&
          why == (u32)WP_SUB_REFUSE_NONE);
    check("subst_the_out_descriptor_carries_our_blob",
          out.CS.pShaderBytecode == (const void*)wp_gtao_dxil &&
          out.CS.BytecodeLength == (usize)wp_gtao_dxil_size);

    // ONLY THE BYTECODE. Every other field compared against the pristine snapshot,
    // one at a time, so a failure names which field moved instead of only saying
    // that something did.
    check("subst_substitution_keeps_the_roots_signature",
          out.pRootSignature == pristine.pRootSignature);
    check("subst_substitution_keeps_the_node_mask",
          out.NodeMask == pristine.NodeMask);
    check("subst_substitution_keeps_the_pso_flags",
          out.Flags == pristine.Flags);
    check("subst_substitution_keeps_the_cached_blob",
          out.CachedPSO.pCachedBlob == pristine.CachedPSO.pCachedBlob &&
          out.CachedPSO.CachedBlobSizeInBytes ==
              pristine.CachedPSO.CachedBlobSizeInBytes);
    check("subst_substitution_changes_nothing_but_the_bytecode",
          out.pRootSignature == pristine.pRootSignature &&
          out.NodeMask == pristine.NodeMask && out.Flags == pristine.Flags &&
          out.CachedPSO.pCachedBlob == pristine.CachedPSO.pCachedBlob &&
          out.CachedPSO.CachedBlobSizeInBytes ==
              pristine.CachedPSO.CachedBlobSizeInBytes);

    // AND THE ENGINE'S DESCRIPTOR IS NOT WRITTEN. The hook forwards the ENGINE'S OWN
    // POINTER on every refusal and copies this module's answer into its own local,
    // so a write here would be a write into the engine's memory.
    check("subst_substitution_never_writes_to_the_engines_descriptor",
          t_desc_same(&in, &pristine));

    // THE COUNTER. It moved exactly once, on the one call that substituted.
    check("subst_the_substitution_counter_moves_on_a_substitution",
          wp_pso_substitute_substituted() == before + 1u);
    // AND THE SHARED INTERFACE'S NAME FOR IT AGREES. Two counters would be two
    // numbers a reader could believe.
    check("subst_the_shared_interface_counter_agrees_with_this_module",
          wp_pso_substitute_count() == wp_pso_substitute_substituted());

    // A refusal AFTER a substitution must not move it. Stated separately because
    // "the counter moved" and "the counter moved only on substitutions" are
    // different claims and the second is the useful one.
    t_layout_record(&rec, (u32)WP_RSP_F_LAYOUT_UNAVAILABLE);
    wp_rootsig_record(&rec, T_RS);
    wp_pso_substitute_apply(&in, &out, &why);
    check("subst_a_refusal_after_a_substitution_does_not_move_the_counter",
          wp_pso_substitute_substituted() == before + 1u);
}

// ---------------------------------------------------------------------------
// THE DRIVER REFUSED OURS.
//
// The one refusal that means we were wrong and the engine was saved by the
// fallback. It is reached through the hook's own call rather than through the
// predicate, because it is the only one whose cause is outside this module.
//
// ACCUMULATES: the baseline is read from the running total rather than from a
// reset, so every refusal the earlier tests recorded survives this one.
// ---------------------------------------------------------------------------
static WP_SUBT_NOINLINE void test_driver_rejection_is_recorded(void) {
    const u32 before = wp_pso_substitute_refuse_count_at(WP_SUB_REFUSE_SUBSTITUTE_REJECTED);
    wp_pso_substitute_note_rejected((HRESULT)0x80004005u, (HRESULT)0);
    check("subst_records_a_driver_that_refused_our_substitute",
          wp_pso_substitute_refuse_count_at(WP_SUB_REFUSE_SUBSTITUTE_REJECTED)
              == before + 1u);
}

// ---------------------------------------------------------------------------
// NO DEAD ENUM VALUE.
//
// Every refusal in the table is driven by the tests above, and this asserts the
// result: each code was REACHED. An unreachable refusal is not harmless - it is a
// row in the census summary that can never move, which reads to a reader as "this
// never happens" about a cause nobody has proved cannot happen.
//
// IT READS THE MODULE'S OWN COUNTERS, which is why the tests above accumulate and
// why only the cap test - which runs after this - resets. An earlier version
// reset inside every test, and this then reported all fifteen reasons UNREACHABLE
// on a run where fourteen had demonstrably just fired: a summary that cannot be
// believed, and worse than no summary at all.
// ---------------------------------------------------------------------------
static WP_SUBT_NOINLINE void test_every_refusal_was_reached(void) {
    for (u32 i = 1u; i < WP_SUB_REFUSE_COUNT; ++i) {
        const BOOL reached =
            (wp_pso_substitute_refuse_count_at(i) > 0u) ? WP_TRUE : WP_FALSE;
        // The NAME is in the check text on purpose: a bare "some refusal was not
        // reached" sends the reader to the enum, and this file is where the answer
        // is.
        char name[96];
        wp_format(name, sizeof name,
                  reached ? "subst_the_%s_refusal_was_reached"
                          : "subst_the_%s_refusal_is_UNREACHABLE",
                  wp_pso_substitute_refuse_name(i));
        check(name, reached);
    }
    check("subst_the_refusal_total_covers_every_reason",
          wp_pso_substitute_refuse_count() > 0u);
}

// ---------------------------------------------------------------------------
// THE LOG CAP, MADE OBSERVABLE. AND THE ONE TEST THAT RESETS.
//
// These refusals fire once per compute pipeline, and an engine with thousands of
// PSOs produces thousands. A writer that quietly logs fewer events than it
// observed is a failure class this project has paid for repeatedly, so the COUNT
// must survive the cap even though the LINES do not. Both halves are asserted: the
// count reaches the true total, and the written lines stop at the cap.
//
// IT RUNS LAST because it must start from zero to assert an exact count, and a
// reset here would erase the evidence the reachability summary above just read.
// ---------------------------------------------------------------------------
static WP_SUBT_NOINLINE void test_the_log_cap_is_bounded_but_the_count_is_not(void) {
    struct D3D12_COMPUTE_PIPELINE_STATE_DESC in, out;
    struct WpRootSigInfo rec;
    u32 why = 0u;
    const u32 kDrives = 25u;

    wp_pso_substitute_test_reset();
    wp_d3d12_capture_reset_tables();
    wp_pso_substitute_set_enabled(WP_TRUE);
    // A CAPTURED ROOT SIGNATURE, so the refusal this drives is replacement-missing
    // and not one of the earlier ones. Without it the calls below stop at
    // no-rootsig-record, the counts asserted here stay zero, and the whole cap check
    // passes over a reason that never fired.
    t_layout_record(&rec, 0u);
    wp_rootsig_record(&rec, T_RS);

    for (u32 i = 0; i < kDrives; ++i) {
        t_engine_desc(&in, T_RS);
        wp_pso_substitute_apply(&in, &out, &why);
    }
    check("subst_the_cap_test_reached_the_reason_it_measures",
          why == (u32)WP_SUB_REFUSE_REPLACEMENT_MISSING);
    check("subst_every_refusal_is_counted_even_when_the_line_is_capped",
          wp_pso_substitute_refuse_count_at(WP_SUB_REFUSE_REPLACEMENT_MISSING)
              == kDrives);
    check("subst_detail_lines_stop_at_the_named_cap",
          wp_pso_substitute_log_count(WP_SUB_REFUSE_REPLACEMENT_MISSING)
              == (u32)WP_SUB_REFUSE_LOG_MAX);
    // The cap is READABLE, which is what makes it a cap rather than a silence: a cap
    // a test cannot read is a cap that can be wrong without anyone noticing.
    check("subst_the_log_cap_is_a_positive_readable_number",
          WP_SUB_REFUSE_LOG_MAX > 0u &&
          wp_pso_substitute_log_count(WP_SUB_REFUSE_REPLACEMENT_MISSING)
              <= (u32)WP_SUB_REFUSE_LOG_MAX);
    check("subst_an_out_of_range_log_count_reads_zero",
          wp_pso_substitute_log_count(WP_SUB_REFUSE_COUNT) == 0u);
}

// ---------------------------------------------------------------------------
// THE RUNNER. THE ORDER IS PART OF THE CONTRACT; see the state discipline note at
// the top of this file.
// ---------------------------------------------------------------------------
i32 wp_pso_substitute_selftest_run(i32* ran) {
    i32 pass_before = g_pass;
    i32 fail_before = g_fail;

    wp_logf("selftest: pso-substitute module checks begin");

    // The fixture size is asserted BEFORE anything touches g_blob. A generated array
    // that changed length would otherwise make every copy below a buffer overflow
    // that might still pass.
    check("subst_fixture_size_matches_the_generated_header",
          wp_gtao_dxil_size == WP_SUBT_GTAO);

    // THE ONE RESET AT THE TOP, so test_ships_inert can say "nothing has happened
    // yet" as a statement about the module.
    wp_pso_substitute_test_reset();
    wp_d3d12_capture_reset_tables();

    test_refusal_names();                          // touches no module state
    test_ships_inert();
    test_opt_out_forwards_untouched();             // first apply; attempts 0 -> 1
    test_engine_side_refusals();                   // accumulates; ends unarmed
    test_arming_refusals();                        // accumulates; entered unarmed
    test_substitutes_when_everything_agrees();     // accumulates; substitutes once
    test_driver_rejection_is_recorded();           // accumulates
    test_every_refusal_was_reached();              // READS what the above recorded
    test_the_log_cap_is_bounded_but_the_count_is_not();  // resets, and runs last

    // EVERYTHING BACK. In-process inside the real game: an armed site or a moved
    // counter left here becomes what the shipped census summary reports, and an
    // armed site left here would mean the shipped game substituted a blob this file
    // made up.
    wp_pso_substitute_test_reset();
    wp_d3d12_capture_reset_tables();

    if (ran) *ran = (g_pass - pass_before) + (g_fail - fail_before);
    wp_logf("selftest: pso-substitute module checks done - %d passed, %d failed",
            (g_pass - pass_before), (g_fail - fail_before));
    return g_fail - fail_before;
}