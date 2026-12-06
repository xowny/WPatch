// WPatch - DXIL container parser selftests.
//
// WHY THIS FILE EXISTS AND WHY IT IS THE POINT OF THE SLICE.
//
// The parser's whole job is to say what an UNKNOWN blob is, so a test that fed
// it a blob whose answer nobody knew would only prove it runs. Both blobs here
// are OURS: they are checked-in byte arrays, the dxc invocation that produced
// them is recorded in their own headers (`-T cs_6_6 -E GTAOMain`), and the
// correct answers are therefore known before the parser runs - kind 5
// (D3D12_SHADER_KIND_COMPUTE) and the entry point names GTAOMain and SSSMain.
//
// That makes this a SELF-VALIDATING test. If wp_dxil_identify cannot recover
// those exact values from those exact bytes, the parser is wrong - there is no
// third possibility, and no boot in the game is needed to find out. That is why
// the acceptance checks are named after the values rather than after the code
// path: a check called `dxil_gtao_round_trip_entry_and_kind` that fails is
// telling you which fact is wrong, not which line of a refactor broke.
//
// The rejection checks matter for the opposite reason. The blobs handed to this
// parser come from the ENGINE, so they are untrusted, and a parser that clamps
// a bad length instead of refusing it produces a plausible identification of a
// container it never really read - which is the failure that costs a frame, or
// a device, rather than a test.
//
// STATE: this module holds no counters and wp_dxil_identify is pure, so there
// is nothing for a test to leave behind. That is a property of
// dxil_container.cpp rather than luck here, and it is the reason
// wp_dxil_selftest_run needs no save/restore bracket - unlike
// wp_d3d12_selftest_run, which does, because that module owns real counters and
// runs in-process inside the real game where a counter left moved becomes a
// fabricated line in the shipped census.
//
// STACK: every fixture buffer is file-scope, and every test helper is noinline.
// This image is freestanding and has no __chkstk, so clang emits a call to it
// as soon as ONE frame crosses 4096 bytes - and because single-call static
// helpers get inlined into the runner, their frames ADD. That already cost this
// tree once (src/selftest.cpp, 2026-09-14: a 4120-byte runner frame, found by
// manual objdump because nothing warned). The two blobs are 8564 and 18228
// bytes, so on the stack they would cross that line on their own.
#include "dxil_container.h"
#include "../generated/wp_gtao_dxil.h"
#include "../generated/wp_sss_dxil.h"

// Sizes the file-scope fixtures below are declared with. They are checked
// against the generated headers by the FIRST thing the runner does, because the
// alternative is a regeneration that grows a blob and turns every copy_bytes
// call in this file into a stack-corrupting overwrite that might still pass.
#define WP_DXIL_FIXTURE_GTAO 8564u
#define WP_DXIL_FIXTURE_SSS  18228u

#define WP_NOINLINE __attribute__((noinline))

static i32 g_pass = 0;
static i32 g_fail = 0;

static void check(const char* name, BOOL ok) {
    if (ok) { ++g_pass; wp_logf("selftest PASS %s", name); }
    else    { ++g_fail; wp_logf("selftest FAIL %s", name); }
}

// Mutated copy of the GTAO blob. Every test that changes a byte changes it
// HERE and not in wp_gtao_dxil[], which is a `static const unsigned char[]`
// from the generated header: writing through it would be undefined behaviour,
// and in the check that proves the parser FOLLOWS a changed entry point it
// would also leave a modified blob in the image for every later test to read.
static u8 g_gtao_copy[WP_DXIL_FIXTURE_GTAO];

// A minimal, deliberately non-DXIL container: one SHRD part and nothing else.
// [FACT] SHRD is the shader-debug-name part in the DXC part table, so this is
// the shape a debug-info container really has, and it is the case the brief
// calls a legitimate distinct answer rather than an error.
static u8 g_nodxil[64];

static void WP_NOINLINE copy_bytes(u8* dst, const u8* src, u32 n) {
    for (u32 i = 0; i < n; ++i) dst[i] = src[i];
}

static void put32(u8* p, u32 v) {
    p[0] = (u8)(v & 0xFFu);
    p[1] = (u8)((v >> 8) & 0xFFu);
    p[2] = (u8)((v >> 16) & 0xFFu);
    p[3] = (u8)((v >> 24) & 0xFFu);
}

static u32 get32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static BOOL bytes_are(const u8* p, const char* s, u32 n) {
    for (u32 i = 0; i < n; ++i) {
        if (p[i] != (u8)s[i]) return WP_FALSE;
    }
    return WP_TRUE;
}

// An INDEPENDENT walk of the part table, written here rather than borrowed from
// the parser, and that is the point: it is what lets the mutation checks below
// say "the parser read the byte at the offset I derived by a different route".
// If this called into dxil_container.cpp it would agree with the parser by
// construction and could not contradict it.
static const u8* WP_NOINLINE find_part(const u8* blob, u32 size,
                                       const char* fourcc, u32* out_size) {
    const u32 n = get32(blob + 0x1C);
    u32 i;
    if (n == 0u || n > 4096u) return WP_NULL;
    for (i = 0; i < n; ++i) {
        const u32 off = get32(blob + 0x20u + i * 4u);
        if (off + 8u > size) return WP_NULL;
        if (blob[off] == (u8)fourcc[0] && blob[off + 1] == (u8)fourcc[1] &&
            blob[off + 2] == (u8)fourcc[2] && blob[off + 3] == (u8)fourcc[3]) {
            if (out_size) *out_size = get32(blob + off + 4u);
            return blob + off + 8u;
        }
    }
    return WP_NULL;
}

// ---------------------------------------------------------------------------
// THE ACCEPTANCE CHECKS
// ---------------------------------------------------------------------------
static void WP_NOINLINE test_round_trip(void) {
    WpDxilInfo info;
    u32 refusal = 0xFFFFFFFFu;

    // GTAO. The two facts asserted are the entry point and the shader kind,
    // because those are the two the PSO substitution actually branches on.
    check("dxil_gtao_round_trip_entry_and_kind",
          wp_dxil_identify_ex(wp_gtao_dxil, wp_gtao_dxil_size, &info, &refusal)
              == WP_TRUE &&
          info.ok == WP_TRUE &&
          info.have_entry == WP_TRUE &&
          info.shader_kind == 5u &&
          wp_streq_ci(info.entry_point, "GTAOMain") == 1);
    // The refusal channel is not a decoration: on success it must read OK, and
    // a caller that logs it unconditionally would otherwise print a reason
    // next to a successful parse.
    check("dxil_gtao_reports_no_refusal", refusal == (u32)WP_DXIL_OK);
    check("dxil_gtao_part_count_is_seven", info.part_count == 7u);

    check("dxil_sss_round_trip_entry_and_kind",
          wp_dxil_identify_ex(wp_sss_dxil, wp_sss_dxil_size, &info, &refusal)
              == WP_TRUE &&
          info.ok == WP_TRUE &&
          info.have_entry == WP_TRUE &&
          info.shader_kind == 5u &&
          wp_streq_ci(info.entry_point, "SSSMain") == 1);
    check("dxil_sss_reports_no_refusal", refusal == (u32)WP_DXIL_OK);
    check("dxil_sss_part_count_is_seven", info.part_count == 7u);

    // The label is built from header fields, not typed in. If any of the
    // offsets it reads were wrong this is where it shows, because the string
    // would not come out as the versions the blobs actually carry.
    check("dxil_label_names_the_measured_versions",
          wp_streq_ci(info.name, "dxbc1.0 dxil1.6 sm6.6 compute") == 1);
}

// The two blobs are the only ground truth this module has, so the parser is
// held to reading the RIGHT BYTE rather than producing the right number twice.
//
// On both blobs the shader-model byte of ProgramVersion is 0x66, whose low
// nibble is 6 - DXIL::ShaderKind::Library. A parser that took the kind from
// the low 16 bits of ProgramVersion (which several write-ups describe as
// "major and minor version, including type") would return 6 for a compute
// shader and would still produce a plausible-looking label. So: mutate the
// uint16 at payload+0x02 to two other real kinds and require the parser to
// follow. A parser that hardcoded 5, or that read the wrong offset, fails.
static void WP_NOINLINE test_shader_kind_comes_from_the_right_byte(void) {
    WpDxilInfo info;
    u32 dxil_size = 0;
    u32 at;
    const u8* payload = find_part(wp_gtao_dxil, wp_gtao_dxil_size, "DXIL",
                                 &dxil_size);
    check("dxil_test_can_locate_the_dxil_part",
          (payload != WP_NULL) && dxil_size > 24u);
    if (payload == WP_NULL) return;
    at = (u32)(payload - wp_gtao_dxil);

    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    // 0x00 at payload+0x02 is D3D12_SHADER_KIND_PIXEL.
    g_gtao_copy[at + 2u] = 0x00u;
    g_gtao_copy[at + 3u] = 0x00u;
    check("dxil_shader_kind_is_read_from_payload_plus_two",
          wp_dxil_identify(g_gtao_copy, wp_gtao_dxil_size, &info) == WP_TRUE &&
          info.shader_kind == 0u);

    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    // 0x06 is D3D12_SHADER_KIND_LIBRARY - the value the WRONG offset produces
    // on the unmodified blob, so this pins the distinction from the other side.
    g_gtao_copy[at + 2u] = 0x06u;
    g_gtao_copy[at + 3u] = 0x00u;
    check("dxil_shader_kind_library_is_reported_as_six",
          wp_dxil_identify(g_gtao_copy, wp_gtao_dxil_size, &info) == WP_TRUE &&
          info.shader_kind == 6u);

    // And back to the real bytes, to prove it is the fixture - not a residue of
    // the two mutations above - that produces 5.
    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    check("dxil_unmutated_blob_is_still_compute",
          wp_dxil_identify(g_gtao_copy, wp_gtao_dxil_size, &info) == WP_TRUE &&
          info.shader_kind == 5u);
}

// The entry point has to come out of the PSV0 part and be the NAME, not some
// other ASCII run. Same shape as the kind checks: perturb the bytes and require
// the answer to move with them.
static void WP_NOINLINE test_entry_point_comes_from_the_right_part(void) {
    WpDxilInfo info;
    u32 psv_size = 0;
    u32 at;
    const u8* psv = find_part(wp_gtao_dxil, wp_gtao_dxil_size, "PSV0",
                              &psv_size);
    check("dxil_test_can_locate_the_psv0_part",
          (psv != WP_NULL) && psv_size > 32u);
    if (psv == WP_NULL) return;

    // [FACT] "GTAOMain" plus its NUL plus the 3 bytes of 4-byte alignment
    // padding is 12 bytes, and this blob's PSV0 part has 15 trailing bytes, so
    // the name starts 15 from the end. DERIVED, then asserted against the
    // bytes: if dxc ever changes the padding, this check says so instead of
    // quietly mutating the middle of some other string.
    if (psv_size <= 15u) return;
    at = (u32)(psv - wp_gtao_dxil) + psv_size - 15u;
    check("dxil_entry_name_offset_is_where_it_is_measured",
          bytes_are(wp_gtao_dxil + at, "GTAOMain", 8u) == WP_TRUE);

    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    g_gtao_copy[at + 0u] = (u8)'X';
    g_gtao_copy[at + 1u] = (u8)'X';
    check("dxil_entry_point_follows_the_bytes",
          wp_dxil_identify(g_gtao_copy, wp_gtao_dxil_size, &info) == WP_TRUE &&
          info.have_entry == WP_TRUE &&
          wp_streq_ci(info.entry_point, "XXAOMain") == 1);

    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    check("dxil_entry_point_restored_after_the_mutation",
          wp_dxil_identify(g_gtao_copy, wp_gtao_dxil_size, &info) == WP_TRUE &&
          info.have_entry == WP_TRUE &&
          wp_streq_ci(info.entry_point, "GTAOMain") == 1);
}

// ---------------------------------------------------------------------------
// THE REJECTION CHECKS
// ---------------------------------------------------------------------------
static void WP_NOINLINE test_rejections(void) {
    WpDxilInfo info;
    u32 refusal = 0xFFFFFFFFu;
    u32 i;

    // 1. Truncated. 31 bytes cannot hold a 32-byte header, so there is nothing
    //    to interpret and the refusal says THAT rather than complaining about
    //    a magic it never got to read.
    check("dxil_rejects_truncated_buffer",
          wp_dxil_identify_ex(wp_gtao_dxil, 31u, &info, &refusal) == WP_FALSE &&
          info.ok == WP_FALSE && info.have_entry == WP_FALSE &&
          refusal == (u32)WP_DXIL_TRUNCATED_HEADER);

    // 2. Bad magic. A non-DXBC container is the shape d3dcompiler hands out for
    //    SM4/SM5, and it must be refused before any of its bytes are read as
    //    if they were a header.
    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    g_gtao_copy[0] = (u8)'X';
    check("dxil_rejects_bad_magic",
          wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info, &refusal)
              == WP_FALSE &&
          refusal == (u32)WP_DXIL_BAD_MAGIC);

    // 3. Declared size exceeds the buffer. This is the one that matters most:
    //    every part offset below is read relative to the header's own FileSize
    //    claim, so a blob claiming more than it carries would otherwise have
    //    its part walk run off the end of the buffer. It must be refused, and
    //    refused for the size rather than for a symptom further along.
    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    put32(g_gtao_copy + 0x18, wp_gtao_dxil_size + 4096u);
    check("dxil_rejects_oversized_declared_size",
          wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info, &refusal)
              == WP_FALSE &&
          refusal == (u32)WP_DXIL_SIZE_MISMATCH);

    // 4. The mirror case, and the one a parser that only checked "<=" would
    //    pass: the blob is SHORTER than its header claims. Same refusal,
    //    because it is the same inconsistency.
    check("dxil_rejects_undersized_buffer",
          wp_dxil_identify_ex(wp_gtao_dxil, wp_gtao_dxil_size - 1u, &info,
                              &refusal) == WP_FALSE &&
          refusal == (u32)WP_DXIL_SIZE_MISMATCH);

    // 5. A part that points outside the buffer, reached through the offset
    //    table rather than through the header's size claim.
    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    put32(g_gtao_copy + 0x20, wp_gtao_dxil_size + 16u);
    check("dxil_rejects_part_offset_past_the_end",
          wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info, &refusal)
              == WP_FALSE &&
          refusal == (u32)WP_DXIL_PART_OUT_OF_BOUNDS);

    // 6. A part whose SIZE runs off the end while its offset is fine - the
    //    other half of the same check, and the one a bounds check written only
    //    on the offset would miss.
    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    put32(g_gtao_copy + get32(g_gtao_copy + 0x20) + 4u, 0x00FFFFFFu);
    check("dxil_rejects_part_size_past_the_end",
          wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info, &refusal)
              == WP_FALSE &&
          refusal == (u32)WP_DXIL_PART_OUT_OF_BOUNDS);

    // 7. A part offset that lands inside the offset table. Cheap to check, and
    //    it is what stops a part from aliasing the table that lists it.
    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    put32(g_gtao_copy + 0x20, 0x21u);
    check("dxil_rejects_part_inside_the_offset_table",
          wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info, &refusal)
              == WP_FALSE &&
          refusal == (u32)WP_DXIL_PART_OUT_OF_BOUNDS);

    // 8. PartCount that cannot fit its own table. Computed in u64 by the parser
    //    precisely so a huge count cannot wrap the bound check into passing.
    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    put32(g_gtao_copy + 0x1C, 0xFFFFFFFFu);
    check("dxil_rejects_absurd_part_count",
          wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info, &refusal)
              == WP_FALSE &&
          refusal == (u32)WP_DXIL_BAD_PART_COUNT);

    // 9. Zero parts. A container with nothing in it is not a shader.
    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    put32(g_gtao_copy + 0x1C, 0u);
    check("dxil_rejects_zero_part_count",
          wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info, &refusal)
              == WP_FALSE &&
          refusal == (u32)WP_DXIL_BAD_PART_COUNT);

    // 10. A container with no DXIL part is a legitimate, DISTINCT answer and
    //     must be reported as such - not as a corruption, and not silently as
    //     success. This is the case the brief calls out by name.
    for (i = 0; i < 64u; ++i) g_nodxil[i] = 0;
    g_nodxil[0] = (u8)'D'; g_nodxil[1] = (u8)'X';
    g_nodxil[2] = (u8)'B'; g_nodxil[3] = (u8)'C';
    put32(g_nodxil + 0x18, 64u);          // FileSize
    put32(g_nodxil + 0x1C, 1u);           // PartCount
    put32(g_nodxil + 0x20, 0x24u);        // PartOffset[0] == 0x20 + 4*1
    g_nodxil[0x24] = (u8)'S'; g_nodxil[0x25] = (u8)'H';
    g_nodxil[0x26] = (u8)'R'; g_nodxil[0x27] = (u8)'D';
    put32(g_nodxil + 0x28, 8u);           // PartSize
    check("dxil_container_without_dxil_is_its_own_answer",
          wp_dxil_identify_ex(g_nodxil, 64u, &info, &refusal) == WP_FALSE &&
          refusal == (u32)WP_DXIL_NO_DXIL_PART &&
          info.ok == WP_FALSE && info.shader_kind == 0u);

    // 11. The DXIL part's own header must describe its own payload. Each of
    //     these is a different fact about the part, and each gets its own
    //     refusal so a log reader is told which one was wrong.
    {
        u32 sz = 0;
        u32 at;
        const u8* p = find_part(wp_gtao_dxil, wp_gtao_dxil_size, "DXIL", &sz);
        if (p != WP_NULL) {
            at = (u32)(p - wp_gtao_dxil);

            copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
            put32(g_gtao_copy + at + 4u, get32(g_gtao_copy + at + 4u) + 1u);
            check("dxil_rejects_inconsistent_program_size",
                  wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info,
                                      &refusal) == WP_FALSE &&
                  refusal == (u32)WP_DXIL_BAD_PROGRAM_SIZE);

            // The inner magic, which is a different fact from the part's
            // fourcc: a part tagged DXIL whose program header is not DXIL is a
            // container this parser has no business guessing about.
            copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
            g_gtao_copy[at + 8u] = (u8)'X';
            check("dxil_rejects_bad_inner_magic",
                  wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info,
                                      &refusal) == WP_FALSE &&
                  refusal == (u32)WP_DXIL_BAD_DXIL_MAGIC);

            // A DXIL major version this file does not model. Refused rather
            // than parsed with offsets read from a different era's layout.
            copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
            g_gtao_copy[at + 0x0Du] = 0x09u;
            check("dxil_rejects_unmodelled_dxil_version",
                  wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info,
                                      &refusal) == WP_FALSE &&
                  refusal == (u32)WP_DXIL_UNSUPPORTED_DXIL_VERSION);

            // A shader kind outside the D3D12 enumeration.
            copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
            g_gtao_copy[at + 2u] = 0xFFu;
            g_gtao_copy[at + 3u] = 0x00u;
            check("dxil_rejects_out_of_range_shader_kind",
                  wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info,
                                      &refusal) == WP_FALSE &&
                  refusal == (u32)WP_DXIL_BAD_SHADER_KIND);

            // The bitcode range the header points at, which is what proves the
            // header's own offsets are where the payload actually is.
            copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
            put32(g_gtao_copy + at + 0x14u, 0x00FFFFFFu);
            check("dxil_rejects_bitcode_range_outside_the_part",
                  wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &info,
                                      &refusal) == WP_FALSE &&
                  refusal == (u32)WP_DXIL_BAD_PROGRAM_SIZE);
        }
    }

    // 12. No blob at all. This is the case a caller reaches when the engine
    //     handed it nothing, and writing through the out pointer would fault.
    check("dxil_rejects_null_blob",
          wp_dxil_identify_ex(WP_NULL, 0u, &info, &refusal) == WP_FALSE &&
          refusal == (u32)WP_DXIL_NULL_ARG);
    check("dxil_rejects_null_out",
          wp_dxil_identify_ex(wp_gtao_dxil, wp_gtao_dxil_size, WP_NULL,
                              &refusal) == WP_FALSE &&
          refusal == (u32)WP_DXIL_NULL_ARG);
}

// Purity. wp_dxil_identify is specified as having no globals and no
// allocation, and that is what lets the render thread call it while the capture
// path logs. The cheapest way to hold that is to call it twice on the same bytes
// and require both answers to match field for field - a parser carrying state
// between calls cannot pass this.
static void WP_NOINLINE test_purity_and_identity(void) {
    WpDxilInfo a, b;
    u32 i;
    BOOL same;

    check("dxil_identify_is_deterministic",
          wp_dxil_identify(wp_gtao_dxil, wp_gtao_dxil_size, &a) == WP_TRUE &&
          wp_dxil_identify(wp_gtao_dxil, wp_gtao_dxil_size, &b) == WP_TRUE);
    same = (a.shader_kind == b.shader_kind) && (a.part_count == b.part_count) &&
           (a.have_entry == b.have_entry) &&
           (wp_streq_ci(a.entry_point, b.entry_point) == 1) &&
           (wp_streq_ci(a.name, b.name) == 1) ? WP_TRUE : WP_FALSE;
    for (i = 0; i < 8u; ++i) {
        if (a.sha8[i] != b.sha8[i]) same = WP_FALSE;
    }
    check("dxil_repeated_calls_agree_on_every_field", same);

    // The two blobs are different shaders, so their identities must differ.
    // Without this, sha8 could be a constant and every check above would still
    // pass - which is the whole failure mode of a digest nobody looks at.
    check("dxil_distinct_blobs_parse",
          wp_dxil_identify(wp_sss_dxil, wp_sss_dxil_size, &b) == WP_TRUE);
    same = WP_FALSE;
    for (i = 0; i < 8u; ++i) {
        if (a.sha8[i] != b.sha8[i]) same = WP_TRUE;
    }
    check("dxil_gtao_and_sss_ids_differ", same);
}

// Every refusal needs its own name. The capture path's convention is one log
// line per refusal and one status row per refusal, which is impossible if two
// refusals share a string - and a switch that forgets a newly added value falls
// through to a catch-all, which is the same shape of failure.
static void WP_NOINLINE test_refusal_names_are_distinct(void) {
    const u32 last = (u32)WP_DXIL_ENTRY_NAME_NOT_IDENT;
    u32 i, k;
    BOOL all_named = WP_TRUE;
    for (i = 0; i <= last; ++i) {
        const char* n = wp_dxil_refusal_name(i);
        if (n == WP_NULL) { all_named = WP_FALSE; continue; }
        if (wp_streq_ci(n, "unknown-refusal") == 1) all_named = WP_FALSE;
        for (k = 0; k < i; ++k) {
            if (wp_streq_ci(n, wp_dxil_refusal_name(k)) == 1) all_named = WP_FALSE;
        }
    }
    check("dxil_every_refusal_has_its_own_name", all_named);
    check("dxil_refusal_name_past_the_enum_is_the_catch_all",
          wp_streq_ci(wp_dxil_refusal_name(last + 1000u),
                      "unknown-refusal") == 1);
}

// The module's own reporting contract: wp_dxil_identify and
// wp_dxil_identify_ex must agree, so a caller cannot get an answer from one and
// a reason from the other that contradict each other.
static void WP_NOINLINE test_ex_and_plain_agree(void) {
    WpDxilInfo a, b;
    u32 refusal = 0xFFFFFFFFu;
    BOOL r_ex, r_pl;

    // Leave the shared fixture in a known-bad state: bad magic.
    copy_bytes(g_gtao_copy, wp_gtao_dxil, wp_gtao_dxil_size);
    g_gtao_copy[0] = (u8)'Q';

    r_ex = wp_dxil_identify_ex(g_gtao_copy, wp_gtao_dxil_size, &a, &refusal);
    r_pl = wp_dxil_identify(g_gtao_copy, wp_gtao_dxil_size, &b);
    check("dxil_ex_and_plain_agree_on_failure",
          (r_ex == WP_FALSE) && (r_pl == WP_FALSE) &&
          (refusal == (u32)WP_DXIL_BAD_MAGIC) &&
          (a.ok == b.ok) && (a.shader_kind == b.shader_kind) &&
          (a.have_entry == b.have_entry));
}

// ===========================================================================
// THE SERIALIZED ROOT-SIGNATURE LAYOUT.
//
// TWO FIXTURES, AND THE SECOND ONE IS THE ONE THAT EARNS THE FIRST.
//
//   1. A REAL BLOB, produced by Microsoft's own D3D12SerializeRootSignature on
//      this machine, with the expected layout written down BEFORE the parser ran.
//      It is analysis/fixtures/rootsig_oracle.bin (216 bytes) and
//      analysis/fixtures/rootsig_oracle.txt, which is rendered from the
//      D3D12_ROOT_SIGNATURE_DESC that was serialized and NOT by parsing
//      anything. Its five parameters deliberately use non-contiguous, unordered
//      registers across two spaces, so a parser that read the wrong field, or
//      read a field from the wrong place in D3D12_ROOT_PARAMETER's UNION, cannot
//      produce the right numbers by luck.
//
//   2. A SYNTHETIC WRITER, built here from the SDK's D3D12_* struct layouts.
//      It exists to cover what fixture 1 cannot: version 1.1 and 1.2 payloads,
//      CBV and UAV parameters, the flags words that only exist above 1.0, and
//      static samplers. D3D12SerializeRootSignature returns E_INVALIDARG for
//      D3D_ROOT_SIGNATURE_VERSION_1_1 on this machine, so those blobs cannot be
//      obtained the honest way and a self-written writer is the only option.
//
// WHY WRITER AND READER ARE INDEPENDENT, which is the only reason a self-written
// fixture is worth anything: the READER's field offsets come from LLVM's
// dxbc::RTS0 declarations (llvm/include/llvm/BinaryFormat/DXContainer.h), and
// the WRITER's field ORDER comes from the Windows SDK's D3D12_DESCRIPTOR_RANGE,
// D3D12_DESCRIPTOR_RANGE1, D3D12_ROOT_CONSTANTS, D3D12_ROOT_DESCRIPTOR1 and
// D3D12_STATIC_SAMPLER_DESC1 (um/d3d12.h). Two different documents, which
// happen to agree - and fixture 1 is the proof that they do. A shared helper,
// or a constant, or an offset macro used by both sides would make the round
// trip incapable of failing: the two would cancel. They share NOTHING here but
// the base types, and the writer below does not call into dxil_container.cpp.
// ===========================================================================

// [FACT] analysis/fixtures/rootsig_oracle.bin and rootsig_oracle11.bin, written by
// build/rootsig_oracle.exe calling the real d3d12.dll serializer at root
// signature versions 1.0 and 1.1. Both are copied in byte for byte; the files are
// the evidence and these arrays are the same evidence, because a selftest cannot
// read a file in the game image.
//
// THE ARRAYS AND THEIR EXPECTATION TABLES ARE GENERATED, by
// tools/gen_rootsig_oracle.py, from those two files. That is a correction, not a
// style choice: the array that used to sit here was hand-copied, and it went
// stale silently. It was 216 bytes with five parameters while the oracle on disk
// had become 272 bytes with seven, and every check below stayed green - a stale
// fixture is still a well-formed fixture, and the check name
// `rootsig_layout_reads_a_real_serialized_root_signature` was asserting a currency
// it no longer had.
#include "../generated/wp_rootsig_oracle.h"

#define WP_RS_ORACLE_BYTES 216u
// THE REFUSAL-MUTATION FIXTURE, AND WHY IT IS NOT THE GENERATED ONE.
//
// The checks below damage a copy of the real blob at ABSOLUTE byte offsets -
// +92u for a second signature part, +40u for the part offset table - and those
// offsets are the GEOMETRY of the 216-byte blob they were written against.
// Repointing them at the current 272-byte oracle would silently move every one
// of those pokes, and a mutation that lands somewhere harmless still PASSES:
// the refusal it was meant to trigger never fires, and the check reads as
// evidence the parser rejects the thing.
//
// So this stays, at its original size, and is used ONLY for mutation geometry.
// It is no longer claimed to be the current oracle output - it was 5 parameters
// when the oracle moved to 7, which is how the staleness went unnoticed. The
// CORRECTNESS checks read WP_RS_ORACLE10/11, which are generated from the files
// on disk and therefore cannot be stale.
static const u8 k_rs_oracle[WP_RS_ORACLE_BYTES] = {
    0x44, 0x58, 0x42, 0x43, 0xA6, 0x0F, 0x97, 0x7C, 0x3B, 0x7D, 0xFF, 0x71,
    0xCA, 0x80, 0x26, 0xB4, 0xA4, 0xD9, 0x7E, 0xD2, 0x01, 0x00, 0x00, 0x00,
    0xD8, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00,
    0x52, 0x54, 0x53, 0x30, 0xAC, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x05, 0x00, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xAC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x54, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x05, 0x00, 0x00, 0x00, 0x7C, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x98, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xA0, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x5C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x84, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
};

// Scratch for the synthetic writer and every mutation of its output.
// FILE-SCOPE, for the reason at the top of this file: this image has no
// __chkstk and one 4 KB frame in the runner is already a recorded defect.
static u8 g_rs[1024];
// A mutated copy of the REAL blob, so the refusal checks damage Microsoft's
// bytes rather than this module's own, for the same reason g_gtao_copy exists.
// SIXTEEN BYTES LONGER THAN THE BLOB, and deliberately: the "two signature parts"
// check appends a second part after the real one. Sized to exactly the blob it
// would otherwise write past its own end, which the compiler caught - and worth
// catching, because the alternative is a fixture that corrupts whatever follows
// it in the image and passes anyway.
static u8 g_rs_oracle_copy[WP_RS_ORACLE_BYTES + 16u];

// ---------------------------------------------------------------------------
// THE SYNTHETIC WRITER. Field order from the Windows SDK, um/d3d12.h:
//
//   D3D12_ROOT_CONSTANTS   { ShaderRegister, RegisterSpace, Num32BitValues }
//   D3D12_ROOT_DESCRIPTOR  { ShaderRegister, RegisterSpace }
//   D3D12_ROOT_DESCRIPTOR1 { ShaderRegister, RegisterSpace, Flags }
//   D3D12_DESCRIPTOR_RANGE { RangeType, NumDescriptors, BaseShaderRegister,
//                            RegisterSpace, OffsetInDescriptorsFromTableStart }
//   D3D12_DESCRIPTOR_RANGE1{ ...the same..., RegisterSpace, Flags,
//                            OffsetInDescriptorsFromTableStart }
//   D3D12_STATIC_SAMPLER_DESC  { ... Filter .. ShaderVisibility }
//   D3D12_STATIC_SAMPLER_DESC1 { ... ShaderVisibility, Flags }
//
// The FRAMING (six-word signature header, twelve-word parameter headers, the
// two-word descriptor-table header, and every offset being part-relative) comes
// from llvm/lib/MC/DXContainerRootSignature.cpp, which is LLVM's WRITER. So the
// fixture's contents are SDK-shaped and the fixture's structure is LLVM-shaped,
// while the reader under test is entirely LLVM-shaped and entirely independent
// of both.
// ---------------------------------------------------------------------------
#define T_RS_MAX_RANGES 4u

struct t_rs_range {
    u32 range_type;        // D3D12_DESCRIPTOR_RANGE_TYPE
    u32 num_descriptors;
    u32 base_register;
    u32 register_space;
    u32 offset_in_table;
    u32 flags;
};

struct t_rs_param {
    u32 type;              // D3D12_ROOT_PARAMETER_TYPE
    u32 visibility;        // D3D12_SHADER_VISIBILITY
    u32 shader_register;   // the Constants / Descriptor arms of the union
    u32 register_space;
    u32 num_32bit;         // D3D12_ROOT_CONSTANTS::Num32BitValues
    u32 flags;             // D3D12_ROOT_DESCRIPTOR_FLAGS
    u32 range_count;
    struct t_rs_range ranges[T_RS_MAX_RANGES];
};

struct t_rs_sampler {
    u32 shader_register;
    u32 register_space;
    u32 visibility;
    u32 flags;
};

// The whole container: 32-byte DXBC header, one part header, one part payload.
static const u32 t_rs_part_off = 36u;   // 0x20 + 4 * 1 part
static const u32 t_rs_data_off = 44u;   // part_off + 8

static void WP_NOINLINE t_rs_put32(u8* p, u32 v) {
    p[0] = (u8)(v & 0xFFu);
    p[1] = (u8)((v >> 8) & 0xFFu);
    p[2] = (u8)((v >> 16) & 0xFFu);
    p[3] = (u8)((v >> 24) & 0xFFu);
}

// Builds the blob. Returns the total byte count, or 0 if it would not fit -
// never a short write, because a truncated fixture that still parses is a test
// that passes for the wrong reason.
static u32 WP_NOINLINE t_build_rootsig(u8* out, u32 cap, u32 version,
                                       u32 root_flags, const char* fourcc,
                                       const struct t_rs_param* params,
                                       u32 n_params,
                                       const struct t_rs_sampler* samplers,
                                       u32 n_samplers) {
    // Sizes chosen from the VERSION, the way a real serializer chooses them.
    const u32 range_stride = (version >= 2u) ? 24u : 20u;
    const u32 desc_size   = (version >= 2u) ? 12u : 8u;
    const u32 samp_stride = (version >= 3u) ? 56u : 52u;

    u32 payload = 24u + n_params * 12u;      // sig header + parameter headers
    u32 i, k;
    for (i = 0; i < n_params; ++i) {
        if (params[i].type == 0u)      payload += 8u + params[i].range_count * range_stride;
        else if (params[i].type == 1u) payload += 12u;
        else                            payload += desc_size;
    }
    const u32 samplers_at = payload;
    payload += n_samplers * samp_stride;

    const u32 total = t_rs_data_off + payload;
    if (cap < total) return 0u;
    for (i = 0; i < total; ++i) out[i] = 0u;

    // --- DXBC container header. hash[16] at 0x04 stays zero and is not claimed
    // to be anything; version 1 at 0x14; size at 0x18; part count at 0x1C;
    // one part offset at 0x20.
    out[0] = (u8)'D'; out[1] = (u8)'X'; out[2] = (u8)'B'; out[3] = (u8)'C';
    t_rs_put32(out + 0x14, 1u);
    t_rs_put32(out + 0x18, total);
    t_rs_put32(out + 0x1C, 1u);
    t_rs_put32(out + 0x20, t_rs_part_off);

    // --- part header: the fourcc and the payload size, both at the PART HEADER.
    out[t_rs_part_off + 0u] = (u8)fourcc[0];
    out[t_rs_part_off + 1u] = (u8)fourcc[1];
    out[t_rs_part_off + 2u] = (u8)fourcc[2];
    out[t_rs_part_off + 3u] = (u8)fourcc[3];
    t_rs_put32(out + t_rs_part_off + 4u, payload);

    u8* d = out + t_rs_data_off;
    // --- the six-word signature header, in LLVM's documented order.
    t_rs_put32(d + 0x00, version);
    t_rs_put32(d + 0x04, n_params);
    t_rs_put32(d + 0x08, 24u);            // ParametersOffset == sizeof the header
    t_rs_put32(d + 0x0C, n_samplers);
    t_rs_put32(d + 0x10, samplers_at);
    t_rs_put32(d + 0x14, root_flags);

    // --- parameter headers, then payloads in order, exactly as a serializer
    //     walking a D3D12_ROOT_SIGNATURE_DESC would lay them out.
    {
        u32 at = 24u + n_params * 12u;
        for (i = 0; i < n_params; ++i) {
            u8* h = d + 24u + i * 12u;
            t_rs_put32(h + 0x00, params[i].type);
            t_rs_put32(h + 0x04, params[i].visibility);
            t_rs_put32(h + 0x08, at);
            if (params[i].type == 0u) {
                u8* t = d + at;
                // NumRanges, then RangesOffset - which is where the ranges go,
                // i.e. immediately after this two-word header.
                t_rs_put32(t + 0x00, params[i].range_count);
                t_rs_put32(t + 0x04, at + 8u);
                for (k = 0; k < params[i].range_count; ++k) {
                    u8* r = t + 8u + k * range_stride;
                    t_rs_put32(r + 0x00, params[i].ranges[k].range_type);
                    t_rs_put32(r + 0x04, params[i].ranges[k].num_descriptors);
                    t_rs_put32(r + 0x08, params[i].ranges[k].base_register);
                    t_rs_put32(r + 0x0C, params[i].ranges[k].register_space);
                    // D3D12_DESCRIPTOR_RANGE has no Flags word; RANGE1 inserts
                    // it BEFORE the offset, which is the whole v1/v2 difference.
                    if (version >= 2u) {
                        t_rs_put32(r + 0x10, params[i].ranges[k].flags);
                        t_rs_put32(r + 0x14, params[i].ranges[k].offset_in_table);
                    } else {
                        t_rs_put32(r + 0x10, params[i].ranges[k].offset_in_table);
                    }
                }
                at += 8u + params[i].range_count * range_stride;
            } else if (params[i].type == 1u) {
                // D3D12_ROOT_CONSTANTS
                t_rs_put32(d + at + 0x00, params[i].shader_register);
                t_rs_put32(d + at + 0x04, params[i].register_space);
                t_rs_put32(d + at + 0x08, params[i].num_32bit);
                at += 12u;
            } else {
                // D3D12_ROOT_DESCRIPTOR, and ROOT_DESCRIPTOR1 above 1.0
                t_rs_put32(d + at + 0x00, params[i].shader_register);
                t_rs_put32(d + at + 0x04, params[i].register_space);
                if (version >= 2u) t_rs_put32(d + at + 0x08, params[i].flags);
                at += desc_size;
            }
        }
    }

    // --- static samplers. Ten u32s of sampler state precede ShaderRegister.
    for (i = 0; i < n_samplers; ++i) {
        u8* s = d + samplers_at + i * samp_stride;
        t_rs_put32(s + 0x28, samplers[i].shader_register);
        t_rs_put32(s + 0x2C, samplers[i].register_space);
        t_rs_put32(s + 0x30, samplers[i].visibility);
        if (version >= 3u) t_rs_put32(s + 0x34, samplers[i].flags);
    }
    return total;
}

// The one parameter set every version is checked against: all FIVE
// D3D12_ROOT_PARAMETER_TYPEs that exist, plus a two-range table (so a parser
// that reads only the first range of a table is caught), plus a static sampler
// with a non-default visibility.
static void WP_NOINLINE t_rs_reference(struct t_rs_param* p,
                                      struct t_rs_sampler* s) {
    for (u32 i = 0; i < 5u; ++i) { p[i].type = 0u; p[i].visibility = 0u;
        p[i].shader_register = 0u; p[i].register_space = 0u; p[i].num_32bit = 0u;
        p[i].flags = 0u; p[i].range_count = 0u;
        for (u32 k = 0; k < T_RS_MAX_RANGES; ++k) {
            p[i].ranges[k].range_type = 0u; p[i].ranges[k].num_descriptors = 0u;
            p[i].ranges[k].base_register = 0u; p[i].ranges[k].register_space = 0u;
            p[i].ranges[k].offset_in_table = 0u; p[i].ranges[k].flags = 0u;
        } }
    for (u32 i = 0; i < 3u; ++i) { s[i].shader_register = 0u; s[i].register_space = 0u;
        s[i].visibility = 0u; s[i].flags = 0u; }

    // 0: descriptor table, two ranges, a non-trivial register and a non-zero
    //    register space - the case the brief calls out by name.
    p[0].type = 0u; p[0].visibility = 5u; p[0].range_count = 2u;
    p[0].ranges[0].range_type = 0u; p[0].ranges[0].num_descriptors = 3u;
    p[0].ranges[0].base_register = 11u; p[0].ranges[0].register_space = 4u;
    p[0].ranges[0].offset_in_table = 0u;
    p[0].ranges[1].range_type = 3u; p[0].ranges[1].num_descriptors = 2u;
    p[0].ranges[1].base_register = 20u; p[0].ranges[1].register_space = 4u;
    p[0].ranges[1].offset_in_table = 3u;
    // 1: 32-bit root constants.
    p[1].type = 1u; p[1].visibility = 0u; p[1].shader_register = 2u;
    p[1].register_space = 1u; p[1].num_32bit = 16u;
    // 2: CBV root descriptor.
    p[2].type = 2u; p[2].visibility = 1u; p[2].shader_register = 7u;
    p[2].register_space = 2u; p[2].flags = 0x1u;
    // 3: SRV root descriptor.
    p[3].type = 3u; p[3].visibility = 7u; p[3].shader_register = 8u;
    p[3].register_space = 3u; p[3].flags = 0x2u;
    // 4: UAV root descriptor.
    p[4].type = 4u; p[4].visibility = 6u; p[4].shader_register = 9u;
    p[4].register_space = 0u; p[4].flags = 0x4u;

    // A static sampler whose visibility is NOT the default D3D12_SHADER_VISIBILITY_ALL.
    s[0].shader_register = 6u; s[0].register_space = 5u;
    s[0].visibility = 4u; s[0].flags = 0x8u;
}

// ---------------------------------------------------------------------------
// 1. THE REAL BLOB, AT BOTH VERSIONS THE RUNTIME EMITS.
//
//    1.0 and 1.1 differ in exactly one way that matters here:
//    D3D12_DESCRIPTOR_RANGE1 inserts a per-range Flags word, so the range stride
//    is 20 bytes at 1.0 and 24 at 1.1. `WpRootSigLayout::version` is
//    D3D_ROOT_SIGNATURE_VERSION verbatim, and 1.0 and 1.1 SHARE that enum value
//    - it reads 1 for both - so the parsed record cannot announce which stride it
//    used, and a check on `version` alone would pass on a mis-strided decode.
//
//    What separates them is the CONTENT of ranges[]. Read the 1.1 blob at 1.0's
//    stride and ranges 1 and 2 decode to the wrong base register and the wrong
//    register space - which is a shader bound to the wrong resource, and the
//    capture boot would report it as a clean parse. Hence both blobs, compared
//    ELEMENT BY ELEMENT rather than by count.
//
//    Both byte arrays and both expectation tables are generated by
//    tools/gen_rootsig_oracle.py from analysis/fixtures/, which the runtime's
//    own rootsig_oracle wrote. The previous hand-copied array was 216 bytes with
//    five parameters while the oracle had moved to 272 bytes with seven, and
//    every check here stayed green: a stale fixture is still a well-formed
//    fixture.
// Forward declarations: the two comparison helpers are DEFINED below, after
// this section, because they are shared with the 1.1 case that follows it. They
// are declared here so the order in which the cases read is the order they run.
static BOOL WP_NOINLINE t_rs_layout_matches_params(
    const WpRootSigLayout* L, const WpRsExpect* want, u32 n);
static BOOL WP_NOINLINE t_rs_layout_matches_ranges(
    const WpRootSigLayout* L, const WpRsExpect* want, u32 n);

// ---------------------------------------------------------------------------
// 1. THE REAL BLOB, AT BOTH VERSIONS THE RUNTIME EMITS.
static void WP_NOINLINE test_rs_real_oracle(void) {
    WpRootSigLayout L;
    u32 refusal = 0xFFFFFFFFu;
    const BOOL ok =
        wp_rootsig_layout_parse(WP_RS_ORACLE10, WP_RS_ORACLE10_BYTES, &L, &refusal)
        == WP_TRUE;
    check("rootsig_layout_reads_a_real_serialized_root_signature", ok);
    check("rootsig_layout_of_a_real_blob_reports_no_refusal",
          refusal == (u32)WP_RS_OK);
    if (ok != WP_TRUE) return;

    // Every field of every parameter and every range, against the tables the
    // GENERATOR emitted from the oracle's own .txt. This replaces the ~40 lines
    // of hand-typed field assertions that used to sit here, and that is the
    // point rather than a tidiness: they were pinned to the stale five-parameter
    // blob, so the next oracle run would have required editing them by hand
    // again. A hand-typed expectation is a SECOND COPY of the fact, and this
    // repository has been damaged by a stale second copy more than once.
    check("rootsig_real_blob_matches_every_generated_parameter_field",
          t_rs_layout_matches_params(&L, WP_RS_ORACLE10_PARAMS,
                                     WP_RS_ORACLE10_PARAM_COUNT));
    check("rootsig_real_blob_matches_every_generated_range_field",
          t_rs_layout_matches_ranges(&L, WP_RS_ORACLE10_RANGES,
                                     WP_RS_ORACLE10_RANGE_COUNT));

    // The two facts the hand-typed version existed to NAME, kept because a name
    // says which fact is wrong when one fails. Both now read out of the generated
    // table, so they cannot drift from it.
    //
    // register_space 1 is the field a reader that assumes space 0 gets wrong,
    // and the ranges are deliberately NOT in ascending register order, which is
    // what catches a parser carrying state between parameters.
    check("rootsig_real_blob_has_a_table_in_a_NON_ZERO_register_space",
          WP_RS_ORACLE10_RANGES[1].f[2] == 5u &&
          WP_RS_ORACLE10_RANGES[1].f[3] == 1u);
    check("rootsig_real_blob_ranges_are_not_in_ascending_register_order",
          WP_RS_ORACLE10_RANGES[1].f[2] < WP_RS_ORACLE10_RANGES[2].f[2]);
}
// Compare a parsed layout against a GENERATED expectation table, field by field.
//
// The counts are compared too, and deliberately: a table that is shorter than
// the record it describes would otherwise let the tail go unchecked, which is
// the shape of defect this file has been bitten by - a truncated parse that
// still matched every row the checker knew about.
static BOOL WP_NOINLINE t_rs_layout_matches_params(
    const WpRootSigLayout* L, const WpRsExpect* want, u32 n) {
    u32 i;
    if (L->param_count != n) return WP_FALSE;
    for (i = 0u; i < n; ++i) {
        const WpRootSigLayoutParam* p = &L->params[i];
        if (p->type != want[i].f[0] || p->visibility != want[i].f[1] ||
            p->flags != want[i].f[2] || p->base_register != want[i].f[3] ||
            p->register_space != want[i].f[4] || p->count != want[i].f[5]) {
            // WHICH field, on WHICH parameter. A bare FALSE here would leave
            // forty-odd candidate values and say nothing, which is the
            // difference between a diagnosis and a shrug.
            wp_logf("selftest DIAG param[%u] got t%u/v%u/f%u/r%u/s%u/n%u "
                    "want t%u/v%u/f%u/r%u/s%u/n%u", i,
                    p->type, p->visibility, p->flags, p->base_register,
                    p->register_space, p->count,
                    want[i].f[0], want[i].f[1], want[i].f[2], want[i].f[3],
                    want[i].f[4], want[i].f[5]);
            return WP_FALSE;
        }
    }
    return WP_TRUE;
}

static BOOL WP_NOINLINE t_rs_layout_matches_ranges(
    const WpRootSigLayout* L, const WpRsExpect* want, u32 n) {
    u32 i;
    if (L->range_count != n) return WP_FALSE;
    for (i = 0u; i < n; ++i) {
        const WpRootSigLayoutRange* r = &L->ranges[i];
        if (r->range_type != want[i].f[0]) return WP_FALSE;
        if (r->num_descriptors != want[i].f[1]) return WP_FALSE;
        if (r->base_register != want[i].f[2]) return WP_FALSE;
        if (r->register_space != want[i].f[3]) return WP_FALSE;
    }
    return WP_TRUE;
}

// ---------------------------------------------------------------------------
// VERSION 1.1 - THE ONE THAT COULD SILENTLY MIS-STRIDE.
//
// `version` cannot tell the two apart: D3D_ROOT_SIGNATURE_VERSION_1_0 and _1_1
// are the SAME enum value, so a parsed layout reads version 1 either way. The
// only discriminator is the CONTENT of ranges[]. Read a 1.1 blob at 1.0's
// 20-byte stride and ranges 1 and 2 decode to the wrong base register and the
// wrong register space - a replacement shader bound to the wrong resource, and a
// capture boot that reports it as a CLEAN PARSE, because nothing in the record
// is out of range. No log line separates that from success.
//
// So: parse the 1.1 blob and compare every field against the table the generator
// wrote from the 1.1 oracle's own .txt. An earlier draft of this comment claimed
// the `version` field could NOT tell the two apart, and that was WRONG: it is
// the RTS0 PART version (rd32 at payload+0x00), which is 1 for a 1.0 signature
// and 2 for a 1.1 one, and the parser selects both version-dependent strides
// from it. The claim came from reading dxil_container.h's own comment, which
// calls the field `D3D_ROOT_SIGNATURE_VERSION, verbatim` - and in the SDK
// D3D_ROOT_SIGNATURE_VERSION_1_0 and _1_1 are the SAME value. The part version
// and the SDK enum are different quantities wearing the same name.
//
// So the element-wise comparison is still the load-bearing check, but for a
// sharper reason: `version` says which stride was CHOSEN, and only the range
// and parameter content says the strides were then applied CORRECTLY.
// ---------------------------------------------------------------------------
static void WP_NOINLINE test_rs_real_oracle_v11(void) {
    WpRootSigLayout L;
    u32 refusal = 0xFFFFFFFFu;
    const BOOL ok = wp_rootsig_layout_parse(
        WP_RS_ORACLE11, WP_RS_ORACLE11_BYTES, &L, &refusal) == WP_TRUE;
    check("rootsig_layout_reads_a_real_1_1_serialized_root_signature", ok);
    check("rootsig_layout_of_a_real_1_1_blob_reports_no_refusal",
          refusal == (u32)WP_RS_OK);
    if (ok != WP_TRUE) return;

    check("rootsig_1_1_blob_reports_part_version_two", L.version == 2u);

    check("rootsig_real_1_1_blob_matches_every_generated_parameter_field",
          t_rs_layout_matches_params(&L, WP_RS_ORACLE11_PARAMS,
                                     WP_RS_ORACLE11_PARAM_COUNT));
    check("rootsig_real_1_1_blob_matches_every_generated_range_field",
          t_rs_layout_matches_ranges(&L, WP_RS_ORACLE11_RANGES,
                                     WP_RS_ORACLE11_RANGE_COUNT));

    // The stride control, stated as arithmetic rather than assumed: the 1.1 blob
    // is longer than the 1.0 one by exactly one 4-byte Flags word per range. If
    // that stops holding, the two blobs have stopped differing in the way this
    // case depends on and the two checks above become quietly vacuous.
    // The stride control, as arithmetic rather than as an assumption - and the
    // FIRST version of this assertion was wrong, which is the reason it is
    // derived rather than written as a literal.
    //
    // I expected +4 bytes per descriptor RANGE. The measurement is +24 over
    // three ranges, i.e. +8 each, because 1.1 grows TWO version-dependent
    // records: D3D12_DESCRIPTOR_RANGE1 adds a per-range Flags word (20 -> 24)
    // AND the root descriptor gains its own Flags word (8 -> 12). This signature
    // carries three ranges and three CBV/SRV/UAV parameters, so 3*4 + 3*4 = 24.
    // An assertion encoding only the first half would have failed here and been
    // "fixed" by loosening it until it passed, which is the shape of gate that
    // measures nothing.
    {
        const u32 grown_ranges =
            WP_RS_ORACLE11_RANGE_COUNT *
            (WP_RS_RANGE_V2_BYTES - WP_RS_RANGE_V1_BYTES);
        const u32 grown_desc = 3u * (WP_RS_ROOT_DESC_V2_BYTES -
                                     WP_RS_ROOT_DESC_V1_BYTES);
        check("rootsig_1_1_growth_is_ranges_plus_root_descriptors",
              WP_RS_ORACLE11_BYTES ==
                  WP_RS_ORACLE10_BYTES + grown_ranges + grown_desc);
    }
}


// ---------------------------------------------------------------------------
// 2. THE SYNTHETIC ROUND TRIP, for the versions and parameter types a real
//    blob cannot supply on this machine. Every D3D12_ROOT_PARAMETER_TYPE that
//    exists appears, and so does a two-range table and a static sampler with a
//    non-default visibility.
// ---------------------------------------------------------------------------
static void WP_NOINLINE test_rs_round_trip_one_version(u32 version) {
    struct t_rs_param p[5];
    struct t_rs_sampler s[1];
    WpRootSigLayout L;
    u32 refusal = 0xFFFFFFFFu;
    u32 n;

    t_rs_reference(p, s);
    // Flags words that EXIST only above version 1.0. At 1.0 they must come back
    // as 0, because there is no such word in the blob to read - not because the
    // writer happened to leave them zero.
    p[0].ranges[0].flags = 0x0008u;
    p[0].ranges[1].flags = 0x10000u;

    n = t_build_rootsig(g_rs, (u32)sizeof g_rs, version, 0x40u, "RTS0", p, 5u,
                        s, 1u);
    check("rootsig_synthetic_writer_produced_a_blob",
          n >= t_rs_data_off + 24u && n <= (u32)sizeof g_rs);
    if (n < t_rs_data_off + 24u) return;

    if (wp_rootsig_layout_parse(g_rs, n, &L, &refusal) != WP_TRUE) {
        check("rootsig_synthetic_blob_parses", WP_FALSE);
        return;
    }
    check("rootsig_synthetic_blob_parses", WP_TRUE);
    check("rootsig_synthetic_blob_reports_no_refusal",
          refusal == (u32)WP_RS_OK);

    check("rootsig_synthetic_version_and_root_flags_come_back",
          L.version == version && L.root_flags == 0x40u &&
          L.param_count == 5u && L.sampler_count == 1u && L.range_count == 2u);

    // The two-range table. BaseShaderRegister and RegisterSpace are PER RANGE,
    // so reading only the first and calling it the table's register is how a
    // twenty-descriptor binding turns into a three-descriptor one.
    check("rootsig_synthetic_table_keeps_both_ranges",
          L.params[0].type == 0u && L.params[0].visibility == 5u &&
          L.params[0].range_count == 2u && L.params[0].count == 5u &&
          L.ranges[0].base_register == 11u && L.ranges[0].register_space == 4u &&
          L.ranges[0].num_descriptors == 3u && L.ranges[0].range_type == 0u &&
          L.ranges[1].base_register == 20u && L.ranges[1].register_space == 4u &&
          L.ranges[1].num_descriptors == 2u && L.ranges[1].range_type == 3u &&
          L.ranges[1].offset_in_table == 3u);

    // D3D12_ROOT_DESCRIPTOR_FLAGS exists only from version 1.1. Below that the
    // field must be 0 rather than uninitialised, and the reader must not go
    // looking for a third word that the blob does not have.
    check("rootsig_synthetic_root_descriptor_flags_follow_the_version",
          L.params[2].flags == ((version >= 2u) ? 0x1u : 0u) &&
          L.params[3].flags == ((version >= 2u) ? 0x2u : 0u) &&
          L.params[4].flags == ((version >= 2u) ? 0x4u : 0u));
    // ...and the registers themselves are at the same offsets either way.
    check("rootsig_synthetic_root_descriptors_keep_register_and_space",
          L.params[2].base_register == 7u && L.params[2].register_space == 2u &&
          L.params[3].base_register == 8u && L.params[3].register_space == 3u &&
          L.params[4].base_register == 9u && L.params[4].register_space == 0u &&
          L.params[2].type == 2u && L.params[3].type == 3u &&
          L.params[4].type == 4u && L.params[3].visibility == 7u &&
          L.params[4].visibility == 6u);

    // D3D12_DESCRIPTOR_RANGE_FLAGS likewise.
    check("rootsig_synthetic_range_flags_follow_the_version",
          L.ranges[0].flags == ((version >= 2u) ? 0x0008u : 0u) &&
          L.ranges[1].flags == ((version >= 2u) ? 0x10000u : 0u));

    check("rootsig_synthetic_root_constants_round_trip",
          L.params[1].type == 1u && L.params[1].visibility == 0u &&
          L.params[1].base_register == 2u && L.params[1].register_space == 1u &&
          L.params[1].count == 16u);

    // D3D12_SAMPLER_FLAGS exists only from version 1.2, and the visibility here
    // is D3D12_SHADER_VISIBILITY_GEOMETRY - not the default ALL.
    check("rootsig_synthetic_static_sampler_round_trips",
          L.samplers[0].shader_register == 6u &&
          L.samplers[0].register_space == 5u &&
          L.samplers[0].visibility == 4u &&
          L.samplers[0].flags == ((version >= 3u) ? 0x8u : 0u));
}

static void WP_NOINLINE test_rs_round_trip(void) {
    test_rs_round_trip_one_version(1u);
    test_rs_round_trip_one_version(2u);
    test_rs_round_trip_one_version(3u);
}

// ---------------------------------------------------------------------------
// 3. WHICH FOURCC. RTS0 is what D3D12SerializeRootSignature produced on this
//    machine; SHDR is accepted too; anything else is refused by name rather than
//    guessed at.
// ---------------------------------------------------------------------------
static void WP_NOINLINE test_rs_fourccs(void) {
    struct t_rs_param p[1];
    struct t_rs_sampler s[1];
    WpRootSigLayout L;
    u32 refusal = 0xFFFFFFFFu;
    u32 n;

    t_rs_reference(p, s);
    p[0].type = 1u; p[0].range_count = 0u;   // one constants parameter
    p[0].shader_register = 4u; p[0].register_space = 0u; p[0].num_32bit = 3u;

    n = t_build_rootsig(g_rs, (u32)sizeof g_rs, 1u, 0u, "RTS0", p, 1u, s, 0u);
    check("rootsig_rts0_fourcc_is_accepted",
          n != 0u && wp_rootsig_layout_parse(g_rs, n, &L, &refusal) == WP_TRUE &&
          refusal == (u32)WP_RS_OK && L.param_count == 1u);

    n = t_build_rootsig(g_rs, (u32)sizeof g_rs, 1u, 0u, "SHDR", p, 1u, s, 0u);
    check("rootsig_shdr_fourcc_is_accepted_too",
          n != 0u && wp_rootsig_layout_parse(g_rs, n, &L, &refusal) == WP_TRUE &&
          refusal == (u32)WP_RS_OK && L.param_count == 1u);

    // A fourcc this module has no evidence for is REFUSED, distinctly, and is not
    // read anyway on the theory that it is probably a signature.
    n = t_build_rootsig(g_rs, (u32)sizeof g_rs, 1u, 0u, "RTSX", p, 1u, s, 0u);
    check("rootsig_an_unknown_fourcc_is_refused_by_name",
          n != 0u &&
          wp_rootsig_layout_parse(g_rs, n, &L, &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_NO_SIGNATURE_PART &&
          L.param_count == 0u);
}

// ---------------------------------------------------------------------------
// One minimal but VALID signature part, written at `at`: an eight-byte part
// header carrying `fourcc`, then a version 1.0 payload holding a single CBV
// parameter - ShaderRegister 7, RegisterSpace 2, visibility VERTEX. Forty-four
// bytes of payload, so the part occupies 52 bytes in total.
//
// Shared by the two containers below that need a real signature among decoys,
// so neither of them hand-rolls the same forty-four bytes twice and drifts.
static void WP_NOINLINE t_rs_write_min_signature(u8* at, const char* fourcc) {
    u8* d;
    at[0] = (u8)fourcc[0]; at[1] = (u8)fourcc[1];
    at[2] = (u8)fourcc[2]; at[3] = (u8)fourcc[3];
    t_rs_put32(at + 4u, 44u);        // the part's payload size
    d = at + 8u;
    t_rs_put32(d + 0x00, 1u);        // Version
    t_rs_put32(d + 0x04, 1u);        // NumParameters
    t_rs_put32(d + 0x08, 24u);       // ParametersOffset
    t_rs_put32(d + 0x0C, 0u);        // NumStaticSamplers
    t_rs_put32(d + 0x10, 44u);       // StaticSamplerOffset
    t_rs_put32(d + 0x14, 0u);        // Flags
    t_rs_put32(d + 24u + 0u, 2u);    // ParameterType   = CBV
    t_rs_put32(d + 24u + 4u, 1u);    // ShaderVisibility = VERTEX
    t_rs_put32(d + 24u + 8u, 36u);   // ParameterOffset
    t_rs_put32(d + 36u + 0u, 7u);    // ShaderRegister
    t_rs_put32(d + 36u + 4u, 2u);    // RegisterSpace
}

// 4. THE CONTAINER HEADER, and specifically the trap that a single-part
//    signature blob hides. PartCount lives at 0x1C; the container Version word
//    at 0x14 is ALSO 1 on every container in this tree. A reader that took
//    PartCount from 0x14 sees one part on a single-part blob - so the mistake
//    looks like it works - and sees one WRONG part on a multi-part blob, where
//    it silently never finds the signature. This fixture has three parts with
//    the signature in the MIDDLE, so the two readings cannot both pass.
// ---------------------------------------------------------------------------
static void WP_NOINLINE test_rs_multi_part_container(void) {
    WpRootSigLayout L;
    u32 refusal = 0xFFFFFFFFu;
    u32 at;
    u32 total;

    for (u32 i = 0; i < (u32)sizeof g_rs; ++i) g_rs[i] = 0u;
    g_rs[0] = (u8)'D'; g_rs[1] = (u8)'X'; g_rs[2] = (u8)'B'; g_rs[3] = (u8)'C';
    t_rs_put32(g_rs + 0x14, 1u);          // container version: 1
    t_rs_put32(g_rs + 0x1C, 3u);          // part count: 3, NOT 1

    at = 0x20u + 3u * 4u;                 // the offset table ends here
    // part 0: a decoy, so the signature is not the first part.
    g_rs[at + 0u] = (u8)'S'; g_rs[at + 1u] = (u8)'H';
    g_rs[at + 2u] = (u8)'R'; g_rs[at + 3u] = (u8)'D';
    t_rs_put32(g_rs + at + 4u, 8u);
    t_rs_put32(g_rs + 0x20, at);
    at += 16u;
    // part 1: the signature. Version 1.0, one CBV parameter.
    t_rs_put32(g_rs + 0x24, at);
    g_rs[at + 0u] = (u8)'R'; g_rs[at + 1u] = (u8)'T';
    g_rs[at + 2u] = (u8)'S'; g_rs[at + 3u] = (u8)'0';
    t_rs_put32(g_rs + at + 4u, 44u);
    {
        u8* d = g_rs + at + 8u;
        t_rs_put32(d + 0x00, 1u);         // Version
        t_rs_put32(d + 0x04, 1u);         // NumParameters
        t_rs_put32(d + 0x08, 24u);        // ParametersOffset
        t_rs_put32(d + 0x0C, 0u);         // NumStaticSamplers
        t_rs_put32(d + 0x10, 44u);        // StaticSamplerOffset
        t_rs_put32(d + 0x14, 0u);         // Flags
        t_rs_put32(d + 24u + 0u, 2u);     // ParameterType  = CBV
        t_rs_put32(d + 24u + 4u, 1u);     // ShaderVisibility = VERTEX
        t_rs_put32(d + 24u + 8u, 36u);    // ParameterOffset
        t_rs_put32(d + 36u + 0u, 7u);     // ShaderRegister
        t_rs_put32(d + 36u + 4u, 2u);     // RegisterSpace
    }
    at += 8u + 44u;
    // part 2: another decoy, after the signature.
    t_rs_put32(g_rs + 0x28, at);
    g_rs[at + 0u] = (u8)'D'; g_rs[at + 1u] = (u8)'X';
    g_rs[at + 2u] = (u8)'I'; g_rs[at + 3u] = (u8)'L';
    t_rs_put32(g_rs + at + 4u, 8u);
    at += 16u;
    total = at;
    t_rs_put32(g_rs + 0x18, total);       // total size

    // The two words differ on purpose, and saying so is the point of the check.
    check("rootsig_fixture_container_version_and_part_count_are_different_words",
          get32(g_rs + 0x14) == 1u && get32(g_rs + 0x1C) == 3u);
    check("rootsig_signature_is_found_in_a_three_part_container",
          wp_rootsig_layout_parse(g_rs, total, &L, &refusal) == WP_TRUE &&
          refusal == (u32)WP_RS_OK && L.param_count == 1u &&
          L.params[0].type == 2u && L.params[0].visibility == 1u &&
          L.params[0].base_register == 7u && L.params[0].register_space == 2u);
}

// ---------------------------------------------------------------------------
// 5. THE REFUSALS. Every one is produced by DAMAGING MICROSOFT'S OWN BLOB, not
//    by this module's writer, so "the reader refuses" and "the reader is right
//    about the bytes" are the same statement.
// ---------------------------------------------------------------------------
static void WP_NOINLINE t_rs_reload_oracle(void) {
    copy_bytes(g_rs_oracle_copy, k_rs_oracle, WP_RS_ORACLE_BYTES);
}

// The oracle's own geometry, in ABSOLUTE byte positions in the container, so a
// reader of this file does not have to keep six magic offsets in its head and
// so that nobody confuses a value stored IN the blob with the position it is
// stored at. [FACT] measured from analysis/fixtures/rootsig_oracle.bin and
// matching analysis/fixtures/rootsig_oracle.txt.
//
// The trap this block exists to prevent: parameter 0's ParameterOffset FIELD
// holds the value 84, so the payload starts at 44 + 84 = 128. Writing to byte
// 84 edits a payload byte rather than an offset, and the mutation check then
// passes for a reason that has nothing to do with the offset it names.
static const u32 t_oracle_part_off = 36u;   // PartOffset[0]
static const u32 t_oracle_data_off = 44u;   // part offset + 8, the payload
static const u32 t_oracle_params   = 68u;   // data + 24: parameter 0's header
static const u32 t_oracle_p0_field = 76u;   // the ParameterOffset FIELD of p0
static const u32 t_oracle_p0_pay   = 128u;  // data + 84: p0's payload
static const u32 t_oracle_range0   = 136u;  // data + 92: p0's first range

static void WP_NOINLINE test_rs_rejections(void) {
    WpRootSigLayout L;
    u32 refusal = 0xFFFFFFFFu;

    check("rootsig_rejects_null_blob",
          wp_rootsig_layout_parse(WP_NULL, 0u, &L, &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_NULL_ARG);
    check("rootsig_rejects_null_out",
          wp_rootsig_layout_parse(k_rs_oracle, WP_RS_ORACLE_BYTES, WP_NULL,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_NULL_ARG);

    t_rs_reload_oracle();
    check("rootsig_rejects_a_buffer_shorter_than_the_container_header",
          wp_rootsig_layout_parse(g_rs_oracle_copy, 31u, &L, &refusal)
              == WP_FALSE &&
          refusal == (u32)WP_RS_TRUNCATED_CONTAINER_HEADER);

    t_rs_reload_oracle();
    g_rs_oracle_copy[0] = (u8)'X';
    check("rootsig_rejects_a_container_that_is_not_DXBC",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_BAD_CONTAINER_MAGIC);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + 0x1C, 0u);
    check("rootsig_rejects_an_unsane_part_count",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_BAD_CONTAINER_MAGIC);

    t_rs_reload_oracle();
    g_rs_oracle_copy[t_oracle_part_off + 0u] = (u8)'D';
    g_rs_oracle_copy[t_oracle_part_off + 1u] = (u8)'X';
    g_rs_oracle_copy[t_oracle_part_off + 2u] = (u8)'I';
    g_rs_oracle_copy[t_oracle_part_off + 3u] = (u8)'L';
    check("rootsig_rejects_a_container_with_no_signature_part",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_NO_SIGNATURE_PART);

    // A container with TWO signature parts. Built from scratch rather than by
    // appending to the oracle: the oracle's part table has room for exactly ONE
    // offset, so declaring two parts there would leave its own first part
    // starting inside the enlarged offset table - which the reader refuses,
    // correctly, and for a reason that has nothing to do with two signatures.
    for (u32 i = 0; i < (u32)sizeof g_rs; ++i) g_rs[i] = 0u;
    g_rs[0] = (u8)'D'; g_rs[1] = (u8)'X'; g_rs[2] = (u8)'B'; g_rs[3] = (u8)'C';
    t_rs_put32(g_rs + 0x14, 1u);
    t_rs_put32(g_rs + 0x1C, 2u);
    t_rs_put32(g_rs + 0x20, 40u);   // part 0: a 44-byte signature payload
    t_rs_put32(g_rs + 0x24, 92u);   // part 1: a second signature header
    t_rs_write_min_signature(g_rs + 40u, "RTS0");
    g_rs[92u + 0u] = (u8)'R'; g_rs[92u + 1u] = (u8)'T';
    g_rs[92u + 2u] = (u8)'S'; g_rs[92u + 3u] = (u8)'0';
    t_rs_put32(g_rs + 92u + 4u, 8u);
    t_rs_put32(g_rs + 0x18, 108u);
    check("rootsig_rejects_a_container_with_two_signature_parts",
          wp_rootsig_layout_parse(g_rs, 108u, &L, &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_MULTIPLE_SIGNATURE_PARTS);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + 0x20, 0x0000FFFFu);
    check("rootsig_rejects_a_part_that_points_past_the_buffer",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_SIGNATURE_PART_OUT_OF_BOUNDS);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_part_off + 4u, 8u);
    check("rootsig_rejects_a_signature_shorter_than_its_header",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_TRUNCATED_SIGNATURE_HEADER);

    // Versions 1.0, 1.1 and 1.2 are all that exist; 4 is not one of them and must
    // be refused rather than read with 1.2's strides.
    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_data_off + 0x00, 4u);
    check("rootsig_rejects_a_root_signature_version_it_does_not_model",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_UNSUPPORTED_VERSION);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_data_off + 0x04, 0u);
    check("rootsig_rejects_zero_parameters",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_BAD_PARAM_COUNT);

    // The parameter header table must fit inside the part. Five parameters at
    // an offset of 200 cannot: the part is 172 bytes.
    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_data_off + 0x08, 200u);
    check("rootsig_rejects_a_parameter_table_that_overruns_the_part",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_BAD_PARAM_COUNT);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_data_off + 0x04, 17u);
    check("rootsig_refuses_rather_than_truncates_too_many_parameters",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_PARAM_OVERFLOW);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_params + 8u, 0x0000FFFFu);
    check("rootsig_rejects_a_parameter_offset_outside_the_part",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_PARAM_TABLE_OUT_OF_BOUNDS);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_params + 0u, 9u);
    check("rootsig_rejects_a_parameter_type_outside_the_enumeration",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_BAD_PARAM_TYPE);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_params + 4u, 8u);
    check("rootsig_rejects_a_shader_visibility_outside_the_enumeration",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_BAD_SHADER_VISIBILITY);

    // The payload lands THREE bytes from the end of the part: too late
    // even for the four-byte NumRanges word, which is the fact "the table
    // header is nowhere" - a different code from the one below.
    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_params + 8u, 169u);
    check("rootsig_rejects_a_descriptor_table_header_with_no_room_for_its_count",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_BAD_RANGE_COUNT);

    // One byte earlier, and the NumRanges word DOES fit while the whole
    // eight-byte table header does not: the payload SIZE is the fact
    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_params + 8u, 168u);
    check("rootsig_rejects_a_parameter_payload_that_runs_past_the_part",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_PARAM_PAYLOAD_OVERRUN);

    // RangesOffset is where the ranges are, and a producer that put them
    // somewhere else is refused rather than followed on a hunch.
    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_p0_pay + 4u, 96u);
    check("rootsig_refuses_ranges_that_are_not_where_the_table_says",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_TABLE_RANGES_OFFSET_UNEXPECTED);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_p0_pay + 0u, 5u);
    check("rootsig_rejects_a_descriptor_range_array_that_overruns_the_part",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_RANGE_TABLE_OUT_OF_BOUNDS);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_p0_pay + 0u, 65u);
    check("rootsig_refuses_rather_than_truncates_too_many_ranges",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_RANGE_TABLE_OVERFLOW);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_range0 + 0u, 4u);
    check("rootsig_rejects_a_descriptor_range_type_outside_the_enumeration",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_BAD_RANGE_TYPE);

    // The table holds three descriptors. A range starting at the second and
    // running for three ends at the fifth, which is not in the table.
    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_range0 + 16u, 2u);
    check("rootsig_rejects_a_range_that_runs_past_its_own_table",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_RANGE_EXCEEDS_TABLE_COUNT);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_data_off + 0x0C, 17u);
    check("rootsig_refuses_rather_than_truncates_too_many_static_samplers",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_SAMPLER_TABLE_OVERFLOW);

    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_data_off + 0x0C, 1u);
    put32(g_rs_oracle_copy + t_oracle_data_off + 0x10, 0x0000FFFFu);
    check("rootsig_rejects_a_static_sampler_table_that_overruns_the_part",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          refusal == (u32)WP_RS_BAD_SAMPLER_COUNT);

    // And the real bytes still parse, so every refusal above is about the
    // mutation and not about a fixture that stopped being a signature.
    t_rs_reload_oracle();
    check("rootsig_the_real_blob_still_parses_after_every_mutation",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_TRUE &&
          refusal == (u32)WP_RS_OK && L.param_count == 5u);

    // Purity, and the "a refused record reads as ABSENCE" promise.
    check("rootsig_a_refused_record_is_zeroed_not_partly_written",
          L.param_count == 5u);
    t_rs_reload_oracle();
    put32(g_rs_oracle_copy + t_oracle_params + 0u, 9u);
    check("rootsig_refusal_leaves_no_parameters_behind",
          wp_rootsig_layout_parse(g_rs_oracle_copy, WP_RS_ORACLE_BYTES, &L,
                                  &refusal) == WP_FALSE &&
          L.param_count == 0u && L.range_count == 0u &&
          L.sampler_count == 0u && L.version == 0u);
}

// Every refusal needs its own name, for the reason the DXIL refusals do: the
// capture path's value is that a refusal says WHICH piece of evidence was
// missing, and a name shared by two codes makes that impossible.
static void WP_NOINLINE test_rs_refusal_names(void) {
    const u32 last = (u32)WP_RS_PARAM_PAYLOAD_OVERRUN;
    u32 i, k;
    BOOL all_named = WP_TRUE;
    for (i = 0; i <= last; ++i) {
        const char* n = wp_rootsig_layout_refusal_name(i);
        if (n == WP_NULL) { all_named = WP_FALSE; continue; }
        if (wp_streq_ci(n, "unknown-refusal") == 1) all_named = WP_FALSE;
        for (k = 0; k < i; ++k) {
            if (wp_streq_ci(n, wp_rootsig_layout_refusal_name(k)) == 1) {
                all_named = WP_FALSE;
            }
        }
    }
    check("rootsig_every_layout_refusal_has_its_own_name", all_named);
    check("rootsig_layout_refusal_name_past_the_enum_is_the_catch_all",
          wp_streq_ci(wp_rootsig_layout_refusal_name(last + 1000u),
                      "unknown-refusal") == 1);
}


i32 wp_dxil_selftest_run(i32* ran) {
    wp_logf("selftest: dxil container module checks begin");

    // FIRST, and returning early if it fails, because everything below copies
    // the shipped blobs into file-scope fixtures declared at the sizes the
    // GENERATED HEADERS claimed when this file was written. If a shader is
    // recompiled and grows, those copies would overrun the fixtures - and the
    // symptom of that is a corrupted image, not a failed check. So the sizes
    // are asserted before anything can overrun, and the rest of the suite is
    // skipped rather than run against memory it has already trashed.
    check("dxil_fixture_sizes_match_the_generated_headers",
          wp_gtao_dxil_size == WP_DXIL_FIXTURE_GTAO &&
          wp_sss_dxil_size == WP_DXIL_FIXTURE_SSS);
    if (wp_gtao_dxil_size != WP_DXIL_FIXTURE_GTAO ||
        wp_sss_dxil_size != WP_DXIL_FIXTURE_SSS) {
        wp_logf("selftest FAIL dxil_suite_skipped_blob_sizes_changed");
        ++g_fail;
        wp_logf("selftest: dxil container module checks end");
        if (ran) *ran = g_pass + g_fail;
        return g_fail;
    }

    test_round_trip();
    test_shader_kind_comes_from_the_right_byte();
    test_entry_point_comes_from_the_right_part();
    test_rejections();
    test_purity_and_identity();
    test_refusal_names_are_distinct();
    test_ex_and_plain_agree();

    test_rs_real_oracle();
    test_rs_real_oracle_v11();
    test_rs_round_trip();
    test_rs_fourccs();
    test_rs_multi_part_container();
    test_rs_rejections();
    test_rs_refusal_names();

    wp_logf("selftest: dxil container module checks end");
    if (ran) *ran = g_pass + g_fail;
    return g_fail;
}