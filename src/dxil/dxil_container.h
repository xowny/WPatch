// WPatch - DXIL/DXBC container parser. Self-contained: no CRT, no allocation,
// no globals, no dependency on src/d3d12/.
//
// WHY THIS EXISTS, and why it is a parser and not a rewriter.
//
// The engine-level AO/SSS work substitutes our shader at the point the ENGINE
// creates the pipeline, so this module only ever has to answer one question
// about a blob the engine handed us: "what is this?" It reads the DXContainer
// header, finds the DXIL part, reports the shader kind, and reports the entry
// point name. It never writes a container.
//
// The alternative - shipping our own bytecode and never looking at theirs -
// is what makes a substitution silently wrong when the engine's blob is not
// what we assumed: a pass running against the wrong shader is worse than no
// pass. See the note on wp_dxil_identify below for what a refusal means.
//
// ---------------------------------------------------------------------------
// OWNERSHIP OF `struct WpDxilInfo` - READ BEFORE EDITING.
//
// This header is the single declaration of WpDxilInfo. It is declared HERE and
// not in src/d3d12/d3d12.h so that this translation unit does not have to
// include the D3D12 module to compile, and so the parser stays testable on its
// own. It includes ../wpatch.h for the base types (u8/u16/u32/BOOL,
// WP_TRUE/WP_FALSE), which is an include-guard-guarded header every translation
// unit in the tree already pulls in, so there is exactly one definition of each
// base type across the build.
//
// Two differently-laid-out structs sharing one tag across translation units is
// an ODR violation whose symptom is a field-offset mismatch, and that symptom
// is invisible until a caller reads a field at the wrong offset. So: DO NOT
// also declare WpDxilInfo in d3d12.h. Include this header instead.
// ---------------------------------------------------------------------------
#ifndef WPATCH_DXIL_DXIL_CONTAINER_H
#define WPATCH_DXIL_DXIL_CONTAINER_H

#include "../wpatch.h"

// What a shader blob turned out to be.
//
// `ok` means "this is a well-formed container carrying a DXIL program whose
// header is self-consistent" - NOT "this is one of ours". `have_entry` is
// separate on purpose: a DXIL container with no PSV0 part is a legitimate,
// complete answer (the entry point simply is not recorded), and collapsing
// that into ok == FALSE would report a working parser as broken.
//
// `name` is a human-readable label for the log ("dxbc1.0 dxil1.6 cs_6_6").
// It is built from fields the header actually carries, never invented.
struct WpDxilInfo {
    u32  shader_kind;      // D3D12_SHADER_KIND verbatim; Compute == 5
    u32  part_count;       // the container header's PartCount
    char entry_point[64];  // NUL-terminated; meaningful only if have_entry
    char name[128];        // NUL-terminated descriptive label
    u8   sha8[8];          // FNV-1a/64 over the WHOLE container, low 8 bytes
    BOOL ok;               // container parsed; see above
    BOOL have_entry;       // an entry point name was recovered
};

// Why a parse was refused. Every refusal is a DISTINCT value on purpose: the
// whole point of the capture path is that a refusal says which piece of
// evidence was missing, and one generic "failed" line cannot. Each of these
// gets its own log line and its own status row at the call site.
enum WpDxilRefusal {
    WP_DXIL_OK = 0,                  // no refusal
    WP_DXIL_NULL_ARG,                // blob == NULL, size == 0, or out == NULL
    WP_DXIL_TRUNCATED_HEADER,        // fewer than 32 bytes: no header to read
    WP_DXIL_BAD_MAGIC,               // first four bytes are not 'DXBC'
    WP_DXIL_SIZE_MISMATCH,           // header FileSize disagrees with `size`
    WP_DXIL_BAD_PART_COUNT,          // PartCount 0, absurd, or its table overruns
    WP_DXIL_PART_OUT_OF_BOUNDS,      // a part offset/size leaves the buffer
    WP_DXIL_NO_DXIL_PART,            // valid container, no DXIL part (e.g. SHRD)
    WP_DXIL_DXIL_PART_TOO_SHORT,     // DXIL part smaller than the 24-byte header
    WP_DXIL_BAD_DXIL_MAGIC,          // the part is 'DXIL' but its inner magic is not
    WP_DXIL_BAD_PROGRAM_SIZE,        // SizeInUint32 * 4 != the DXIL part's size
    WP_DXIL_UNSUPPORTED_DXIL_VERSION,// DXIL major version is not the one we model
    WP_DXIL_BAD_SHADER_KIND,         // shader kind outside the D3D12 enumeration
    WP_DXIL_NO_PSV_PART,             // no PSV0, so no entry point: not an error
    WP_DXIL_NO_ENTRY_NAME,           // PSV0 present but its string table is empty
    WP_DXIL_ENTRY_NAME_NOT_IDENT     // the recovered string is not an identifier
};

// Stable text for a refusal, for the log line. Never returns NULL.
const char* wp_dxil_refusal_name(u32 refusal);

// The parsing entry point.
//
// PURE: no globals, no allocation, no I/O, no logging, and it never modifies
// the input buffer. Two calls with the same bytes give the same answer, which
// is what makes the selftest's round-trip assertions mean anything.
//
// `out` is fully written on every return, including on refusal, so a caller
// that ignores the return value still reads a zeroed struct rather than a
// half-filled one. `blob` and `size` come from the ENGINE's own call
// (CreateComputePipelineState's pShaderBytecode / BytecodeLength) and are
// therefore untrusted: every field read from them is bounds-checked, and any
// inconsistency is a refusal rather than a clamp.
BOOL wp_dxil_identify(const u8* blob, u32 size, WpDxilInfo* out);

// As wp_dxil_identify, and additionally reports WHY.
//
// The reason is an out-parameter rather than a file-scope "last error" global
// because wp_dxil_identify is specified pure, and a global written from inside
// it would be a data race between the render thread's PSO creations and
// whatever else calls it - and a wrong reason in a log is worse than no reason.
// Call wp_dxil_identify when you only need the answer; call this when you are
// about to write the refusal down.
BOOL wp_dxil_identify_ex(const u8* blob, u32 size, WpDxilInfo* out, u32* refusal);

// The module's checks, in the shape wp_d3d12_selftest_run uses: *ran is set to
// the TOTAL number of checks and the return value is the number that FAILED,
// so the caller folds them in as pass += (*ran - fail).
//
// EVERY piece of global state this touches is restored. wp_dxil_identify is
// pure and this module holds no counters, so there is nothing to restore - but
// that is a property of the code above this line and not an accident of it,
// which is why the round-trip test below is written to fail loudly rather than
// to be skipped.
i32 wp_dxil_selftest_run(i32* ran);

// ===========================================================================
// THE SERIALIZED ROOT-SIGNATURE LAYOUT (the "RTS0" part).
//
// WHAT THIS IS FOR. ID3D12Device::CreateRootSignature takes
// pBlobWithRootSignature: a SERIALIZED blob, not a D3D12_ROOT_SIGNATURE_DESC
// (Windows SDK um/d3d12.h declares D3D12SerializeRootSignature as the producer
// of that blob and the device as its only consumer). So every per-parameter
// fact a substitution needs - which root parameters exist, their types,
// descriptor counts, base registers, register spaces and visibility flags - is
// inside that blob and nowhere else. Until this reader existed, `param_count`
// was 0 and WP_RSP_F_LAYOUT_UNAVAILABLE was set on every record, which is a
// MEASURED statement about the API and not a missing feature
// (src/d3d12/d3d12.h).
//
// IT LIVES HERE, NOT IN src/d3d12/, for the same reason WpDxilInfo lives here:
// this module stays self-contained (it includes only ../wpatch.h), so the layout
// reader is testable with no device, no driver and no d3d12.dll, and two
// differently-laid-out structs cannot share one tag across translation units.
// The d3d12 side maps WpRootSigLayout into WpRootSigInfo; it does not redeclare
// the type.
//
// ===========================================================================
// THE PART IS "RTS0" OR "SHDR", AND NEITHER IS PROVEN TO BELONG TO A GIVEN
// VERSION. [FACT] "RTS0" is measured: on this machine
// D3D12SerializeRootSignature with D3D_ROOT_SIGNATURE_VERSION_1_0 returns a
// single-part DXBC container whose part fourcc is RTS0, and the six-word header
// and every per-type payload in it read at exactly the offsets this module uses
// (analysis/fixtures/rootsig_oracle.bin, produced by tools/rootsig_oracle.cpp and
// checked against analysis/fixtures/rootsig_oracle.txt).
// [FACT] "SHDR" is also accepted, and accepting it is NOT a guess about which
// version it belongs to: the same measurement could not produce a 1.1 blob at
// all - D3D12SerializeRootSignature returns E_INVALIDARG for
// D3D_ROOT_SIGNATURE_VERSION_1_1 on this machine - so NO pairing of fourcc to
// version has been observed. The fourcc is therefore matched independently of
// the version word, and a container carrying neither fourcc is refused as
// WP_RS_NO_SIGNATURE_PART rather than guessed at. [INFERENCE] The pairing the
// brief describes (SHDR == 1.1) is plausible and is deliberately NOT relied on:
// relying on it would mean refusing a 1.1-as-RTS0 blob, and reading an
// SHDR-as-1.1 blob with whatever stride the version word happened to carry.
// ===========================================================================

// Bounds on what this reader will REPORT. They are caps on the RECORD, stated
// here because a signature with more parameters than this is a refusal, not a
// truncation: a truncated layout reads as "the engine's root signature declares
// these N parameters", which is a false claim about the engine's own binding
// contract.
// [FACT] D3D12_ROOT_SIGNATURE_DESC::NumParameters is a UINT with no stated
// maximum; 16 is this module's cap, chosen to match WP_ROOTSIG_MAX_PARAMS in
// src/d3d12/d3d12.h so the two sides cannot disagree about what fits.
#define WP_RS_LAYOUT_MAX_PARAMS   16u
// Descriptor ranges are recorded in ONE flat array shared by every table,
// because a table's ranges are not contiguous in the blob and re-deriving them
// per parameter is how a two-range table comes to look like a one-range one.
#define WP_RS_LAYOUT_MAX_RANGES   64u
#define WP_RS_LAYOUT_MAX_SAMPLERS 16u

// One D3D12_DESCRIPTOR_RANGE as the blob carries it, verbatim.
//
// `num_descriptors` is D3D12_DESCRIPTOR_RANGE::NumDescriptors. 0xFFFFFFFF means
// "to the end of the heap" and is recorded verbatim; such a range TERMINATES the
// table and is excluded from the table's descriptor total, because a count of
// four billion cannot be summed. [INFERENCE] - stated as such because it is
// reasoning: the Windows SDK names no constant for it (um/d3d12.h declares
// D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND for the OFFSET field and nothing for the
// count), and the only corroboration available is
// llvm/lib/ObjectYAML/DXContainerYAML.cpp, whose descriptor-range mapping says
// "handling the edge case where NumDescriptors might be -1". If that reading is
// ever wrong the symptom is a table total that is too small, and the
// range-exceeds-table check below would then refuse a valid signature - a
// refusal, not a wrong register, which is the right way round for this failure.
struct WpRootSigLayoutRange {
    u32 range_type;        // D3D12_DESCRIPTOR_RANGE_TYPE, verbatim
    u32 num_descriptors;   // as above; 0xFFFFFFFF == unbounded
    u32 base_register;     // D3D12_DESCRIPTOR_RANGE::BaseShaderRegister
    u32 register_space;    // D3D12_DESCRIPTOR_RANGE::RegisterSpace
    u32 offset_in_table;   // D3D12_DESCRIPTOR_RANGE::OffsetInDescriptorsFromTableStart
    u32 flags;             // D3D12_DESCRIPTOR_RANGE_FLAGS, verbatim. ALWAYS 0 for a
                           // version 1.0 signature, which has no such word - see
                           // RTS0::v1::DescriptorRange in the citation above.
};

// One root parameter.
//
// `type` is D3D12_ROOT_PARAMETER_TYPE verbatim, so a reader of this record can
// name the case without a table of its own. `count` is the per-type descriptor
// or constant count and MEANS DIFFERENT THINGS BY TYPE, which is why it is not
// folded into `base_register`: for a descriptor table it is the summed
// descriptor count of the table (0 when the table holds only an unbounded
// range), for 32-bit root constants it is Num32BitValues, and for CBV/SRV/UAV
// it is 1.
//
// The visibility field is the VERBATIM D3D12_SHADER_VISIBILITY value. No
// stage-bitmask is emitted: no header available to this tree defines a
// canonical bit order for a shader-stage mask, and inventing one would be a
// value that LOOKS measured and is not. The verbatim enum is the fact; the mask
// would be a convention.
struct WpRootSigLayoutParam {
    u32 type;              // D3D12_ROOT_PARAMETER_TYPE, verbatim
    u32 visibility;        // D3D12_SHADER_VISIBILITY, verbatim
    u32 flags;             // RTS0::v1/v2::RootDescriptor::Flags, verbatim; ALWAYS 0 for
                           // 32-bit constants and descriptor tables, which carry no
                           // flags word, and for a version 1.0 signature
    u32 base_register;     // see the note on `count`
    u32 register_space;
    u32 count;
    u32 range_first;       // index into WpRootSigLayout::ranges; meaningful only when
                           // range_count != 0
    u32 range_count;       // number of D3D12_DESCRIPTOR_RANGE records; 0 unless type is
                           // D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE
};

// One static sampler, reduced to the three fields that decide where it lands.
struct WpRootSigLayoutSampler {
    u32 shader_register;
    u32 register_space;
    u32 visibility;        // D3D12_SHADER_VISIBILITY, verbatim
    u32 flags;             // D3D12_SAMPLER_FLAGS, verbatim; ALWAYS 0 below version 1.2
};

// The whole measured layout. Zeroed on every refusal, exactly like WpDxilInfo,
// so a caller that ignores the return value reads absence rather than a
// partly-written answer.
//
// The version-dependent strides, in bytes. These are FORMAT facts rather than
// implementation details, so they are declared here rather than buried in
// dxil_container.cpp: `wp_rootsig_layout_parse` selects both the range stride
// and the root-descriptor size from the part version, and the selftest needs the
// numbers to DERIVE what a 1.1 blob's size must be rather than assert a literal.
// That derivation earned its place - the first version of the assertion said
// "+4 bytes per range" and the measurement is +8, because 1.1 grows the range
// AND the root descriptor. A literal would have been "corrected" by loosening.
// [FACT] Field counts from llvm/include/llvm/BinaryFormat/DXContainer.h,
// dxbc::RTS0::v1 and v2, times four; each is a plain u32 struct.
#define WP_RS_CONSTANTS_BYTES    12u
#define WP_RS_ROOT_DESC_V1_BYTES  8u
#define WP_RS_ROOT_DESC_V2_BYTES 12u
#define WP_RS_ROOT_DESC_V2_BYTES 12u
#define WP_RS_RANGE_V1_BYTES     20u
#define WP_RS_RANGE_V2_BYTES     24u
#define WP_RS_SAMPLER_V1_BYTES   52u
#define WP_RS_SAMPLER_V3_BYTES   56u
struct WpRootSigLayout {
    u32 version;           // D3D_ROOT_SIGNATURE_VERSION, verbatim (1, 2 or 3)
    u32 root_flags;        // D3D12_ROOT_SIGNATURE_FLAGS, verbatim
    u32 param_count;
    u32 range_count;       // ranges[] used
    u32 sampler_count;     // samplers[] used
    u32 reserved;          // keeps the next array 4-aligned on every ABI in reach
    struct WpRootSigLayoutParam    params[WP_RS_LAYOUT_MAX_PARAMS];
    struct WpRootSigLayoutRange    ranges[WP_RS_LAYOUT_MAX_RANGES];
    struct WpRootSigLayoutSampler  samplers[WP_RS_LAYOUT_MAX_SAMPLERS];
};

// Why a layout parse was refused. DISTINCT per cause, for the reason
// WpDxilRefusal is: the capture path's value is that the refusal names the
// piece of evidence that was missing, and one generic "failed" cannot.
//
// NOT HERE: any refusal that is not about the LAYOUT. A blob that is not a DXBC
// container is refused by the caller's own wp_dxbc_header pass with its own
// code, so this enum stays about what only this reader can see.
// WP_RS_TRUNCATED_CONTAINER_HEADER and WP_RS_BAD_CONTAINER_MAGIC are here only
// because this reader is also driven standalone from the selftest, where
// nothing has already checked them.
enum WpRootSigParseRefusal {
    WP_RS_OK = 0,
    WP_RS_NULL_ARG,                       // blob == NULL, size == 0, or out == NULL
    WP_RS_TRUNCATED_CONTAINER_HEADER,     // fewer than 32 bytes: no DXBC header to read
    WP_RS_BAD_CONTAINER_MAGIC,            // the first four bytes are not "DXBC"
    WP_RS_NO_SIGNATURE_PART,                // a valid DXBC container with no RTS0 and no SHDR part
    WP_RS_MULTIPLE_SIGNATURE_PARTS,         // two signature parts; which one is the signature?
    WP_RS_SIGNATURE_PART_OUT_OF_BOUNDS,     // the signature part header or payload leaves the buffer
    WP_RS_TRUNCATED_SIGNATURE_HEADER,     // the part is shorter than the 24-byte header
    WP_RS_UNSUPPORTED_VERSION,            // D3D_ROOT_SIGNATURE_VERSION outside 1.0/1.1/1.2
    WP_RS_BAD_PARAM_COUNT,                // zero parameters, or the header table overruns
    WP_RS_PARAM_OVERFLOW,                 // more parameters than WP_RS_LAYOUT_MAX_PARAMS
    WP_RS_PARAM_TABLE_OUT_OF_BOUNDS,      // a parameter header or its payload leaves the part
    WP_RS_BAD_PARAM_TYPE,                 // ParameterType outside D3D12_ROOT_PARAMETER_TYPE
    WP_RS_BAD_SHADER_VISIBILITY,          // ShaderVisibility outside D3D12_SHADER_VISIBILITY
    WP_RS_BAD_RANGE_COUNT,                // NumRanges absurd, or its header leaves the part
    WP_RS_RANGE_TABLE_OUT_OF_BOUNDS,      // the DescriptorRange array leaves the part
    WP_RS_TABLE_RANGES_OFFSET_UNEXPECTED, // RangesOffset is not where the ranges are
    WP_RS_BAD_RANGE_TYPE,                 // RangeType outside D3D12_DESCRIPTOR_RANGE_TYPE
    WP_RS_RANGE_EXCEEDS_TABLE_COUNT,      // a range runs past the table's descriptor count
    WP_RS_RANGE_TABLE_OVERFLOW,           // more ranges than WP_RS_LAYOUT_MAX_RANGES
    WP_RS_BAD_SAMPLER_COUNT,              // the static-sampler table overruns the part
    WP_RS_SAMPLER_TABLE_OVERFLOW,         // more samplers than WP_RS_LAYOUT_MAX_SAMPLERS
    WP_RS_PARAM_PAYLOAD_OVERRUN,          // the parameters end past the samplers: the version's
                                          // payload sizes and the blob disagree
    WP_RS_COUNT
};

// Stable text for a refusal, for the log line. Never returns NULL, never returns
// "unknown-refusal" for any code in the enum, and every code maps to a DISTINCT
// string - which is what makes "one log line per cause" possible at all.
const char* wp_rootsig_layout_refusal_name(u32 refusal);

// The parse entry point.
//
// PURE, for the same reasons and with the same contract as
// wp_dxil_identify_ex: no globals, no allocation, no I/O, no logging, and the
// input buffer is never modified. `out` is fully written on EVERY return,
// including on refusal. `blob`/`size` are the engine's own
// pBlobWithRootSignature and are therefore untrusted: every field is read
// through an explicit bounds check, and every inconsistency is a refusal rather
// than a clamp.
//
// Versions 1.0, 1.1 and 1.2 are all three that exist and all three are
// implemented; the version-dependent payload sizes are cited per field at the
// definitions above, and they are the ONLY thing that varies.
BOOL wp_rootsig_layout_parse(const u8* blob, u32 size, WpRootSigLayout* out,
                             u32* refusal);

#endif // WPATCH_DXIL_DXIL_CONTAINER_H