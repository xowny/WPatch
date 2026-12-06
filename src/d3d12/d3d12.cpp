// WPatch - D3D12 interposition. See src/d3d12/d3d12.h for what this is for.
//
// MSVC SEH is an extension clang supports on the msvc target but warns about;
// every barrier-bearing file in this project carries the same suppression. See
// hooks.cpp and net.cpp for the rule behind it.
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

#include "d3d12.h"

// The generated vtable indices. Every subscript in this file is a WP_IDX_*
// macro from here, and there is no bare integer subscript anywhere - that is
// gate G2 (tools/w27_check_generated.py), and it is why the two includes are
// listed explicitly rather than folded into d3d12.h: this file is where the
// indices are dereferenced, so this is where their provenance should be visible.
#include "../generated/w27_vtable_index.h"

// The two shader blobs. Each generated header is `static const` on purpose - see
// shaders/gtao/emit_header.py, which explains why - so this translation unit
// includes them and gets the bytes directly. No externs, no link-time symbol,
// and no second TU carrying a duplicate copy.
//
// A MISSING BLOB FAILS THE LINK. That is the intended behaviour and is why
// there is no fallback: a pass running against the wrong bytecode is worse than
// no pass. Both arrays begin with the DXBC container magic (dxc wraps DXIL in a
// DXBC container, which is what CreateComputePipelineState accepts), asserted by
// each shader slice's build script. Note that the magic alone would not
// distinguish a DXIL container from a DXBC one - they share it - which is why no
// container-version check is added here: these blobs are built in-tree by dxc
// and never ingested from an untrusted source, and a malformed module is
// rejected by the OS DXIL loader before a driver sees it.
#include "../generated/wp_gtao_dxil.h"
#include "../generated/wp_sss_dxil.h"

// The engine-side name half of the same census. gfx_ao_live_names calls
// wp_nameres_lookup to turn one of the MEASURED name constants into the resource
// the engine currently binds to it - the join this module cannot make from its
// own tables, because the names arrive as arguments to a function in the GAME's
// image and nothing here ever sees them otherwise. Included here rather than in
// d3d12.h for the same reason the generated indices are: this is the file that
// dereferences the seam, so this is where its provenance should be visible.
#include "../patches/nameres.h"

// The DXIL/DXBC container parser. IMPLEMENTED in src/dxil/ - a separate slice -
// and the single declaration of struct WpDxilInfo, which is why this header is
// included here rather than being redeclared below: two definitions of one tag
// across translation units are an ODR violation whose symptom is a field read at
// the wrong offset. The parser is specified pure (no globals, no allocation, no
// I/O), and the scratch copy made before it runs is what turns that from a
// promise into a property - engine memory is not ours to risk a writer into.
#include "../dxil/dxil_container.h"

// The guarded substitution decision, and nothing else from it. Kept in its own
// module so the refusal table, the counters and the selftests have somewhere to
// live that this file - which another slice is actively rewriting - does not
// have to carry. What lands here is one call before the forward, one fallback
// inside it, and the counter below.
#include "pso_substitute.h"

#define WP_NOINLINE __attribute__((noinline))

// ---------------------------------------------------------------------------
// LAYOUT ASSERTIONS - every number this module hands the driver, checked by the
// compiler.
//
// The SDK structures are declared in d3d12.h rather than included, so these are
// the only thing standing between a wrong offset and a driver reading a field
// that is not there. A struct whose size or field offset differs from the SDK
// fails the BUILD. The expected values are the SDK's own, for x64:
//   WpGuid                     16   (4 + 2 + 2 + 8, no padding on any ABI)
//   D3D12_RESOURCE_DESC        56
//   D3D12_HEAP_PROPERTIES      20
//   D3D12_DESCRIPTOR_HEAP_DESC 16
//   D3D12_RANGE                16
//   D3D12_ROOT_DESCRIPTOR       8
//   D3D12_ROOT_CONSTANTS      12
//   D3D12_ROOT_DESCRIPTOR_TABLE 16  (u32 + 4 pad + pointer)
//   D3D12_DESCRIPTOR_RANGE     20
//   D3D12_ROOT_PARAMETER       32  (u32 + 4 pad + 16-byte union + u32 + 4 pad)
//   D3D12_ROOT_SIGNATURE_DESC  40
//   D3D12_SHADER_BYTECODE      16
//   D3D12_CACHED_PIPELINE_STATE 16
//   D3D12_COMPUTE_PIPELINE_STATE_DESC 56
//   D3D12_RENDER_TARGET_VIEW_DESC    20
//   D3D12_DEPTH_STENCIL_VIEW_DESC   24
//   D3D12_SRV_DESC             36
//   D3D12_UAV_DESC             64
//   D3D12_RESOURCE_ALLOCATION_INFO  16
//   WpGfxParams               256
// ---------------------------------------------------------------------------

// C++17 gives us static_assert and offsetof on a standard-layout type. The type
// is std::nullptr_t-only-free; nothing here needs <type_traits> or any header,
// because offsetof is usable on any POD struct.
#define WP_GFX_ASSERT_SIZE(type, want) \
    static_assert(sizeof(type) == (usize)(want), \
                  "SDK struct size mismatch: " #type)
#define WP_GFX_ASSERT_OFFSET(type, field, want) \
    static_assert(__builtin_offsetof(type, field) == (usize)(want), \
                  "SDK struct field offset mismatch: " #type "::" #field)


WP_GFX_ASSERT_SIZE(WpGuid, 16);
// D3D12_RESOURCE_DESC IS A DRIVER-WRITTEN BUFFER, so its SIZE is load-bearing -
// and it was the one property of this struct nothing enforced. The offsets below
// were already pinned; the total was not.
//
// `ID3D12Resource::GetDesc` returns the struct BY VALUE under _MSC_VER, and a
// by-value return larger than a word travels through a hidden destination buffer
// on x64 MSVC. CAREFUL WITH THE ORDER: "hidden buffer goes FIRST" is the rule for
// FREE functions. GetDesc is a virtual MEMBER function, so `this` keeps RCX and
// the destination arrives in RDX - the game itself calls it `mov rcx, rdi` /
// `lea rdx, [rsp+0x98]` / `call *0x50(%rax)` at exe+0x1b31263. A comment here
// used to assert the free-function rule without that exception, and that is the
// sentence that produced a transposed call and a crash.
// The SDK's value is 56 - the fields sum to 52 and the u64 Alignment member rounds
// the struct up. Were the out-buffer aimed at memory this module owns, one field
// removed would be a heap or stack overflow rather than a mis-call.
WP_GFX_ASSERT_SIZE(struct D3D12_RESOURCE_DESC, 56);

WP_GFX_ASSERT_OFFSET(struct D3D12_RESOURCE_DESC, Dimension, 0);
WP_GFX_ASSERT_OFFSET(struct D3D12_RESOURCE_DESC, Alignment, 8);
WP_GFX_ASSERT_OFFSET(struct D3D12_RESOURCE_DESC, Width, 16);
WP_GFX_ASSERT_OFFSET(struct D3D12_RESOURCE_DESC, Height, 24);
WP_GFX_ASSERT_OFFSET(struct D3D12_RESOURCE_DESC, DepthOrArraySize, 28);
WP_GFX_ASSERT_OFFSET(struct D3D12_RESOURCE_DESC, MipLevels, 30);
WP_GFX_ASSERT_OFFSET(struct D3D12_RESOURCE_DESC, Format, 32);
WP_GFX_ASSERT_OFFSET(struct D3D12_RESOURCE_DESC, SampleDesc, 36);
WP_GFX_ASSERT_OFFSET(struct D3D12_RESOURCE_DESC, Layout, 44);
WP_GFX_ASSERT_OFFSET(struct D3D12_RESOURCE_DESC, Flags, 48);

WP_GFX_ASSERT_SIZE(struct D3D12_HEAP_PROPERTIES, 20);
WP_GFX_ASSERT_OFFSET(struct D3D12_HEAP_PROPERTIES, Type, 0);
WP_GFX_ASSERT_OFFSET(struct D3D12_HEAP_PROPERTIES, CPUPageProperty, 4);
WP_GFX_ASSERT_OFFSET(struct D3D12_HEAP_PROPERTIES, MemoryPoolPreference, 8);
WP_GFX_ASSERT_SIZE(struct D3D12_DESCRIPTOR_HEAP_DESC, 16);
WP_GFX_ASSERT_SIZE(struct D3D12_RANGE, 16);
WP_GFX_ASSERT_SIZE(struct D3D12_COMMAND_QUEUE_DESC, 16);
WP_GFX_ASSERT_OFFSET(struct D3D12_COMMAND_QUEUE_DESC, NodeMask, 12);
WP_GFX_ASSERT_SIZE(struct D3D12_CPU_DESCRIPTOR_HANDLE, 8);
WP_GFX_ASSERT_SIZE(struct D3D12_GPU_DESCRIPTOR_HANDLE, 8);
WP_GFX_ASSERT_SIZE(struct D3D12_RESOURCE_ALLOCATION_INFO, 16);

WP_GFX_ASSERT_SIZE(struct D3D12_ROOT_DESCRIPTOR, 8);
WP_GFX_ASSERT_OFFSET(struct D3D12_ROOT_DESCRIPTOR, ShaderRegister, 0);
WP_GFX_ASSERT_SIZE(struct D3D12_ROOT_CONSTANTS, 12);
WP_GFX_ASSERT_SIZE(struct D3D12_ROOT_DESCRIPTOR_TABLE, 16);
WP_GFX_ASSERT_OFFSET(struct D3D12_ROOT_DESCRIPTOR_TABLE, pDescriptorRanges, 8);
WP_GFX_ASSERT_SIZE(struct D3D12_DESCRIPTOR_RANGE, 20);
WP_GFX_ASSERT_OFFSET(struct D3D12_DESCRIPTOR_RANGE, OffsetInDescriptorsFromTableStart, 16);
WP_GFX_ASSERT_SIZE(struct D3D12_ROOT_PARAMETER, 32);
WP_GFX_ASSERT_OFFSET(struct D3D12_ROOT_PARAMETER, DescriptorTable, 8);
WP_GFX_ASSERT_OFFSET(struct D3D12_ROOT_PARAMETER, ShaderVisibility, 24);
WP_GFX_ASSERT_SIZE(struct D3D12_ROOT_SIGNATURE_DESC, 40);
WP_GFX_ASSERT_OFFSET(struct D3D12_ROOT_SIGNATURE_DESC, pParameters, 8);
WP_GFX_ASSERT_OFFSET(struct D3D12_ROOT_SIGNATURE_DESC, Flags, 32);

WP_GFX_ASSERT_SIZE(struct D3D12_SHADER_BYTECODE, 16);
WP_GFX_ASSERT_SIZE(struct D3D12_CACHED_PIPELINE_STATE, 16);
WP_GFX_ASSERT_SIZE(struct D3D12_COMPUTE_PIPELINE_STATE_DESC, 56);
WP_GFX_ASSERT_OFFSET(struct D3D12_COMPUTE_PIPELINE_STATE_DESC, CS, 8);
WP_GFX_ASSERT_OFFSET(struct D3D12_COMPUTE_PIPELINE_STATE_DESC, CachedPSO, 32);

WP_GFX_ASSERT_SIZE(struct D3D12_RENDER_TARGET_VIEW_DESC, 20);
WP_GFX_ASSERT_OFFSET(struct D3D12_RENDER_TARGET_VIEW_DESC, ViewDimension, 4);
WP_GFX_ASSERT_SIZE(struct D3D12_DEPTH_STENCIL_VIEW_DESC, 24);
WP_GFX_ASSERT_OFFSET(struct D3D12_DEPTH_STENCIL_VIEW_DESC, ViewDimension, 4);

WP_GFX_ASSERT_SIZE(struct D3D12_SRV_DESC, 36);
WP_GFX_ASSERT_OFFSET(struct D3D12_CONSTANT_BUFFER_VIEW_DESC, BufferLocation, 0);
WP_GFX_ASSERT_OFFSET(struct D3D12_CONSTANT_BUFFER_VIEW_DESC, SizeInBytes, 8);
WP_GFX_ASSERT_SIZE(struct D3D12_CONSTANT_BUFFER_VIEW_DESC, 16);
WP_GFX_ASSERT_OFFSET(struct D3D12_SRV_DESC, BorderColor, 20);
WP_GFX_ASSERT_SIZE(struct D3D12_UAV_DESC, 64);
WP_GFX_ASSERT_OFFSET(struct D3D12_UAV_DESC, CounterOffset, 24);
WP_GFX_ASSERT_OFFSET(struct D3D12_UAV_DESC, StructureByteStride, 48);

// The shared cbuffer. 68 bytes of members, padded to the 256-byte allocation.
// The field offsets are the ones BOTH shaders read by, and they are the plain
// C++ ones - DXC's 16-byte-aligned float[5] padding changes only the tail,
// which no shader reads.
WP_GFX_ASSERT_SIZE(struct WpGfxParams, 256);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, frameIndex, 0);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, width, 4);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, height, 8);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, flags, 12);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, aoRadius, 16);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, aoIntensity, 20);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, aoFalloff, 24);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, aoThickness, 28);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, sssStrength, 32);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, sssRadiusScale, 36);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, sssProfile, 40);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, exposure, 44);
WP_GFX_ASSERT_OFFSET(struct WpGfxParams, unused, 48);

// ---------------------------------------------------------------------------
// THE IIDs. Read from DEFINE_GUID in the SDK's d3d12.h / d3dcommon.h.
// ---------------------------------------------------------------------------
const WpGuid WP_IID_ID3D12Device =
    { 0x189819f1u, 0x1db6u, 0x4b57u, { 0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7 } };
const WpGuid WP_IID_ID3D12RootSignature =
    { 0xc54a6b66u, 0x72dfu, 0x4ee8u, { 0x8b, 0xe5, 0xa9, 0x46, 0xa1, 0x42, 0x92, 0x14 } };
const WpGuid WP_IID_ID3D12PipelineState =
    { 0x765a30f3u, 0xf624u, 0x4c6fu, { 0xa8, 0x28, 0xac, 0xe9, 0x48, 0x62, 0x24, 0x45 } };
const WpGuid WP_IID_ID3D10Blob =
    { 0x8ba5fb08u, 0x5195u, 0x40e2u, { 0xac, 0x58, 0x0d, 0x98, 0x9c, 0x3a, 0x01, 0x02 } };

// Word compare over a GUID. memcmp is not used: this image is freestanding and
// the project's helpers are the ones available, and a GUID is 16 bytes so the
// loop is trivial. Byte order matters (the Data4 array is in memory order) and
// this preserves it, which a u32-at-a-time compare with the wrong field type
// would not.
static BOOL guid_eq(const WpGuid* a, const WpGuid* b) {
    const u8* x = (const u8*)a;
    const u8* y = (const u8*)b;
    for (u32 i = 0; i < 16u; ++i) {
        if (x[i] != y[i]) return WP_FALSE;
    }
    return WP_TRUE;
}

// ---------------------------------------------------------------------------
// Module state. One device per session in practice; the census is written
// single-device because the engine creates one, and a second device arriving
// would be logged rather than silently merged into the first one's counts.
// ---------------------------------------------------------------------------
static void* g_device;                    // ID3D12Device*, NULL until captured
static volatile u32 g_device_count;       // CreateDevice calls we accepted

// The original entry points, stored before the IAT slot is written. Every hook
// calls through these; none of them may be NULL once the hook is live, and each
// hook checks anyway because the pre-install window is real.
typedef HRESULT (__stdcall* WP_CREATE_DEVICE_FN)(void* adapter, u32 min_feature_level,
                                                const WpGuid* riid, void** pp_device);
static WP_CREATE_DEVICE_FN g_real_create_device;

// Forward declarations, so the hook order below reads top-down rather than in
// definition order. Each is defined once, further down.
static void gfx_patch_device(void* dev);
// dev_slot reads a raw vtable slot, and it is defined in the dispatch half of
// this file while the census half already needed it to obtain a stride. Forward
// declared here rather than duplicating the two lines, because a second reader of
// a vtable is exactly the kind of near-copy that drifts from the first one.
static void* dev_slot(void* dev, u32 index);

// Command lists seen, and how many have had their vtable patched. Kept apart
// because they answer different questions: the first is "is the census being
// fed at all", the second is "did every list get hooked".
//
// DECLARED HERE, NOT AT ITS FIRST USE SITE. g_lists_patched is incremented by
// the command-list patcher (which installs SetDescriptorHeaps and
// OMSetRenderTargets), and that patcher is defined ABOVE the
// ExecuteCommandLists machinery further down this file. Declaring the counter
// beside g_lists_seen keeps both counters in one place and puts the definition
// ahead of every reader, which is the only order C++ accepts.
static volatile u32 g_lists_seen;
static volatile u32 g_lists_patched;

static volatile u32 g_installed;

// ---------------------------------------------------------------------------
// THE DXGI_FORMAT NAME TABLE.
//
// GENERATED from shared/dxgiformat.h's DXGI_FORMAT enum (123 named members,
// FORCE_UINT excluded), not typed. A name table typed by hand is a name table
// with the wrong name on one row, and the wrong name is worse than no name: a
// reader would trust it. The numeric format is what the census logs as the
// authoritative field; this is the convenience beside it.
// ---------------------------------------------------------------------------
struct WpGfxFormatName { u32 value; const char* name; };

static const WpGfxFormatName k_formats[] = {
    {   0, "UNKNOWN" },  {   1, "R32G32B32A32_TYPELESS" },
    {   2, "R32G32B32A32_FLOAT" },  {   3, "R32G32B32A32_UINT" },
    {   4, "R32G32B32A32_SINT" },  {   5, "R32G32B32_TYPELESS" },
    {   6, "R32G32B32_FLOAT" },  {   7, "R32G32B32_UINT" },
    {   8, "R32G32B32_SINT" },  {   9, "R16G16B16A16_TYPELESS" },
    {  10, "R16G16B16A16_FLOAT" },  {  11, "R16G16B16A16_UNORM" },
    {  12, "R16G16B16A16_UINT" },  {  13, "R16G16B16A16_SNORM" },
    {  14, "R16G16B16A16_SINT" },  {  15, "R32G32_TYPELESS" },
    {  16, "R32G32_FLOAT" },  {  17, "R32G32_UINT" },
    {  18, "R32G32_SINT" },  {  19, "R32G8X24_TYPELESS" },
    {  20, "D32_FLOAT_S8X24_UINT" },  {  21, "R32_FLOAT_X8X24_TYPELESS" },
    {  22, "X32_TYPELESS_G8X24_UINT" },  {  23, "R10G10B10A2_TYPELESS" },
    {  24, "R10G10B10A2_UNORM" },  {  25, "R10G10B10A2_UINT" },
    {  26, "R11G11B10_FLOAT" },  {  27, "R8G8B8A8_TYPELESS" },
    {  28, "R8G8B8A8_UNORM" },  {  29, "R8G8B8A8_UNORM_SRGB" },
    {  30, "R8G8B8A8_UINT" },  {  31, "R8G8B8A8_SNORM" },
    {  32, "R8G8B8A8_SINT" },  {  33, "R16G16_TYPELESS" },
    {  34, "R16G16_FLOAT" },  {  35, "R16G16_UNORM" },
    {  36, "R16G16_UINT" },  {  37, "R16G16_SNORM" },
    {  38, "R16G16_SINT" },  {  39, "R32_TYPELESS" },
    {  40, "D32_FLOAT" },  {  41, "R32_FLOAT" },
    {  42, "R32_UINT" },  {  43, "R32_SINT" },
    {  44, "R24G8_TYPELESS" },  {  45, "D24_UNORM_S8_UINT" },
    {  46, "R24_UNORM_X8_TYPELESS" },  {  47, "X24_TYPELESS_G8_UINT" },
    {  48, "R8G8_TYPELESS" },  {  49, "R8G8_UNORM" },
    {  50, "R8G8_UINT" },  {  51, "R8G8_SNORM" },
    {  52, "R8G8_SINT" },  {  53, "R16_TYPELESS" },
    {  54, "R16_FLOAT" },  {  55, "D16_UNORM" },
    {  56, "R16_UNORM" },  {  57, "R16_UINT" },
    {  58, "R16_SNORM" },  {  59, "R16_SINT" },
    {  60, "R8_TYPELESS" },  {  61, "R8_UNORM" },
    {  62, "R8_UINT" },  {  63, "R8_SNORM" },
    {  64, "R8_SINT" },  {  65, "A8_UNORM" },
    {  66, "R1_UNORM" },  {  67, "R9G9B9E5_SHAREDEXP" },
    {  68, "R8G8_B8G8_UNORM" },  {  69, "G8R8_G8B8_UNORM" },
    {  70, "BC1_TYPELESS" },  {  71, "BC1_UNORM" },
    {  72, "BC1_UNORM_SRGB" },  {  73, "BC2_TYPELESS" },
    {  74, "BC2_UNORM" },  {  75, "BC2_UNORM_SRGB" },
    {  76, "BC3_TYPELESS" },  {  77, "BC3_UNORM" },
    {  78, "BC3_UNORM_SRGB" },  {  79, "BC4_TYPELESS" },
    {  80, "BC4_UNORM" },  {  81, "BC4_SNORM" },
    {  82, "BC5_TYPELESS" },  {  83, "BC5_UNORM" },
    {  84, "BC5_SNORM" },  {  85, "B5G6R5_UNORM" },
    {  86, "B5G5R5A1_UNORM" },  {  87, "B8G8R8A8_UNORM" },
    {  88, "B8G8R8X8_UNORM" },  {  89, "R10G10B10_XR_BIAS_A2_UNORM" },
    {  90, "B8G8R8A8_TYPELESS" },  {  91, "B8G8R8A8_UNORM_SRGB" },
    {  92, "B8G8R8X8_TYPELESS" },  {  93, "B8G8R8X8_UNORM_SRGB" },
    {  94, "BC6H_TYPELESS" },  {  95, "BC6H_UF16" },
    {  96, "BC6H_SF16" },  {  97, "BC7_TYPELESS" },
    {  98, "BC7_UNORM" },  {  99, "BC7_UNORM_SRGB" },
    { 100, "AYUV" },  { 101, "Y410" },
    { 102, "Y416" },  { 103, "NV12" },
    { 104, "P010" },  { 105, "P016" },
    { 106, "420_OPAQUE" },  { 107, "YUY2" },
    { 108, "Y210" },  { 109, "Y216" },
    { 110, "NV11" },  { 111, "AI44" },
    { 112, "IA44" },  { 113, "P8" },
    { 114, "A8P8" },  { 115, "B4G4R4A4_UNORM" },
    { 130, "P208" },  { 131, "V208" },
    { 132, "V408" },  { 189, "SAMPLER_FEEDBACK_MIN_MIP_OPAQUE" },
    { 190, "SAMPLER_FEEDBACK_MIP_REGION_USED_OPAQUE" },  { 191, "A4B4G4R4_UNORM" },

};

const char* wp_gfx_format_name(u32 format) {
    for (u32 i = 0; i < sizeof(k_formats) / sizeof(k_formats[0]); ++i) {
        if (k_formats[i].value == format) return k_formats[i].name;
    }
    return "UNKNOWN";
}

// The resource-flag names, in bit order. A table rather than a chain of ifs
// because the point is to be EXTENSIBLE: a flag this table has never heard of
// still appears as hex in the census line, so an unrecognised bit is a finding
// and not a silently dropped one.
static const struct { u32 bit; const char* name; } k_flags[] = {
    { 0x001, "RT" },
    { 0x002, "DS" },
    { 0x004, "UAV" },
    { 0x008, "DENY_SRV" },
    { 0x010, "CROSS_ADAPTER" },
    { 0x020, "SIMULTANEOUS" },
    { 0x040, "VID_DEC_REF" },
    { 0x080, "VID_ENC_REF" },
    { 0x100, "RT_AS" }
};

// Bounded by construction: the buffer is sized from the longest possible
// rendering (every name, every separator, the hex tail and a terminator), and
// every write into it checks the bound.
const char* wp_gfx_flags_name(u32 flags) {
    // 10 names, each <= 14 chars, plus 9 commas = 149, plus "0x" + 8 hex = 159,
    // plus a terminator. Rounded up so the arithmetic is not what fails.
    static char buf[192];
    usize at = 0;
    u32 known = 0;
    for (u32 i = 0; i < sizeof(k_flags) / sizeof(k_flags[0]); ++i) {
        if (!(flags & k_flags[i].bit)) continue;
        if (at) { if (at + 1 < sizeof(buf)) buf[at++] = ','; }
        for (const char* s = k_flags[i].name; *s; ++s) {
            if (at + 1 >= sizeof(buf)) break;
            buf[at++] = *s;
        }
        known |= k_flags[i].bit;
    }
    // Bits this table does not name, in hex. A flag dropped here would be a
    // finding lost, which is the whole failure class this census is trying to
    // avoid repeating.
    u32 rest = flags & ~known;
    if (rest || at == 0) {
        char tail[16];
        wp_format(tail, sizeof(tail), "0x%x", (u32)rest);
        if (at) { if (at + 1 < sizeof(buf)) buf[at++] = ','; }
        for (const char* s = tail; *s; ++s) {
            if (at + 1 >= sizeof(buf)) break;
            buf[at++] = *s;
        }
    }
    buf[at] = 0;
    return buf;
}

// ---------------------------------------------------------------------------
// THE SLOT-SAFETY GUARD.
//
// See d3d12.h for why this is module-relative rather than "inside the game exe":
// an ID3D12 vtable belongs to d3d12.dll / the driver, never to WWE2K23_x64.exe,
// and a single-module guard would refuse every legitimate slot and make the
// census permanently unable to run. What the guard rejects is the thing that
// actually crashes the game: a slot that does not hold a plausible method
// pointer because the index we used is wrong.
// ---------------------------------------------------------------------------

static u16 gfx_rd16(const u8* p) { return (u16)((u16)p[0] | ((u16)p[1] << 8)); }

static u32 gfx_rd32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

// The .text section's [base+va, base+va+size) for one loaded module.
//
// Walks the section table by hand, like pe.cpp does for the import table: the
// plugin has no CRT and no image helper, and the section header layout is fixed
// by the PE format rather than by anything a person has to get right twice.
// Returns WP_FALSE for anything that is not a PE32+ image with a .text section,
// and the caller treats that as "no range", which makes the guard refuse rather
// than pass.
static BOOL gfx_text_range(HMODULE mod, struct WpGfxRange* out) {
    if (!mod || !out) return WP_FALSE;
    out->lo = 0; out->hi = 0;
    const u8* base = (const u8*)mod;
    if (gfx_rd16(base) != 0x5A4D) return WP_FALSE;               // 'MZ'
    u32 nt = gfx_rd32(base + 0x3C);
    if (gfx_rd32(base + nt) != 0x00004550u) return WP_FALSE;     // 'PE\0\0'
    u16 opt_size = gfx_rd16(base + nt + 20);
    u16 n_sections = gfx_rd16(base + nt + 6);
    u8* opt = (u8*)(base + nt + 24);
    if (gfx_rd16(opt) != 0x020B) return WP_FALSE;                // PE32+ only
    if (n_sections == 0 || n_sections > 96u) return WP_FALSE;
    u8* sect = opt + opt_size;
    for (u16 i = 0; i < n_sections; ++i, sect += 40) {
        if (sect[0] != '.' || sect[1] != 't' || sect[2] != 'e' ||
            sect[3] != 'x' || sect[4] != 't' || sect[5] != 0) continue;
        u32 va = gfx_rd32(sect + 12);
        u32 vsize = gfx_rd32(sect + 8);
        // A section with no virtual size but raw data is legal; fall back to the
        // raw size rather than reporting an empty range, which would make every
        // slot look like it lived outside the module.
        if (vsize == 0) vsize = gfx_rd32(sect + 16);
        if (vsize == 0) return WP_FALSE;
        out->lo = (usize)(base + va);
        out->hi = (usize)(base + va + vsize);
        return WP_TRUE;
    }
    return WP_FALSE;
}

// The two ranges the live guard consults. Host exe first, d3d12.dll second - the
// order is the order the log prints them in, and host-first is the one that
// matters for anything the game itself patched into a vtable.
static struct WpGfxRange g_ranges[2];
static volatile u32 g_ranges_n;

static void gfx_capture_ranges(void) {
    u32 n = 0;
    if (gfx_text_range(wp_host_base(), &g_ranges[n])) ++n;
    // d3d12.dll is a LOAD-TIME dependency of the game (it imports it by ordinal
    // 101), so by the time anything of ours runs it is mapped. GetModuleHandleA
    // rather than LoadLibraryA on purpose: this module never causes a DLL to
    // load, because a load from the install path is a loader-lock hazard.
    HMODULE d3d = GetModuleHandleA("d3d12.dll");
    if (d3d && n < 2u) {
        if (gfx_text_range(d3d, &g_ranges[n])) ++n;
    }
    __atomic_store_n(&g_ranges_n, n, __ATOMIC_RELEASE);
}

BOOL wp_gfx_ptr_in_ranges(const void* fn, const struct WpGfxRange* ranges, u32 count) {
    // NULL is refused explicitly rather than by falling out of the loop: a null
    // slot is the single most likely thing a wrong index finds, and it is the
    // cheapest case to name in the log.
    if (!fn || !ranges) return WP_FALSE;
    usize p = (usize)fn;
    for (u32 i = 0; i < count; ++i) {
        if (ranges[i].hi <= ranges[i].lo) continue;   // an unusable range
        // Half-open: the low bound is inside, the high bound is not. So a
        // pointer one byte below `lo`, or exactly at `hi`, is refused - which is
        // what the selftest drives.
        if (p >= ranges[i].lo && p < ranges[i].hi) return WP_TRUE;
    }
    return WP_FALSE;
}

// IS THE POINTER EXECUTABLE CODE?
//
// This replaces a hardcoded two-module list, and that replacement is the fix
// for a defect the 2026-10-01 boot found. The log says:
//
//   gfx: slot guard armed on 2 module .text range(s)
//   gfx: device captured: 0x...dbb7f13b0 (feature level 0xc000)
//   gfx: GUARD REFUSED ID3D12Device::CreateRenderTargetView - slot 20 holds
//        0x7ffb42b284c0, which is not executable code in a loaded module
//
// The device WAS captured, and the three refused slots held pointers about
// 0x1000 apart from each other - one module, which simply was not the two the
// guard had cached. On this system System32\d3d12.dll is a 146 KB forwarding
// shim, so the real vtable code lives in the DLL it forwards to. A list of
// names can never be right here; the driver is free to put an interface's
// methods in any module it likes.
//
// VirtualQuery asks the question directly: is this a committed page with
// execute protection? That is KERNEL32, so the import gate still holds, and it
// needs no module list at all. It refuses null, wild pointers, free heap and
// every data section - which is what caught the original case.
//
// WHAT IT IS NOT, and this matters: a pointer in the wrong slot is still
// executable code, so this cannot by itself distinguish slot N from slot M.
// It is a NECESSARY condition, not a sufficient one - and the whole point of
// widening it was that the old, stronger-looking test was plain wrong.
static BOOL wp_exec_protect(DWORD protect) {
    // Mask off PAGE_GUARD / PAGE_NOCACHE / PAGE_WRITECOMBINE, which are flag
    // bits not base types, then test the four execute base types explicitly
    // rather than with a range, because PAGE_EXECUTE_READ (0x20) is not
    // PAGE_EXECUTE (0x10) + anything in between.
    DWORD b = protect & 0xFFu;
    return b == 0x10u || b == 0x20u || b == 0x40u || b == 0x80u;
}

BOOL wp_gfx_ptr_exec_probe(const void* fn, WpGfxMemoryBasicInformation* out,
                           const char** why) {
    // Asserted, not assumed: the PartitionId word is the whole reason this
    // struct is declared locally, and a size that drifts means Protect/Type
    // would be read from the wrong offsets.
    static_assert(sizeof(WpGfxMemoryBasicInformation) == 48,
                  "MEMORY_BASIC_INFORMATION layout changed - the guard would "
                  "read State/Protect/Type from the wrong offsets");
    // AND THE FIELD OFFSETS, because a size-only assert cannot see the failure
    // that actually matters here. Trailing padding absorbs a reorder and a
    // type-width slip equally well, so a struct with Protect and Type swapped
    // is still 48 bytes, still passes the assert above, and then this function
    // reads a protection flag out of the Type field and an object type out of
    // the Protect field. Nothing crashes. The guard simply refuses every
    // pointer it is given, and the only symptom is a log line repeated once
    // per view creation for a whole session - which is precisely the
    // 614,607-line failure these asserts exist to make impossible to ship
    // silently. The values are x64 MEMORY_BASIC_INFORMATION, which is the ABI
    // the VirtualQuery declaration in wpatch.h is written against.
    WP_GFX_ASSERT_OFFSET(WpGfxMemoryBasicInformation, BaseAddress, 0);
    WP_GFX_ASSERT_OFFSET(WpGfxMemoryBasicInformation, AllocationBase, 8);
    WP_GFX_ASSERT_OFFSET(WpGfxMemoryBasicInformation, AllocationProtect, 16);
    WP_GFX_ASSERT_OFFSET(WpGfxMemoryBasicInformation, PartitionId, 20);
    WP_GFX_ASSERT_OFFSET(WpGfxMemoryBasicInformation, RegionSize, 24);
    WP_GFX_ASSERT_OFFSET(WpGfxMemoryBasicInformation, State, 32);
    WP_GFX_ASSERT_OFFSET(WpGfxMemoryBasicInformation, Protect, 36);
    WP_GFX_ASSERT_OFFSET(WpGfxMemoryBasicInformation, Type, 40);
    // Zero-initialised so a future edit which drops the call below fails
    // CLOSED rather than reading whatever was on the stack.
    WpGfxMemoryBasicInformation mbi = {0};
    if (why) *why = "ok";
    if (!fn) { if (why) *why = "null"; return WP_FALSE; }
    if (VirtualQuery(fn, &mbi, sizeof(mbi)) != sizeof(mbi)) {
        if (why) *why = "VirtualQuery returned nothing";
        if (out) *out = mbi;
        return WP_FALSE;
    }
    if (out) *out = mbi;
    if (mbi.State != WP_GFX_MEM_COMMIT) { if (why) *why = "not committed"; return WP_FALSE; }
    // MEM_IMAGE ONLY. MEM_PRIVATE executable memory is JIT territory and no
    // D3D12 vtable lives there; accepting it would let a wrong-index pointer
    // into JIT code pass. Refusing costs a logged, diagnosable no-op, which is
    // the right way round to be wrong.
    if (mbi.Type != WP_GFX_MEM_IMAGE) {
        if (why) *why = (mbi.Type == WP_GFX_MEM_PRIVATE) ? "MEM_PRIVATE (not an image)"
                                                         : "not MEM_IMAGE";
        return WP_FALSE;
    }
    if (!wp_exec_protect(mbi.Protect)) { if (why) *why = "page is not execute-protected"; return WP_FALSE; }
    // VirtualQuery answers about the region CONTAINING fn, so containment is a
    // formality - stated rather than assumed, since half-open is one character
    // from being an off-by-one.
    usize p = (usize)fn;
    usize lo = (usize)mbi.BaseAddress;
    if (!(p >= lo && p - lo < mbi.RegionSize)) { if (why) *why = "outside its own region"; return WP_FALSE; }
    return WP_TRUE;
}

BOOL wp_gfx_ptr_is_exec(const void* fn) {
    return wp_gfx_ptr_exec_probe(fn, WP_NULL, WP_NULL);
}

// WHICH MODULE OWNS THIS POINTER?
//
// The exec probe above answers "is this committed, MEM_IMAGE, executable code".
// That is necessary but it does not say WHICH image, and the module name is the
// field that discriminates the hypotheses a reader actually has. The 2026-10-01
// census refusal is the case in point: the same predicate ACCEPTED
// ID3D12Device slots 20/21/8 and ID3D12CommandQueue slot 10 in that same
// session, and a standalone probe against this machine's HARDWARE D3D12 adapter
// found every slot of a real ID3D12Resource vtable to be committed,
// MEM_IMAGE and execute-protected. So the guard demonstrably admits live D3D12
// vtables, and a refusal on one object is specific to that object. "MEM_PRIVATE
// and executable" would mean a proxy/thunk vtable, which the comment above
// asserts cannot exist; "MEM_IMAGE in <some module>" means a real resource the
// module list had not heard of. Only the name separates those.
//
// WHY GetProcAddress AND NOT A DIRECT CALL. RtlPcToFileHeader lives in ntdll,
// The return type is i32, and it must be. NTSTATUS is a 32-bit LONG: on x64 a
// function returning 32 bits leaves the UPPER half of RAX undefined. Declaring
// this as a 64-bit pointer type and testing the result against 0 therefore reads
// undefined bits, and a SUCCESS (status 0) becomes indistinguishable from a
// failure. The standalone harness demonstrated exactly that: a kernel32
// address resolved its module correctly through a direct call, and through
// this declaration the same address printed "(no module)" - a successful
// lookup, thrown away. It is the same defect as the HRESULT/void
// CreateRenderTargetView typedef further down, written the other way round: a
// return type that disagrees with the callee.
// Removed: a stale first attempt that contradicted the comment directly above
// it. RtlPcToFileHeader returns PVOID; the declaration further down is the one
// that matches it, and two typedefs of the same name cannot both compile.
// the build on any other module, and the reason it exists is that a plugin
// which fails to load is a plugin that does nothing. d3d12_selftest.cpp already
// resolves an ntdll export the same way, so this is the established shape here
// rather than a new one. ntdll is mapped in every process including this one,
// and GetModuleHandleA on a name that is already resident cannot cause a load.
//
// The result is cached after the first resolution. Not for speed - this runs
// only on a refused slot, which is rare - but so that a diagnostic path cannot
// itself become a difference between two lines about the same failure.
typedef void* (__stdcall* WP_RTL_PCTOFILEHEADER_FN)(const void* pc, void** base);
static WP_RTL_PCTOFILEHEADER_FN g_pcto_file_header;
static volatile u32 g_pcto_tried;

// Writes the containing module's BASE NAME (the "d3d12core.dll" in
// "C:\\Windows\\System32\\d3d12core.dll") into `out`, or the literal
// "(no module)" when the address belongs to no image at all. Always
// NUL-terminates and never writes past `cap`.
//
// Bounded by construction: a local MAX_PATH-sized buffer, one GetModuleFileNameA
// whose return value is checked against the size it was given, and a copy loop
// that checks the bound on every byte. No allocation - this runs on the render
// thread inside a hook's SEH barrier.
#define WP_GFX_MODNAME_MAX 64u
static const char* gfx_module_basename(const void* addr, char* out, u32 cap) {
    static const char k_none[] = "(no module)";
    if (!out || cap == 0) return k_none;
    out[0] = 0;
    if (!addr) {
        wp_strcpy_z(out, cap, k_none);
        return out;
    }
    if (__atomic_load_n(&g_pcto_tried, __ATOMIC_ACQUIRE) == 0) {
        HMODULE ntdll = GetModuleHandleA("ntdll.dll");
        void* fn = ntdll ? GetProcAddress(ntdll, "RtlPcToFileHeader") : WP_NULL;
        // Release, so the pointer is visible to every later reader rather than
        // to whichever thread happened to resolve it. A reader that saw the
        // tried flag but not the pointer would skip the name and print a
        // plausible-looking line that is missing a field.
        __atomic_store_n((usize*)&g_pcto_file_header, (usize)fn, __ATOMIC_RELEASE);
        __atomic_store_n(&g_pcto_tried, 1u, __ATOMIC_RELEASE);
    }
    WP_RTL_PCTOFILEHEADER_FN fn =
        (WP_RTL_PCTOFILEHEADER_FN)__atomic_load_n((usize*)&g_pcto_file_header,
                                                  __ATOMIC_ACQUIRE);
    if (!fn) {
        // Said plainly rather than silently omitted: a reader must be able to
        // tell "the name is absent" from "this build never looked".
        wp_strcpy_z(out, cap, "(ntdll export unresolved)");
        return out;
    }
    void* mod = WP_NULL;
    // RtlPcToFileHeader returns NTSTATUS; STATUS_SUCCESS is 0. A non-zero status
    // means the address is not inside a mapped image, which is a real answer
    // for MEM_PRIVATE memory, not an error to paper over.
    if (fn(addr, &mod) != 0 || !mod) {
        wp_strcpy_z(out, cap, k_none);
        return out;
    }
    char path[260];
    path[0] = 0;
    DWORD got = GetModuleFileNameA((HMODULE)mod, path, (DWORD)sizeof path);
    if (!got || got >= sizeof path) {
        // Truncation is reported, not shown as a partial path that looks whole.
        wp_strcpy_z(out, cap, "(module name unavailable)");
        return out;
    }
    path[got] = 0;
    // Base name: everything after the last separator. A full path in a log line
    // is noise on a machine with one, and the directory is not what identifies
    // the image.
    const char* leaf = path;
    for (u32 i = 0; i < got; ++i) {
        if (path[i] == '\\' || path[i] == '/') leaf = path + i + 1;
    }
    if (!*leaf) {
        wp_strcpy_z(out, cap, "(module name unavailable)");
        return out;
    }
    // Truncate to the cap rather than failing: a truncated name still
    // identifies the module, a refusal would not.
    u32 at = 0;
    while (leaf[at] && at + 1u < cap) { out[at] = leaf[at]; ++at; }
    out[at] = 0;
    return out;
}

BOOL wp_gfx_slot_ptr_ok(const void* fn) {
    if (__atomic_load_n(&g_ranges_n, __ATOMIC_ACQUIRE) == 0) gfx_capture_ranges();
    // Either test is sufficient to refuse; both are asked so the range list
    // keeps a purpose (the installer logs it, the selftest drives
    // wp_gfx_ptr_in_ranges) while the decision rests on the one that works
    // regardless of which module the driver chose.
    if (wp_gfx_ptr_is_exec(fn)) return WP_TRUE;
    u32 n = __atomic_load_n(&g_ranges_n, __ATOMIC_ACQUIRE);
    if (n == 0) return WP_FALSE;
    return wp_gfx_ptr_in_ranges(fn, g_ranges, n);
}

u32 wp_gfx_ranges(const struct WpGfxRange** out) {
    if (__atomic_load_n(&g_ranges_n, __ATOMIC_ACQUIRE) == 0) gfx_capture_ranges();
    if (out) *out = g_ranges;
    return __atomic_load_n(&g_ranges_n, __ATOMIC_ACQUIRE);
}

// ---------------------------------------------------------------------------
// THE CENSUS LINE.
//
// One shape, produced by one function, so a reader and the selftest are looking
// at the same bytes. The NUMERIC format is authoritative and the name beside it
// is a convenience; a reader parsing this line should key on fmt=, never on the
// name.
// ---------------------------------------------------------------------------
u32 wp_gfx_census_line(const struct WpGfxCensusEntry* e, char* out, u32 out_n) {
    if (!out || out_n == 0) return 0;
    out[0] = 0;
    if (!e) {
        wp_format(out, out_n, "%sentry=(null)", WP_GFX_LOG_TAG);
        return wp_strlen(out);
    }
    wp_format(out, out_n,
        "%s%s res=%p slot=%u nrts=%u w=%llu h=%u fmt=%u(%s) viewfmt=%u "
        "samples=%u flags=%x(%s) dim=%u array=%u mips=%u",
        WP_GFX_LOG_TAG,
        e->kind == WP_GFX_VIEW_DSV ? "dsv" : "rtv",
        e->resource,
        (u32)e->slot, (u32)e->nrtv,
        (u64)e->width, (u32)e->height,
        (u32)e->format, wp_gfx_format_name(e->format),
        (u32)e->view_format,
        (u32)e->samples, (u32)e->flags, wp_gfx_flags_name(e->flags),
        (u32)e->dimension, (u32)e->array_size, (u32)e->mip_levels);
    return wp_strlen(out);
}

// ---------------------------------------------------------------------------
// NO VIEW MAP. There used to be one here. It was deleted, deliberately, and this
// comment is here so nobody re-adds it without reading why.
//
// WHAT IT WAS. A 2048-entry round-robin table of
// (view -> resource, view_format, kind), written by gfx_view_publish() from the
// CreateRenderTargetView and CreateDepthStencilView hook bodies on every view
// the engine created. Publication was a RELEASE-store of the view pointer after
// the fields beside it; gfx_view_lookup() read it back with an ACQUIRE load.
//
// WHY IT EXISTED. The census needs the ID3D12Resource behind each view, and
// ID3D12RenderTarget::GetResource does not exist in this SDK: zero occurrences
// across all 4,494 .h/.idl files under Include/10.0.26100.0, so there is no
// Vtbl struct for the generator to parse and no WP_IDX_ a generator could
// honestly emit. Inventing the number would defeat the entire point of the
// generated indices. The map was the substitute: build the association at view
// CREATION, where the engine hands over the resource outright, then resolve a
// descriptor handle back to it at bind time.
//
// WHY IT IS GONE. Its only reader was the bind-time census inside the
// OMSetRenderTargets hook. That hook was suspended on 2026-10-01 - slot 46 of
// ID3D12GraphicsCommandListVtbl is the 5-argument descriptor-handle overload,
// the 4-argument pointer overload had been bound to it, a stack-garbage depth
// descriptor was forwarded, and the user's device was removed. With the reader
// gone the table was a 2048-entry ring written on every RTV/DSV creation and
// read by nothing: pure cost on the render thread, and a place for the next
// reader to start looking for an association that is already in hand.
//
// THE CENSUS NEEDS NO REVERSE LOOKUP. It runs at view-CREATION time, where
// gfx_census_record_creation() is handed the ID3D12Resource as an argument.
// There is nothing to resolve. If a bind-time census is ever restored, do NOT
// restore this as a ring buffer: a view we never saw created resolves to
// nothing, and a ring turns "we missed it" into "we resolved it to whichever
// view last took that slot" - a wrong resource in a census log is a wrong
// format attributed to a shader, and an admitted gap is far cheaper than a
// plausible wrong answer.
// ---------------------------------------------------------------------------
// THE CENSUS TABLE.
//
// One entry per distinct resource, deduplicated by pointer. The dedup is what
// keeps the log readable: the engine binds the same G-buffer targets thousands
// of times a session and a line per binding would bury every other line in the
// file. The cap is announced rather than silently applied - see census_note.
// ---------------------------------------------------------------------------
static struct WpGfxCensusEntry g_census[WP_GFX_CENSUS_MAX];
static volatile u32 g_census_n;
// ---------------------------------------------------------------------------
// CREATION-TIME DESCRIPTOR MAP - the census without a foreign call.
//
// The census asks each ID3D12Resource to describe itself through its own GetDesc
// vtable slot, and that slot is refused. Rather than guess at why, this records the
// descriptor the ENGINE already handed to CreateCommittedResource, so the same data
// arrives without this module ever calling into the driver's object.
//
// The descriptor is a by-value PARAMETER of a method we already forward, copied out
// of the engine's own stack. There is no foreign vtable dereference, so the guard
// has nothing to refuse and no ABI is assumed beyond the call we forward anyway.
// Where the map has an entry the census never touches the resource's vtable at all.
//
// Bounded on purpose: a resource pointer can be freed and its address reused, and
// an unbounded map would be both a leak and a source of wrong answers. Capped and
// announced, like every other table in this module.
// ---------------------------------------------------------------------------
// WP_GFX_RESDESC_MAX, WpGfxResDesc, g_resdesc, g_resdesc_n and g_resdesc_full are
// declared in d3d12.h, not here. The selftest runs in-process at init and has to
// be able to snapshot and restore what it wrote, and it cannot reach a file-static.
//
// g_resdesc_full is set once the map is full, and reported in the census summary.
// A map that silently stops accepting entries would make a later resource look
// like one the engine had not just created - which reads as a GetDesc count
// rather than as a lost record, so the cap is stated rather than absorbed.
// The definitions, to match the extern declarations in d3d12.h. The selftest is a
// separate translation unit and has to be able to restore what it wrote.
struct WpGfxResDesc g_resdesc[WP_GFX_RESDESC_SLOTS];
volatile u32 g_resdesc_n;
volatile u32 g_resdesc_full;
// How the census answered, so one boot says WHICH path worked rather than only how
// many resources it found. The two are different findings: a boot where the map
// answered everything means the refused vtable slot was irrelevant, and a boot with
// a non-zero GetDesc figure means resources existed that the engine had not just
// created - so the refusal is still load-bearing for those and still unexplained.
static volatile u32 g_t_from_map;     // answered from the creation-time map
static volatile u32 g_t_from_getdesc; // answered by calling GetDesc
// There is deliberately no third "neither was available" counter. A view creation
// has exactly three outcomes - the map answers, GetDesc answers, or the guard
// refuses and `unresolved` moves - so such a counter could only ever read zero, and
// a number nothing increments is the thing this summary is required not to print.
static volatile u32 g_t_omset;
static volatile u32 g_t_views;
static volatile u32 g_t_resolved;
static volatile u32 g_t_unresolved;
static volatile u32 g_t_desc_fail;
// Install-time slot-guard refusals (a hook that was not written).
static volatile u32 g_t_guard_fail;

// TWO REFUSAL COUNTS, DELIBERATELY NOT ONE.
//
// g_t_guard_fail below counts slots the guard refused while INSTALLING A HOOK:
// the hook was not written, so the capability is absent for the whole session.
// g_t_census_guard_fail counts slots the guard refused while DESCRIBING A
// RESOURCE: the hook is live and working, and one object could not be read
// through it. They are the same predicate applied at two different moments
// with two different consequences, and the 2026-10-01 census summary proved
// that omitting the second lies: it printed "0 slot-guard refusal(s)" directly
// beneath 614,607 lines that each said the guard had refused, because only the
// install-time counter existed and the census path incremented nothing. A
// reader sent by that line to look for guard refusals found a zero.
//
// Both are reported, separately named, in wp_gfx_census_dump.
static volatile u32 g_t_census_guard_fail;
static volatile u32 g_t_capped;

//
// HOW MANY REFUSALS GET A FULL DIAGNOSTIC LINE.
//
// WHY A CAP EXISTS AT ALL. The refusal path in gfx_census_record_creation is
// reached once per view creation the engine performs, and a resource whose
// GetDesc slot fails the guard NEVER REACHES THE CENSUS TABLE - so the dedup
// scan in wp_gfx_census_publish never sees it and can never suppress it. That
// is structural, not incidental: on 2026-10-01 the guard refused slot 10 of
// ID3D12Resource for a whole session, 614,607 view creations all failed the
// same way, and every one of them wrote the identical line. boots/WPatch-
// 20261001-123138.log came to 74 MB and 616,439 lines of which 614,607 were
// one sentence - which buries every other line in the file, including the
// census lines that would otherwise have been evidence.
//
// WHY THE CAP IS 8. The information a refusal line carries is: the resource
// pointer, the slot number, the pointer found in that slot, which exec-probe
// test refused it, and the four VirtualQuery words. None of those vary once
// the generated index disagrees with the runtime vtable - the vtable is
// shared by every object of the class, so the slot pointer is literally the
// same value 614,607 times. Eight is therefore not a tuning knob; it is
// "enough to see whether more than one pointer or more than one `why` is in
// play", which is the only thing a later line could add over the first, and
// it bounds the worst case to a few hundred bytes. A cap of 1 would hide a
// genuine second failure mode; a cap in the hundreds is the 74 MB defect
// again with extra steps.
//
// THE COUNT IS NOT LOST. g_t_desc_fail and g_t_unresolved are incremented on
// EVERY refusal, before this cap is ever consulted, and both are already
// reported by wp_gfx_census_totals and printed by wp_gfx_census_dump. The cap
// governs how many lines are WRITTEN, never how many refusals are COUNTED.
//
// Concurrency: relaxed add_fetch, no lock. This counter is a log throttle,
// not census state - nothing reads it to decide whether a resource is known,
// so two threads racing past the cap costs one extra diagnostic line, the
// cheapest possible outcome, and cannot corrupt a count.
#define WP_GFX_REFUSE_LOG_MAX 8u
static volatile u32 g_t_refuse_logged;

// The refusal diagnostic for the census path, split out of
// gfx_census_record_creation so the reasoning above sits beside one function
// rather than being spread across the call site.
//
// BARRIER DISCIPLINE, unchanged: this runs inside the CreateRenderTargetView /
// CreateDepthStencilView hook bodies, inside their existing WP_BARRIER, exactly
// as the unguarded GetDesc call beside it does. Everything here is bounded and
// non-throwing - VirtualQuery (KERNEL32, which answers "nothing" for a wild
// pointer rather than faulting), a 48-byte stack struct, wp_logf into the
// fixed 1024-byte formatter buffer, and relaxed atomics. No allocation, no new
// lock, no foreign call that could raise.
static void gfx_census_refuse_diagnose(void* resource, u32 index, void* slot) {
    u32 n = __atomic_add_fetch(&g_t_refuse_logged, 1u, __ATOMIC_RELAXED);
    if (n > WP_GFX_REFUSE_LOG_MAX) {
        // Past the cap: write nothing at all. Announcing the suppression on
        // every refusal would be the same 74 MB defect wearing a hat.
        return;
    }
    // The same probe and the same wording as gfx_install_slot, which already
    // carries the full diagnosis because "the guard refused" alone was a dead
    // end: the 2026-10-01 boot produced three such lines all reading "not
    // executable code in a loaded module", which is true of the check and
    // useless to a reader - the pointer WAS executable, the module was simply
    // one the guard had not heard of. State/Type/Protect/AllocationBase turn
    // that into one lookup. Reusing the same literal and the same field order
    // is deliberate: one refusal format in the module, so a reader who has
    // learned one has learned both.
    WpGfxMemoryBasicInformation mbi = {0};
    const char* why = "unknown";
    BOOL probe_ok = wp_gfx_ptr_exec_probe(slot, &mbi, &why);
    // The guard is TWO tests, not one. wp_gfx_slot_ptr_ok accepts on either
    // (the exec probe first, then the two cached .text ranges), and a reader
    // who sees only "refused" cannot tell which test did the refusing - or
    // whether the one that would have accepted it even ran. Reporting the range
    // test's own verdict here is what separates the four cases:
    //
    //   probe ok                  -> the guard was wrong for another reason;
    //                                 the bug is not here
    //   probe bad, in-range yes    -> the probe is broken and the range list is
    //                                 silently carrying the load
    //   probe bad, in-range no     -> the pointer is in neither the host exe
    //                                 nor d3d12.dll; the MODULE NAME below says
    //                                 which DLL it actually is
    //   MEM_PRIVATE                -> falsifies the note beside the probe's
    //                                 MEM_IMAGE rule
    //
    // Collapsing those into one word "refused" is the defect this line exists
    // to fix. The 2026-10-01 boot is the concrete cost: ID3D12Device slots
    // 20/21/8 and ID3D12CommandQueue slot 10 DID install through this same
    // predicate, which proves the predicate admits live D3D12 vtables but
    // proves nothing about WHICH of its two tests did the admitting.
    if (__atomic_load_n(&g_ranges_n, __ATOMIC_ACQUIRE) == 0) gfx_capture_ranges();
    u32 nranges = __atomic_load_n(&g_ranges_n, __ATOMIC_ACQUIRE);
    BOOL in_range = nranges ? wp_gfx_ptr_in_ranges(slot, g_ranges, nranges)
                            : WP_FALSE;
    char modname[WP_GFX_MODNAME_MAX];
    gfx_module_basename(slot, modname, (u32)sizeof modname);
    // `resource` is logged because the call site receives it as a bare void*
    // and nothing else in the log says WHICH object was inspected. Without it
    // a reader cannot tell one refused resource from a thousand - the same
    // undiagnosable-refusal defect, one field over.
    wp_logf("%scensus REFUSED to describe a target - res=%p, ID3D12Resource "
            "slot %u (GetDesc) holds %p, module %s. probe: %s. in-range: %s "
            "(%u cached .text range(s)). VirtualQuery: state=0x%x type=0x%x "
            "protect=0x%x allocbase=%p. GetDesc was NOT called, so this "
            "resource is NOT described by the census.",
            WP_GFX_LOG_TAG, resource, index, slot, modname,
            probe_ok ? "ok" : why, in_range ? "yes" : "no", nranges,
            (u32)mbi.State, (u32)mbi.Type, (u32)mbi.Protect,
            mbi.AllocationBase);
    // Same second line as the installer, and for the same reason: the sentence
    // is true only when the page really IS executable, so it is gated on the
    // same evidence. Printed on a refusal where `why` was "not committed" it
    // would state a conclusion the line above has just disproved.
    if (mbi.Type == WP_GFX_MEM_IMAGE && wp_exec_protect(mbi.Protect)) {
        wp_logf("%s  type is image and the page is execute-protected, so the "
                "slot DOES hold code - this is a bad slot number, not a "
                "missing module.", WP_GFX_LOG_TAG);
    }
    if (n == WP_GFX_REFUSE_LOG_MAX) {
        // Both figures are arguments, not just the one. With a single %u the
        // second specifier reads whatever follows on the stack and the line
        // states a cap nobody chose - the standalone harness caught exactly
        // that, printing "occurrence 8 of 10" against a cap of 8.
        wp_logf("%scensus: further GetDesc-slot refusals are NOT logged - this "
                "was occurrence %u of %u, and every later one says the same "
                "thing. They are still COUNTED: read the 'GetDesc failure(s)' "
                "figure in the census totals line for the true total.",
                WP_GFX_LOG_TAG, n, (u32)WP_GFX_REFUSE_LOG_MAX);
    }
}

// WHO IS ALLOWED TO DRIVE THE CONCURRENCY STRESS.
//
// The stress publishes synthetic entries into the SAME g_census table the live
// census writes to, and WP_GFX_CENSUS_MAX is 256 while the stress contributes
// order 190 of them - so a run inside the game would fill two thirds of the
// table with fake resource pointers before the renderer had created a single
// real view. Every real target after that hits the cap, rc goes negative,
// capped=1 fires, and the genuine targets are silently not described: the exact
// failure this census exists to prevent, produced BY the census.
//
// So it is an explicit opt-in, not a heuristic. The heuristic that looks right
// - "g_device is NULL, therefore nobody is really watching" - is false at the
// point it would be read: the in-game selftest runs inside wp_init BEFORE the
// d3d12 patch installs the D3D12CreateDevice IAT hook, so g_device is still
// NULL in-game too and the two hosts are indistinguishable that way. Nothing
// in-process is reliably different at that point, so the host that is running
// has to say so. testhost.cpp sets it immediately before wp_selftest_run;
// main.cpp deliberately does not, and that absence IS the in-game refusal.
static volatile int g_census_stress_ok;

void wp_gfx_census_allow_stress(int allow) {
    // Release, so the flag is visible to whatever the caller is about to start.
    // A stress thread reading a stale "not allowed" would be a race that
    // silently skipped the test rather than a race that failed.
    __atomic_store_n(&g_census_stress_ok, allow ? 1 : 0, __ATOMIC_RELEASE);
}

int wp_gfx_census_stress_allowed(void) {
    // Acquire, paired with the store above. Unset is 0 by static
    // initialisation, which is the safe direction: a host that forgets to opt
    // in skips the stress rather than corrupting the live census.
    return __atomic_load_n(&g_census_stress_ok, __ATOMIC_ACQUIRE);
}

void wp_gfx_census_totals(struct WpGfxCensusTotals* out) {
    if (!out) return;
    out->omset_calls     = __atomic_load_n(&g_t_omset, __ATOMIC_RELAXED);
    out->views_seen      = __atomic_load_n(&g_t_views, __ATOMIC_RELAXED);
    out->resolved        = __atomic_load_n(&g_t_resolved, __ATOMIC_RELAXED);
    out->unresolved      = __atomic_load_n(&g_t_unresolved, __ATOMIC_RELAXED);
    out->desc_failures   = __atomic_load_n(&g_t_desc_fail, __ATOMIC_RELAXED);
    out->guard_failures  = __atomic_load_n(&g_t_guard_fail, __ATOMIC_RELAXED);
    out->new_resources   = __atomic_load_n(&g_census_n, __ATOMIC_RELAXED);
    out->capped          = __atomic_load_n(&g_t_capped, __ATOMIC_RELAXED);
}
// Test-only, and it exists for one reason: wp_d3d12_selftest_run runs IN-PROCESS
// at init inside the real game (the shipped boot log carries these same check
// names), so whatever a test leaves behind is what the census summary REPORTS.
// A test that poisons the thing it tests is worse than no test - and the census
// summary is the artefact G6d reads, so a fabricated "1 GetDesc failure(s), 1
// unresolved" in every shipped session is a wrong answer shipped silently.
//
// Narrow on purpose: only the counters the creation path moves are restorable
// here, and the caller's snapshot is what it is given back. A blanket "reset
// everything" would be a foot-gun aimed at the live boot.
void wp_gfx_census_restore_counters(const struct WpGfxCensusTotals* s) {
    if (!s) return;
    __atomic_store_n(&g_t_omset,       s->omset_calls,   __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_views,      s->views_seen,    __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_resolved,    s->resolved,      __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_unresolved,  s->unresolved,    __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_desc_fail,   s->desc_failures, __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_census_guard_fail, s->guard_failures, __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_capped,      s->capped,        __ATOMIC_RELAXED);
}

// ---------------------------------------------------------------------------
// THE CENSUS AT CREATION TIME.
//
// WHY THIS EXISTS, and it is a consequence of the OMSetRenderTargets suspension
// rather than a second design chosen alongside it.
//
// The bind-time census is dead for a documented reason: slot 46 of
// ID3D12GraphicsCommandListVtbl is the FIVE-argument descriptor-handle overload,
// and the four-argument hook that used it removed the user's device on
// 2026-10-01. The note at gfx_patch_command_list also says the bind-time design
// needs the descriptor-heap base to resolve a handle to its view - which is true,
// and is why it is not being attempted.
//
// But resolving a HANDLE is only necessary because the bind-time hook receives a
// handle. At view CREATION the engine states the resource outright, as the
// pResource argument of CreateRenderTargetView and CreateDepthStencilView. So
// the same census - every distinct render target the engine makes, with its
// width, height, DXGI_FORMAT, sample count and resource flags - can be taken
// there, and it needs no descriptor heap, no SetDescriptorHeaps bookkeeping, and
// no OMSetRenderTargets at all.
//
// That is strictly less risky as well as simpler: no new vtable slot is written.
// Both view hooks were already live and correct on 2026-10-01 - the line
// "hooked ID3D12Device::CreateRenderTargetView (slot 20)" is in the archived
// boots 0x8d68896e (2026-10-01-w27-guardfix-boot.log), 0x26aca29d
// (2026-10-01-w27-deviceremoved.log) and 0x72efc4e9
// (2026-10-01-live-test-suspended.log) - and this function is called from
// inside their existing SEH barrier, so a fault here is contained by the same
// mechanism that contains the original driver call.
//
// The builds are named rather than "the boot log" because the census boot log
// CONTRADICTS the bare citation: in 0x8052f18d - 2026-10-01-w27-census-boot
// and 2026-10-01-1551-w18-boot, the same two boots - that same slot reads
// "GUARD REFUSED", because those builds predate the index/guard fix. A claim a
// reader can grep straight into a contradiction is the same defect as a claim
// with no evidence, and worse, because it costs them the evidence too.
//
// WHAT THAT DOES NOT ESTABLISH, and it is the honest half: the hooks being
// live is what makes this path REACHABLE, and reachable is not exercised. This
// creation-time path has never run in a boot. Every 2026-10-01 log in the
// archive holds zero anchored `gfx: rtv` / `gfx: dsv` lines, and the three
// builds among them that DID hook these slots still logged none - their
// bind-time census was, respectively, removed with the device, suspended by
// design, and never anchored. The first boot that runs this code is the one
// that says whether it works. Nothing in this paragraph reports that it does.
//
// WHAT IS DIFFERENT FROM A BIND-TIME LINE, stated so a reader is not misled:
// `slot` and `nrts` describe WHICH render-target slot a target was bound to, in
// a pass. At creation there is no pass, so both are sentinels:
//     slot = WP_GFX_CENSUS_SLOT_NONE (255), nrts = 0.
// 255 cannot collide with a real slot: D3D12 has at most 8 simultaneous render
// targets (D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT), so a bound slot is 0..7.
// Every OTHER field - res, w, h, fmt, viewfmt, samples, flags, dim, array, mips
// - carries its normal meaning, which is what G6d needs in order to identify the
// G-buffer targets. The line shape is unchanged, so the selftest and any reader
// anchored on `^gfx: (rtv|dsv) res= ` see the same thing they always did.
//
// The honest limitation, because a census that overstates itself is the failure
// class this whole module exists to avoid: this reports every render target the
// engine CREATES, not the subset it BINDS in any one pass. It therefore cannot
// say which targets are co-bound into a G-buffer. It can say exactly which
// formats and sizes exist and which resource flags they carry - which is what
// G6d is blocked on - and it says nothing it has not measured.
// ---------------------------------------------------------------------------
static void gfx_census_emit(struct WpGfxCensusEntry* e) {
    char line[320];
    u32 n = wp_gfx_census_line(e, line, (u32)sizeof line);
    if (n) wp_logf("%s", line);
}

// THE LOCK, and why this function needs one at all.
//
// The dedup-scan, the cap test and the append are ONE read-modify-write of the
// census table. Without a lock two game threads creating views concurrently can
// both load the same `n`, both pass the cap test, and both write g_census[n]:
// one target is silently dropped, and whichever thread reaches the emit last
// logs whichever entry happens to be sitting there - a line describing a
// resource the reader never asked about. That is precisely the failure class
// this module exists to prevent: a log that describes something other than what
// was measured.
//
// A plain fetch_add on g_census_n would NOT fix it, and looks like it would:
// incrementing the published count before the entry is written publishes a
// half-filled slot to the dedup scan of a third thread, which would compare
// against whatever garbage is there. The count is advanced only after the entry
// is complete, under the lock.
//
// A spinlock is the right shape because view creation is a cold path: dozens of
// calls a session against a table capped at WP_GFX_CENSUS_MAX, so contention is
// not a performance question. Correctness is the only question, and a CAS loop
// answers it without introducing a blocking primitive into a module that runs on
// the game's threads.
static volatile u32 g_census_lock;

static void gfx_census_lock(void) {
    for (;;) {
        u32 expect = 0u;
        if (__atomic_compare_exchange_n(&g_census_lock, &expect, 1u, 0u,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return;
        // Both calls are cold and the critical section is a few dozen
        // instructions, so this spins rather than ever blocking a game thread.
        __builtin_ia32_pause();
    }
}

static void gfx_census_unlock(void) {
    __atomic_store_n(&g_census_lock, 0u, __ATOMIC_RELEASE);
}

// Records one resource's descriptor, as the ENGINE declared it. Called from inside
// the CreateCommittedResource hook, after the real call has already succeeded, so
// `out` is a resource the driver genuinely created.
//
// Deduplicated by resource pointer under the census lock. The lock is taken for
// data-structure work only: no foreign call happens inside it, which is the same
// rule the census itself follows and the reason a spinlock is safe here at all.
// A deleted slot. It must be distinguishable from a live entry AND from an empty
// one, and it must be a value no real ID3D12Resource can have: the address of a
// byte in this module's own image is neither, and testing against it costs one
// load. NULL alone cannot express it, because NULL also means "never used", and a
// search that stopped at the first NULL would miss every entry placed after a
// deletion - which is exactly the corruption an erase without a tombstone causes
// in an open-addressed table.
static u8 g_resdesc_tombstone_byte;
#define WP_RESDESC_TOMBSTONE ((void*)&g_resdesc_tombstone_byte)

// The slot a resource hashes to. A multiplicative mix rather than the raw pointer,
// because these are COM objects allocated from heaps with a granularity of 8 or
// 16, so the low bits carry no entropy and masking on them would collide almost
// every pair of resources into the same slot.
static u32 gfx_resdesc_slot(void* resource) {
    u64 x = (u64)(usize)resource;
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;
    return (u32)x & (WP_GFX_RESDESC_SLOTS - 1u);
}

// Records a descriptor the ENGINE declared. Called from inside the
// CreateCommittedResource hook, after the real call has already succeeded, so
// `out` is a resource the driver genuinely created.
//
// The lock is taken for data-structure work only: no foreign call happens inside
// it, which is the same rule the census itself follows and the reason a spinlock
// is safe here at all. WP_TRUE means this created a NEW entry; WP_FALSE means it
// replaced one, or that the table is full.
BOOL gfx_resdesc_record(void* resource,
                                const struct D3D12_RESOURCE_DESC* desc) {
    if (!resource || !desc) return WP_FALSE;
    const u32 mask = WP_GFX_RESDESC_SLOTS - 1u;
    u32 i = gfx_resdesc_slot(resource);
    u32 free_slot = WP_GFX_RESDESC_SLOTS;   // "none seen yet"
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        void* cur = g_resdesc[i].resource;
        if (cur == resource) {
            // Replace in place. Not an insert: a resource that changed size is
            // the SAME resource, and counting it as a new one would fill the
            // table with copies of a handful of long-lived targets.
            g_resdesc[i].desc = *desc;
            gfx_census_unlock();
            return WP_FALSE;
        }
        if (cur == WP_NULL || cur == WP_RESDESC_TOMBSTONE) {
            // Keep the FIRST reusable slot, and stop only at a never-used one: a
            // NULL terminates the chain, because nothing past it was ever placed.
            if (free_slot == WP_GFX_RESDESC_SLOTS) free_slot = i;
            if (cur == WP_NULL) break;
        }
        i = (i + 1u) & mask;
    }
    if (free_slot == WP_GFX_RESDESC_SLOTS) {
        gfx_census_unlock();
        __atomic_store_n(&g_resdesc_full, 1u, __ATOMIC_RELAXED);
        return WP_FALSE;
    }
    g_resdesc[free_slot].resource = resource;
    g_resdesc[free_slot].desc = *desc;
    __atomic_add_fetch(&g_resdesc_n, 1u, __ATOMIC_RELAXED);
    gfx_census_unlock();
    return WP_TRUE;
}

// Looks a resource up. WP_TRUE means `out` was filled from the map and NO foreign
// call was made - that is the whole point, and the caller must then not touch the
// resource's vtable at all.
BOOL gfx_resdesc_find(void* resource, struct D3D12_RESOURCE_DESC* out) {
    if (!resource || !out) return WP_FALSE;
    const u32 mask = WP_GFX_RESDESC_SLOTS - 1u;
    u32 i = gfx_resdesc_slot(resource);
    BOOL found = WP_FALSE;
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        void* cur = g_resdesc[i].resource;
        // A never-used slot ends the search. A tombstone does NOT: the entry it
        // replaced may have hashed to the same place and still be further along.
        if (cur == WP_NULL) break;
        if (cur == resource) {
            *out = g_resdesc[i].desc;
            found = WP_TRUE;
            break;
        }
        i = (i + 1u) & mask;
    }
    gfx_census_unlock();
    return found;
}

// Removes one resource by pointer, leaving a tombstone rather than a NULL.
//
// This exists for the selftest, which runs in-process at init and has to leave the
// table exactly as it found it. It cannot restore by slot index: under open
// addressing the slots the test wrote are scattered among the engine's own, and
// clearing a CONTIGUOUS RANGE would delete descriptors this module never wrote
// while leaving the test's behind - a test that corrupts the thing it measures
// and then reports it restored.
BOOL gfx_resdesc_erase(void* resource) {
    if (!resource) return WP_FALSE;
    const u32 mask = WP_GFX_RESDESC_SLOTS - 1u;
    u32 i = gfx_resdesc_slot(resource);
    BOOL removed = WP_FALSE;
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        void* cur = g_resdesc[i].resource;
        if (cur == WP_NULL) break;
        if (cur == resource) {
            g_resdesc[i].resource = WP_RESDESC_TOMBSTONE;
            g_resdesc[i].desc.Width = 0;
            __atomic_sub_fetch(&g_resdesc_n, 1u, __ATOMIC_RELAXED);
            removed = WP_TRUE;
            break;
        }
        i = (i + 1u) & mask;
    }
    gfx_census_unlock();
    return removed;
 }

// ---------------------------------------------------------------------------
// THE DESCRIPTOR -> RESOURCE MAP, and the heap bookkeeping it is checked against.
//
// Read the block comment in d3d12.h above struct WpGfxDescEntry first: the whole
// reason this table exists is that a D3D12_CPU_DESCRIPTOR_HANDLE does not name a
// resource, and the engine states the pairing exactly once - in the view-creation
// calls, which hand over the resource AND the destination handle together.
//
// The heap records below exist for a different job and must not be confused with
// it. The map answers "which resource is this handle"; the heap records answer "is
// this handle a legal descriptor address at all", which is a bounds check, and a
// bounds check that can be skipped is not a bounds check.
// ---------------------------------------------------------------------------
struct WpGfxDescEntry g_descmap[WP_GFX_DESCMAP_SLOTS];
volatile u32 g_descmap_n;
volatile u32 g_descmap_full;
WP_GFX_ASSERT_SIZE(struct WpGfxDescEntry, 24);

static u32 gfx_desc_slot(usize handle) {
    u64 x = (u64)handle;
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a90dec9ULL;
    x ^= x >> 33;
    return (u32)x & (WP_GFX_DESCMAP_SLOTS - 1u);
}

// A deleted slot, distinct from a never-used one for exactly the reason
// WP_RESDESC_TOMBSTONE above is: under open addressing a probe chain that hit a
// tombstone must CONTINUE, and a chain that hit a NULL must STOP.
static u8 g_desc_tombstone_byte;
#define WP_DESC_TOMBSTONE ((usize)&g_desc_tombstone_byte)

// Called from inside the CreateRenderTargetView / CreateDepthStencilView hook
// bodies, i.e. from the thread that created the view. No foreign call happens
// inside the lock, which is the same rule the census and the resdesc map follow
// and the reason a spinlock is safe on the render thread at all.
//
// REPLACE-ON-MATCH, and that is load-bearing rather than tidiness. A descriptor
// slot is reused: the engine writes a fresh view into the same destination handle
// whenever a target is recreated, which is what a window resize does hundreds of
// times. Appending on a second write to the same handle would leave the table
// full of stale associations for a handle that now names something else, and the
// bind-time census would then attribute a resource to a slot it was never bound
// to. Replacing keeps the entry for an address equal to the CURRENT occupant,
// which is the same argument the resdesc map's replace-on-match rests on.
BOOL gfx_desc_record(usize handle, void* resource, u32 view_format, u32 kind) {
    if (!handle || !resource) return WP_FALSE;
    const u32 mask = WP_GFX_DESCMAP_SLOTS - 1u;
    u32 i = gfx_desc_slot(handle);
    u32 free_slot = WP_GFX_DESCMAP_SLOTS;   // "none seen yet"
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        usize cur = g_descmap[i].handle;
        if (cur == handle) {
            g_descmap[i].resource    = resource;
            g_descmap[i].view_format = view_format;
            g_descmap[i].kind        = kind;
            gfx_census_unlock();
            return WP_FALSE;
        }
        if (cur == 0u || cur == WP_DESC_TOMBSTONE) {
            if (free_slot == WP_GFX_DESCMAP_SLOTS) free_slot = i;
            if (cur == 0u) break;
        }
        i = (i + 1u) & mask;
    }
    if (free_slot == WP_GFX_DESCMAP_SLOTS) {
        gfx_census_unlock();
        __atomic_store_n(&g_descmap_full, 1u, __ATOMIC_RELAXED);
        return WP_FALSE;
    }
    g_descmap[free_slot].handle      = handle;
    g_descmap[free_slot].resource    = resource;
    g_descmap[free_slot].view_format = view_format;
    g_descmap[free_slot].kind        = kind;
    __atomic_add_fetch(&g_descmap_n, 1u, __ATOMIC_RELAXED);
    gfx_census_unlock();
    return WP_TRUE;
}

// A MISS IS A MISS. The caller must report it as unresolved and must NOT fall back
// to "the descriptor we saw last at this address" - that fallback is the exact
// defect the deleted view map was removed for, and it is the one way this path
// could produce a confident wrong resource.
BOOL gfx_desc_find(usize handle, struct WpGfxDescEntry* out) {
    if (!handle || !out) return WP_FALSE;
    const u32 mask = WP_GFX_DESCMAP_SLOTS - 1u;
    u32 i = gfx_desc_slot(handle);
    BOOL found = WP_FALSE;
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        usize cur = g_descmap[i].handle;
        if (cur == 0u) break;
        if (cur == handle) {
            *out = g_descmap[i];
            found = WP_TRUE;
            break;
        }
        i = (i + 1u) & mask;
    }
    gfx_census_unlock();
    return found;
}

BOOL gfx_desc_erase(usize handle) {
    if (!handle) return WP_FALSE;
    const u32 mask = WP_GFX_DESCMAP_SLOTS - 1u;
    u32 i = gfx_desc_slot(handle);
    BOOL removed = WP_FALSE;
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        usize cur = g_descmap[i].handle;
        if (cur == 0u) break;
        if (cur == handle) {
            g_descmap[i].handle   = WP_DESC_TOMBSTONE;
            g_descmap[i].resource = WP_NULL;
            __atomic_sub_fetch(&g_descmap_n, 1u, __ATOMIC_RELAXED);
            removed = WP_TRUE;
            break;
        }
        i = (i + 1u) & mask;
    }
    gfx_census_unlock();
    return removed;
}

// Records one newly created view's resource, deduplicated by resource pointer.
//
// The dedup is by RESOURCE, not by view: the engine creates several views over
// one resource (an RTV and a DSV over a depth target, and targets recreated as
// the window resizes), and the question being answered is "which distinct
// targets exist", so keying on the view would print one target many times.
// NOT static, and for the same reason g_real_create_committed is not: the
// selftest drives this directly with a synthetic resource whose vtable slot 10
// is a stub, to pin the invariant that the foreign GetDesc call is NEVER made.
// A pure-function test cannot reach a branch that only runs inside a hook, and
// the 2026-10-02 crash was exactly a branch nothing had ever executed.
void gfx_census_record_creation(void* resource, u32 view_format, u32 kind) {
    if (!resource) return;

    // STEP 1, deliberately OUTSIDE the lock: describe the resource through the
    // driver's vtable. Holding a spinlock across a call into a module this one
    // knows nothing about is the kind of thing that deadlocks, and GetDesc only
    // reads - so doing it first costs one extra call for a duplicate and makes
    // the lock a pure data-structure critical section with no foreign code in it.
    // ------------------------------------------------------------------
    // WHY THERE IS NO CALL HERE AT ALL (2026-10-02, wave 35).
    //
    // This used to be a GetDesc call, typed (out, self) on the strength of the
    // return-size rule: a 56-byte struct returned by value goes through a hidden
    // buffer, and for a FREE function that buffer takes RCX, shifting `this` to
    // RDX. That rule does not apply to a virtual MEMBER function. MSVC x64 keeps
    // `this` in RCX and puts the caller's out-pointer in RDX, which is exactly
    // what the shipped game does at WWE2K23_x64.exe+0x1b31263:
    //
    //     mov  rax, [rdi]              ; vtable
    //     lea  rdx, [rsp + 0x98]       ; RDX = the out buffer
    //     mov  rcx, rdi                ; RCX = this
    //     call qword ptr [rax + 0x50]  ; slot 10 = GetDesc
    //
    // and what the SDK's own vtable declares:
    //
    //     D3D12_RESOURCE_DESC *( STDMETHODCALLTYPE *GetDesc )(
    //         ID3D12Resource * This, D3D12_RESOURCE_DESC * RetVal );
    //
    // So (out, self) was BACKWARDS. The callee was handed `this` = a zeroed
    // 56-byte stack local and `RetVal` = the live resource, and wrote 56 bytes
    // of whatever it derived from the zeros straight over that resource, its
    // vtable pointer included. The engine's own GetDesc, three instructions
    // later, read a small integer where the vtable should be:
    //
    //     12:16:46  RIP=exe+0x1b31271, read of 0x56  = 6 + 0x50
    //     12:16:25  RIP=0x0,        [rsp]=exe+0x1b31274 (return address, 3 past)
    //
    // Two resources, two boots, the same shape.
    //
    // It stayed hidden for two reasons that are both now gone. It "had never
    // fired" because the slot guard refused before the call - and wave 33 fixed
    // sixteen vtable subscripts, after which the guard PASSES, so the call ran
    // for the first time in this project's history. And the "verified by
    // reading generated assembly" claim verified a synthetic caller of the
    // by-value form, never this vtable slot: a member call and a free call
    // disagree here, and only the member form is the one that ships.
    //
    // The call is not re-ordered. Re-ordering is the change that passes the
    // arity gate, the selftests and every other check in this tree and is still
    // wrong. There is no call. The map above still describes every resource the
    // engine committed through the hooked CreateCommittedResource - the set
    // G6d needs - and `from_getdesc` now reads a constant zero, which is an
    // honest answer instead of a number produced by a call nothing verified.
    // ------------------------------------------------------------------
    // THE MAP IS CONSULTED FIRST, AND WHEN IT HITS, NOTHING BELOW RUNS.
    //
    // Everything from here to the guarded call exists to ask the resource to
    // describe itself. If the engine's own CreateCommittedResource already told us
    // what this resource is, that question is redundant - and asking it is the only
    // step in the census that can fail against a foreign vtable.
    //
    // So the map is not a fallback for when GetDesc fails; it is the PREFERRED path,
    // and GetDesc is the fallback. That inverts the risk: the common case makes no
    // foreign call at all. Structured as a branch rather than a `goto` to a shared
    // tail, because jumping past an initialisation is a Microsoft extension and
    // this file is built with -Wpedantic.
    struct D3D12_RESOURCE_DESC rd = {0};
    // A view creation this module saw. Counted ONCE, before either path, because
    // the guard's refusal is a failed resolution of a view that genuinely happened
    // - not an absence of one. views_seen was declared and read by
    // wp_gfx_census_totals but never written, so resolved+unresolved <=
    // views_seen held only because both sides were zero.
    __atomic_add_fetch(&g_t_views, 1u, __ATOMIC_RELAXED);
    if (gfx_resdesc_find(resource, &rd)) {
        // `resolved` is NOT incremented here. The single increment lives BELOW,
        // immediately after wp_gfx_census_publish returns, and it is deliberately
        // NOT inside publish itself: the concurrency selftest drives publish
        // directly with synthetic entries that are not views, and a counter inside
        // publish would move for those and no longer describe view creations.
        //
        // So the map branch and the GetDesc branch both fall through to that one
        // increment, exactly once each. Incrementing it here as well would make
        // every map hit move resolved by 2 while a GetDesc hit moved it by 1 -
        // which no compiler and no selftest in this tree can see, because the
        // tests exercise pure functions and this counter is only ever written
        // inside a hook. The summary asserts the arithmetic; see the invariant
        // check beside it.
        __atomic_add_fetch(&g_t_from_map, 1u, __ATOMIC_RELAXED);
    } else {
        void* slot = (*(void***)resource)[WP_IDX_ID3D12RESOURCE_GETDESC];
        if (!wp_gfx_slot_ptr_ok(slot)) {
            __atomic_add_fetch(&g_t_desc_fail, 1u, __ATOMIC_RELAXED);
            // A guard refusal, counted as one. The summary used to read
            // "0 slot-guard refusal(s)" under 614,607 refusal lines because this
            // site incremented only desc_fail/unresolved and nothing that the
            // "N slot(s) were refused by the guard, read those lines" text was
            // counting.
            __atomic_add_fetch(&g_t_census_guard_fail, 1u, __ATOMIC_RELAXED);
            __atomic_add_fetch(&g_t_unresolved, 1u, __ATOMIC_RELAXED);
            // Every counter above moves on EVERY refusal, before the throttle is
            // consulted: the counts are the finding, the written lines are only the
            // first few of them. gfx_census_refuse_diagnose names the resource, the
            // slot, both guard tests, the module and what VirtualQuery saw, and
            // writes at most WP_GFX_REFUSE_LOG_MAX of those.
            gfx_census_refuse_diagnose(resource,
                                       (u32)WP_IDX_ID3D12RESOURCE_GETDESC, slot);
            return;
        }
        // THE FOREIGN CALL IS NOT MADE. This is the only place the census calls
        // through a vtable slot taken from an object this module did not create,
        // and it is the one step that can fail against a foreign vtable - so it
        // is the step to make impossible rather than merely correct.
        //
        // WHY, from the 2026-10-02 boot: the census logged this resource with
        // w=0 h=0 fmt=0 UNKNOWN, and the log carries NO "FAULT:" line - so at
        // that moment *(void**)resource was still a real vtable, because the
        // read at WP_IDX_ID3D12RESOURCE_GETDESC would otherwise have faulted at
        // 0x50+ and the barrier would have logged it. Three instructions after
        // this hook returned, the engine did `mov rax,[rdi]` and got 6, then
        // called [6+0x50] = 0x56 and died at WWE2K23_x64.exe+0x1b31271. Two
        // boots, two objects, the same shape: a small integer where a vtable
        // pointer belongs.
        //
        // Whether this call is the writer is NOT proved. So the call is removed
        // instead of re-ordered: swapping two arguments is precisely the change
        // that passes the arity gate, the selftests and every other check in
        // this tree, and is still wrong.
        //
        // The map above is untouched and remains the preferred path - a resource
        // the engine committed through the hooked CreateCommittedResource is
        // still described, and that is the set whose formats G6d needs. What is
        // lost is only a resource this module never saw created, and for that
        // case `from_getdesc` now reads a constant zero, which is the honest
        // answer rather than a number produced by a call nothing verified.
        __atomic_add_fetch(&g_t_desc_fail, 1u, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_t_unresolved, 1u, __ATOMIC_RELAXED);
        gfx_census_refuse_diagnose(resource,
                                   (u32)WP_IDX_ID3D12RESOURCE_GETDESC, slot);
        return;
    }

    struct WpGfxCensusEntry e = {0};
    e.resource     = resource;
    e.width        = (u32)rd.Width;
    e.height       = (u32)rd.Height;
    e.format       = (u32)rd.Format;
    e.samples      = (u32)rd.SampleDesc.Count;
    e.flags        = (u32)rd.Flags;
    e.dimension    = (u32)rd.Dimension;
    e.mip_levels   = (u32)rd.MipLevels;
    e.array_size   = (u32)rd.DepthOrArraySize;

    e.view_format  = view_format;
    e.slot         = WP_GFX_CENSUS_SLOT_NONE;
    e.nrtv         = 0u;
    e.kind         = kind;

    // STEP 2: the atomic read-modify-publish, and STEP 3: the I/O. Both live in
    // wp_gfx_census_publish and the emit below respectively, both AFTER the lock
    // is dropped - so no foreign call and no wp_logf ever runs while the census
    // table is held.
    int rc = wp_gfx_census_publish(&e);
    // `resolved` counts VIEWS this module resolved to a resource, so it belongs
    // here rather than inside the table operation: wp_gfx_census_publish is also
    // driven directly by the concurrency selftest, which publishes synthetic
    // entries that are deliberately not views and must not move this counter -
    // it would break the resolved+unresolved <= views_seen invariant for no
    // reason.
    // rc >= 0 means the view resolved to a resource this module can describe:
    // either it was a new entry (1) or one already known (0). rc < 0 is the cap,
    // which is a resolution this module declined to record, so it is unresolved
    // rather than resolved - otherwise new_resources <= resolved would be a
    // statement about the cap rather than about the work.
    __atomic_add_fetch(rc >= 0 ? &g_t_resolved : &g_t_unresolved, 1u,
                       __ATOMIC_RELAXED);

    if (rc < 0 &&
        __atomic_exchange_n(&g_t_capped, 1u, __ATOMIC_ACQ_REL) == 0u) {
        wp_logf("%scensus CAPPED at %u entries - further targets are NOT being "
                "described, so a format absent from this log may be absent "
                "because of the cap rather than because the engine never made "
                "it.", WP_GFX_LOG_TAG, (u32)WP_GFX_CENSUS_MAX);
    }
    if (rc > 0) gfx_census_emit(&e);
}

// The locked half. See the declaration in d3d12.h for the contract and for why
// it stands alone well enough to be driven by a test from several threads at
// once.
int wp_gfx_census_publish(const struct WpGfxCensusEntry* e) {
    if (!e || !e->resource) return 0;

    gfx_census_lock();
    u32 n = __atomic_load_n(&g_census_n, __ATOMIC_RELAXED);
    for (u32 i = 0; i < n; ++i) {
        if (g_census[i].resource != e->resource) continue;

        // A REAL SLOT IS NEW INFORMATION even for a resource already in the table.
        // Before the bind-time census the only way an entry existed was creation,
        // where slot is the 255 sentinel - so an existing row would dedup a real
        // binding away and the slot would never reach the log at all. That is the
        // specific reason this branch exists rather than the generic "update the
        // row".
        //
        // The bitmask is what makes it safe to re-emit. A resource bound at the
        // same slot on every frame must produce ONE line, not one per frame - and a
        // resource alternating between two slots must produce two, not thousands.
        // So a row is re-emitted only when the incoming slot is one this resource
        // has not occupied before. The mask caps a resource at 9 lines for the whole
        // session (eight colour slots plus depth), which is what keeps this from
        // becoming the 74 MB defect the GetDesc refusal cap exists to prevent.
        u32 bit = 0u;
        if (e->slot < WP_GFX_MAX_RT_SLOTS) {
            bit = 1u << e->slot;
        } else if (e->slot == WP_GFX_CENSUS_SLOT_DEPTH) {
            bit = 1u << 8u;
        }
        // A creation-time record carries slot = WP_GFX_CENSUS_SLOT_NONE, which maps
        // to no bit. So it never re-emits on the slot path, and the existing
        // view-format rule below still governs it exactly as before - the
        // creation-time behaviour is unchanged, which the selftest pins.
        if (bit && !(g_census[i].slots_seen & bit)) {
            g_census[i].slots_seen |= bit;
            g_census[i].slot        = e->slot;
            g_census[i].nrtv        = e->nrtv;
            if (e->view_format) g_census[i].view_format = e->view_format;
            gfx_census_unlock();
            return 3;
        }

        // A later view over the same resource may carry a different view format,
        // which is worth one more line - but only when it actually differs, so a
        // stable target stays a single line.
        if (e->view_format && g_census[i].view_format != e->view_format) {
            g_census[i].view_format = e->view_format;
            gfx_census_unlock();
            return 2;
        }
        gfx_census_unlock();
        return 0;
    }
    if (n >= WP_GFX_CENSUS_MAX) {
        gfx_census_unlock();
        return -1;
    }
    g_census[n] = *e;
    // Published only now that the entry is complete. Advancing this before the
    // write would expose a half-filled slot to the dedup scan of a third thread.
    __atomic_store_n(&g_census_n, n + 1u, __ATOMIC_RELEASE);
    gfx_census_unlock();
    return 1;
}

// The test-only seam. See d3d12.h for why a test that drives the table needs it.
void wp_gfx_census_state_save(struct WpGfxCensusState* out) {
    if (!out) return;
    gfx_census_lock();
    out->n          = __atomic_load_n(&g_census_n, __ATOMIC_RELAXED);
    out->resolved   = __atomic_load_n(&g_t_resolved, __ATOMIC_RELAXED);
    out->unresolved = __atomic_load_n(&g_t_unresolved, __ATOMIC_RELAXED);
    out->views_seen = __atomic_load_n(&g_t_views, __ATOMIC_RELAXED);
    gfx_census_unlock();
}

void wp_gfx_census_state_restore(const struct WpGfxCensusState* in) {
    if (!in) return;
    gfx_census_lock();
    __atomic_store_n(&g_t_resolved, in->resolved, __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_unresolved, in->unresolved, __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_views, in->views_seen, __ATOMIC_RELAXED);
    __atomic_store_n(&g_census_n, in->n, __ATOMIC_RELEASE);
    gfx_census_unlock();
}

// ---------------------------------------------------------------------------
// THE RESOLVER'S READ SIDE OF THE CENSUS. See d3d12.h for why this joins on the
// resource pointer and why a miss is a miss.
//
// The table is read under the census lock and the entry is COPIED out rather than
// handed back as a pointer: the caller reasons about the row after the lock is
// dropped, and the bind-time hook publishes into this table from the render
// thread, so a pointer would be a race dressed as a result.
//
// Every field is copied by name. `*out = g_census[i]` would be shorter and would
// silently acquire any field a later edit adds to WpGfxCensusEntry - which is how
// W36-02's descriptor-source line ended up reading an unfilled varargs slot.
// Naming each field makes a new one a compile-visible omission here.
// ---------------------------------------------------------------------------
BOOL wp_gfx_census_find(void* resource, struct WpGfxCensusEntry* out) {
    if (!resource || !out) return WP_FALSE;
    out->resource    = WP_NULL;
    out->width       = 0u;
    out->height      = 0u;
    out->format      = 0u;
    out->samples     = 0u;
    out->flags       = 0u;
    out->dimension   = 0u;
    out->mip_levels  = 0u;
    out->array_size  = 0u;
    out->view_format = 0u;
    out->slot        = WP_GFX_CENSUS_SLOT_NONE;
    out->nrtv        = 0u;
    out->kind        = 0u;
    out->slots_seen  = 0u;

    gfx_census_lock();
    u32 n = __atomic_load_n(&g_census_n, __ATOMIC_RELAXED);
    if (n > WP_GFX_CENSUS_MAX) n = WP_GFX_CENSUS_MAX;
    BOOL found = WP_FALSE;
    for (u32 i = 0; i < n; ++i) {
        if (g_census[i].resource != resource) continue;
        out->resource    = g_census[i].resource;
        out->width       = g_census[i].width;
        out->height      = g_census[i].height;
        out->format      = g_census[i].format;
        out->samples     = g_census[i].samples;
        out->flags       = g_census[i].flags;
        out->dimension   = g_census[i].dimension;
        out->mip_levels  = g_census[i].mip_levels;
        out->array_size  = g_census[i].array_size;
        out->view_format = g_census[i].view_format;
        out->slot        = g_census[i].slot;
        out->nrtv        = g_census[i].nrtv;
        out->kind        = g_census[i].kind;
        out->slots_seen  = g_census[i].slots_seen;
        found = WP_TRUE;
        break;
    }
    gfx_census_unlock();
    return found;
}

//
// The GetDesc slot is guarded like every other slot. That guard is doing real
// work here rather than ceremony: ID3D12Resource::GetDesc is the FIRST call this
// module makes through a vtable the driver owns, so if any index in the generated
// table were wrong, this is where the game's memory would first be read as
// though it were a function pointer. Refusing costs one logged line; being wrong
// costs the process.
// Noinline, and it is load-bearing rather than style. This function carries one
// of the module's SEH barriers, and clang is free to inline a barrier into its
// caller - at which point the handler lands on the CALLER and tools/check_seh.py
// cannot match a barrier to the function that declares it. Every barrier-bearing
// function in this project is noinline for the same reason; see wpatch.h.

// ---------------------------------------------------------------------------
// VTABLE PATCHING.
//
// One guarded writer, used for every slot in this file. Nothing overwrites a
// vtable slot except through here, so "was the guard run?" has one answer.
//
// The vtable lives in the module's read-only data, hence the VirtualProtect
// pair. Both calls are checked: a failed protect means the write must not
// happen, and a failed restore is logged rather than swallowed because leaving
// .text writable in the game's own image is not a state to pass over in silence.
// ---------------------------------------------------------------------------
static BOOL gfx_patch_slot(void* obj, u32 index, void* hook, void** out_original,
                           const char* what) {
    if (!obj || !hook) return WP_FALSE;
    void** vt = *(void***)obj;
    if (!vt) return WP_FALSE;
    void** slot = &vt[index];
    void* current = (void*)__atomic_load_n((usize*)slot, __ATOMIC_ACQUIRE);
    // Already ours. Idempotence, not a guard: the same vtable is shared by every
    // object of that class, so the engine's second command list arrives at a slot
    // that already holds this hook. Testing for our own pointer first is what
    // turns that into a no-op instead of a guard refusal, which would log a
    // failure for entirely normal behaviour.
    if (current == hook) {
        if (out_original && !*out_original) *out_original = WP_NULL;
        return WP_TRUE;
    }
    // The guard. See the note in d3d12.h for why it is module-relative: a
    // literal "inside the game exe" test would refuse every real D3D12 slot.
    //
    // The refusal names WHICH test refused and what VirtualQuery actually saw.
    // Without that, "refused" is a dead end: the 2026-10-01 boot produced three
    // of these lines that all read "not executable code in a loaded module",
    // which is true of the check and useless for diagnosis - the pointer was
    // perfectly executable, it was simply in a module the guard had not heard
    // of. State/Protect/Type/AllocationBase turn that into one lookup.
    if (!wp_gfx_slot_ptr_ok(current)) {
        __atomic_add_fetch(&g_t_guard_fail, 1u, __ATOMIC_RELAXED);
        WpGfxMemoryBasicInformation mbi = {0};
        const char* why = "unknown";
        (void)wp_gfx_ptr_exec_probe(current, &mbi, &why);
        wp_logf("%sGUARD REFUSED %s - slot %u holds %p. exec-test says '%s'; "
                "VirtualQuery: state=0x%x type=0x%x protect=0x%x allocbase=%p. "
                "Not written, not overwritten.",
                WP_GFX_LOG_TAG, what, index, current, why,
                (u32)mbi.State, (u32)mbi.Type, (u32)mbi.Protect,
                mbi.AllocationBase);
        // Only printed when the slot really IS executable code. Without this
        // test the sentence would fire on `why` = "not committed" or "not
        // MEM_IMAGE" too, where the pointer is plainly NOT executable - a log
        // that states a conclusion the same log has just disproved is worse
        // than no second line at all.
        if (mbi.Type == WP_GFX_MEM_IMAGE && wp_exec_protect(mbi.Protect)) {
            wp_logf("%s  type is image and the page is execute-protected, so the "
                    "slot DOES hold code - this is a bad slot number, not a "
                    "missing module.", WP_GFX_LOG_TAG);
        }
        return WP_FALSE;
    }
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), WP_PAGE_READWRITE, &old)) {
        wp_logf("%sREFUSED %s - slot %u could not be made writable (gle=%lu)",
                WP_GFX_LOG_TAG, what, index, (u32)GetLastError());
        return WP_FALSE;
    }
    void* prev = *slot;
    *slot = hook;
    DWORD tmp = 0;
    if (!VirtualProtect(slot, sizeof(void*), old, &tmp)) {
        wp_logf("%sWARNING %s - slot %u was patched but its page protection "
                "could not be restored (gle=%lu)",
                WP_GFX_LOG_TAG, what, index, (u32)GetLastError());
    }
    if (out_original) *out_original = prev;
    return WP_TRUE;
}

// ---------------------------------------------------------------------------
// THE HOOKS.
//
// Every one of them: run the original, pass every argument through untouched,
// observe, return the original's result unchanged. Not one changes an argument,
// a return value or the control flow. That is not restraint for its own sake -
// an observation that perturbs the path it observes cannot answer a question
// about it, and the whole value of this module is the answer it produces.
// ---------------------------------------------------------------------------

// CreateRenderTargetView / CreateDepthStencilView: the only place the resource
// behind a view is stated outright.
// THE SDK SIGNATURES, WHICH THESE ONCE DISAGREED WITH. From
// Windows Kits 10.0.26100.0 um/d3d12.h:9069 and :9074:
//
//   virtual void STDMETHODCALLTYPE CreateRenderTargetView(
//       _In_opt_ ID3D12Resource *pResource,
//       _In_opt_ const D3D12_RENDER_TARGET_VIEW_DESC *pDesc,
//       _In_ D3D12_CPU_DESCRIPTOR_HANDLE DestDescriptor) = 0;
//
//   virtual void STDMETHODCALLTYPE CreateDepthStencilView(
//       _In_opt_ ID3D12Resource *pResource,
//       _In_opt_ const D3D12_DEPTH_STENCIL_VIEW_DESC *pDesc,
//       _In_ D3D12_CPU_DESCRIPTOR_HANDLE DestDescriptor) = 0;
//
// TWO defects, and the second is the one that mattered. The return type was
// declared HRESULT where the SDK declares void, and the fourth parameter was
// declared void** where the SDK passes a D3D12_CPU_DESCRIPTOR_HANDLE BY VALUE.
//
// The void return is what the census was silently reading garbage for. These
// are void, so nothing is returned and RAX on return is whatever the callee
// happened to leave there. The old hook did:
//
//     hr = g_real_create_rtv(...);
//     if (hr == WP_D3D12_S_OK && res) { gfx_census_record_creation(...); }
//
// so `hr` was uninitialised-RAX, and the whole census ran only because that
// register read 0 in the 2026-10-01 boot - 614,607 view creations, every one of
// them admitted by a coin flip. A build where the driver left anything else in
// RAX would have stopped the census with no line of any kind, and a reader
// would have seen a census that simply did not run. There is no HRESULT to
// check: these methods return void, and a failed creation simply leaves the
// destination descriptor untouched.
//
// The handle-by-value parameter is a landmine that happened not to go off.
// D3D12_CPU_DESCRIPTOR_HANDLE is a one-member struct wrapping a UINT64, so it
// and a pointer both travel in R9 and the call site worked. Nothing ever
// dereferenced `out`. But the natural next edit - reading back the view the
// hook supposedly produced - dereferences a raw descriptor handle as a
// pointer, on the render thread, inside the game. Typing it as a plain integer
// matching the handle's payload makes that mistake unrepresentable rather than
// merely absent: there is no `void**` here to dereference by accident.
// `usize` is this tree's existing spelling of a register-sized integer, used
// for the same purpose by WP_DEV_CREATECBV_FN and friends further down.
typedef void (__stdcall* WP_CREATE_RTV_FN)(void* dev, void* res,
    const struct D3D12_RENDER_TARGET_VIEW_DESC* desc, usize dest);
typedef void (__stdcall* WP_CREATE_DSV_FN)(void* dev, void* res,
    const struct D3D12_DEPTH_STENCIL_VIEW_DESC* desc, usize dest);

static WP_CREATE_RTV_FN g_real_create_rtv;
static WP_CREATE_DSV_FN g_real_create_dsv;

// THE BARRIER IN EACH HOOK IS NOT DECORATION.
//
// Every one of these bodies dereferences memory the module does not own: the
// descriptor pointer came from the driver, the out-parameter is the driver's, and
// the vtable pointer behind any object came from a module whose layout this
// module has only INFERRED. wpatch.h states the rule - the plugin lives inside
// the game's process and runs on the game's threads, so a fault inside a hook
// body must be contained rather than becoming a host crash.
//
// The original call is INSIDE the barrier, not after it. That is deliberate: a
// barrier wrapping only our own loads would protect our bookkeeping and leave
// the driver's own dereference unprotected, which is the case that actually
// faults. It also means the body contains a CALL, which is what stops clang
// dropping the handler entirely (wpatch.h: "the rule that costs a crash if you
// forget it"). On a fault the handler logs and the hook returns; the view
// creation's own observable effect is the destination descriptor, and a hook
// that faults before writing it leaves it exactly as the driver left it.

// A null descriptor is legal and means "the whole resource"; the format is then
// the resource's own, which the census reads from GetDesc anyway. Only a
// non-null descriptor's Format is the view's to record.
// `dest` is a D3D12_CPU_DESCRIPTOR_HANDLE passed by value, spelled here as the
// usize its payload is. It is passed through untouched and never dereferenced:
// it is a descriptor-heap offset the DRIVER dereferences, not a pointer this
// module owns or may read.
//
//
// THE ORDER HERE IS THE SDK'S, AND AN EARLIER VERSION GOT IT WRONG.
//
// Windows Kits 10.0.26100.0 d3d12.h:9438 declares the vtable entry as
//
//   HRESULT CreateCommittedResource(
//       ID3D12Device *This,                              1
//       const D3D12_HEAP_PROPERTIES *pHeapProperties,    2
//       D3D12_HEAP_FLAGS HeapFlags,                      3
//       const D3D12_RESOURCE_DESC *pDesc,                4
//       D3D12_RESOURCE_STATES InitialResourceState,      5
//       const D3D12_CLEAR_VALUE *pOptimizedClearValue,   6
//       REFIID riidResource,                             7
//       void **ppvResource);                             8
//
// The previous declaration was (dev, heap, desc, clear, alloc, heap_flags,
// riid, out): the COUNT was right and the ORDER was not. It also carried a
// D3D12_RESOURCE_ALLOCATION_INFO* that this method does not have at all - that
// parameter belongs to CreatePlacedResource. So forwarding handed the real
// function HeapFlags = a pointer and pDesc = pOptimizedClearValue (usually
// NULL), the driver answered E_INVALIDARG, and - because the hook returned
// void - the engine never saw that answer. It saw a stale RAX, believed the
// call had succeeded, and dereferenced the resource it had never received.
//
// THAT IS THE 2026-10-02 BOOT CRASH, and it is why the arity test stayed green:
// a count check cannot see a reordering. Both faults had to be present - the
// wrong order alone returns an error the engine would have handled, and the
// void return alone would have been harmless while every call succeeded.
typedef HRESULT (__stdcall* WP_DEV_CREATECOMMITTED_HOOK_FN)(void* dev,
    const struct D3D12_HEAP_PROPERTIES* heap, u32 heap_flags,
    const struct D3D12_RESOURCE_DESC* desc, u32 initial_state,
    const struct D3D12_CLEAR_VALUE* clear,
    const WpGuid* riid, void** out);
// NOT static: the selftest swaps in a recording stub to observe the forwarding
// order, and restores the real pointer before returning. Deliberately a plain
// global rather than a setter so the swap is visible in the object file, the
// same way g_resdesc_n is.
WP_DEV_CREATECOMMITTED_HOOK_FN g_real_create_committed;

// CreateCommittedResource, intercepted ONLY to copy out the descriptor the caller
// already supplied. This is the fallback that makes the census possible if the
// resource's own GetDesc slot stays refused: the data comes from the engine's
// stack, so there is no foreign vtable call for the guard to refuse and no ABI
// assumed beyond the call being forwarded anyway.
//
// Forwarded FIRST and recorded only on success, so a failed creation never puts a
// null or half-built resource in the map.
// RETURNS HRESULT, and that is the second half of the 2026-10-02 crash fix.
// This function occupies a vtable slot whose type returns HRESULT, but it was
// declared `void`: `hr` was computed, tested, and then thrown away, so whatever
// the last call happened to leave in RAX is what the engine received. On the
// success path the gfx_resdesc_record call below clobbers RAX; on the failure
// path there is no explicit return value at all. The engine therefore could not
// see a failure even when one had happened, and would go on to use a resource
// that was never created. Returning `hr` is the whole fix.
// NOT static: the selftest drives this hook directly (d3d12_selftest.cpp,
// test_committed_forwarding) to pin the FORWARDING ORDER, which is the defect
// that crashed the 2026-10-02 boot. A count check cannot see a reordering, so
// the only way to hold this is to call it and look at which value lands in
// which slot. Same exposure g_resdesc_n already has at line 769.
WP_NOINLINE HRESULT __stdcall gfx_hook_create_committed(void* dev,
        const struct D3D12_HEAP_PROPERTIES* heap,
        u32 heap_flags,
        const struct D3D12_RESOURCE_DESC* desc,
        u32 initial_state,
        const struct D3D12_CLEAR_VALUE* clear,
        const WpGuid* riid, void** out) {
    // `hr` IS DECLARED OUTSIDE THE BARRIER, and that is forced by the shape of
    // the macro: the opening barrier token expands to `__try {` (wpatch.h:572),
    // so anything declared inside it is out of scope at the `return` below. A
    // failure inside the barrier therefore leaves `hr` at E_FAIL, which is the
    // safe answer - the engine sees an error rather than a resource that was
    // never created. The macro's own name is deliberately NOT spelled out in
    // this comment: tools/check_seh.py counts the token textually, and naming it
    // here reads as a seventh barrier that no object carries.
    HRESULT hr = WP_D3D12_E_FAIL;
    WP_BARRIER_BEGIN
        if (g_real_create_committed) {
            // Every argument forwarded, in the SDK's order (d3d12.h:9438).
            // `heap_flags`, `initial_state` and `clear` are of no use to the
            // census and are passed through untouched - the real method reads
            // them positionally, so dropping or moving one shifts riid and the
            // output pointer, and the driver writes the created resource
            // through whatever it believes was the IID. The previous version
            // reordered these AND passed a D3D12_RESOURCE_ALLOCATION_INFO* that
            // this method does not have; the driver rejected the call with
            // E_INVALIDARG and the void return type hid that from the engine.
            hr = g_real_create_committed(dev, heap, heap_flags, desc,
                                         initial_state, clear, riid, out);
        }
        // SUCCEEDED(hr) is not used: it is a macro that would need <windows.h>
        // semantics this file deliberately avoids. `hr >= 0` is the same test and
        // is stated once, here, rather than spread.
        if (hr >= 0 && out && *out && desc) {
            gfx_resdesc_record(*out, desc);
        }
    WP_BARRIER_END
    // THE STATUS GOES BACK TO THE ENGINE. See the note above the signature.
    return hr;
}

static WP_NOINLINE void __stdcall gfx_hook_create_rtv(void* dev, void* res,
        const struct D3D12_RENDER_TARGET_VIEW_DESC* desc, usize dest) {
    WP_BARRIER_BEGIN
        if (g_real_create_rtv) g_real_create_rtv(dev, res, desc, dest);
        // The census is taken HERE, at creation, because the engine states the
        // resource outright in `res` - the descriptor's pResource. That is the
        // whole reason there is no view->resource map any more: the answer is
        // an argument, not something to be recovered later. See the NO VIEW MAP
        // comment above the census table.
        //
        // GATED ON `res` ALONE, and that is the point. The old test was
        // `hr == WP_D3D12_S_OK && res` against a function the SDK declares void,
        // so the condition was really "did RAX happen to be zero" - the census
        // ran 614,607 times in the 2026-10-01 boot purely because it did, and
        // would have stopped dead and silently in any build where it did not.
        // `res` is the actual precondition: with no resource there is no target
        // to describe, and the SDK permits a null pResource. Nothing is
        // fabricated to stand in for a status the callee never returns.
        //
        // AND THE RESOURCE IS NOT NECESSARILY THE DRIVER'S. Where a wrapping
        // layer interposes, `res` can be a proxy object rather than an
        // ID3D12Resource. Forwarding it to the real call is the wrapper's
        // business, not ours. Calling GetDesc on it is OURS, which is why that
        // call goes through the guard at all - and the refusal diagnostic above
        // is what says what the pointer actually was.
        if (res) {
            // No foreign call happens in here: the census resolves the resource
            // from the creation-time map, and its GetDesc fallback REFUSES
            // rather than calling through a vtable slot taken from an object
            // this module did not create. See the refusal block above.
            gfx_census_record_creation(res, desc ? desc->Format : 0u,
                                       WP_GFX_VIEW_RTV);
            // AND THE DESCRIPTOR HANDLE IS RECORDED WITH IT, which is the half
            // the bind-time census needs and could not have had before.
            //
            // `dest` is a D3D12_CPU_DESCRIPTOR_HANDLE passed BY VALUE, already
            // spelled as the usize its payload is (see the note above on why it is
            // not a pointer). It is the address of the descriptor this call just
            // wrote, and pairing it with `res` here is the ONLY place user mode
            // learns which resource a descriptor names: the descriptor's own bytes
            // carry format, dimension, mip and plane, and the resource lives behind
            // a driver-private GPU address.
            //
            // Recorded AFTER the creation-time census, and independently of it:
            // a boot may have one without the other, and neither is derived from
            // the other. gfx_desc_record is pure bookkeeping - no foreign call, no
            // allocation, no logging - so it cannot fail the path or fault.
            gfx_desc_record(dest, res, desc ? desc->Format : 0u,
                            WP_GFX_VIEW_RTV);
        }
    WP_BARRIER_END
}

static WP_NOINLINE void __stdcall gfx_hook_create_dsv(void* dev, void* res,
        const struct D3D12_DEPTH_STENCIL_VIEW_DESC* desc, usize dest) {
    WP_BARRIER_BEGIN
        if (g_real_create_dsv) g_real_create_dsv(dev, res, desc, dest);
        // Same reasoning as the RTV hook above, and for the same reason the view
        // map is gone: the resource is an argument here, not a lookup. Gated on
        // `res` alone for the same reason, and because there is no status to
        // check.
        if (res) {
            // Same: no foreign call. The GetDesc fallback refuses.
            gfx_census_record_creation(res, desc ? desc->Format : 0u,
                                       WP_GFX_VIEW_DSV);
            // And the same descriptor pairing, for the same reason: the bind hook
            // receives the depth-stencil handle by pointer and has to turn it into
            // this resource, and this call is where that fact exists.
            gfx_desc_record(dest, res, desc ? desc->Format : 0u,
                            WP_GFX_VIEW_DSV);
        }
    WP_BARRIER_END
}

// OMSetRenderTargets: the census's trigger. One call per render pass, so this
// is the hot path - it runs a couple of dozen times a frame, and everything in
// it is a pointer compare except the once-per-resource GetDesc.
// REMOVED 2026-10-01: WP_OMSETRT_FN was the 4-argument RTV-pointer overload,
// but slot 46 of ID3D12GraphicsCommandListVtbl is the 5-argument
// descriptor-handle overload. Forwarding 4 arguments to a 5-argument function
// bound a stack-garbage depth descriptor and removed the device. The type is
// gone with the hook that used it - see gfx_patch_command_list for the full
// reason and for why the census is suspended.



// The forward patch. Command lists are created by the engine through
// ID3D12Device::CreateCommandList, and discovering them is how the census would
// have reached OMSetRenderTargets. THE PATCH IS SUSPENDED - it is not applied,
// and the command list's vtable is left exactly as the driver built it. The
// lists themselves belong to the game and are only ever read. See the definition
// below for why, and for the SDK evidence.
static void gfx_patch_command_list(void* cl);


// SUSPENDED. The hook this replaces removed the device on 2026-10-01, and the
// reason is an SDK fact rather than a guess. Slot 46 of
// ID3D12GraphicsCommandListVtbl is:
//
//   void (STDMETHODCALLTYPE *OMSetRenderTargets)(
//       ID3D12GraphicsCommandList * This,
//       UINT NumRenderTargetDescriptors,
//       const D3D12_CPU_DESCRIPTOR_HANDLE *pRenderTargetDescriptors,
//       BOOL RTsSingleHandleToDescriptorRange,
//       const D3D12_CPU_DESCRIPTOR_HANDLE *pDepthStencilDescriptor);
//
// FIVE parameters. The old hook was declared with FOUR - (cl, nrtv, rts, dsv) -
// which is the other, RTV-pointer overload: an inline convenience on the
// interface rather than a vtable entry. The engine therefore called a
// four-argument function with five arguments. The BOOL at R9 was read as a
// depth-stencil POINTER and only four arguments were forwarded, so the real
// function bound a stack-garbage depth descriptor on a live render pass.
// Device removal, immediately after install.
//
// It could not have worked even with the arity corrected: this overload binds
// CPU DESCRIPTOR HANDLES, not ID3D12RenderTargetView pointers. The census
// resolved views through a map keyed on the view POINTER, published by
// CreateRenderTargetView, so it could never match. The crash log says so: the
// first call emitted 'unresolved view 0x...' and zero census lines, right
// before the device went. Resolving a descriptor handle to its view needs the
// descriptor-heap base plus the handle's offset - SetDescriptorHeaps and
// arithmetic - not a view-pointer map. That is a different design, and it is
// not being attempted while this one takes the game down.
//
// The device and queue hooks stay: they are correct and cost nothing.
// ---------------------------------------------------------------------------
// DISPATCH READINESS, SECOND HALF - the COMMAND LIST's slots.
//
// The device-slot report is only half the question. wp_gfx_dispatch also calls
// seven methods on the command list: Dispatch itself, SetDescriptorHeaps,
// SetPipelineState, the compute root signature / descriptor table / CBV / SRV
// / UAV setters. Those are slots on a DIFFERENT object, and a different object
// is exactly what an interposing layer is most likely to wrap - ReShade has to
// wrap command lists, because injecting its own work means recording into them.
//
// So a device that is perfectly reachable tells you nothing about whether the
// pass can dispatch, and reporting only the device half would let a boot read as
// "the feature can run" when the dispatch would have been refused at its first
// call. Both halves are reported, and neither is inferred from the other.
//
// Indistinguishable on purpose from the device classifier above: same shape,
// same wording, same test. A reader who has learned one has learned both.
struct WpGfxDispatchClSlot { const char* what; u32 index; };
static const struct WpGfxDispatchClSlot k_dispatch_cl_slots[] = {
    { "SetDescriptorHeaps",              WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETDESCRIPTORHEAPS },
    { "SetPipelineState",                WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETPIPELINESTATE },
    { "SetComputeRootSignature",         WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTSIGNATURE },
    { "SetComputeRootDescriptorTable",   WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTDESCRIPTORTABLE },
    { "SetComputeRootConstantBufferView", WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTCONSTANTBUFFERVIEW },
    { "SetComputeRootShaderResourceView", WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTSHADERRESOURCEVIEW },
    { "SetComputeRootUnorderedAccessView", WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTUNORDEREDACCESSVIEW },
    { "Dispatch",                        WP_IDX_ID3D12GRAPHICSCOMMANDLIST_DISPATCH },
};

u32 wp_gfx_dispatch_cl_slots_ready(void* cl, u32* out_total) {
    if (out_total) *out_total = 0u;
    if (!cl) return 0u;
    void** vt = *(void***)cl;
    if (!vt) return 0u;
    u32 ready = 0u, total = 0u;
    for (u32 i = 0; i < sizeof(k_dispatch_cl_slots) / sizeof(k_dispatch_cl_slots[0]); ++i) {
        ++total;
        if (wp_gfx_slot_ptr_ok(vt[k_dispatch_cl_slots[i].index])) ++ready;
    }
    if (out_total) *out_total = total;
    return ready;
}

static void gfx_report_command_list_readiness(void* cl) {
    u32 total = 0u;
    u32 ready = wp_gfx_dispatch_cl_slots_ready(cl, &total);
    if (!cl || !total) return;
    void** vt = *(void***)cl;
    u32 refused = 0u;
    for (u32 i = 0; i < sizeof(k_dispatch_cl_slots) / sizeof(k_dispatch_cl_slots[0]); ++i) {
        void* fn = vt[k_dispatch_cl_slots[i].index];
        char modname[WP_GFX_MODNAME_MAX];
        gfx_module_basename(fn, modname, (u32)sizeof modname);
        if (wp_gfx_slot_ptr_ok(fn)) {
            wp_logf("%sdispatch-ready (command list): %s slot %u -> %p in %s",
                    WP_GFX_LOG_TAG, k_dispatch_cl_slots[i].what,
                    k_dispatch_cl_slots[i].index, fn, modname);
            continue;
        }
        ++refused;
        wp_logf("%sNOT dispatch-ready (command list): %s slot %u -> %p in %s - "
                "the guard refuses this. A reachable DEVICE does not imply a "
                "reachable command list, and an interposing layer wraps command "
                "lists before it wraps devices, because injecting work means "
                "recording into them.",
                WP_GFX_LOG_TAG, k_dispatch_cl_slots[i].what,
                k_dispatch_cl_slots[i].index, fn, modname);
    }
    wp_logf("%scommand-list dispatch readiness: %u of %u slot(s). %s",
            WP_GFX_LOG_TAG, ready, total,
            refused ? "THE PASS CANNOT DISPATCH on this list."
                    : "Every slot the pass needs is reachable on this list.");
}

// ---------------------------------------------------------------------------
// THE BIND-TIME CENSUS. Restored 2026-10-05, on the CORRECT overload, with
// descriptor-handle resolution and a refusal for every case it cannot cover.
//
// WHY THIS IS NOT THE 2026-10-01 HOOK, and the difference is three facts, each
// of which the previous version got wrong:
//
//  1. THE OVERLOAD. Slot 46 of ID3D12GraphicsCommandListVtbl is the
//     FIVE-parameter descriptor-handle overload, quoted in full in the block
//     comment above. The old hook was typed with FOUR - the other overload, the
//     inline RTV-pointer convenience the SDK provides on the interface rather
//     than in the vtable. The engine called a four-argument function with five
//     arguments, the BOOL at R9 was read as a depth-stencil pointer, and only
//     four arguments were forwarded. The hook below is typed with five and
//     forwards five, in the SDK's order, untouched.
//
//  2. THE LOOKUP. The old hook resolved a view by looking up the map published
//     by CreateRenderTargetView, keyed on the VIEW POINTER. This overload binds
//     CPU DESCRIPTOR HANDLES, and a handle is not a view pointer - it is an
//     address inside a descriptor heap. There was nothing to look up, which is
//     why the 2026-10-01 log read "unresolved view 0x..." and then went silent.
//     The lookup below is keyed on the HANDLE, paired with its resource by the
//     view-creation hooks above, which is the only place that pairing exists.
//
//  3. NO INTERPRETATION OF THE ENGINE'S ARGUMENTS. Not one is reordered,
//     synthesised, defaulted or dropped. `nrtv`, the descriptor array, the BOOL
//     and the depth pointer reach the real function exactly as the engine passed
//     them. Everything this hook learns, it learns by READING them.
//
// WHAT REMAINS IMPOSSIBLE FROM USER MODE, stated here rather than discovered in a
// crash or assumed away:
//   * A descriptor handle names no resource. The CPU descriptor is a
//     D3D12_RENDER_TARGET_VIEW_DESC - format, dimension, mip, plane - and the
//     resource is behind a driver-private GPU address. So the engine must have
//     stated the pairing at view-creation time, and a descriptor this module did
//     not see written resolves to NOTHING. That logs a REFUSAL naming the handle
//     and says the descriptor was never seen written.
//   * A descriptor may be written BEFORE this module's view hooks install, or by
//     a path that does not go through ID3D12Device::CreateRenderTargetView. Same
//     outcome: a refusal, never a guess.
//   * The bound descriptor array may name a heap this module never saw bound via
//     SetDescriptorHeaps (see below). Refusal again.
//   * RTsSingleHandleToDescriptorRange: when TRUE, the single handle names a
//     CONTIGUOUS RANGE of nrtv descriptors, and slot i's descriptor is
//     base + i*stride rather than rts[i]. Honouring it is not optional - ignoring
//     it attributes every slot after the first to the wrong descriptor. So the
//     hook implements it, using the driver-reported stride, and says so.
// ---------------------------------------------------------------------------

// The heaps this module has seen BOUND to a command list, with the CPU base and
// the descriptor count for each. Recorded from SetDescriptorHeaps, which is the
// only call through which the engine hands a command list its descriptor heaps,
// and which is why no base recovery from the device is needed: the heap OBJECTS
// arrive, and the base is one guarded accessor call away.
//
// WHY THE FIELDS ARE NOT RECOVERED BY ARITHMETIC. The CPU base is whatever
// GetCPUDescriptorHandleForHeapStart says it is - a heap method, so it is the
// driver's own answer. Never a computed offset into a guessed allocation, and never
// the heap's own address. The Type and NumDescriptors come from the engine's own
// CreateDescriptorHeap argument, for the reason set out at the heap-desc map below.
//
// Capacity 256: a renderer binds a handful of heaps, and this table is only
// appended to by SetDescriptorHeaps, which is rare. A full table is ANNOUNCED
// rather than silently dropping the newest heap - see g_heap_full in the dump.
#define WP_GFX_HEAP_SLOTS 256u
struct WpGfxHeapRec {
    void* heap;        // ID3D12DescriptorHeap*, NULL = empty
    usize cpu_base;    // GetCPUDescriptorHandleForHeapStart(heap).ptr
    u32   num;         // NumDescriptors, from the engine's CreateDescriptorHeap call
    u32   type;        // D3D12_DESCRIPTOR_HEAP_TYPE, from that same call
    u32   stride;      // driver-reported increment for that type; 0 = unknown
    // WHICH REFUSALS HAVE ALREADY BEEN LOGGED for this heap, as bits, so a refusal
    // that persists is named ONCE rather than on every SetDescriptorHeaps call.
    //
    // Load-bearing rather than cosmetic: the engine binds descriptor heaps many
    // times a second, so a heap whose accessor the guard refuses would otherwise
    // write the identical line at that rate - the 74 MB defect the GetDesc refusal
    // throttle was added for, arriving through a second door. The COUNTS are always
    // moved (g_t_bind_refused, g_t_heap_nodesc); only the writing is suppressed.
    u32   reported;    // bit 0 base refused, bit 1 descriptor unknown,
                       // bit 2 zero base/num/stride
};
static struct WpGfxHeapRec g_heaps[WP_GFX_HEAP_SLOTS];
static volatile u32 g_heap_n;
static volatile u32 g_heap_full;
// Heaps the engine bound whose DESCRIPTOR this module never saw, so no base and no
// bounds check are possible. Every handle naming such a heap is REFUSED. Counted
// apart from g_t_bind_refused because it is a different cause with a different fix:
// the CreateDescriptorHeap hook did not install, or the heap predates it. A boot
// that hits this should say so rather than report a bare refusal count whose cause
// a reader cannot name.
static volatile u32 g_t_heap_nodesc;
// Heaps whose CPU base could not be recovered: the accessor slot refused by the
// guard, or the driver answered with a zero base, count or stride. Every handle
// naming such a heap is UNRESOLVED. Separate from g_t_heap_nodesc because the two
// have different causes and different fixes - one means the create hook never saw
// the heap, the other means the heap's own accessor could not be called - and a
// reader handed one combined number cannot tell which they are looking at.
static volatile u32 g_t_heap_nobase;
// The stride for each heap TYPE, cached once from the driver. Indexed by the
// heap's own Type, because CBV_SRV_UAV and RTV descriptors are different sizes on
// some configurations and using the wrong one is how a descriptor table ends up
// writing over its neighbour - the reason gfx_make_runtime asks the driver rather
// than assuming (see its srv_stride comment).
static u32 g_stride_by_type[4];

static u32 gfx_heap_slot(void* heap) {
    u64 x = (u64)(usize)heap;
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a90dec9ULL;
    x ^= x >> 33;
    return (u32)x & (WP_GFX_HEAP_SLOTS - 1u);
}

// The stride for a heap type, from the driver, asked at most once per type.
// Returns 0 on any refusal, and the caller treats 0 as "cannot resolve" - which
// is the whole contract: a zero stride must never be used as a divisor.
static u32 gfx_heap_stride(void* dev, u32 type) {
    if (type >= 4u) return 0u;
    u32 s = __atomic_load_n(&g_stride_by_type[type], __ATOMIC_RELAXED);
    if (s) return s;
    if (!dev) return 0u;
    WP_DEV_DESCHINCREMENT_FN inc = (WP_DEV_DESCHINCREMENT_FN)
        dev_slot(dev, WP_IDX_ID3D12DEVICE_GETDESCRIPTORHANDLEINCREMENTSIZE);
    // Guarded like every other foreign vtable call in this module, and for the
    // same reason: this pointer came out of a vtable this module does not own.
    if (!wp_gfx_slot_ptr_ok((void*)inc)) {
        wp_logf("%sGUARD REFUSED ID3D12Device::GetDescriptorHandleIncrementSize - "
                "slot %u holds %p. A bound descriptor heap of type %u cannot have "
                "its stride recovered, so handles naming it will be REFUSED rather "
                "than resolved with a guessed divisor.",
                WP_GFX_LOG_TAG,
                (u32)WP_IDX_ID3D12DEVICE_GETDESCRIPTORHANDLEINCREMENTSIZE,
                (void*)inc, type);
        return 0u;
    }
    s = inc(dev, type);
    if (!s) {
        wp_logf("%sREFUSED - the driver reported a zero descriptor stride for heap "
                "type %u. Every handle naming such a heap is refused.",
                WP_GFX_LOG_TAG, type);
        return 0u;
    }
    __atomic_store_n(&g_stride_by_type[type], s, __ATOMIC_RELAXED);
    return s;
}

// Records one heap the engine BOUND to a command list, together with everything
// the bounds check needs: the CPU base, the descriptor count, and the stride.
//
// THE TYPE AND THE COUNT COME FROM THE ENGINE'S OWN CreateDescriptorHeap CALL, not
// from ID3D12DescriptorHeap::GetDesc, and that choice is forced rather than
// preferred. GetDesc would be the obvious source and there is a second reason to
// avoid it beyond the obvious one: this module has NO WP_IDX_ macro for it. The
// generated index (src/generated/w27_vtable_index.h) carries
// GetCPUDescriptorHandleForHeapStart and GetGPUDescriptorHandleForHeapStart for
// this interface and nothing else, so reading GetDesc would mean hand-typing a
// slot index - which is exactly what gate G2 exists to forbid, and what produced
// the 2026-10-01 device removal.
//
// The engine's own call is better anyway, and for the same reason the resdesc map
// takes its descriptor from CreateCommittedResource rather than from GetDesc: the
// descriptor is a by-value ARGUMENT of a method this module already forwards, so
// reading it costs no foreign vtable dereference and assumes no ABI beyond the
// call being forwarded anyway.
//
// So CreateDescriptorHeap is hooked as well, and it records (heap -> type, count)
// the moment the heap exists. This function then only has to supply the CPU base,
// which genuinely does require the heap's own accessor.
//
// The base is obtained from GetCPUDescriptorHandleForHeapStart, a heap method -
// never computed as an offset into a guessed allocation and never taken to be the
// heap's own address.
//
// WHY A FAILURE LEAVES THE RECORD PRESENT BUT UNUSABLE. base 0 / num 0 means every
// handle naming this heap is refused by gfx_handle_resolve, which is the honest
// outcome. It is not deleted, because heaps are bound repeatedly and a one-shot
// refusal would then be permanent for no reason.
//
// ---- the heap-descriptor map: (heap -> type, NumDescriptors) ----------------
// Taken from the ENGINE'S OWN CreateDescriptorHeap argument, and the reason is
// forced rather than preferred: this module has NO WP_IDX_ macro for
// ID3D12DescriptorHeap::GetDesc. The generated index carries only
// GetCPUDescriptorHandleForHeapStart and GetGPUDescriptorHandleForHeapStart for
// that interface, so reading GetDesc would mean hand-typing a slot index - exactly
// what gate G2 forbids and what produced the 2026-10-01 device removal. The
// descriptor is an argument of a call this module forwards anyway, so reading it
// costs no foreign vtable dereference at all.
//
// Separate from g_heaps because it is written at CREATION and read at BIND, and
// because a heap can exist before this module ever sees it bound. A heap in this
// table with no entry in g_heaps is a heap whose base has not been recovered yet,
// which is a different fact from a heap that does not exist.
#define WP_GFX_HEAPDESC_SLOTS 256u
struct WpGfxHeapDescRec {
    void* heap;        // ID3D12DescriptorHeap*, NULL = empty
    u32   type;        // D3D12_DESCRIPTOR_HEAP_TYPE
    u32   num;         // NumDescriptors
};
static struct WpGfxHeapDescRec g_heapdesc[WP_GFX_HEAPDESC_SLOTS];
static volatile u32 g_heapdesc_n;

static u32 gfx_heapdesc_slot(void* heap) {
    u64 x = (u64)(usize)heap;
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a90dec9ULL;
    x ^= x >> 33;
    return (u32)x & (WP_GFX_HEAPDESC_SLOTS - 1u);
}

// Replaces on a pointer match, for the same reason gfx_resdesc_record does: a heap
// recreated at a recycled address would otherwise leave the old count in place.
static void gfx_heapdesc_record(void* heap, u32 type, u32 num) {
    if (!heap) return;
    const u32 mask = WP_GFX_HEAPDESC_SLOTS - 1u;
    u32 i = gfx_heapdesc_slot(heap);
    u32 free_slot = WP_GFX_HEAPDESC_SLOTS;
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        void* cur = g_heapdesc[i].heap;
        if (cur == heap) {
            g_heapdesc[i].type = type;
            g_heapdesc[i].num  = num;
            gfx_census_unlock();
            return;
        }
        if (cur == WP_NULL) {
            if (free_slot == WP_GFX_HEAPDESC_SLOTS) free_slot = i;
            break;
        }
        i = (i + 1u) & mask;
    }
    if (free_slot == WP_GFX_HEAPDESC_SLOTS) {
        gfx_census_unlock();
        __atomic_add_fetch(&g_t_heap_nodesc, 1u, __ATOMIC_RELAXED);
        return;
    }
    g_heapdesc[free_slot].heap = heap;
    g_heapdesc[free_slot].type = type;
    g_heapdesc[free_slot].num  = num;
    __atomic_add_fetch(&g_heapdesc_n, 1u, __ATOMIC_RELAXED);
    gfx_census_unlock();
}

static BOOL gfx_heap_desc_find(void* heap, u32* out_type, u32* out_num) {
    if (out_type) *out_type = 0u;
    if (out_num)  *out_num  = 0u;
    if (!heap) return WP_FALSE;
    // Whole-table walk, not `i < g_heapdesc_n`: this table is open-addressed, so an
    // entry sits wherever its key hashed and the count is not a usable bound. Same
    // defect and same fix as the heap scans further down - a loop bound that reads
    // as "the driver gave me nothing" while the answer was sitting at index 40.
    gfx_census_lock();
    BOOL found = WP_FALSE;
    for (u32 i = 0; i < WP_GFX_HEAPDESC_SLOTS; ++i) {
        if (g_heapdesc[i].heap == heap) {
            if (out_type) *out_type = g_heapdesc[i].type;
            if (out_num)  *out_num  = g_heapdesc[i].num;
            found = WP_TRUE;
            break;
        }
    }
    gfx_census_unlock();
    return found;
}

// CreateDescriptorHeap, intercepted ONLY to copy out the descriptor the caller
// already supplied. Same shape and same reason as the CreateCommittedResource hook
// above: the data comes from the engine's own stack, so there is no foreign vtable
// call for the guard to refuse and no ABI assumed beyond the call being forwarded.
//
// The signature is the SDK's (Windows Kits 10.0.26100.0 d3d12.h:9039):
//
//   virtual HRESULT STDMETHODCALLTYPE CreateDescriptorHeap(
//       const D3D12_DESCRIPTOR_HEAP_DESC *pDescriptorHeapDesc,
//       REFIID riid,
//       _COM_Outptr_ void **ppvHeap) = 0;
//
// HRESULT RETURNED UNCHANGED, which the 2026-10-02 crash write-up is entirely
// about: a hook that computes a status and drops it leaves the engine reading
// whatever happened to be in RAX.
typedef HRESULT (__stdcall* WP_DEV_CREATEDESCHEAP_HOOK_FN)(void* dev,
    const struct D3D12_DESCRIPTOR_HEAP_DESC* desc, const WpGuid* riid, void** out);
WP_DEV_CREATEDESCHEAP_HOOK_FN g_real_create_descheap;

WP_NOINLINE HRESULT __stdcall gfx_hook_create_descheap(void* dev,
        const struct D3D12_DESCRIPTOR_HEAP_DESC* desc, const WpGuid* riid,
        void** out) {
    // Declared outside the barrier because the macro's opening token expands to
    // __try, so anything declared inside is out of scope at the return below.
    volatile HRESULT hr = WP_D3D12_E_FAIL;
    WP_BARRIER_BEGIN
        // Every argument forwarded, in the SDK's order, untouched.
        hr = g_real_create_descheap ? g_real_create_descheap(dev, desc, riid, out)
                                    : WP_D3D12_E_FAIL;
        // Recorded on SUCCESS ONLY, so a failed creation never puts a half-built
        // heap in the table. The out-parameter is dereferenced here, which is a
        // reason the whole body is inside the barrier.
        if (hr >= 0 && out && *out && desc) {
            gfx_heapdesc_record(*out, desc->Type, desc->NumDescriptors);
        }
    WP_BARRIER_END
    return hr;
}

// Claims one refusal bit for a heap and returns WP_TRUE the FIRST time only, so the
// caller writes one line per cause per heap rather than one per call.
//
// The bit is claimed under the census lock; the COUNT is the caller's to move. That
// split is the whole point: every refusal is counted, and the sentence naming it is
// written once. A reader who counts refusal lines must never be told those lines
// ARE the count - that is exactly what the 2026-10-01 summary did, printing "0
// slot-guard refusal(s)" directly beneath 614,607 lines that each said the guard
// had refused.
static BOOL gfx_heap_report_once(void* heap, u32 bit) {
    const u32 mask = WP_GFX_HEAP_SLOTS - 1u;
    u32 i = gfx_heap_slot(heap);
    BOOL first = WP_FALSE;
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        if (g_heaps[i].heap == heap) {
            if (!(g_heaps[i].reported & bit)) {
                g_heaps[i].reported |= bit;
                first = WP_TRUE;
            }
            break;
        }
        if (g_heaps[i].heap == WP_NULL) break;
        i = (i + 1u) & mask;
    }
    gfx_census_unlock();
    return first;
 }

static void gfx_heap_record(void* dev, void* heap) {
    if (!heap) return;
    u32 type = 0u, num = 0u;
    BOOL known = gfx_heap_desc_find(heap, &type, &num);

    const u32 mask = WP_GFX_HEAP_SLOTS - 1u;
    u32 i = gfx_heap_slot(heap);
    u32 free_slot = WP_GFX_HEAP_SLOTS;
    BOOL exists = WP_FALSE;
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        void* cur = g_heaps[i].heap;
        if (cur == heap) {
            // Already present. If its base is already recovered there is nothing
            // to add and returning here is what keeps SetDescriptorHeaps - which the
            // engine calls repeatedly - from doing the accessor work every time.
            // If the base is MISSING, a previous attempt was refused, so fall
            // through and retry rather than giving up: heaps are bound over and
            // over, and a one-shot refusal would otherwise be permanent for no
            // reason. `exists` stops the insert below from placing a SECOND row
            // for the same heap, which is the bug an unconditional break here
            // would introduce.
            exists = WP_TRUE;
            if (g_heaps[i].cpu_base) {
                gfx_census_unlock();
                return;
            }
            break;
        }
        if (cur == WP_NULL) {
            if (free_slot == WP_GFX_HEAP_SLOTS) free_slot = i;
            break;
        }
        i = (i + 1u) & mask;
    }
    if (!exists) {
        if (free_slot == WP_GFX_HEAP_SLOTS) {
            gfx_census_unlock();
            __atomic_store_n(&g_heap_full, 1u, __ATOMIC_RELAXED);
            return;
        }
        g_heaps[free_slot].heap     = heap;
        g_heaps[free_slot].cpu_base = 0u;
        g_heaps[free_slot].num      = 0u;
        g_heaps[free_slot].type     = 0u;
        g_heaps[free_slot].stride   = 0u;
        g_heaps[free_slot].reported = 0u;
    }
    gfx_census_unlock();

    // ONE refusal line per cause per heap, ever. The count moves every time; the
    // sentence is written once. See the `reported` field for why that split is the
    // one that matters - the engine rebinds heaps many times a second, and a
    // persistent refusal repeated at that rate is how the 2026-10-01 boot produced
    // 614,607 identical lines.
    if (!known) {
        __atomic_add_fetch(&g_t_heap_nodesc, 1u, __ATOMIC_RELAXED);
        if (gfx_heap_report_once(heap, 1u)) {
            wp_logf("%sbind-census REFUSED heap %p - this module never saw the engine "
                    "CREATE it, so its Type and NumDescriptors are unknown, no CPU "
                    "base can be bounds-checked, and every handle naming it is "
                    "UNRESOLVED. The usual cause is the CreateDescriptorHeap hook not "
                    "having installed, or the heap predating it. Counted, not "
                    "repeated: see the \"bind-time\" summary line.",
                    WP_GFX_LOG_TAG, heap);
        }
        return;   // nothing more can be learned here; resolution will refuse
    }

    // GetCPUDescriptorHandleForHeapStart: RETURNS BY VALUE under the SDK branch
    // this module compiles (_MSC_VER || !_WIN32), so the handle comes back in RAX
    // and there is NO out-parameter. See the W36-01 note in d3d12.h - the same
    // mistake made there (declared (heap, out)) left the base at zero and every
    // descriptor counted from NULL. WP_HEAP_CPUH_FN is the corrected declaration
    // and is the one used here.
    WP_HEAP_CPUH_FN cpu_fn = (WP_HEAP_CPUH_FN)
        (*(void***)heap)[WP_IDX_ID3D12DESCRIPTORHEAP_GETCPUDESCRIPTORHANDLEFORHEAPSTART];
    if (!wp_gfx_slot_ptr_ok((void*)cpu_fn)) {
        __atomic_add_fetch(&g_t_heap_nobase, 1u, __ATOMIC_RELAXED);
        if (gfx_heap_report_once(heap, 1u)) {
            wp_logf("%sbind-census REFUSED heap %p - "
                    "GetCPUDescriptorHandleForHeapStart (slot %u) holds %p, so no "
                    "handle naming this heap can be turned into an index and every "
                    "binding through it is UNRESOLVED. Counted, not repeated.",
                    WP_GFX_LOG_TAG, heap,
                    (u32)WP_IDX_ID3D12DESCRIPTORHEAP_GETCPUDESCRIPTORHANDLEFORHEAPSTART,
                    (void*)cpu_fn);
        }
        return;
    }
    struct D3D12_CPU_DESCRIPTOR_HANDLE base = cpu_fn(heap);
    u32 stride = gfx_heap_stride(dev, type);

    if (!base.ptr || !num || !stride) {
        // NAMED RATHER THAN ABSORBED, because each of these makes the offset
        // arithmetic meaningless and proceeding with any of them would attribute
        // descriptors to resources that were never bound - a wrong answer rather
        // than a missing one, which is the failure this whole module exists to
        // avoid. A stride of zero in particular must never reach a divisor.
        __atomic_add_fetch(&g_t_heap_nobase, 1u, __ATOMIC_RELAXED);
        if (gfx_heap_report_once(heap, 4u)) {
            wp_logf("%sbind-census REFUSED heap %p - cpu_base=%p num_descriptors=%u "
                    "stride=%u type=%u. Any of those being zero makes the offset "
                    "arithmetic meaningless, so every handle naming this heap is "
                    "UNRESOLVED rather than resolved against a guess. Counted, not "
                    "repeated.",
                    WP_GFX_LOG_TAG, heap, (void*)base.ptr, num, stride, type);
        }
        return;
    }

    gfx_census_lock();
    // Re-find by pointer: the table is shared and another thread may have inserted
    // between the unlock above and here. Probing again is the same discipline the
    // resdesc map uses, and it is why this write cannot land on someone else's slot.
    i = gfx_heap_slot(heap);
    for (u32 probe = 0; probe <= mask; ++probe) {
        if (g_heaps[i].heap == heap) {
            g_heaps[i].cpu_base = base.ptr;
            g_heaps[i].num      = num;
            g_heaps[i].type     = type;
            g_heaps[i].stride   = stride;
            break;
        }
        if (g_heaps[i].heap == WP_NULL) break;
        i = (i + 1u) & mask;
    }
    gfx_census_unlock();

    wp_logf("%sbind-census: descriptor heap %p recorded - cpu_base=%p "
            "num_descriptors=%u type=%u stride=%u.",
            WP_GFX_LOG_TAG, heap, (void*)base.ptr, num, type, stride);
 }

// The stride of whichever recorded heap CONTAINS `handle`, or 0 when no heap does.
// This exists so the RTsSingleHandleToDescriptorRange path can step from a resolved
// base handle to slot i's descriptor without re-deriving which heap it came from -
// a second, independent heap search would be a second place for the two to
// disagree.
//
// WHY THE SCAN IS OVER THE WHOLE TABLE AND NOT OVER g_heap_n. g_heap_n counts
// ENTRIES; under open addressing an entry sits wherever its key hashed, so the
// third heap recorded can be at index 40 while g_heap_n is 3. Scanning i < n would
// find an empty prefix, report "no heap contains this handle", and refuse every
// binding in the session - a refusal storm produced by a loop bound, which is
// precisely the kind of bug that reads as a driver problem.
static u32 gfx_bind_stride_of(usize handle) {
    gfx_census_lock();
    for (u32 i = 0; i < WP_GFX_HEAP_SLOTS; ++i) {
        struct WpGfxHeapRec* h = &g_heaps[i];
        if (!h->heap || !h->cpu_base || !h->stride) continue;
        if (handle < h->cpu_base) continue;
        if (((handle - h->cpu_base) % (usize)h->stride) != 0u) continue;
        u32 idx = (u32)((handle - h->cpu_base) / (usize)h->stride);
        if (idx >= h->num) continue;
        u32 st = h->stride;
        gfx_census_unlock();
        return st;
    }
    gfx_census_unlock();
    return 0u;
}

// Bind-census counters. Declared here, ABOVE gfx_handle_resolve, because that
// function is what increments `refused` on both of its refusal paths and
// C++ will not accept a use above the declaration. They sit with the other
// module counters for the same reason g_lists_patched moved up: one place that
// defines them, ahead of every reader.
//
// `refused` is incremented ONLY inside gfx_handle_resolve. The hook sites that
// call it must NOT increment again - one failed handle contributing twice makes
// the summary print a refusal count larger than the number of attempts, which
// reads as an engine fault rather than a bound this module could not resolve.
static volatile u32 g_t_bind_resolved;
static volatile u32 g_t_bind_refused;
static volatile u32 g_t_bind_refuse_logged;

// Turns a CPU descriptor handle into (resource, view_format, kind) by locating the
// heap that contains it, bounds-checking the offset, and looking the handle up.
//
// THE BOUNDS CHECK IS NOT OPTIONAL AND NOT DECORATIVE. Without it a handle is just
// an integer from the engine's stack, and the map lookup would happily return
// whatever association this module recorded for that ADDRESS - which for a handle
// that is not a descriptor at all is a confident wrong resource, the exact failure
// the census exists to prevent. So the order is fixed: find the heap, verify the
// handle lies inside it, verify the resulting index is below NumDescriptors, and
// only then look anything up.
//
// `out_index` receives the descriptor index when one was computed, purely so the
// refusal log can name it. It is not used to address anything.
static BOOL gfx_handle_resolve(usize handle, struct WpGfxDescEntry* out,
                               u32* out_index) {
    if (out_index) *out_index = 0u;
    if (!handle || !out) return WP_FALSE;
    // Scans the WHOLE table, for the same reason gfx_bind_stride_of does: g_heap_n
    // counts entries and open addressing scatters them, so `i < n` would walk an
    // empty prefix and refuse every binding in the session. An empty slot is skipped
    // by its NULL heap pointer, so the full walk costs a compare per slot and no
    // false answers.
    gfx_census_lock();
    for (u32 i = 0; i < WP_GFX_HEAP_SLOTS; ++i) {
        struct WpGfxHeapRec* h = &g_heaps[i];
        if (!h->heap || !h->cpu_base || !h->num || !h->stride) continue;
        // Below the base is not in this heap. Unsigned, so this also rejects the
        // underflow case that a subtraction would otherwise wrap into range.
        if (handle < h->cpu_base) continue;
        usize off = handle - h->cpu_base;
        // A descriptor sits on a stride boundary. A handle between two of them is
        // not a descriptor this heap ever handed out, and treating it as one is
        // how a census starts reporting addresses nobody bound.
        if (off % (usize)h->stride) continue;
        u32 idx = (u32)(off / (usize)h->stride);
        if (idx >= h->num) continue;               // THE bounds check
        gfx_census_unlock();
        if (out_index) *out_index = idx;
        // A handle that is inside a heap, on a stride boundary and below
        // NumDescriptors can STILL be unresolvable: this module may not have
        // recorded the descriptor written there. That is a refusal, and it is
        // counted HERE rather than by each caller - the callers count too, and
        // double counting would report a refusal rate above 100%.
        if (gfx_desc_find(handle, out)) return WP_TRUE;
        __atomic_add_fetch(&g_t_bind_refused, 1u, __ATOMIC_RELAXED);
        return WP_FALSE;
    }
    gfx_census_unlock();
    // No heap contains this handle at all: before SetDescriptorHeaps ran, or
    // after the heap hook was refused, or from a heap this module never saw.
    // Counted here for the same reason as above - one place that decides, one
    // place that accounts.
    __atomic_add_fetch(&g_t_bind_refused, 1u, __ATOMIC_RELAXED);
    return WP_FALSE;
}

// SetDescriptorHeaps: the ONLY way a command list is told which descriptor heaps
// it may bind from, and therefore the only place this module learns the heap
// objects the engine actually uses. It also arrives as arguments rather than
// being inferred, which is what makes the heap-base recovery above a lookup
// instead of a reconstruction.
//
// FORWARDED FIRST AND UNTOUCHED, like every other hook in this file. The heap array
// is the ENGINE's, and its count is the engine's; both reach the real function
// exactly as given.
typedef void (__stdcall* WP_CL_SETHEAPS_FN)(void* cl, u32 n, void* const* heaps);
static WP_CL_SETHEAPS_FN g_real_set_heaps;
static volatile u32 g_t_setheaps;

static WP_NOINLINE void __stdcall gfx_hook_set_heaps(void* cl, u32 n,
                                                    void* const* heaps) {
    WP_BARRIER_BEGIN
        if (g_real_set_heaps) g_real_set_heaps(cl, n, heaps);
        // Everything after the forward is observation. The barrier wraps it all
        // because the two accessor calls in gfx_heap_record dereference memory this
        // module does not own - the heap's vtable and the driver's descriptor -
        // on the game's own threads.
        __atomic_add_fetch(&g_t_setheaps, 1u, __ATOMIC_RELAXED);
        // The count is the engine's and is clamped before any walk over it, the
        // same reason the OMSetRenderTargets hook clamps its own: an unbounded walk
        // over a foreign count is this module's most dangerous line.
        u32 k = n;
        if (k > WP_GFX_MAX_RT_SLOTS) k = WP_GFX_MAX_RT_SLOTS;
        for (u32 i = 0; i < k; ++i) {
            if (heaps && heaps[i]) gfx_heap_record(g_device, heaps[i]);
        }
    WP_BARRIER_END
}

// OMSetRenderTargets, the FIVE-parameter descriptor-handle overload at slot 46.
// Quoted from the SDK above; the parameter list here is that signature exactly.
//
// `rts` is an ARRAY of handles - one per bound render target - and `ds` is a
// POINTER to a single handle, or NULL when the pass binds no depth target. Both
// are read, never written: the engine's descriptors are the engine's.
typedef void (__stdcall* WP_CL_OMSETRT_FN)(void* cl, u32 nrtv,
    const struct D3D12_CPU_DESCRIPTOR_HANDLE* rts, u32 single_range,
    const struct D3D12_CPU_DESCRIPTOR_HANDLE* ds);
static WP_CL_OMSETRT_FN g_real_omsetrt;

// One refusal line, capped. The count is ALWAYS moved; only the writing is
// capped. This is the same rule WP_GFX_REFUSE_LOG_MAX applies to the GetDesc
// refusals and for the same reason - a vtable and a handle set are shared by every
// object of their kind, so a persistent refusal repeats verbatim, and 614,607
// identical lines bury every other line in the file.
#define WP_GFX_BIND_REFUSE_LOG_MAX 8u

// Records ONE bound target into the EXISTING census table. No parallel structure:
// the entry is the same WpGfxCensusEntry, published through the same
// wp_gfx_census_publish, and the per-resource line is the same shape - only `slot`
// and `nrtv` now carry real values instead of the creation-time sentinels.
//
// The descriptor is resolved to a resource FIRST and the resource's descriptor is
// taken from the creation-time map, so this path never calls GetDesc and never
// touches a resource vtable. A resource the map does not hold is a REFUSAL, not a
// fallback: the alternative is the call wave 35 removed because it wrote 56 bytes
// over a live resource.
static void gfx_census_record_bind(void* resource, u32 view_format, u32 kind,
                                   u32 slot, u32 nrtv) {
    if (!resource) return;
    struct D3D12_RESOURCE_DESC rd = {0};
    if (!gfx_resdesc_find(resource, &rd)) {
        __atomic_add_fetch(&g_t_bind_refused, 1u, __ATOMIC_RELAXED);
        u32 n = __atomic_add_fetch(&g_t_bind_refuse_logged, 1u, __ATOMIC_RELAXED);
        if (n <= WP_GFX_BIND_REFUSE_LOG_MAX) {
            wp_logf("%sbind-census REFUSED - res=%p is bound at slot %u of %u but "
                    "the creation-time descriptor map does not hold it, so this "
                    "target's format and size are UNKNOWN. It was NOT described and "
                    "no vtable was read. GetDesc is never called here.",
                    WP_GFX_LOG_TAG, resource, slot, nrtv);
        }
        return;
    }
    struct WpGfxCensusEntry e = {0};
    e.resource     = resource;
    e.width        = (u32)rd.Width;
    e.height       = (u32)rd.Height;
    e.format       = (u32)rd.Format;
    e.samples      = (u32)rd.SampleDesc.Count;
    e.flags        = (u32)rd.Flags;
    e.dimension    = (u32)rd.Dimension;
    e.mip_levels   = (u32)rd.MipLevels;
    e.array_size   = (u32)rd.DepthOrArraySize;
    e.view_format  = view_format;
    e.slot         = slot;
    e.nrtv         = nrtv;
    e.kind         = kind;
    // rc 1 = a new row; rc 3 = an existing row seen at a slot it had not occupied
    // before. Both are worth a line, and the second is the ONLY way a resource
    // already described at creation time ever stops carrying slot=255 - suppressing
    // it would leave the bind-time census running and silent, which reads exactly
    // like never having run it. rc 2 (a view-format change on a row already holding
    // this slot) is deliberately NOT re-emitted here: the creation path owns that
    // line, and emitting it from both would double every view-format change.
    int rc = wp_gfx_census_publish(&e);
    if (rc > 0) gfx_census_emit(&e);
    __atomic_add_fetch(&g_t_bind_resolved, 1u, __ATOMIC_RELAXED);
}

// THE HOOK. Five parameters, in the SDK's order, forwarded untouched.
//
// WHY FORWARDING COMES FIRST here as everywhere else: a fault in the observation
// must not cost the engine its render pass. The engine's own binding has already
// been recorded by the driver by the time this hook returns either way, so
// observing first and faulting would leave the pass unbound - a wrong frame rather
// than a missing log line. Forward first, then look.
static WP_NOINLINE void __stdcall gfx_hook_omsetrt(void* cl, u32 nrtv,
        const struct D3D12_CPU_DESCRIPTOR_HANDLE* rts, u32 single_range,
        const struct D3D12_CPU_DESCRIPTOR_HANDLE* ds) {
    WP_BARRIER_BEGIN
        if (g_real_omsetrt) g_real_omsetrt(cl, nrtv, rts, single_range, ds);
        // A REAL bind, counted as one. This is what makes the summary say ACTIVE
        // rather than SUSPENDED: the condition is the counter, not a flag kept in
        // step by hand, because a hand-kept flag is one more thing that can
        // disagree with the code.
        __atomic_add_fetch(&g_t_omset, 1u, __ATOMIC_RELAXED);

        // CLAMP THE ENGINE'S COUNT before any walk over it. 8 is
        // D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; a larger count is not a licence
        // to read further into the engine's array than the API allows.
        u32 k = nrtv;
        if (k > WP_GFX_MAX_RT_SLOTS) {
            k = WP_GFX_MAX_RT_SLOTS;
            __atomic_add_fetch(&g_t_bind_refused, 1u, __ATOMIC_RELAXED);
            u32 ln = __atomic_add_fetch(&g_t_bind_refuse_logged, 1u, __ATOMIC_RELAXED);
            if (ln <= WP_GFX_BIND_REFUSE_LOG_MAX) {
                wp_logf("%sbind-census REFUSED - the engine bound %u render targets, "
                        "above the D3D12 maximum of %u. Only the first %u were read; "
                        "the rest are NOT described.",
                        WP_GFX_LOG_TAG, nrtv, (u32)WP_GFX_MAX_RT_SLOTS,
                        (u32)WP_GFX_MAX_RT_SLOTS);
            }
        }

        // RTsSingleHandleToDescriptorRange: when SET, rts[0] names a CONTIGUOUS RANGE
        // of k descriptors and slot i's is rts[0] + i*stride. Honouring it is not a
        // refinement - ignoring it attributes every slot after the first to the
        // wrong descriptor, which is a census of real addresses describing the wrong
        // resources, and it would look entirely healthy while doing it.
        //
        // The stride is resolved ONCE, before the loop, from the heap that contains
        // rts[0]. Two reasons it is hoisted rather than recomputed per slot: it is the
        // same answer every time, and a per-slot recomputation would be a second
        // place for the base resolution and the stride lookup to disagree - which is
        // how a census ends up stepping by one heap's increment through another's.
        u32 range_stride = 0u;
        if (rts && single_range && k > 0u) {
            range_stride = gfx_bind_stride_of(rts[0].ptr);
            if (!range_stride) {
                // No stride means no range. Every slot is refused rather than the
                // first being recorded and the rest guessed - a partial answer here
                // would put real slot numbers beside fabricated ones in the same log.
                __atomic_add_fetch(&g_t_bind_refused, (u32)k, __ATOMIC_RELAXED);
                u32 ln = __atomic_add_fetch(&g_t_bind_refuse_logged, 1u,
                                            __ATOMIC_RELAXED);
                if (ln <= WP_GFX_BIND_REFUSE_LOG_MAX) {
                    wp_logf("%sbind-census REFUSED - RTsSingleHandleToDescriptorRange "
                            "is set and the stride of the heap holding %p could not be "
                            "obtained, so NONE of the %u bound slots was resolved. "
                            "Guessing the increment would attribute descriptors to the "
                            "wrong resources.",
                            WP_GFX_LOG_TAG, (void*)rts[0].ptr, k);
                }
                k = 0u;
            }
        }

        for (u32 i = 0; i < k; ++i) {
            usize handle = 0u;
            if (rts) handle = single_range
                             ? (rts[0].ptr + (usize)i * (usize)range_stride)
                            : rts[i].ptr;
            // A NULL handle is not a refusal: the SDK permits it and a slot the
            // engine left unbound names no descriptor to resolve.
            if (!handle) continue;
            struct WpGfxDescEntry de;
            u32 idx = 0u;
            if (!gfx_handle_resolve(handle, &de, &idx)) {
                // The resolver already counted this refusal. Counting again here
                // would let one failed handle contribute twice to a total that
                // the census summary prints as a rate - a refusal count above the
                // attempt count, which reads as a bug in the engine rather than in
                // this module. The LOG is still emitted here, because the log is
                // throttled per cause and only this site knows the slot.
                u32 ln = __atomic_add_fetch(&g_t_bind_refuse_logged, 1u,
                                            __ATOMIC_RELAXED);
                if (ln <= WP_GFX_BIND_REFUSE_LOG_MAX) {
                    wp_logf("%sbind-census REFUSED - handle %p at RT slot %u of %u "
                            "resolved to no known descriptor. The causes are "
                            "disjoint and each is a refusal, never a guess: it lies "
                            "outside every descriptor heap this module saw bound; "
                            "its index is past that heap's NumDescriptors; its offset "
                            "is not on a descriptor boundary; or the descriptor was "
                            "written before this module's view hooks installed. "
                            "NOTHING was recorded for this target.",
                            WP_GFX_LOG_TAG, (void*)handle, i, k);
                }
                continue;
            }
            gfx_census_record_bind(de.resource, de.view_format, de.kind, i, k);
        }

        // The depth-stencil attachment. It is a POINTER to a handle, and NULL means
        // the pass binds no depth target - which is a normal state, not a refusal,
        // so it is not counted as one.
        if (ds && ds->ptr) {
            struct WpGfxDescEntry de;
            u32 idx = 0u;
            if (gfx_handle_resolve(ds->ptr, &de, &idx)) {
                gfx_census_record_bind(de.resource, de.view_format,
                    de.kind ? de.kind : (u32)WP_GFX_VIEW_DSV,
                    WP_GFX_CENSUS_SLOT_DEPTH, k);
            } else {
                // Counted by the resolver, exactly as the RT path above - see
                // that comment for why a second increment here would inflate the
                // published refusal total past the number of attempts.
                u32 ln = __atomic_add_fetch(&g_t_bind_refuse_logged, 1u,
                                            __ATOMIC_RELAXED);
                if (ln <= WP_GFX_BIND_REFUSE_LOG_MAX) {
                    wp_logf("%sbind-census REFUSED - depth handle %p resolved to no "
                            "known descriptor. NOTHING was recorded for it.",
                            WP_GFX_LOG_TAG, (void*)ds->ptr);
                }
            }
        }

        // ---- THE AO ARM POLL -------------------------------------------
        //
        // The only thing this hook does that is not census, and the last thing it
        // does, deliberately.
        //
        // WHY HERE. The poll needs three things at once and this hook is the only
        // point in the tree that has all three: the render thread, a moment when
        // the bind-time census is demonstrably live (g_t_omset was incremented by
        // a REAL bind above), and a counter to pace itself on. Pacing on a real
        // event rather than on a clock is the point - it cannot drift, and in a
        // boot where this hook never installed there is no counter to poll and so
        // no AO opinion at all, which is the correct answer for that boot and the
        // one the census summary already says out loud.
        //
        // WHY IT IS SAFE HERE, which is the question that matters. wp_gfx_ao_arm
        // reaches nothing outside this module: it reads the namebind snapshot and
        // the census table - both ours - under our own two locks, and calls no
        // ID3D12 method. It cannot disturb the engine's recording, so running it in
        // the middle of the engine setting up its own render pass costs the engine
        // nothing and costs us one modulo.
        //
        // LAST, so no census work is left half-finished and no lock is held across
        // it. The census lock is a SPINLOCK and this hook runs inside none;
        // placing the poll after the depth-stencil bind makes that structural
        // rather than something a later edit has to remember.
        //
        // IT DOES NOT FIRE THE PASS. There is deliberately no wp_gfx_ao_dispatch
        // call anywhere in this hook and there must not be one: wp_gfx_dispatch
        // binds descriptor heaps, a compute root signature and a compute PSO on
        // this list, and the engine's imminent draw would then read OUR heaps
        // through tables the SDK says are undefined after a heap change. That is a
        // device removal, not a wrong image. See the block above wp_gfx_ao_dispatch
        // for the full argument and for what is missing.
        (void)wp_gfx_ao_poll(__atomic_load_n(&g_t_omset, __ATOMIC_RELAXED));
    WP_BARRIER_END
 }

// ---------------------------------------------------------------------------
// THE SELFTEST SEAMS for the bind-time census. See d3d12.h for why they exist:
// this path only ever runs inside a hook, and the defect it must be able to catch -
// a wrong overload, an unforwarded argument, a bounds check that is off by one -
// cannot be reached by a test that cannot call the code.
//
// gfx_bind_test_heap writes the same g_heaps row gfx_heap_record writes, so the
// test exercises the REAL resolution rather than a copy of it. A test with its own
// arithmetic would agree with a broken implementation by construction.
// ---------------------------------------------------------------------------
BOOL gfx_bind_test_heap(void* heap, usize cpu_base, u32 num, u32 type, u32 stride) {
    if (!heap) return WP_FALSE;
    const u32 mask = WP_GFX_HEAP_SLOTS - 1u;
    u32 i = gfx_heap_slot(heap);
    u32 free_slot = WP_GFX_HEAP_SLOTS;
    BOOL exists = WP_FALSE;
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        if (g_heaps[i].heap == heap) { exists = WP_TRUE; break; }
        if (g_heaps[i].heap == WP_NULL) {
            if (free_slot == WP_GFX_HEAP_SLOTS) free_slot = i;
            break;
        }
        i = (i + 1u) & mask;
    }
    if (!exists) {
        if (free_slot == WP_GFX_HEAP_SLOTS) { gfx_census_unlock(); return WP_FALSE; }
        i = free_slot;
        g_heaps[i].heap = heap;
        __atomic_add_fetch(&g_heap_n, 1u, __ATOMIC_RELAXED);
    }
    g_heaps[i].cpu_base = cpu_base;
    g_heaps[i].num      = num;
    g_heaps[i].type     = type;
    g_heaps[i].stride   = stride;
    g_heaps[i].reported = 0u;
    gfx_census_unlock();
    return WP_TRUE;
}

BOOL gfx_bind_test_resolve(usize handle, struct WpGfxDescEntry* out, u32* out_index) {
    return gfx_handle_resolve(handle, out, out_index);
}

// Drives the REAL bind record. On any refusal it returns WP_FALSE and the census
// table is untouched - which is the property the refusal tests assert directly,
// rather than inferring it from the absence of a log line nobody captured.
BOOL gfx_bind_test_record(usize handle, u32 slot, u32 nrtv) {
    struct WpGfxDescEntry de;
    u32 idx = 0u;
    if (!gfx_handle_resolve(handle, &de, &idx)) {
        // The resolver counts its own refusal. Adding to it here as well would
        // report more refusals than attempts, which is the kind of number that
        // reads as a bug in the engine rather than in this module.
        return WP_FALSE;
    }
    gfx_census_record_bind(de.resource, de.view_format, de.kind, slot, nrtv);
    return WP_TRUE;
}

void wp_gfx_bind_totals(struct WpGfxBindTotals* out) {
    if (!out) return;
    out->omset_calls    = __atomic_load_n(&g_t_omset, __ATOMIC_RELAXED);
    out->setheaps_calls = __atomic_load_n(&g_t_setheaps, __ATOMIC_RELAXED);
    out->resolved       = __atomic_load_n(&g_t_bind_resolved, __ATOMIC_RELAXED);
    out->refused        = __atomic_load_n(&g_t_bind_refused, __ATOMIC_RELAXED);
    out->heaps          = __atomic_load_n(&g_heap_n, __ATOMIC_RELAXED);
    out->desc_entries   = __atomic_load_n(&g_descmap_n, __ATOMIC_RELAXED);
}

void wp_gfx_bind_restore(const struct WpGfxBindTotals* s) {
    if (!s) return;
    __atomic_store_n(&g_t_omset,          s->omset_calls,    __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_setheaps,       s->setheaps_calls, __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_bind_resolved,  s->resolved,       __ATOMIC_RELAXED);
    __atomic_store_n(&g_t_bind_refused,   s->refused,        __ATOMIC_RELAXED);
}

// Clears both tables. ONLY the selftest calls it, and only before it has installed
// its own synthetic entries - never while the engine's are live, because a heap or
// descriptor dropped here is one the bind-time census can no longer resolve, and
// the symptom would be a run of refusals that looks like a driver fault.

// Scratch for wp_gfx_bind_reset_tables: the handles to erase, collected under the
// lock and erased after it is dropped. A fixed buffer rather than an allocation
// because this image is freestanding and has no allocator, and because the count is
// bounded by the table anyway. 64 is well above the handful of distinct descriptors
// a boot has at the moment the selftest runs, and if it were ever exceeded the
// remainder is simply left in place rather than silently dropped mid-table.
#define WP_GFX_BIND_RESET_MAX 64u
static usize g_bind_reset_scratch[WP_GFX_BIND_RESET_MAX];

void wp_gfx_bind_reset_tables(void) {
    gfx_census_lock();
    for (u32 i = 0; i < WP_GFX_HEAP_SLOTS; ++i) {
        g_heaps[i].heap = WP_NULL;
        g_heaps[i].cpu_base = 0u;
        g_heaps[i].num = 0u;
        g_heaps[i].type = 0u;
        g_heaps[i].stride = 0u;
        g_heaps[i].reported = 0u;
    }
    __atomic_store_n(&g_heap_n, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_heap_full, 0u, __ATOMIC_RELAXED);
    gfx_census_unlock();
    // The associations are cleared by ERASE rather than by rewriting the table,
    // because gfx_desc_erase leaves a tombstone and so keeps every probe chain
    // intact. Zeroing the handle instead would truncate a chain in the middle and
    // make an entry placed after that slot unreachable - a silent loss that looks
    // exactly like a descriptor this module never saw written.
    //
    // The handles are COLLECTED under the lock and erased after it is dropped,
    // because gfx_desc_erase takes the census lock itself and that lock is a
    // spinlock: taking it recursively would hang the very thread running the tests.
    u32 got = 0u;
    gfx_census_lock();
    for (u32 i = 0; i < WP_GFX_DESCMAP_SLOTS && got < WP_GFX_BIND_RESET_MAX; ++i) {
        usize h = g_descmap[i].handle;
        if (h == 0u || h == WP_DESC_TOMBSTONE) continue;
        g_bind_reset_scratch[got++] = h;
    }
    gfx_census_unlock();
    for (u32 i = 0; i < got; ++i) (void)gfx_desc_erase(g_bind_reset_scratch[i]);
}

static void gfx_patch_command_list(void* cl) {
    if (!cl) return;
    // Reported ONCE, for the first command list this module sees. Every list
    // would print the same eight verdicts about the same vtable, and 614,607 of
    // anything is the defect this wave exists to remove. The first list is
    // representative: if the engine wraps command lists it wraps all of them
    // the same way, and if it does not, the first list already says so.
    {
        static volatile u32 cl_reported;
        if (__atomic_exchange_n(&cl_reported, 1u, __ATOMIC_ACQ_REL) == 0u) {
            gfx_report_command_list_readiness(cl);
        }
    }

    // BOTH SLOTS ARE GUARDED BY gfx_patch_slot, which refuses to write a slot
    // whose current pointer is not executable code in a loaded module. That guard is
    // the only reason a wrong index is a logged refusal instead of a crash on the
    // game's next call to that slot - and it is why neither index below is typed by
    // hand even though the numbers are right there in the SDK header.
    //
    // SetDescriptorHeaps first: it is what supplies the descriptor heaps the census
    // resolves handles against, so a bind observed before any heap was recorded is a
    // bind this module must refuse rather than guess at. Order of installation does
    // not change either hook's behaviour once both are in - each forwards first -
    // but recording the supply before the consumer is the honest dependency order.
    if (gfx_patch_slot(cl, WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETDESCRIPTORHEAPS,
                       (void*)&gfx_hook_set_heaps, (void**)&g_real_set_heaps,
                       "ID3D12GraphicsCommandList::SetDescriptorHeaps")) {
        wp_logf("%shooked ID3D12GraphicsCommandList::SetDescriptorHeaps (slot %u) - "
                "the descriptor heaps the engine binds are now recorded, which is "
                "what lets a bound handle be resolved to a descriptor",
                WP_GFX_LOG_TAG,
                (u32)WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETDESCRIPTORHEAPS);
    }

    // OMSetRenderTargets, the 5-argument descriptor-handle overload. See the long
    // comment above this hook for the three ways the 2026-10-01 version was wrong
    // and why this one is not: right overload, handle-keyed lookup, and no
    // reinterpretation of a single argument.
    if (gfx_patch_slot(cl, WP_IDX_ID3D12GRAPHICSCOMMANDLIST_OMSETRENDERTARGETS,
                       (void*)&gfx_hook_omsetrt, (void**)&g_real_omsetrt,
                       "ID3D12GraphicsCommandList::OMSetRenderTargets")) {
        wp_logf("%shooked ID3D12GraphicsCommandList::OMSetRenderTargets (slot %u, "
                "the 5-argument descriptor-handle overload) - the bind-time census "
                "is LIVE and bound targets will carry a real slot number",
                WP_GFX_LOG_TAG,
                (u32)WP_IDX_ID3D12GRAPHICSCOMMANDLIST_OMSETRENDERTARGETS);
    } else {
        // Named explicitly, because "the summary says 0 OMSetRenderTargets calls"
        // is otherwise indistinguishable from "the hook fired and saw nothing".
        wp_logf("%sOMSetRenderTargets NOT hooked - the bind-time census is INACTIVE. "
                "The creation-time census still runs and every line it writes carries "
                "slot=255; no line in this session will name a render-target slot.",
                WP_GFX_LOG_TAG);
    }

    __atomic_add_fetch(&g_lists_patched, 1u, __ATOMIC_RELAXED);
    static volatile u32 announced;
    if (__atomic_exchange_n(&announced, 1u, __ATOMIC_ACQ_REL) == 0u) {
        wp_logf("%scensus bind-time path RESTORED at the command list: "
                "OMSetRenderTargets is hooked on its CORRECT 5-argument "
                "descriptor-handle overload with every argument forwarded untouched, "
                "and SetDescriptorHeaps supplies the heaps a handle is resolved "
                "against. A handle that resolves to no known descriptor is REFUSED "
                "and logged, never guessed. See the 2026-10-01 note above this hook "
                "for what the suspended version did instead.",
                WP_GFX_LOG_TAG);
    }
}

// ExecuteCommandLists: where command lists are discovered. The queue is the
// game's, not ours, so nothing is recorded on it beyond counting.
typedef void (__stdcall* WP_EXECLISTS_FN)(void* queue, u32 n, void* const* lists);
static WP_EXECLISTS_FN g_real_execlists;

static WP_NOINLINE void __stdcall gfx_hook_execlists(void* queue, u32 n, void* const* lists) {
    // The list array is the engine's and n is its own count. Bounded by an
    // explicit ceiling: an unbounded walk over a count the engine supplies would
    // be this module's most dangerous line. 64 is above any plausible per-frame
    // submission count for one queue.
    WP_BARRIER_BEGIN
        if (lists) {
            u32 k = n;
            if (k > 64u) k = 64u;
            for (u32 i = 0; i < k; ++i) {
                if (!lists[i]) continue;
                __atomic_add_fetch(&g_lists_seen, 1u, __ATOMIC_RELAXED);
                gfx_patch_command_list(lists[i]);
            }
        }
        if (g_real_execlists) g_real_execlists(queue, n, lists);
    WP_BARRIER_END
}

// One command list's OMSetRenderTargets. Guarded, and idempotent by the
// already-ours test inside gfx_patch_slot.
// SUSPENDED, AND THE REASON IS AN SDK FACT, NOT A TASTE.
//
// This hook caused `graphics_device_removed` on 2026-10-01. Root cause, proven
// from the SDK's own ID3D12GraphicsCommandListVtbl (slot 46):
//
//   void (STDMETHODCALLTYPE *OMSetRenderTargets)(
//       ID3D12GraphicsCommandList * This,
//       UINT NumRenderTargetDescriptors,
//       const D3D12_CPU_DESCRIPTOR_HANDLE *pRenderTargetDescriptors,
//       BOOL RTsSingleHandleToDescriptorRange,
//       const D3D12_CPU_DESCRIPTOR_HANDLE *pDepthStencilDescriptor);
//
// FIVE parameters. The hook was declared with FOUR - (cl, nrtv, rts, dsv) -
// which is the OTHER, RTV-pointer overload, the one the SDK provides as an
// inline convenience on the interface rather than as a vtable entry. So the
// engine called our four-argument function with five arguments: we read the
// BOOL at R9 as a depth-stencil POINTER, and forwarded four arguments, so the
// real function bound a stack-garbage depth descriptor on a live render pass.
// Device removal, and the timing matches exactly - the first
// OMSetRenderTargets after install was the first and last.
//
// THE SECOND REASON, and it is the one that would have kept this broken even
// with the signature corrected: this overload binds CPU DESCRIPTOR HANDLES,
// not ID3D12RenderTargetView pointers. The census resolves a view by looking
// it up in the map published by CreateRenderTargetView, keyed on the VIEW
// POINTER. A CPU_DESCRIPTOR_HANDLE is an OFFSET INTO A HEAP, not a pointer, so
// there is nothing to look up: the hook receives a number whose meaning depends
// entirely on which descriptor heap the engine committed it to, and that heap
// base is not an argument of this call. Hooking it correctly and logging the
// handles raw would produce a census of integers, which is worse than no census
// - it looks like data.
//
// (The paragraph above is a RECONSTRUCTION, written 2026-10-02 while reopening
// the question. This comment was TRUNCATED mid-sentence in the file - it ended
// at "keyed on the view" and was followed by a blank line and then the unrelated
// ExecuteCommandLists block. The reasoning is derived from the SDK signature
// quoted above and from CreateRenderTargetView's own contract, NOT recovered
// from a lost original, and is labelled as such so a reader can discount it. The
// dangling fragment it replaces was worse: it stated a conclusion and stopped
// before the reason.)
//
// WHAT UNBLOCKS IT, AND IT IS NOT THE SIGNATURE ALONE. Resolving a handle needs
// the ENGINE's descriptor-heap base, which must be captured from the engine's
// own CreateDescriptorHeap call on the real device - not from the heap this
// module creates for the pass. Note the connection to W36-01: that finding was
// that the heap accessors were declared (heap, out) while the SDK branch this
// module compiles returns the handle BY VALUE, so the base handle stayed
// {ptr = 0} and every descriptor in the pass was counted from NULL. That defect
// is fixed, and the fixed handle is precisely the one this resolution needs.
//
// NOTE: this paragraph describes a D3D12-VTABLE route. Before spending more on
// it, weigh the alternative - analysis/re/re-ao/REPORT.md:129-131 already names
// the AO node's inputs BY NAME (`GBufferNormals`, `LinearDepthTexture`,
// `LinearDepthTextureArray`, `AOBeforeBlurTexture`, `InColor`, `OutColor`) for
// the chain `DepthDeinterleave -> ComputeHBAO -> BlurResult -> BilateralUpsample
// -> Reinterleave`. That node receives its inputs already resolved by the
// engine, so it has no heap-base step to fail and no interleave guess to make.
// The route choice is not settled here.

// The queue's ExecuteCommandLists. Guarded, and this is where command lists are
// found in the first place.
static void gfx_patch_queue(void* queue) {
    if (!queue) return;
    if (gfx_patch_slot(queue, WP_IDX_ID3D12COMMANDQUEUE_EXECUTECOMMANDLISTS,
                       (void*)&gfx_hook_execlists, (void**)&g_real_execlists,
                       "ID3D12CommandQueue::ExecuteCommandLists")) {
        wp_logf("%shooked ID3D12CommandQueue::ExecuteCommandLists (slot %u) - "
                "command lists are discovered here and each one's "
                "OMSetRenderTargets is hooked on first sight",
                WP_GFX_LOG_TAG, (u32)WP_IDX_ID3D12COMMANDQUEUE_EXECUTECOMMANDLISTS);
    }
}

// The game's only route to a command queue is ID3D12Device::CreateCommandQueue,
// and it is called before any list exists - so hooking it here means every queue
// and every list is reached, with no window in which the engine has already
// submitted work we never saw.
typedef HRESULT (__stdcall* WP_DEV_CREATECMDQUEUE_FN)(void* dev,
    const struct D3D12_COMMAND_QUEUE_DESC* desc, const WpGuid* riid, void** out);
static WP_DEV_CREATECMDQUEUE_FN g_real_create_cmdqueue;

// THE RETURN VALUE IS AN HRESULT. THE QUEUE COMES OUT THROUGH `out`.
//
// This was typed `void*` and read the queue off the return, which is wrong in
// the one way that is invisible: on success the return is S_OK, which is 0, so
// `queue` was always NULL, `gfx_patch_queue` was never called, and the whole
// chain past the queue died quietly. The game kept running - the HRESULT was
// forwarded correctly by accident, because RAX carries it either way - so the
// 2026-10-01 boot logged three successful "hooked" lines, zero refusals, and
// zero census lines, and nothing in the log said why.
//
// Why that is fatal rather than cosmetic. NOTE this describes the bind-time
// design, which no longer exists: it is history, kept because the chain this
// hook sits in is why the queue is hooked at all today. In THAT design,
// CreateRenderTargetView and CreateDepthStencilView only MAP views to
// resources; the census line was emitted at OMSetRenderTargets, which lives on
// a command list, and command lists were discovered from ExecuteCommandLists on
// the queue - so with the queue unhooked, no command list was ever seen and
// nothing was ever counted. The census now runs at view-CREATION time, where
// this queue is not on the path at all; it is hooked because the bind-time
// path may be reinstated, not because the current census needs it.
static WP_NOINLINE HRESULT __stdcall gfx_hook_create_cmdqueue(void* dev,
        const struct D3D12_COMMAND_QUEUE_DESC* desc, const WpGuid* riid, void** out) {
    // volatile so a fault after the call returns still yields the ORIGINAL's
    // value - the same shape every sibling uses, and the reason it is volatile
    // rather than a plain HRESULT.
    volatile HRESULT hr = WP_D3D12_E_FAIL;
    WP_BARRIER_BEGIN
        // Everything that can fault is inside the barrier: the driver call, the
        // `*out` dereference of an out-param we did not allocate, and
        // gfx_patch_slot walking a vtable and VirtualProtect-ing a slot in it.
        // This runs on the game's own threads inside the game's process, so a
        // fault here must be contained rather than becoming a host crash.
        hr = g_real_create_cmdqueue ? g_real_create_cmdqueue(dev, desc, riid, out)
                                    : WP_D3D12_E_FAIL;
        if (hr == WP_D3D12_S_OK && out && *out) {
            gfx_patch_queue(*out);
            wp_logf("%scommand queue %p seen (hr=0x%08lx) - ExecuteCommandLists is "
                    "now hooked, so command lists and OMSetRenderTargets can be "
                    "reached", WP_GFX_LOG_TAG, *out, (unsigned long)hr);
        } else {
            // Named explicitly, because the failure this replaces was a chain
            // that stopped with no line at all: three "hooked" messages, zero
            // refusals, zero census lines, and nothing saying why.
            wp_logf("%scommand queue NOT obtained (hr=0x%08lx) - the census chain "
                    "stops here: no command list, so no render target will be "
                    "described", WP_GFX_LOG_TAG, (unsigned long)hr);
        }
    WP_BARRIER_END
    return hr;
}

// D3D12CreateDevice, hooked at the IAT slot. Ordinal #101, not by name: the
// import has no name to match (that is what an ordinal import IS), so this is
// located by module plus ordinal and the slot's identity is asserted.
//
// WHY THE IAT AND NOT THE DRIVER'S ENTRY POINT: patching the export would
// affect every D3D12 user in the process, including any overlay, and the ASI
// loader's own. The IAT slot belongs to the game image and to this one import.
// ---------------------------------------------------------------------------
// DISPATCH READINESS - is the DEVICE a proxy, or only the resources?
//
// WHY THIS EXISTS. wp_gfx_slot_ptr_ok does not only gate the census. It gates
// every call wp_gfx_dispatch makes: CreateComputePipelineState,
// CreateRootSignature, CreateDescriptorHeap, CreateCommittedResource, the
// three view creations, and six ID3D12GraphicsCommandList compute slots
// including Dispatch itself. A boot on 2026-10-01 established that ReShade
// 6.7.3 interposes D3D12 in this process and that WPatch sits above it, so
// objects handed to this module may be PROXIES whose vtables are allocated on
// the heap and are therefore MEM_PRIVATE - which the guard refuses by design.
//
// The census is not the case that matters. It refused all 614,607 view
// creations, which is a missing report. The question that decides whether the
// FEATURE can work at all is whether the DEVICE is a proxy too: if it is,
// wp_gfx_dispatch stops at its first call and no amount of census relaxation
// helps; if the device is real and only resources are proxied, the pass can
// still create its pipeline and record its dispatch.
//
// That distinction is decidable the instant a device exists, so it is decided
// here, once, instead of being inferred from whichever refusal happens to fire
// first. It is a REPORT, not a decision: nothing below changes the guard, and
// relaxing the guard stays a separate, evidence-driven step.
// The device slots the GTAO/SSS pass must reach before it can create a
// pipeline and record a dispatch. File scope rather than local so the counting
// function and the reporting function cannot drift apart - a report that
// counted a different set than the pass actually needs would be worse than no
// report, because it would answer the wrong question confidently.
struct WpGfxDispatchSlot { const char* what; u32 index; };
static const struct WpGfxDispatchSlot k_dispatch_slots[] = {
    { "CreateDescriptorHeap",      WP_IDX_ID3D12DEVICE_CREATEDESCRIPTORHEAP },
    { "CreateRootSignature",        WP_IDX_ID3D12DEVICE_CREATEROOTSIGNATURE },
    { "CreateConstantBufferView",   WP_IDX_ID3D12DEVICE_CREATECONSTANTBUFFERVIEW },
    { "CreateShaderResourceView",   WP_IDX_ID3D12DEVICE_CREATESHADERRESOURCEVIEW },
    { "CreateUnorderedAccessView",  WP_IDX_ID3D12DEVICE_CREATEUNORDEREDACCESSVIEW },
    { "CreateRenderTargetView",     WP_IDX_ID3D12DEVICE_CREATERENDERTARGETVIEW },
    { "CreateComputePipelineState", WP_IDX_ID3D12DEVICE_CREATECOMPUTEPIPELINESTATE },
    { "CreateCommittedResource",    WP_IDX_ID3D12DEVICE_CREATECOMMITTEDRESOURCE },
    // Not a creation, but the dispatch path guards it and needs it: it is what
    // turns a descriptor count into a byte stride, and every descriptor this
    // module writes depends on the answer. Found by
    // tools/w27_check_dispatch_coverage.py, which exists because a report that
    // silently omits a slot is a report that reads as evidence and is not.
    { "GetDescriptorHandleIncrementSize",
                                    WP_IDX_ID3D12DEVICE_GETDESCRIPTORHANDLEINCREMENTSIZE },
};

// The CLASSIFICATION, separated from the reporting so it can be tested. Returns
// how many of the slots the pass needs pass the guard, and writes the total it
// counted into *out_total. `dev` may be a synthetic object: this reads a vtable
// and asks the guard a question, it makes no D3D12 call, which is exactly what
// makes it testable without a device.
//
// A count of 0 against a null or vtable-less object is a real answer, not an
// error: there is no device, so no slot is reachable. The caller distinguishes
// that by having passed a device at all.
u32 wp_gfx_dispatch_slots_ready(void* dev, u32* out_total) {
    if (out_total) *out_total = 0u;
    if (!dev) return 0u;
    void** vt = *(void***)dev;
    if (!vt) return 0u;
    u32 ready = 0u, total = 0u;
    for (u32 i = 0; i < sizeof(k_dispatch_slots) / sizeof(k_dispatch_slots[0]); ++i) {
        ++total;
        if (wp_gfx_slot_ptr_ok(vt[k_dispatch_slots[i].index])) ++ready;
    }
    if (out_total) *out_total = total;
    return ready;
}

static void gfx_report_dispatch_readiness(void* dev) {
    u32 total = 0u;
    u32 ready = wp_gfx_dispatch_slots_ready(dev, &total);
    if (!dev || !total) {
        wp_logf("%sdispatch readiness: no device vtable to inspect (%p). Nothing "
                "was counted and nothing is claimed.", WP_GFX_LOG_TAG, dev);
        return;
    }
    void** vt = *(void***)dev;
    u32 refused = 0u;
    for (u32 i = 0; i < sizeof(k_dispatch_slots) / sizeof(k_dispatch_slots[0]); ++i) {
        void* fn = vt[k_dispatch_slots[i].index];
        char modname[WP_GFX_MODNAME_MAX];
        gfx_module_basename(fn, modname, (u32)sizeof modname);
        if (wp_gfx_slot_ptr_ok(fn)) {
            wp_logf("%sdispatch-ready: ID3D12Device::%s slot %u -> %p in %s",
                    WP_GFX_LOG_TAG, k_dispatch_slots[i].what,
                    k_dispatch_slots[i].index, fn, modname);
            continue;
        }
        ++refused;
        wp_logf("%sNOT dispatch-ready: ID3D12Device::%s slot %u -> %p in %s - the "
                "guard refuses this, so wp_gfx_dispatch stops before it can call "
                "it. Read the module name: no module at all means the entries in "
                "this vtable are not code, which is what a wrapper object looks "
                "like; an image module means the guard's provenance test is too "
                "narrow for a legitimate forwarder.",
                WP_GFX_LOG_TAG, k_dispatch_slots[i].what,
                k_dispatch_slots[i].index, fn, modname);
    }
    wp_logf("%sdispatch readiness: %u of %u device slot(s) the GTAO/SSS pass needs "
            "pass the guard. %s", WP_GFX_LOG_TAG, ready, total,
            refused ? "THE PASS CANNOT RUN AS WRITTEN - the NOT dispatch-ready "
                      "lines above say which module owns the refused slots."
                    : "Every slot the pass needs is reachable, so a compute pass "
                      "can be created and dispatched once the G-buffer formats are "
                      "known.");
}

static WP_NOINLINE HRESULT __stdcall gfx_hook_create_device(void* adapter, u32 min_feature_level,
                                                const WpGuid* riid, void** pp_device) {
    HRESULT hr = g_real_create_device
        ? g_real_create_device(adapter, min_feature_level, riid, pp_device)
        : WP_D3D12_E_FAIL;
    if (hr != WP_D3D12_S_OK || !pp_device || !*pp_device) return hr;
    // Check what we were handed rather than assuming why we were called. The
    // engine calls D3D12CreateDevice at least twice before it settles - see the
    // ppDevice=NULL probe in analysis/boots/2026-09-12-0750-reshade.log - and
    // only the successful ID3D12Device one is ours to record.
    if (!riid || !guid_eq(riid, &WP_IID_ID3D12Device)) {
        wp_logf("%sdevice: D3D12CreateDevice returned %p for a non-device riid "
                "- not captured, and nothing else about this call was touched",
                WP_GFX_LOG_TAG, *pp_device);
        return hr;
    }
    if (__atomic_exchange_n((usize*)&g_device, (usize)*pp_device, __ATOMIC_ACQ_REL) != 0) {
        wp_logf("%sdevice: a second ID3D12Device appeared (%p). The census "
                "follows the first (%p); two devices would need two sets of "
                "counts and this wave does not claim that.",
                WP_GFX_LOG_TAG, *pp_device, (void*)__atomic_load_n(&g_device, __ATOMIC_RELAXED));
        return hr;
    }
    __atomic_add_fetch(&g_device_count, 1u, __ATOMIC_RELAXED);
    wp_logf("%sdevice captured: %p (feature level 0x%x). The render-target "
            "census is now live; render targets are described as the engine "
            "binds them.", WP_GFX_LOG_TAG, *pp_device, (u32)min_feature_level);
    // The device's vtable is patched HERE rather than at install, because this is
    // the earliest moment a device exists - and therefore the only moment at which
    // every later CreateCommandQueue call is guaranteed to happen after us. There
    // is no window in which the engine has a queue this module never saw.
    gfx_patch_device(*pp_device);
    // Once, immediately after the vtable is patched, so the answer lands in the
    // same log as the census it explains rather than in whichever refusal
    // happens to fire first. A report only - it changes no guard and creates no
    // D3D12 object.
    gfx_report_dispatch_readiness(*pp_device);
    return hr;
}

// ---------------------------------------------------------------------------
// INSTALL.
//
// Two steps, in this order, and the order is not incidental: the device's own
// vtable can only be patched once a device exists, so the IAT hook goes in
// first and the vtable patches happen inside the D3D12CreateDevice hook the
// moment the device appears.
//
// NOTHING HERE CREATES A D3D12 OBJECT. wp_d3d12_install writes one pointer. The
// root signature, both pipeline states, the descriptor heaps and the upload
// buffer are all made on first use, from wp_gfx_dispatch, which runs on the
// render thread. Creating D3D12 objects from an install path that may be under
// the loader lock is how a plugin gets a deadlock instead of a feature.
// ---------------------------------------------------------------------------

// The d3d12.dll IAT thunks in WWE2K23_x64.exe, read out of the shipped image's
// import directory rather than typed from memory. Verified against the pinned
// build (sha256 5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4,
// 60,611,944 bytes, imagebase 0x140000000):
//
//   d3d12.dll  OriginalFirstThunk 0x0352b190   FirstThunk 0x0297e2e8
//     idx 0  ORDINAL #101 (D3D12CreateDevice)                IAT rva 0x0297e2e8
//     idx 1  NAME D3D12SerializeVersionedRootSignature       IAT rva 0x0297e2f0
//
// The assertion below is the same discipline pe.cpp applies to WINHTTP: locate
// the slot by module and ordinal, then REQUIRE it to land on that RVA. A game
// update that reorders the import table then fails loudly instead of hooking an
// unrelated function.
#define WP_GFX_D3D12_IAT_CREATE_DEVICE 0x0297e2e8u

// The ordinal itself. ord#101 is D3D12CreateDevice: it is the game's only D3D12
// entry point besides the named serializer, d3d12.dll exports it by ordinal, and
// the game's own ReShade log shows D3D12CreateDevice being called at FL 12_0
// through exactly this import.
#define WP_GFX_D3D12_ORD_CREATE_DEVICE 101u

// Finds the IAT slot for `module`'s import by ORDINAL, and refuses unless the
// slot sits at exactly `expected_rva`.
//
// This is a sibling of pe.cpp's wp_find_iat_slot, not a replacement for it, and
// the reason is specific: that function matches by NAME and explicitly skips
// ordinal imports (`if (thunk & 0x8000000000000000ull) continue;`), because a
// named lookup cannot match an entry that has no name. The game's device-creation
// import is exactly such an entry, so this walk exists only for ordinals and
// nothing else should use it.
static void** gfx_find_ordinal_iat(const char* module, u16 ordinal, u32 expected_rva) {
    u8* host = wp_host_base();
    if (!host || !module) return WP_NULL;
    if (gfx_rd16(host) != 0x5A4D) return WP_NULL;
    u32 nt_off = gfx_rd32(host + 0x3C);
    u8* nt = host + nt_off;
    if (gfx_rd32(nt) != 0x00004550u) return WP_NULL;
    u8* opt = nt + 24;
    if (gfx_rd16(opt) != 0x020B) return WP_NULL;          // PE32+ only
    u32 import_rva = gfx_rd32(opt + 112 + 8);             // directory index 1
    u32 import_size = gfx_rd32(opt + 112 + 12);
    if (!import_rva || import_size < 20u) return WP_NULL;

    u8* desc = host + import_rva;
    u32 limit = import_size / 20u;
    for (u32 d = 0; d < limit; ++d, desc += 20) {
        u32 name_rva = gfx_rd32(desc + 12);
        u32 first_thunk = gfx_rd32(desc + 16);
        if (!name_rva && !first_thunk) break;             // terminator
        if (!name_rva || !first_thunk) continue;
        const char* mod_name = (const char*)(host + name_rva);
        if (!wp_streq_ci(mod_name, module)) continue;

        u32 ilt_rva = gfx_rd32(desc + 0);
        u32 walk_rva = ilt_rva ? ilt_rva : first_thunk;
        for (u32 i = 0;; ++i) {
            u64 thunk = (u64)gfx_rd32(host + walk_rva + (usize)i * 8) |
                        ((u64)gfx_rd32(host + walk_rva + (usize)i * 8 + 4) << 32);
            if (!thunk) break;
            if (!(thunk & 0x8000000000000000ull)) continue;   // named, not ours
            u16 ord = (u16)(thunk & 0xFFFFu);
            if (ord != ordinal) continue;
            void** slot = (void**)(host + first_thunk + (usize)i * 8);
            if (expected_rva) {
                u32 got = (u32)((u8*)slot - host);
                if (got != expected_rva) {
                    wp_logf("%sIAT REFUSED - %s ordinal %u resolved to rva "
                            "0x%x but the pinned build has it at 0x%x. The "
                            "import table moved; nothing was hooked.",
                            WP_GFX_LOG_TAG, module, (u32)ordinal, got,
                            expected_rva);
                    return WP_NULL;
                }
            }
            return slot;
        }
        return WP_NULL;                                  // module found, ord absent
    }
    return WP_NULL;
}

// ---------------------------------------------------------------------------
// ENGINE-LEVEL PASS CAPTURE.
//
// THE MECHANISM, and it is the one the census already uses: copy out what the
// caller already supplied, forward the call UNCHANGED, log. The data comes from
// the engine's own stack, so there is no foreign vtable call for the slot guard
// to refuse and no ABI assumed beyond the call being forwarded anyway. Every
// argument goes through in the SDK's order, and the HRESULT the driver produced
// is what goes back to the engine.
//
// WHAT THIS SECTION IS NOT: a substitution path. No blob is replaced, no
// descriptor is edited, no second CreateComputePipelineState is issued. That
// is a separate slice, and the counter wp_pso_substitute_count exists so the
// census summary can say "0, and here is why" instead of saying nothing.
//
// WHAT CreateRootSignature ACTUALLY HANDS OVER is a SERIALIZED BLOB, not a
// D3D12_ROOT_SIGNATURE_DESC - measured, Windows Kits 10.0.26100.0
// um/d3d12.h:9047. There is therefore no per-parameter layout to capture at
// that boundary, and the full argument for that, plus the two alternatives that
// were considered and rejected, is at the end of d3d12.h. Every OTHER fact below
// is measured.
// ---------------------------------------------------------------------------
//
// wp_dxil_identify and struct WpDxilInfo are DECLARED IN src/dxil/dxil_container.h,
// included at the top of this file. They are not re-declared here: two definitions
// of one tag across translation units are an ODR violation whose symptom is a
// field read at the wrong offset, which review does not see and the game does not
// survive. wp_dxil_identify_ex - the same parser with the refusal reason as an
// out-parameter - is used where a refusal is about to be written down, because a
// wrong reason in a log is worse than no reason.
//
// The forward-through pointers, named after the slot each occupies rather than
// after what it returns. The signature typedefs are the ones d3d12.h already
// declares and gate G34 already pins against the SDK
// (tools/w27_sig_oracle.cpp:96-97); a second spelling of either would be a
// second thing to drift.
WP_DEV_CREATEROOTSIG_FN    g_real_create_rootsig;
WP_DEV_CREATECOMPUTEPSO_FN g_real_create_compute_pso;

// Both tables are open-addressed with LINEAR PROBING and replaced on a pointer
// match, for the reason gfx_heapdesc_record states: an object recreated at a
// recycled address would otherwise leave the old record in place.
//
// 16 entries each. An engine creates thousands of root signatures and hundreds
// of compute pipelines, so this WILL overflow on a long session - which is why
// the cap is a reported state (see the census summary) and not a silent one.
// A CAP OF 16 WAS NOT A CONSTRAINT, IT WAS A GUESS, AND IT WOULD HAVE COST A BOOT.
//
// Both tables are open-addressed and DROP a record when they are full (the
// 2026-10-01 census lesson: a dropped record is counted and reported, never
// silently the same as a capture). So a cap is not a limit on how many rows get
// printed - it decides WHICH signatures survive, and the survivors are the
// EARLIEST ones, because insertion order is creation order.
//
// That is exactly wrong for this deliverable. WWE2K23 creates its startup
// pipelines long before the GTAO and SSS compute passes exist, so a boot that
// filled all 16 slots would print sixteen perfectly-formed layout blocks, look
// healthy, and contain NONE of the signatures Phase 6 is waiting on. A reader
// counting blocks would call that a successful capture. It is the same defect as
// the census printing counts with no data behind them, one level up, and it is
// invisible from inside the log - which is why it is fixed here rather than
// documented as a caveat.
//
// 128, not 100: the probe is a bitmask (`mask = WP_ROOTSIG_SLOTS - 1u`), so the
// size MUST be a power of two. A non-power-of-two would not fail loudly - insert
// and lookup would compute different masks' worth of probe sequence and the
// table would quietly disagree with itself. WP_SLOTS_IS_POW2 below makes that a
// BUILD failure instead.
//
// COST, since the alternative is a boot wasted. A slot is one pointer plus one
// WpRootSigInfo: 16 parameters of 7 u32 plus a small header, about 480 bytes,
// so ~488 per slot and ~62 KB for 128 in static storage. That is not a budget
// worth arguing about next to the log this writes.
#define WP_ROOTSIG_SLOTS 128u
// Same reasoning, same size, same reason - see WP_ROOTSIG_SLOTS above. This table
// decides which compute PIPELINES are identifiable, and identifying the AO one is
// the next deliverable, so a cap that keeps only the startup pipelines would cost
// that step exactly as it would cost the layout step.
#define WP_PSO_SLOTS 128u

struct WpRootSigSlot { void* rs;   struct WpRootSigInfo info; };
struct WpPsoSlot     { void* pso;  struct WpPsoInfo     info; };

// A BITMASK PROBE REQUIRES A POWER-OF-TWO SIZE, AND NOTHING ELSE WOULD SAY SO.
//
// Both tables hash with `(key >> 4) & (SLOTS - 1)`, which is only a correct
// index when SLOTS is a power of two. At 100 slots the mask is 99, the index
// spans 100 values and every wrap-around is wrong; insertion and lookup would
// each be self-consistent and would disagree with each other, so a record could
// be written and then not found. Nothing about that is detectable at runtime by
// looking at the log - the census would just print fewer records than were
// captured, which reads like a cap.
//
// So it is a compile error. The check is written as a mask test rather than
// `n & (n-1)` alone because a zero size would pass that and then divide the
// probe loop's bound by nothing useful.
#define WP_SLOTS_IS_POW2(n) ((n) != 0u && (((n) & ((n) - 1u)) == 0u))
static_assert(WP_SLOTS_IS_POW2(WP_ROOTSIG_SLOTS),
              "WP_ROOTSIG_SLOTS must be a power of two: the probe is a bitmask");
static_assert(WP_SLOTS_IS_POW2(WP_PSO_SLOTS),
              "WP_PSO_SLOTS must be a power of two: the probe is a bitmask");

static struct WpRootSigSlot g_rootsigs[WP_ROOTSIG_SLOTS];
static struct WpPsoSlot     g_psos[WP_PSO_SLOTS];
static volatile u32 g_rootsig_n;        // records currently held
static volatile u32 g_psos_n;
static volatile u32 g_rootsig_captured; // successful captures, monotonic
static volatile u32 g_psos_captured;
static volatile u32 g_rootsig_seen;     // hook invocations, successful or not
static volatile u32 g_psos_seen;
static volatile u32 g_rootsig_dropped;  // captures lost to a full table
static volatile u32 g_psos_dropped;
static volatile u32 g_rootsig_full;
static volatile u32 g_psos_full;
static void* g_rootsig_last;            // the most recent record's key
static void* g_pso_last;

// One counter per refusal REASON, never a single aggregate. The aggregate is
// printed too (wp_pso_refuse_count), but the per-reason rows are what a reader
// needs: "3 refusals" cannot say whether the parser or the guard declined.
static volatile u32 g_rootsig_refusals[WP_ROOTSIG_REFUSE_COUNT];
// THE LAYOUT-REFUSAL COUNTERS, SEPARATE FROM THE CAPTURE COUNTERS ABOVE and
// sized by the PARSER's own enumeration. Separate because the two count
// different things: WP_ROOTSIG_REFUSE_* counts captures that never produced a
// record, and WP_RS_* counts records that EXIST but whose layout could not be
// read. Merging them would make "no record at all" and "a record with no
// layout" print the same number, which is the confusion the census summary
// already suffered once.
static volatile u32 g_rootsig_parse_refusals[WP_RS_COUNT];
static volatile u32 g_pso_refusals[WP_PSO_REFUSE_COUNT];

// Structurally zero for this whole slice. Declared anyway so the census summary
// THE SUBSTITUTION COUNTER IS NOT HERE. It lives in
// src/d3d12/pso_substitute.cpp, which is the only thing that increments it, and
// wp_pso_substitute_count above forwards to it. A second word in this file would
// be a second number a reader could believe and a second one nothing would keep
// in step.
// THE SCRATCH POOL wp_dxil_identify is handed instead of engine memory. The copy
// is what turns "the parser is specified pure" from a promise about a function
// this module does not own into a property: engine memory is not ours to risk a
// writer into.
//
// EIGHT BUFFERS, NOT ONE, and the reason is CONCURRENCY rather than taste. One
// shared buffer forces the whole copy-and-parse to run under the census lock,
// which serialises a multi-thousand-PSO init on a memcpy. Eight claimable slots
// remove that serialisation: each creation copies into its own buffer, releases
// the lock - in fact needs no lock at all - and parses. The size is a bound on
// how many pipeline creations may be in flight at once; exceeding it falls back
// to the in-place path, which is counted, not silent.
#define WP_PSO_SCRATCH_SLOTS 8u
#define WP_PSO_BLOB_SCRATCH  8192u
// ---------------------------------------------------------------------------
// THE BOUNDED COPY IS ONLY SOUND BECAUSE THE PARSER IS EXACT-SIZE. This coupling
// is invisible in both files and is written down here because getting it wrong
// is silent.
//
// A buffer is 8 KiB and a container may be shorter, so the tail past the end of
// the copy holds STALE BYTES from whatever blob used this buffer last. That is
// unreachable for exactly one reason: wp_dxil_identify requires the container
// header's FileSize to equal the `size` argument EXACTLY - refusal
// WP_DXIL_SIZE_MISMATCH, in both directions - and it never reads a byte outside
// `size`. The stale tail is therefore past the end of a region nothing reads.
//
// IF THAT IS EVER RELAXED - to FileSize <= size, or to "tolerate a short buffer"
// - the bounded copy stops being safe and the stale tail becomes a way to get a
// confidently WRONG identification out of a buffer that looks valid. The
// alternatives are zeroing the tail (a second pass over 8 KiB per PSO, paid for
// by nothing) or copying to an exactly-sized allocation (this image has no
// allocator). Either is defensible; silently relying on the parser's rule is not,
// because the rule lives in another module and can be changed there alone.
// ---------------------------------------------------------------------------
static u8 g_pso_scratch[WP_PSO_SCRATCH_SLOTS][WP_PSO_BLOB_SCRATCH];
static volatile u32 g_pso_scratch_busy[WP_PSO_SCRATCH_SLOTS];
static volatile u32 g_pso_scratch_rr;

// Containers larger than one buffer, parsed in place rather than refused.
// REFUSING WOULD BE WORSE: the engine's own bytecode would still be handed to
// the driver, we would simply lose the ability to NAME it, and the whole point
// of this capture is the name. A prefix would be worse still - it would produce
// a confidently wrong entry point.
static volatile u32 g_pso_inplace;
static volatile u32 g_pso_inplace_logged;

static u8* gfx_claim_scratch(void) {
    const u32 mask = WP_PSO_SCRATCH_SLOTS - 1u;
    u32 start = __atomic_load_n(&g_pso_scratch_rr, __ATOMIC_RELAXED) & mask;
    for (u32 k = 0; k < WP_PSO_SCRATCH_SLOTS; ++k) {
        u32 i = (start + k) & mask;
        u32 expect = 0u;
        if (__atomic_compare_exchange_n(&g_pso_scratch_busy[i], &expect, 1u, 0u,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            __atomic_store_n(&g_pso_scratch_rr, (i + 1u) & mask, __ATOMIC_RELAXED);
            return &g_pso_scratch[i][0];
        }
    }
    return WP_NULL;
}

static void gfx_release_scratch(u8* p) {
    if (!p) return;
    const usize base = (usize)&g_pso_scratch[0][0];
    if ((usize)p < base || (usize)p >= base +
        (usize)WP_PSO_SCRATCH_SLOTS * WP_PSO_BLOB_SCRATCH) return;   // not ours
    u32 i = (u32)(((usize)p - base) / WP_PSO_BLOB_SCRATCH);
    __atomic_store_n(&g_pso_scratch_busy[i], 0u, __ATOMIC_RELEASE);
}

// ---------------------------------------------------------------------------
// REFUSAL LINES ARE CAPPED. THE COUNT IS ALWAYS MOVED; ONLY THE WRITING IS
// CAPPED - WP_GFX_REFUSE_LOG_MAX's rule, for its reason. A vtable is shared by
// every object of its class and a root signature blob by every pipeline built on
// it, so a persistent refusal repeats VERBATIM, and an engine that creates
// thousands of pipelines at init turns one sentence into thousands of lines
// that bury every other line in the file. That is the 74 MB defect the GetDesc
// refusal throttle exists to prevent, arriving through a different door.
//
// The TRUE totals are in the census summary's per-reason rows, which are
// unconditional. A reader who counts log lines must never be told those lines
// ARE the count - that is precisely what the 2026-10-01 census summary did.
// ---------------------------------------------------------------------------
#define WP_GFX_CAPTURE_REFUSE_LOG_MAX 8u
static volatile u32 g_t_capture_refuse_logged[WP_ROOTSIG_REFUSE_COUNT +
                                              WP_PSO_REFUSE_COUNT];

static BOOL gfx_capture_refuse_log_ok(u32 idx) {
    if (idx >= WP_ROOTSIG_REFUSE_COUNT + WP_PSO_REFUSE_COUNT) return WP_FALSE;
    u32 n = __atomic_add_fetch(&g_t_capture_refuse_logged[idx], 1u, __ATOMIC_RELAXED);
    return (n <= WP_GFX_CAPTURE_REFUSE_LOG_MAX) ? WP_TRUE : WP_FALSE;
}

static u32 gfx_capture_refuse_logged(u32 idx) {
    if (idx >= WP_ROOTSIG_REFUSE_COUNT + WP_PSO_REFUSE_COUNT) return 0u;
    return __atomic_load_n(&g_t_capture_refuse_logged[idx], __ATOMIC_RELAXED);
}

const char* wp_rootsig_refuse_name(u32 code) {
    if (code >= WP_ROOTSIG_REFUSE_COUNT) return "unknown";
    switch (code) {
    case WP_ROOTSIG_REFUSE_NONE:          return "none";
    case WP_ROOTSIG_REFUSE_NO_ORIGINAL:   return "no-original";
    case WP_ROOTSIG_REFUSE_CALL_FAILED:   return "call-failed";
    case WP_ROOTSIG_REFUSE_NULL_OBJECT:   return "null-object";
    case WP_ROOTSIG_REFUSE_NO_BLOB:       return "no-blob";
    case WP_ROOTSIG_REFUSE_SHORT:         return "short";
    case WP_ROOTSIG_REFUSE_MAGIC:         return "bad-magic";
    case WP_ROOTSIG_REFUSE_HEADER:        return "bad-header";
    case WP_ROOTSIG_REFUSE_PART_OFFSETS:  return "bad-part-offsets";
    case WP_ROOTSIG_REFUSE_FAULT:         return "fault";
    default:                              return "unknown";
    }
}

// ---------------------------------------------------------------------------
// THE LAYOUT PARSER'S INTERFACE, MAPPED ONTO THE RECORD.
//
// The parser itself is wp_rootsig_layout_parse, in src/dxil/, and it is NOT
// reimplemented here. What lives here is the PROJECTION: which of the parser's
// fields WpRootSigInfo carries, and the refusal bookkeeping the census reads.
// A second copy of the parse would be a second set of offsets to keep correct,
// which is the whole reason the parser was put behind one interface.
// ---------------------------------------------------------------------------
static void gfx_note_rootsig_parse_refuse(u32 code) {
    if (code == (u32)WP_RS_OK || code >= (u32)WP_RS_COUNT) return;
    __atomic_add_fetch(&g_rootsig_parse_refusals[code], 1u, __ATOMIC_RELAXED);
}

u32 wp_rootsig_parse_refusal_count(u32 code) {
    if (code >= (u32)WP_RS_COUNT) return 0u;
    return __atomic_load_n(&g_rootsig_parse_refusals[code], __ATOMIC_RELAXED);
}

const char* wp_rootsig_parse_refusal_name(u32 refusal) {
    // ONE definition. The switch over the parser's codes lives in the parser,
    // so a code added there cannot also be added here, and therefore cannot be
    // named in one place and "unknown-refusal" in the other.
    return wp_rootsig_layout_refusal_name(refusal);
}

BOOL wp_rootsig_layout_read(const u8* blob, u32 size,
                            struct WpRootSigLayout* out, u32* refusal) {
    return wp_rootsig_layout_parse(blob, size, out, refusal);
}

// D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, verbatim. [FACT] Windows SDK
// um/d3d12.h: DESCRIPTOR_TABLE 0, 32BIT_CONSTANTS 1, CBV 2, SRV 3, UAV 4.
//
// NAMED RATHER THAN WRITTEN AS 0 AT THE USE SITE. The bug this constant now
// guards was a 0 that meant something else entirely - a parameter field left at
// zero because the register was never in it - so a bare 0 here would be the same
// shape of mistake wearing a different hat. src/dxil/dxil_container.cpp carries
// the same table under WP_RS_PT_*; it is private to that translation unit and is
// deliberately NOT reused from here, because a shared name for a value two
// modules must agree on is a coupling, and agreeing by construction is not the
// same as agreeing by measurement.
#define WP_ROOTPARAM_DESCRIPTOR_TABLE 0u

// THE PARAMETER-TYPE NAMES, from D3D12_ROOT_PARAMETER_TYPE. A table for the same
// reason wp_gfx_format_name is one: a number the reader has to look up is a
// number that can be misread as significant, and the census is read by whoever
// authors the replacement shader - exactly the person who should not have to hold
// the SDK enum in their head to tell a UAV binding from a CBV one.
//
// A switch rather than a data table because the set is five values and closed.
// The default is here because "unreachable" is a claim and a fallthrough is a
// fact: a value the parser did not produce would print as its number, and a bare
// number in this position reads like a real type rather than a gap in the table.
static const char* wp_rootparam_type_name(u32 type) {
    switch (type) {
        case 0u: return "descriptor-table";
        case 1u: return "32bit-constants";
        case 2u: return "cbv";
        case 3u: return "srv";
        case 4u: return "uav";
        default:  return "UNKNOWN";
    }
}

BOOL wp_rootsig_parse_layout(const u8* blob, u32 size,
                             struct WpRootSigInfo* out, u32* refusal) {
    struct WpRootSigLayout L;
    u32 why = (u32)WP_RS_OK;
    if (refusal) *refusal = (u32)WP_RS_OK;
    if (!out) {
        if (refusal) *refusal = (u32)WP_RS_NULL_ARG;
        return WP_FALSE;
    }
    if (!blob || size == 0u) {
        if (refusal) *refusal = (u32)WP_RS_NULL_ARG;
        return WP_FALSE;
    }
    if (wp_rootsig_layout_parse(blob, size, &L, &why) != WP_TRUE) {
        gfx_note_rootsig_parse_refuse(why);
        if (refusal) *refusal = why;
        return WP_FALSE;
    }

    // The container facts in `out` are left exactly as the capture measured
    // them; this fills the PARAMETER half, and only once the parser has agreed
    // the blob describes a binding contract at all.
    //
    // WP_ROOTSIG_MAX_PARAMS and WP_RS_LAYOUT_MAX_PARAMS are both 16 and are
    // CHECKED rather than assumed, because a cap only one side knows about is a
    // cap that one day is not equal - and the failure would be a record that
    // claims fewer parameters than the engine's own signature declares.
    if ((u32)WP_RS_LAYOUT_MAX_PARAMS != (u32)WP_ROOTSIG_MAX_PARAMS) {
        gfx_note_rootsig_parse_refuse((u32)WP_RS_PARAM_OVERFLOW);
        if (refusal) *refusal = (u32)WP_RS_PARAM_OVERFLOW;
        return WP_FALSE;
    }
    out->param_count = L.param_count;
    out->layout_flags = 0u;
    for (u32 i = 0; i < L.param_count; ++i) {
        struct WpRootSigParam* p = &out->params[i];
        p->type           = L.params[i].type;
        p->count          = L.params[i].count;
        p->base_register  = L.params[i].base_register;
        p->visibility     = L.params[i].visibility;
        p->flags          = L.params[i].flags;
        p->register_space = L.params[i].register_space;
        p->range_count    = L.params[i].range_count;
        // A DESCRIPTOR TABLE'S REGISTER AND SPACE COME FROM ITS RANGE, NOT FROM
        // THE PARAMETER. The parameter header carries none - a table is
        // identified by position and points at its range array - so
        // WpRootSigLayoutParam::base_register is 0 for every table and the real
        // register is in ranges[range_first]. Copying the parameter's own field
        // upwards, which is what the two lines above do, therefore wrote 0 and 0
        // into the record for EVERY descriptor table in the engine's signature.
        // That reads as "binds nothing, at register 0 of space 0", and it is true
        // only of a table whose first range happens to sit there.
        //
        // IT WAS A WRONG FRAME RATHER THAN AN ERROR, which is why it survived
        // every check until one asserted the register against a blob whose table
        // is at register 7 in space 1: a fixture whose table sat at 0/0 would
        // have agreed with the bug exactly. WpRootSigParam::base_register's own
        // field comment already promises this - "`count`, `base_register` and
        // `register_space` above describe the FIRST range" - and
        // WP_RSP_F_RANGES_SUMMARY's comment promises it again for the multi-range
        // case. This is where that promise is kept.
        if (p->type == WP_ROOTPARAM_DESCRIPTOR_TABLE && p->range_count != 0u) {
            // The parser guarantees range_first + range_count <= its own
            // range_count, but an index into a fixed array filled by another
            // translation unit is checked rather than reasoned about: an index
            // that were ever wrong would read whatever follows the array.
            if (L.params[i].range_first < L.range_count) {
                const struct WpRootSigLayoutRange* r0 =
                    &L.ranges[L.params[i].range_first];
                p->base_register  = r0->base_register;
                p->register_space = r0->register_space;
            }
        }
        // A descriptor table's register, space and count are PER RANGE, and
        // this record has one slot per PARAMETER. Where a table carries more
        // than one range the fields above are its FIRST range, the flag says
        // so, and the full list is one wp_rootsig_layout_read away. Silently
        // projecting a three-range table onto a one-range slot is precisely the
        // wrong-register outcome this whole record exists to prevent.
        if (L.params[i].range_count > 1u) {
            out->layout_flags |= WP_RSP_F_RANGES_SUMMARY;
        }
    }
    if (refusal) *refusal = (u32)WP_RS_OK;
    return WP_TRUE;
}

const char* wp_pso_refuse_name(u32 code) {
    if (code >= WP_PSO_REFUSE_COUNT) return "unknown";
    switch (code) {
    case WP_PSO_REFUSE_NONE:           return "none";
    case WP_PSO_REFUSE_NO_ORIGINAL:    return "no-original";
    case WP_PSO_REFUSE_CALL_FAILED:    return "call-failed";
    case WP_PSO_REFUSE_NULL_OBJECT:    return "null-object";
    case WP_PSO_REFUSE_NULL_DESC:      return "null-desc";
    case WP_PSO_REFUSE_NULL_BYTECODE:  return "null-bytecode";
    case WP_PSO_REFUSE_SHORT:          return "short";
    case WP_PSO_REFUSE_MAGIC:          return "bad-magic";
    case WP_PSO_REFUSE_PARSE:          return "parse-failed";
    case WP_PSO_REFUSE_FAULT:          return "fault";
    default:                           return "unknown";
    }
}

// A digest of our OWN, FNV-1a/64. NOT the container's Digest[16] field: that is
// a proprietary algorithm (DXContainer.html says so) and this module cannot
// compute it. This one keys OUR tables and is never reported as the container's
// hash - a number that looks like a shader hash and is not one is worse than no
// number, so the summary calls it a digest.
static void gfx_sha8(const u8* p, u32 n, u8 out[8]) {
    u64 h = 0xCBF29CE484222325ull;
    for (u32 i = 0; i < n; ++i) { h ^= (u64)p[i]; h *= 0x100000001B3ull; }
    for (u32 i = 0; i < 8u; ++i) out[i] = (u8)((h >> (8u * i)) & 0xFFu);
}

// ---------------------------------------------------------------------------
// wp_dxbc_header - THE DXBC CONTAINER HEADER, and the whole of it.
//
// Reads the DXBC container header out of an UNTRUSTED blob, and every field it
// copies comes from bytes it has already bounds-checked - because the caller is
// the engine's own. CreateRootSignature hands us whatever it was given, and a
// truncated or malformed container must become a REFUSAL, not an offset read
// past the end.
//
// WHAT IT RETURNS. On success `out` carries the container's magic-derived facts,
// its declared size, its part count, its version words and the bounds of its part
// table. That is the whole of the header; nothing here parses a part.
//
// PROVENANCE, because a reader deserves to know which words are load-bearing: an
// edit on 2026-10-05 landed here by a stale line anchor and overwrote the original
// opening of this comment. Everything from "PURE:" downward is the ORIGINAL text,
// unchanged. The paragraphs above were written to replace the lost opening and say
// what the function actually does - they are a RECONSTRUCTION, not the original
// wording. This tree is not under git, so there was no other copy to recover it
// from. If the original phrasing mattered to you, treat the above as the version
// to argue with.
// ---------------------------------------------------------------------------
// PURE: no globals, no allocation, no I/O and no logging, so the capture can
// call it from inside the barrier without touching anything it would have to
// restore, and so
// the selftest can drive it with no device, no driver and no d3d12.dll.
//
// IT REFUSES RATHER THAN GUESSES, and each refusal is a DIFFERENT failure:
//
//   * shorter than the 32-byte header - there is nothing to read at all;
//   * wrong magic - not a container. NOTE the magic is DXBC for DXIL too, so
//     passing here does NOT mean "this is DXIL";
//   * ContainerSizeInBytes greater than the bytes offered - the blob is
//     TRUNCATED, and parsing its part table off the end is exactly the fault a
//     wrong offset produces. ContainerSizeInBytes SMALLER than the bytes offered
//     is accepted: trailing padding is legal and is not a reason to refuse;
//   * a part offset outside the declared container - same fault, one field
//     further in.
BOOL wp_dxbc_header(const u8* blob, u32 size, struct WpDxbcInfo* out) {
    if (out) {
        out->container_size = 0u; out->part_count = 0u;
        out->version_major = 0u;  out->version_minor = 0u;
    }
    if (!blob || !out || size < WP_DXBC_HEADER_BYTES) return WP_FALSE;
    if (blob[0] != 0x44u || blob[1] != 0x58u ||
        blob[2] != 0x42u || blob[3] != 0x43u) return WP_FALSE;   // 'D','X','B','C'
    WpDxbcInfo h;
    h.container_size = gfx_rd32(blob + 0x18);
    h.part_count     = gfx_rd32(blob + 0x1C);
    h.version_major  = gfx_rd16(blob + 0x14);
    h.version_minor  = gfx_rd16(blob + 0x16);
    if (h.container_size < WP_DXBC_HEADER_BYTES) return WP_FALSE;
    if (h.container_size > size) return WP_FALSE;             // truncated
    // The part table must fit inside the bytes we were actually given, or the
    // loop below reads memory the caller never promised.
    if (h.part_count > (size - WP_DXBC_HEADER_BYTES) / 4u) return WP_FALSE;
    for (u32 i = 0; i < h.part_count; ++i) {
        u32 off = gfx_rd32(blob + WP_DXBC_HEADER_BYTES + i * 4u);
        if (off >= h.container_size) return WP_FALSE;
    }
    *out = h;
    return WP_TRUE;
}

static void gfx_note_rootsig_refuse(u32 code) {
    if (code == WP_ROOTSIG_REFUSE_NONE || code >= WP_ROOTSIG_REFUSE_COUNT) return;
    __atomic_add_fetch(&g_rootsig_refusals[code], 1u, __ATOMIC_RELAXED);
}

static void gfx_note_pso_refuse(u32 code) {
    if (code == WP_PSO_REFUSE_NONE || code >= WP_PSO_REFUSE_COUNT) return;
    __atomic_add_fetch(&g_pso_refusals[code], 1u, __ATOMIC_RELAXED);
}

// ---------------------------------------------------------------------------
// THE REFUSAL SENTENCES, in one place each, and CAPPED through
// gfx_capture_refuse_log_ok. Centralised rather than written at the call site
// so a cap cannot be forgotten at one branch - the failure mode of a rule
// enforced by remembering it in six places is that the seventh place forgets.
// ---------------------------------------------------------------------------
// ONE SENTENCE PER LAYOUT REFUSAL, and capped like every other refusal line
// here: a root signature blob is handed to the hook by every pipeline built on
// it, so a persistent refusal repeats verbatim thousands of times and buries
// every other line in the file. The TRUE total is ALWAYS moved by
// gfx_note_rootsig_parse_refuse; only the WRITING is capped, and
// wp_rootsig_parse_refusal_count is what a reader should count.
//
// NO GENERIC LINE. There is no `default` arm that prints the code: an unhandled
// refusal would then print something true but useless, and the next person would
// read it as the reason. Silence is the honest output for a cause nobody has
// written a sentence for.
//
// WHY ONE TEMPLATE AND NOT A SWITCH WITH AN ARM PER CAUSE. This line carries the
// PARSER'S OWN NAME, and those names are pairwise distinct and say what happened
// - "descriptor-ranges-not-where-the-table-says" is a cause, not a category. A
// switch here would add twenty-three sentences that each restate the name in
// prose, and the twenty-third would be the one nobody edits when a twenty-fourth
// cause is added.
//
// ---------------------------------------------------------------------------
// THE ROOT-SIGNATURE VERSION WORD, read back out of the blob for ONE refusal.
//
// WHY IT IS READ HERE AND NOT TAKEN FROM THE PARSER. The parser's version out-
// parameter does not exist: wp_rootsig_layout_parse writes WpRootSigLayout::version
// only AFTER it has accepted the version, so on WP_RS_UNSUPPORTED_VERSION the
// number the reader most needs is the one number the struct does not carry. That
// is the parser's contract and this is not the place to change it, so the word is
// re-derived here - bounds-checked, read-only, and used for nothing but a
// sentence. The parser's CODE is still what decided the refusal; if the two ever
// disagree the code stands and only the number is wrong, which is the right way
// round for a wrong number.
//
// WHY THE SENTENCE NEEDS IT AT ALL. "The root signature version is unsupported" is
// true of every blob this module has ever declined, including a version it does
// model arriving malformed - so as a log line it distinguishes nothing. The
// engine's root-signature version is unknown until a boot, which is the whole
// reason the capture exists, and a refusal that does not say WHICH version arrived
// is a refusal the next reader cannot act on.
//
// THE BLOB'S CONTAINER VERSION IS NOT A SUBSTITUTE. All three measured blobs -
// 1.0 via D3D12SerializeRootSignature, and 1.0 and 1.1 via
// D3D12SerializeVersionedRootSignature - carry container major 1 minor 0. It is
// already in the record as version_major/version_minor and it says nothing about
// the root signature version; printing it here would be a plausible number that
// is not the one being asked about.
//
// THE VALUE IS PRINTED RAW, AND NOT CONVERTED TO major.minor.
// [FACT] Windows SDK um/d3d12.h: D3D_ROOT_SIGNATURE_VERSION_1_0 = 0x1,
// _1_1 = 0x2, _1_2 = 0x3. So the word is 1, 2 or 3 for every version that exists,
// and dividing it into a major and a minor would produce "0.1" for version 1.0 -
// a wrong number that looks like a right one. An unrecognised word prints as the
// word it is, which is the only honest form for a version this module does not
// model.
static BOOL gfx_rootsig_peek_sig_version(const u8* blob, u32 size, u32* out_version) {
    if (out_version) *out_version = 0u;
    struct WpDxbcInfo h;
    if (wp_dxbc_header(blob, size, &h) != WP_TRUE) return WP_FALSE;
    // The part table fits inside `size` and every offset is below
    // container_size - wp_dxbc_header has refused the cases where either is
    // false. What it does NOT check is that a part HEADER fits at that offset,
    // so the twelve bytes this reads are checked here. A bounds check that is
    // assumed rather than performed is not a bounds check, and this reads
    // memory the engine owns.
    for (u32 i = 0u; i < h.part_count; ++i) {
        const u32 off = gfx_rd32(blob + WP_DXBC_HEADER_BYTES + i * 4u);
        if ((u64)off + 8u + 4u > (u64)h.container_size) continue;
        const u8* tag = blob + off;
        const BOOL is_sig =
            (tag[0] == 'R' && tag[1] == 'T' && tag[2] == 'S' && tag[3] == '0') ||
            (tag[0] == 'S' && tag[1] == 'H' && tag[2] == 'D' && tag[3] == 'R');
        if (is_sig != WP_TRUE) continue;
        if (out_version) *out_version = gfx_rd32(blob + off + 8u);
        return WP_TRUE;
    }
    return WP_FALSE;
}
static void gfx_log_rootsig_layout_refuse(u32 code, const u8* blob, u32 blob_n) {
    if (code == (u32)WP_RS_OK || code >= (u32)WP_RS_COUNT) return;
    if (!gfx_capture_refuse_log_ok(WP_ROOTSIG_REFUSE_COUNT + code)) return;
    // THE ONE REFUSAL THAT NAMES A VALUE RATHER THAN A CATEGORY. Every other line
    // here is fully described by its name, because every other refusal is about
    // the SHAPE of the bytes. This one is about a NUMBER in them, and the number
    // is the whole content of the refusal: a reader who knows the engine is
    // sending 1.1 needs the reader to model 1.1, and one who is not cannot tell
    // that case from a corrupt header. So the version word is read back out of
    // the blob and printed RAW - see gfx_rootsig_peek_sig_version for why it is
    // not converted into major.minor, and why it is not substituted by the
    // container version.
    if (code == (u32)WP_RS_UNSUPPORTED_VERSION) {
        u32 ver = 0u;
        if (gfx_rootsig_peek_sig_version(blob, blob_n, &ver) == WP_TRUE) {
            wp_logf("%sREFUSED rootsig-layout (%s, code %u) - the %u-byte blob the "
                    "engine passed as pBlobWithRootSignature declares "
                    "D3D_ROOT_SIGNATURE_VERSION 0x%x (%u), which this module does "
                    "not model. 0x1 is 1.0, 0x2 is 1.1, 0x3 is 1.2; a word outside "
                    "that range is a version that does not exist.",
                    WP_GFX_LOG_TAG, wp_rootsig_parse_refusal_name(code), code,
                    blob_n, ver, ver);
        } else {
            // A version number this module could not read is a number it will
            // not print. Saying so is the difference between a reader who knows
            // the sentence is incomplete and one who assumes the blob said
            // something it did not.
            wp_logf("%sREFUSED rootsig-layout (%s, code %u) - the %u-byte blob the "
                    "engine passed as pBlobWithRootSignature declares a root "
                    "signature version this module does not model, and the version "
                    "word could NOT be read back out of the blob. The refusal is "
                    "the parser's; only the number is missing.",
                    WP_GFX_LOG_TAG, wp_rootsig_parse_refusal_name(code), code,
                    blob_n);
        }
        return;
    }
    wp_logf("%sREFUSED rootsig-layout (%s, code %u) - the %u-byte blob the",
            WP_GFX_LOG_TAG, wp_rootsig_parse_refusal_name(code), code, blob_n);
    wp_logf("%s  engine passed as pBlobWithRootSignature is not a layout this", WP_GFX_LOG_TAG);
    wp_logf("%s  module can read. The capture is NOT failed and the engine's", WP_GFX_LOG_TAG);
    wp_logf("%s  root signature and pipeline are unaffected; only the measured", WP_GFX_LOG_TAG);
    wp_logf("%s  layout is missing from the record. The total is in the census", WP_GFX_LOG_TAG);
    wp_logf("%s  summary's rootsig-layout rows, which are unconditional.", WP_GFX_LOG_TAG);
}

static void gfx_log_rootsig_refuse(u32 code, const void* blob, usize blob_n,
                                   HRESULT hr) {
    switch (code) {
    case WP_ROOTSIG_REFUSE_NO_ORIGINAL:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED rootsig-capture - no original CreateRootSignature "
                    "entry point, so slot %u was never overwritten. The engine's call "
                    "cannot be forwarded, which is a missing hook rather than a "
                    "capture decision.", WP_GFX_LOG_TAG,
                    (u32)WP_IDX_ID3D12DEVICE_CREATEROOTSIGNATURE);
        }
        return;
    case WP_ROOTSIG_REFUSE_NO_BLOB:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED rootsig-capture - pBlobWithRootSignature was %p with a "
                    "length of %u bytes. There is nothing to identify, and an "
                    "unidentified root signature is worse than an absent one.",
                    WP_GFX_LOG_TAG, blob, (u32)blob_n);
        }
        return;
    case WP_ROOTSIG_REFUSE_SHORT:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED rootsig-capture - the %u-byte blob is shorter than the "
                    "%u-byte DXBC container header.", WP_GFX_LOG_TAG, (u32)blob_n,
                    (u32)WP_DXBC_HEADER_BYTES);
        }
        return;
    case WP_ROOTSIG_REFUSE_MAGIC: {
        const u8* b = blob ? (const u8*)blob : WP_NULL;
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED rootsig-capture - the blob does not begin with the DXBC "
                    "container magic (%02x %02x %02x %02x), so it is not a serialized "
                    "root signature this module can identify.",
                    WP_GFX_LOG_TAG, b ? b[0] : 0u, b ? b[1] : 0u,
                    b ? b[2] : 0u, b ? b[3] : 0u);
        }
        return;
    }
    case WP_ROOTSIG_REFUSE_HEADER:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED rootsig-capture - the container header of a %u-byte blob "
                    "is inconsistent with the bytes offered: ContainerSizeInBytes or "
                    "PartCount does not fit inside them. The blob is truncated or "
                    "misaligned, and its part table would read past the end.",
                    WP_GFX_LOG_TAG, (u32)blob_n);
        }
        return;
    case WP_ROOTSIG_REFUSE_CALL_FAILED:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED rootsig-capture - the engine's CreateRootSignature "
                    "returned 0x%08x, so no root signature exists to record. The "
                    "status was passed back unchanged.", WP_GFX_LOG_TAG, (u32)hr);
        }
        return;
    case WP_ROOTSIG_REFUSE_NULL_OBJECT:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED rootsig-capture - CreateRootSignature reported success "
                    "but wrote no interface pointer through ppRootSignature, so there "
                    "is no object to key a record on.", WP_GFX_LOG_TAG);
        }
        return;
    case WP_ROOTSIG_REFUSE_FAULT:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED rootsig-capture - reading the %u-byte blob faulted and "
                    "the barrier caught it. The engine's CreateRootSignature was still "
                    "called with its own arguments; only the capture was lost.",
                    WP_GFX_LOG_TAG, (u32)blob_n);
        }
        return;
    default:
        return;         // no generic "failed" line, ever
    }
}

static void gfx_log_pso_refuse(u32 code, const u8* blob, u32 size, HRESULT hr,
                               u32 dxil_refusal) {
    switch (code) {
    case WP_PSO_REFUSE_NO_ORIGINAL:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED pso-capture - no original CreateComputePipelineState "
                    "entry point, so slot %u was never overwritten. The engine's call "
                    "cannot be forwarded, which is a missing hook rather than a "
                    "capture decision.", WP_GFX_LOG_TAG,
                    (u32)WP_IDX_ID3D12DEVICE_CREATECOMPUTEPIPELINESTATE);
        }
        return;
    case WP_PSO_REFUSE_NULL_OBJECT:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED pso-capture - CreateComputePipelineState reported success "
                    "but wrote no interface pointer through ppPipelineState, so there "
                    "is no object to key a record on.", WP_GFX_LOG_TAG);
        }
        return;
    case WP_PSO_REFUSE_NULL_DESC:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED pso-capture - the engine passed a null "
                    "D3D12_COMPUTE_PIPELINE_STATE_DESC, so there is no bytecode pointer "
                    "to record. The driver was still given the call it was given; only "
                    "the capture is skipped.", WP_GFX_LOG_TAG);
        }
        return;
    case WP_PSO_REFUSE_NULL_BYTECODE:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED pso-capture - pShaderBytecode was %p with a length of "
                    "%u bytes, so there is no container to identify.",
                    WP_GFX_LOG_TAG, blob, size);
        }
        return;
    case WP_PSO_REFUSE_SHORT:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED pso-capture - the %u-byte compute container is shorter "
                    "than the %u-byte DXBC container header.",
                    WP_GFX_LOG_TAG, size, (u32)WP_DXBC_HEADER_BYTES);
        }
        return;
    case WP_PSO_REFUSE_MAGIC:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED pso-capture - the compute bytecode does not begin with "
                    "the DXBC container magic (%02x %02x %02x %02x), so it is not a "
                    "container this module can read.",
                    WP_GFX_LOG_TAG, blob ? blob[0] : 0u, blob ? blob[1] : 0u,
                    blob ? blob[2] : 0u, blob ? blob[3] : 0u);
        }
        return;
    case WP_PSO_REFUSE_PARSE:
        // The PARSER'S OWN REASON, by name and by number. One umbrella row in the
        // summary and the exact cause in the log: "the container did not parse" on
        // its own is not actionable, and the parser already knows which piece of
        // evidence was missing.
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED pso-capture - wp_dxil_identify refused the %u-byte "
                    "container: %s (code %u). The pipeline was still created by the "
                    "driver with the engine's own bytecode; only the record was lost.",
                    WP_GFX_LOG_TAG, size, wp_dxil_refusal_name(dxil_refusal),
                    dxil_refusal);
        }
        return;
    case WP_PSO_REFUSE_CALL_FAILED:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED pso-capture - the engine's CreateComputePipelineState "
                    "returned 0x%08x, so no pipeline exists to record. The status was "
                    "passed back unchanged.", WP_GFX_LOG_TAG, (u32)hr);
        }
        return;
    case WP_PSO_REFUSE_FAULT:
        if (gfx_capture_refuse_log_ok(code)) {
            wp_logf("%sREFUSED pso-capture - reading the %u-byte compute container "
                    "faulted and the barrier caught it. The pipeline was still created "
                    "by the driver with the engine's own bytecode; only the record was "
                    "lost.", WP_GFX_LOG_TAG, size);
        }
        return;
    default:
        return;         // no generic "failed" line, ever
    }
}

// ---------------------------------------------------------------------------
// THE ROOT-SIGNATURE CAPTURE, run BEFORE the forward so nothing the engine may
// reclaim on return is read afterwards. The caller's own stack memory is
// guaranteed valid for the DURATION of the call, which includes this moment,
// and not necessarily one instruction later - so a capture after the forward
// would be reading a lifetime the SDK does not promise.
//
// It has its OWN barrier, and that is what makes the hook fail safe rather than
// merely guarded: a fault here is caught HERE, leaves this function returning
// WP_FALSE, and the hook still forwards. Inside the hook's own barrier the same
// fault would skip the forward entirely, and an engine that never got its root
// signature would lose every pipeline built on it.
// ---------------------------------------------------------------------------
static WP_NOINLINE BOOL gfx_rootsig_capture(const void* blob, usize blob_n,
                               struct WpRootSigInfo* out, u32* refuse) {
    if (refuse) *refuse = WP_ROOTSIG_REFUSE_NONE;
    // Zeroed FIRST and unconditionally, so that every refusal path - including a
    // fault - leaves a record a reader can trust rather than a partly-written
    // one they cannot tell from a good one.
    for (u32 i = 0; i < (u32)sizeof(*out); ++i) ((u8*)out)[i] = 0u;
    out->layout_flags = WP_RSP_F_LAYOUT_UNAVAILABLE;
    u32 code = WP_ROOTSIG_REFUSE_NONE;
    // NAMED FOR WHAT IT MEANS, not for what it feels like. "reached" reads as
    // "the capture succeeded", and it does not - it means THE BARRIER DID NOT
    // FIRE. Those are opposites, and a flag whose name means the opposite of its
    // value gets set on the wrong branch by anyone not already holding both
    // meanings in their head. That is not hypothetical: it is the defect the first
    // real build found, in this file, twice. `barrier_ran` cannot be misread.
    volatile u32 barrier_ran = 0u;
    WP_BARRIER_BEGIN
        if (!blob || blob_n == 0u) {
            code = WP_ROOTSIG_REFUSE_NO_BLOB;
        } else if (blob_n > (usize)0xFFFFFFFFu) {
            code = WP_ROOTSIG_REFUSE_HEADER;
        } else if (blob_n < (usize)WP_DXBC_HEADER_BYTES) {
            code = WP_ROOTSIG_REFUSE_SHORT;
        } else {
            const u8* b = (const u8*)blob;
            if (b[0] != 0x44u || b[1] != 0x58u ||
                b[2] != 0x42u || b[3] != 0x43u) {
                code = WP_ROOTSIG_REFUSE_MAGIC;
            } else {
                struct WpDxbcInfo h;
                if (!wp_dxbc_header(b, (u32)blob_n, &h)) {
                    // wp_dxbc_header already rejected the short case and the
                    // magic above, so reaching here means a HEADER or a PART
                    // OFFSET is inconsistent with the bytes offered. It does not
                    // say which, so the caller is told the honest umbrella here
                    // and the header-level reason is re-derived below rather
                    // than reported as a cause it may not be.
                    code = WP_ROOTSIG_REFUSE_HEADER;
                } else {
                    out->blob_size      = (u32)blob_n;
                    out->part_count     = h.part_count;
                    out->version_major  = h.version_major;
                    out->version_minor  = h.version_minor;
                    out->magic[0] = b[0]; out->magic[1] = b[1];
                    out->magic[2] = b[2]; out->magic[3] = b[3];
                    gfx_sha8(b, (u32)blob_n, out->sha8);
                    // THE LAYOUT IS NOW MEASURED from the blob the engine just
                    // handed us, and only after wp_dxbc_header has agreed the
                    // container is a container. On success the record carries the
                    // engine's own NumParameters and every parameter's type,
                    // count, register, register space and visibility.
                    //
                    // On refusal WP_RSP_F_LAYOUT_UNAVAILABLE STAYS SET and
                    // param_count stays 0, which is a different statement from
                    // the one this comment used to make: not "the API does not
                    // expose it" but "the parser looked and declined". The
                    // parser's own reason is counted by wp_rootsig_parse_refusal_count
                    // and named by wp_rootsig_parse_refusal_name, so the flag says
                    // THAT rather than covering every cause with one word.
                    {
                        u32 layout_refusal = 0u;
                        if (wp_rootsig_parse_layout(b, (u32)blob_n, out,
                                                   &layout_refusal) == WP_TRUE) {
                            // LAYOUT_UNAVAILABLE is NOT set: the parser read a
                            // binding contract out of the engine's own bytes.
                            out->layout_flags &= ~(u32)WP_RSP_F_LAYOUT_UNAVAILABLE;
                        }
                        // On refusal `out` still carries the container facts and
                        // still has LAYOUT_UNAVAILABLE set. The capture is NOT
                        // failed for it: the root signature exists whatever this
                        // module could or could not measure, and failing the
                        // capture here would lose the record, not the feature.
                        gfx_log_rootsig_layout_refuse(layout_refusal, b, (u32)blob_n);
                    }
                }
            }
        }
        // SET ON EVERY PATH OUT OF THE BODY, which is what makes it mean what its
        // name says. With it set only on the success branch, every ordinary
        // refusal - missing blob, short blob, bad magic - fell through to the
        // `if (!barrier_ran)` arm and was reported as WP_ROOTSIG_REFUSE_FAULT.
        // The log said "reading the 0-byte blob faulted and the barrier caught it"
        // for a NULL blob that was never read. Seven selftests failed and every
        // message pointed at a page fault that never happened - which is the
        // whole argument for a distinct code per cause arriving as evidence
        // against me: a refusal that names the wrong cause sends the next person
        // looking in the wrong place.
        barrier_ran = 1u;
    WP_BARRIER_END
    if (!barrier_ran) {
        // A fault is its OWN refusal, never folded into one of the others: a
        // record that says "bad magic" when the real answer is "the read
        // faulted" sends the next person looking in the wrong place.
        code = WP_ROOTSIG_REFUSE_FAULT;
        for (u32 i = 0; i < (u32)sizeof(*out); ++i) ((u8*)out)[i] = 0u;
        out->layout_flags = WP_RSP_F_LAYOUT_UNAVAILABLE;
    }
    if (code != WP_ROOTSIG_REFUSE_NONE) {
        if (refuse) *refuse = code;
        return WP_FALSE;
    }
    return WP_TRUE;
}

void wp_rootsig_record(const struct WpRootSigInfo* sig, void* returned_root_sig) {
    if (!sig || !returned_root_sig) return;
    const u32 mask = WP_ROOTSIG_SLOTS - 1u;
    u32 start = (u32)(((usize)returned_root_sig >> 4) & (usize)mask);
    gfx_census_lock();
    u32 i = start;
    u32 free_slot = WP_ROOTSIG_SLOTS;
    BOOL found = WP_FALSE;
    for (u32 probe = 0; probe <= mask; ++probe) {
        if (g_rootsigs[i].rs == returned_root_sig) { found = WP_TRUE; break; }
        if (g_rootsigs[i].rs == WP_NULL) {
            if (free_slot == WP_ROOTSIG_SLOTS) free_slot = i;
            break;
        }
        i = (i + 1u) & mask;
    }
    if (found) {
        // Replace on a pointer match: an object recreated at a recycled address
        // must not leave the previous occupant's layout standing.
        g_rootsigs[i].info = *sig;
    } else if (free_slot != WP_ROOTSIG_SLOTS) {
        g_rootsigs[free_slot].rs = returned_root_sig;
        g_rootsigs[free_slot].info = *sig;
        g_rootsig_n = g_rootsig_n + 1u;
    } else {
        // A DROPPED RECORD, counted and reported, never silently the same as a
        // capture. This is the whole lesson of the 2026-10-01 census summary,
        // which printed 0 for something that had refused 614,607 times.
        __atomic_add_fetch(&g_rootsig_dropped, 1u, __ATOMIC_RELAXED);
        __atomic_store_n(&g_rootsig_full, 1u, __ATOMIC_RELAXED);
    }
    g_rootsig_last = returned_root_sig;
    gfx_census_unlock();
}

BOOL wp_rootsig_get(struct WpRootSigInfo* out) {
    if (!out) return WP_FALSE;
    for (u32 i = 0; i < (u32)sizeof(*out); ++i) ((u8*)out)[i] = 0u;
    out->layout_flags = WP_RSP_F_LAYOUT_UNAVAILABLE;
    if (!g_rootsig_last) return WP_FALSE;
    return wp_rootsig_find(g_rootsig_last, out);
}

// THE INDEXED WALK. wp_rootsig_find needs a key this module only ever learns by
// hooking a call, so it can answer "what was this root signature" and cannot
// answer "list everything you captured". The census summary has no other way to
// reach a record whose creating call is long gone, which is why the measured
// layout was not readable: the capture wrote it into the slot array and no path
// led out of it, so a boot that captured the engine's real signature would have
// logged nothing a shader author could compile against. A capture nobody can
// read is the same defect as no capture at all.
//
// So the census enumerates by slot index instead. Enumeration rather than lookup,
// deliberately: the summary wants EVERY layout, and a key-based walk would have
// to guess keys to find one. The scan is bounded by the slot count, takes the
// census lock (the same lock wp_rootsig_find takes, because this reads a table
// writers insert into), and returns WP_FALSE past the end so a caller that loops
// forever is a caller that stops.
//
// A NULL SLOT IS SKIPPED, NOT TERMINATED. The array is open-addressed and
// find() early-outs on the first empty slot, but that early-out is valid only
// along a single probe sequence from a key that IS present. Walking indices sees
// the holes a collision probe leaves behind, and stopping at the first one would
// silently truncate the listing - which for a census is the worst possible
// failure: a shorter answer that reads like a complete one.
BOOL wp_rootsig_at(u32 index, struct WpRootSigInfo* out) {
    if (!out) return WP_FALSE;
    if (index >= (u32)WP_ROOTSIG_SLOTS) return WP_FALSE;
    gfx_census_lock();
    const struct WpRootSigSlot* slot = &g_rootsigs[index];
    if (slot->rs == WP_NULL) {
        gfx_census_unlock();
        return WP_FALSE;
    }
    *out = slot->info;
    gfx_census_unlock();
    return WP_TRUE;
}

BOOL wp_rootsig_find(void* root_sig, struct WpRootSigInfo* out) {
    if (!root_sig || !out) return WP_FALSE;
    const u32 mask = WP_ROOTSIG_SLOTS - 1u;
    u32 i = (u32)(((usize)root_sig >> 4) & (usize)mask);
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        if (g_rootsigs[i].rs == root_sig) {
            *out = g_rootsigs[i].info;
            gfx_census_unlock();
            return WP_TRUE;
        }
        if (g_rootsigs[i].rs == WP_NULL) break;
        i = (i + 1u) & mask;
    }
    gfx_census_unlock();
    return WP_FALSE;
}

// ---------------------------------------------------------------------------
// THE COMPUTE-PSO CAPTURE. Everything the descriptor carries is copied out -
// pRootSignature, the CS bytecode pointer and length, NodeMask, Flags and the
// cached blob - and the container is identified by wp_dxil_identify, so the
// record answers "which shader is this, what is it called, and what was it
// bound against" without anybody having to guess.
//
// THE BYTECODE IS COPIED BEFORE THE PARSER SEES IT. That is the property the
// scratch is for: wp_dxil_identify is specified pure, but a promise about a
// function this module does not own is not a property, and engine memory is not
// this module's to risk. The copy is bounded, so an oversized container takes the
// in-place path - counted and capped in the log, never silent, because a silent
// truncation here would be a parser reading a prefix and reporting a wrong entry
// point.
// ---------------------------------------------------------------------------
void wp_pso_record_compute(const u8* blob, u32 size, const void* desc,
                           void* returned_pso) {
    // The two refusals reachable before anything is read. Logged here rather than
    // left to the caller's dispatcher, because the caller never sees them: it has
    // already got a non-null object and descriptor by the time it calls.
    if (!returned_pso) {
        gfx_note_pso_refuse(WP_PSO_REFUSE_NULL_OBJECT);
        gfx_log_pso_refuse(WP_PSO_REFUSE_NULL_OBJECT, blob, size, (HRESULT)0, 0u);
        return;
    }
    if (!desc) {
        gfx_note_pso_refuse(WP_PSO_REFUSE_NULL_DESC);
        gfx_log_pso_refuse(WP_PSO_REFUSE_NULL_DESC, blob, size, (HRESULT)0, 0u);
        return;
    }
    // The parser's refusal reason, hoisted OUT of the barrier so the dispatcher
    // below can name it. Zero until the parser has actually run, which is why the
    // non-parse reasons pass it unused.
    volatile u32 dxil_reason = 0u;
    const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* d =
        (const struct D3D12_COMPUTE_PIPELINE_STATE_DESC*)desc;
    struct WpPsoInfo info;
    for (u32 i = 0; i < (u32)sizeof info; ++i) ((u8*)&info)[i] = 0u;

    u32 code = WP_PSO_REFUSE_NONE;
    // Same flag, same meaning, same rename as the root-signature capture above.
    volatile u32 barrier_ran = 0u;
    WP_BARRIER_BEGIN
        // The descriptor fields are the ENGINE's own arguments, copied here
        // while `desc` is certainly live, and never read from the caller's
        // memory again.
        info.root_signature   = d->pRootSignature;
        info.blob_size        = (u32)d->CS.BytecodeLength;
        info.node_mask        = d->NodeMask;
        info.pso_flags        = d->Flags;
        info.cached_blob_size = (u32)d->CachedPSO.CachedBlobSizeInBytes;
        info.have_cached_blob = (d->CachedPSO.pCachedBlob != WP_NULL) ? WP_TRUE
                                                                     : WP_FALSE;
        if (!blob || size == 0u) {
            code = WP_PSO_REFUSE_NULL_BYTECODE;
        } else if (size < WP_DXBC_HEADER_BYTES) {
            code = WP_PSO_REFUSE_SHORT;
        } else if (blob[0] != 0x44u || blob[1] != 0x58u ||
                   blob[2] != 0x42u || blob[3] != 0x43u) {
            code = WP_PSO_REFUSE_MAGIC;
        } else {
            struct WpDxbcInfo h;
            if (!wp_dxbc_header(blob, size, &h)) {
                code = WP_PSO_REFUSE_PARSE;
            } else {
                info.part_count    = h.part_count;
                info.version_major = h.version_major;
                info.version_minor = h.version_minor;
                info.magic[0] = blob[0]; info.magic[1] = blob[1];
                info.magic[2] = blob[2]; info.magic[3] = blob[3];
                gfx_sha8(blob, size, info.sha8);

                struct WpDxilInfo di;
                for (u32 i = 0; i < (u32)sizeof di; ++i) ((u8*)&di)[i] = 0u;
                const u8* parse_from = blob;
                u8* buf = WP_NULL;
                if (size <= WP_PSO_BLOB_SCRATCH) buf = gfx_claim_scratch();
                if (buf) {
                    for (u32 i = 0; i < size; ++i) buf[i] = blob[i];
                    parse_from = buf;
                } else {
                    // No scratch - the container is larger than one buffer, or all
                    // eight are busy. Counted, never silent, and NEVER a
                    // truncation: refusing would lose a shader we could have named,
                    // and a prefix would produce a confidently wrong entry point.
                    __atomic_add_fetch(&g_pso_inplace, 1u, __ATOMIC_RELAXED);
                    if (__atomic_add_fetch(&g_pso_inplace_logged, 1u,
                                           __ATOMIC_RELAXED) <=
                        WP_GFX_CAPTURE_REFUSE_LOG_MAX) {
                        wp_logf("%spso-capture - a %u-byte container exceeded the "
                                "%u-byte scratch, so wp_dxil_identify read the engine's "
                                "buffer in place. The parser is specified pure and "
                                "non-mutating, so the answer is the same one the copy "
                                "would have given; the copy exists so a future parser "
                                "cannot WRITE engine memory. It is NOT a truncation - "
                                "the parser saw all %u bytes. This line is capped at "
                                "%u; the true total is in the census summary.",
                                WP_GFX_LOG_TAG, size,
                                (u32)WP_PSO_BLOB_SCRATCH, size,
                                (u32)WP_GFX_CAPTURE_REFUSE_LOG_MAX);
                    }
                }
                // OUTSIDE ANY LOCK. The buffer is this call's own claim and the
                // parser touches no shared state, so a multi-thousand-PSO init does
                // not serialise on a memcpy - which is the whole reason the pool
                // has eight slots rather than one.
                u32 reason_here = 0u;
                const BOOL parsed =
                    wp_dxil_identify_ex(parse_from, size, &di, &reason_here);
                dxil_reason = reason_here;
                gfx_release_scratch(buf);
                if (!parsed) {
                    code = WP_PSO_REFUSE_PARSE;
                } else {
                    info.shader_kind = di.shader_kind;
                    if (di.part_count) info.part_count = di.part_count;
                    for (u32 i = 0; i < (u32)sizeof info.entry_point - 1u; ++i) {
                        info.entry_point[i] = di.entry_point[i];
                        if (!di.entry_point[i]) break;
                    }
                    // The parser's own digest wins when it produced one: it has
                    // seen the whole container, including parts this module does
                    // not read. Ours is the fallback for a parser that reports no
                    // digest, and the two are never mixed.
                    BOOL have_sha = WP_FALSE;
                    for (u32 i = 0; i < 8u; ++i) {
                        if (di.sha8[i]) { have_sha = WP_TRUE; break; }
                    }
                    if (have_sha) {
                        for (u32 i = 0; i < 8u; ++i) info.sha8[i] = di.sha8[i];
                    }
                }
            }
        }
        // SAME RULE AND THE SAME DEFECT, in the second of the two places it
        // appeared. With the flag set only on the parse success branch, every
        // ordinary refusal - no bytecode, short bytecode, bad magic, unparseable
        // container - was reported as WP_PSO_REFUSE_FAULT, and the log said
        // "reading the 4-byte compute container faulted" about a buffer the
        // refusal path never read past its length. Seven of the eleven failing
        // selftests were this one line, in one build, in this file.
        barrier_ran = 1u;
    WP_BARRIER_END
    if (!barrier_ran) {
        code = WP_PSO_REFUSE_FAULT;
        for (u32 i = 0; i < (u32)sizeof info; ++i) ((u8*)&info)[i] = 0u;
    }
    if (code != WP_PSO_REFUSE_NONE) {
        gfx_note_pso_refuse(code);
        // ONE SENTENCE PER REASON, written once by gfx_log_pso_refuse and capped
        // there. A refusal loses one feature, and a reader holding a single
        // umbrella line cannot tell a missing blob from a truncated one - which is
        // the whole reason these are separate enum values rather than a bool.
        gfx_log_pso_refuse(code, blob, size, (HRESULT)0, dxil_reason);
        return;                                  // the engine already has its PSO
    }

    const u32 mask = WP_PSO_SLOTS - 1u;
    u32 start = (u32)(((usize)returned_pso >> 4) & (usize)mask);
    gfx_census_lock();
    u32 i = start;
    u32 free_slot = WP_PSO_SLOTS;
    BOOL found = WP_FALSE;
    for (u32 probe = 0; probe <= mask; ++probe) {
        if (g_psos[i].pso == returned_pso) { found = WP_TRUE; break; }
        if (g_psos[i].pso == WP_NULL) {
            if (free_slot == WP_PSO_SLOTS) free_slot = i;
            break;
        }
        i = (i + 1u) & mask;
    }
    if (found) {
        g_psos[i].info = info;
    } else if (free_slot != WP_PSO_SLOTS) {
        g_psos[free_slot].pso = returned_pso;
        g_psos[free_slot].info = info;
        g_psos_n = g_psos_n + 1u;
    } else {
        __atomic_add_fetch(&g_psos_dropped, 1u, __ATOMIC_RELAXED);
        __atomic_store_n(&g_psos_full, 1u, __ATOMIC_RELAXED);
    }
    g_pso_last = returned_pso;
    gfx_census_unlock();
    __atomic_add_fetch(&g_psos_captured, 1u, __ATOMIC_RELAXED);
}

// THE INDEXED WALK, for the same reason wp_rootsig_at exists and with the same
// hazard: a NULL slot is SKIPPED, not treated as the end. See that function's
// comment for why an early-out on the first empty slot is valid for a keyed
// lookup and wrong for an index sweep.
BOOL wp_pso_at(u32 index, struct WpPsoInfo* out) {
    if (!out) return WP_FALSE;
    if (index >= (u32)WP_PSO_SLOTS) return WP_FALSE;
    gfx_census_lock();
    const struct WpPsoSlot* slot = &g_psos[index];
    if (slot->pso == WP_NULL) {
        gfx_census_unlock();
        return WP_FALSE;
    }
    *out = slot->info;
    gfx_census_unlock();
    return WP_TRUE;
}

BOOL wp_pso_find(void* pso, struct WpPsoInfo* out) {
    if (!pso || !out) return WP_FALSE;
    const u32 mask = WP_PSO_SLOTS - 1u;
    u32 i = (u32)(((usize)pso >> 4) & (usize)mask);
    gfx_census_lock();
    for (u32 probe = 0; probe <= mask; ++probe) {
        if (g_psos[i].pso == pso) {
            *out = g_psos[i].info;
            gfx_census_unlock();
            return WP_TRUE;
        }
        if (g_psos[i].pso == WP_NULL) break;
        i = (i + 1u) & mask;
    }
    gfx_census_unlock();
    return WP_FALSE;
}

u32 wp_rootsig_count(void)   { return __atomic_load_n(&g_rootsig_n, __ATOMIC_RELAXED); }
u32 wp_pso_count(void)       { return __atomic_load_n(&g_psos_n, __ATOMIC_RELAXED); }
u32 wp_rootsig_seen(void)    { return __atomic_load_n(&g_rootsig_seen, __ATOMIC_RELAXED); }
u32 wp_pso_seen(void)        { return __atomic_load_n(&g_psos_seen, __ATOMIC_RELAXED); }
u32 wp_rootsig_captured(void){ return __atomic_load_n(&g_rootsig_captured, __ATOMIC_RELAXED); }
u32 wp_pso_compute_count(void) {
    return __atomic_load_n(&g_psos_captured, __ATOMIC_RELAXED);
}
u32 wp_pso_substitute_count(void) {
    // FORWARDS, rather than keeping a second word here. The count is owned by
    // src/d3d12/pso_substitute.cpp, which is the only thing that moves it; a
    // second copy in this file would be a second number a reader could believe
    // and a second one nothing keeps in step. This function is the shared
    // interface's name for it and stays declared in d3d12.h.
    return wp_pso_substitute_substituted();
}
u32 wp_rootsig_dropped(void) { return __atomic_load_n(&g_rootsig_dropped, __ATOMIC_RELAXED); }
u32 wp_pso_dropped(void)     { return __atomic_load_n(&g_psos_dropped, __ATOMIC_RELAXED); }

u32 wp_rootsig_refuse_count(u32 code) {
    if (code >= WP_ROOTSIG_REFUSE_COUNT) return 0u;
    return __atomic_load_n(&g_rootsig_refusals[code], __ATOMIC_RELAXED);
}

u32 wp_pso_refuse_count(void) {
    u32 total = 0u;
    for (u32 i = 1u; i < WP_PSO_REFUSE_COUNT; ++i) {
        total += __atomic_load_n(&g_pso_refusals[i], __ATOMIC_RELAXED);
    }
    return total;
}

u32 wp_pso_refuse_count_at(u32 code) {
    if (code >= WP_PSO_REFUSE_COUNT) return 0u;
    return __atomic_load_n(&g_pso_refusals[code], __ATOMIC_RELAXED);
}

u32 wp_pso_inplace_count(void) {
    return __atomic_load_n(&g_pso_inplace, __ATOMIC_RELAXED);
}

// Refusal detail lines counted but NOT written. Reported by the census summary
// beside the true counts, so a reader who counted lines in the file can tell
// that what they see is fewer than what happened - which is the whole point of
// capping rather than of staying silent.
u32 wp_capture_refuse_suppressed(void) {
    const u32 n = WP_ROOTSIG_REFUSE_COUNT + WP_PSO_REFUSE_COUNT;
    u32 total = 0u;
    for (u32 i = 0u; i < n; ++i) {
        u32 seen = gfx_capture_refuse_logged(i);
        total += (seen > WP_GFX_CAPTURE_REFUSE_LOG_MAX)
                     ? (seen - WP_GFX_CAPTURE_REFUSE_LOG_MAX) : 0u;
    }
    // The in-place overflow line carries its own counter and its own cap and is
    // part of the same volume budget: it fires once per oversized container.
    u32 ip = __atomic_load_n(&g_pso_inplace_logged, __ATOMIC_RELAXED);
    total += (ip > WP_GFX_CAPTURE_REFUSE_LOG_MAX)
                 ? (ip - WP_GFX_CAPTURE_REFUSE_LOG_MAX) : 0u;
    return total;
}

// Detail lines WRITTEN OR ELIGIBLE TO BE WRITTEN for one refusal reason - the
// uncapped count the cap applies to. `code` indexes the rootsig and pso tables
// together: 0..WP_ROOTSIG_REFUSE_COUNT-1 are root-signature reasons and from there
// up are compute-PSO reasons. Exposed because a selftest has to be able to check
// the CAP arithmetic, and a cap that cannot be observed is a cap that can be
// wrong silently.
u32 wp_capture_refuse_log_count(u32 code) {
    if (code >= WP_ROOTSIG_REFUSE_COUNT + WP_PSO_REFUSE_COUNT) return 0u;
    return gfx_capture_refuse_logged(code);
}

// ---------------------------------------------------------------------------
// THE HOOKS.
//
// CreateRootSignature, the SDK's declaration at um/d3d12.h:9047. The blob form
// is NOT a choice - it is what the method takes - and getting it wrong would
// read a serialized root signature as a descriptor and "capture" a NumParameters
// that is really part of the container header.
//
// HRESULT RETURNED UNCHANGED, which is the same lesson the committed-resource
// hook's comment records: a hook that computes a status and drops it leaves the
// engine reading whatever happened to be in RAX. The engine would go on to build
// pipelines against a root signature this module never created.
//
// FAILS SAFE. The capture runs first and has its own barrier, so a fault in it
// cannot skip the forward. The forward is unconditional otherwise. There is no
// path through this function on which the engine's CreateRootSignature is not
// called with the engine's own arguments.
// ---------------------------------------------------------------------------
WP_NOINLINE HRESULT __stdcall gfx_hook_create_rootsig(void* dev, u32 node_mask,
        const void* blob, usize blob_size, const WpGuid* riid, void** out) {
    __atomic_add_fetch(&g_rootsig_seen, 1u, __ATOMIC_RELAXED);
    if (!g_real_create_rootsig) {
        gfx_note_rootsig_refuse(WP_ROOTSIG_REFUSE_NO_ORIGINAL);
        gfx_log_rootsig_refuse(WP_ROOTSIG_REFUSE_NO_ORIGINAL, blob, blob_size,
                               WP_D3D12_E_FAIL);
        return WP_D3D12_E_FAIL;
    }

    struct WpRootSigInfo info;
    u32 refuse = WP_ROOTSIG_REFUSE_NONE;
    const BOOL have = gfx_rootsig_capture(blob, blob_size, &info, &refuse);
    if (!have) {
        gfx_note_rootsig_refuse(refuse);
        // NO GENERIC "refusal code %u" LINE. An unhandled code would be a
        // programming error in THIS file, and printing the number would put a
        // useless line in a boot log while the useful one - the reason a reader
        // needs - went missing. The count still moves, so the summary row shows
        // that it happened.
        gfx_log_rootsig_refuse(refuse, blob, blob_size, WP_D3D12_E_FAIL);
    }

    volatile HRESULT hr = WP_D3D12_E_FAIL;
    WP_BARRIER_BEGIN
        // Every argument forwarded, in the SDK's order, untouched.
        hr = g_real_create_rootsig(dev, node_mask, blob, blob_size, riid, out);
        if (hr < 0) {
            gfx_note_rootsig_refuse(WP_ROOTSIG_REFUSE_CALL_FAILED);
            gfx_log_rootsig_refuse(WP_ROOTSIG_REFUSE_CALL_FAILED, blob, blob_size, hr);
        } else if (!out || !*out) {
            gfx_note_rootsig_refuse(WP_ROOTSIG_REFUSE_NULL_OBJECT);
            gfx_log_rootsig_refuse(WP_ROOTSIG_REFUSE_NULL_OBJECT, blob, blob_size, hr);
        } else if (have) {
            wp_rootsig_record(&info, *out);
        }
    WP_BARRIER_END
    return hr;
}

// CreateComputePipelineState, the SDK's declaration at um/d3d12.h:9021. The
// descriptor is forwarded by POINTER and UNMODIFIED - not copied over the
// caller's, not rebuilt field by field. A rebuilt descriptor would be a
// re-implementation, and a re-implementation of a pipeline descriptor is a
// descriptor this module got wrong.
WP_NOINLINE HRESULT __stdcall gfx_hook_create_compute_pso(void* dev,
        const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* desc,
        const WpGuid* riid, void** out) {
    __atomic_add_fetch(&g_psos_seen, 1u, __ATOMIC_RELAXED);
    if (!g_real_create_compute_pso) {
        gfx_note_pso_refuse(WP_PSO_REFUSE_NO_ORIGINAL);
        gfx_log_pso_refuse(WP_PSO_REFUSE_NO_ORIGINAL, WP_NULL, 0u, WP_D3D12_E_FAIL,
                           0u);
        return WP_D3D12_E_FAIL;
    }

    // The descriptor is the ENGINE's memory and stays the engine's: what is read
    // from it is read HERE, before the forward, and never again.
    struct D3D12_COMPUTE_PIPELINE_STATE_DESC snap;
    snap.pRootSignature = WP_NULL;
    snap.CS.pShaderBytecode = WP_NULL;
    snap.CS.BytecodeLength = 0u;
    snap.NodeMask = 0u;
    snap._pad0 = 0u;
    snap.CachedPSO.pCachedBlob = WP_NULL;
    snap.CachedPSO.CachedBlobSizeInBytes = 0u;
    snap.Flags = 0u;
    if (desc) snap = *desc;

    // THE NULL-DESCRIPTOR CASE IS DECIDED HERE, NOT DOWNSTREAM. Without this the
    // snapshot would be a zeroed descriptor and wp_pso_record_compute would
    // report "no bytecode behind it" - a refusal about a field the ENGINE never
    // supplied, reported for a call the engine made with a null argument. Two
    // different faults, two different next steps, so they get two rows.
    const BOOL have_desc = (desc != WP_NULL) ? WP_TRUE : WP_FALSE;

    // THE SUBSTITUTION DECISION, TAKEN BEFORE THE FORWARD AND INDEPENDENTLY OF IT.
    //
    // `sub` starts as the engine's own descriptor and differs from it in at most
    // two fields, so on every refusal below the engine is handed `desc` - the
    // caller's own pointer, not this copy - exactly as it would have been with
    // this module absent.
    //
    // It runs BEFORE the barrier on purpose. Inside the barrier a fault in the
    // decision would skip the forward entirely, and an engine that never got its
    // pipeline would lose every pass built on it; the rootsig capture above
    // already argues this at length and the same reasoning applies here.
    struct D3D12_COMPUTE_PIPELINE_STATE_DESC sub = snap;
    // NOT volatile, and deliberately. `substituted` below IS, because it is
    // assigned inside the barrier and read outside it. `sub_refusal` is written
    // before the barrier and never read after it, so qualifying it volatile would
    // have bought nothing and cost a cast that drops the qualifier at the call -
    // which is exactly the kind of cast that later gets copied somewhere it is
    // load-bearing.
    u32 sub_refusal = WP_SUB_REFUSE_NONE;
    volatile BOOL substituted = WP_FALSE;
    if (have_desc) {
        substituted = wp_pso_substitute_apply(&snap, &sub, &sub_refusal);
    }

    volatile HRESULT hr = WP_D3D12_E_FAIL;
    WP_BARRIER_BEGIN
        hr = g_real_create_compute_pso(dev, substituted ? &sub : desc, riid, out);
        // THE ENGINE IS NEVER LEFT WITHOUT A PIPELINE BECAUSE OF US. If the driver
        // refused OUR substitute, the engine's own blob is forwarded straight
        // away and the engine gets a working pipeline; the fact is recorded after
        // the fact, so this only ever reports something already recovered from the
        // game rather than predicting it.
        //
        // ONLY ON A FAILING STATUS. A SUCCESS that wrote no interface pointer is
        // the existing WP_PSO_REFUSE_NULL_OBJECT case, and retrying there would
        // risk creating a second pipeline the engine never asked for - the SDK
        // guarantees the write on success, so a missing pointer is not a refusal
        // of our blob.
        if (substituted && hr < 0) {
            const HRESULT sub_hr = hr;
            hr = g_real_create_compute_pso(dev, desc, riid, out);
            substituted = WP_FALSE;
            wp_pso_substitute_note_rejected(sub_hr, hr);
        }
        if (hr < 0) {
            gfx_note_pso_refuse(WP_PSO_REFUSE_CALL_FAILED);
            gfx_log_pso_refuse(WP_PSO_REFUSE_CALL_FAILED,
                               (const u8*)snap.CS.pShaderBytecode,
                               (u32)snap.CS.BytecodeLength, hr, 0u);
        } else if (!out || !*out) {
            gfx_note_pso_refuse(WP_PSO_REFUSE_NULL_OBJECT);
            gfx_log_pso_refuse(WP_PSO_REFUSE_NULL_OBJECT,
                               (const u8*)snap.CS.pShaderBytecode,
                               (u32)snap.CS.BytecodeLength, hr, 0u);
        } else if (!have_desc) {
            gfx_note_pso_refuse(WP_PSO_REFUSE_NULL_DESC);
            gfx_log_pso_refuse(WP_PSO_REFUSE_NULL_DESC, WP_NULL, 0u, hr, 0u);
        } else {
            // THE RECORD DESCRIBES THE BYTECODE THE PIPELINE WAS ACTUALLY BUILT
            // FROM, which after a substitution is OURS and not the engine's. The
            // engine's container never reached the driver in that case, so a
            // record naming its entry point would be a statement about a blob
            // this module did not hand over - and wp_pso_find is what a later
            // reader trusts to say what a live pipeline is.
            wp_pso_record_compute(
                (const u8*)(substituted ? sub.CS.pShaderBytecode
                                        : snap.CS.pShaderBytecode),
                substituted ? (u32)sub.CS.BytecodeLength
                            : (u32)snap.CS.BytecodeLength,
                substituted ? &sub : &snap, *out);
    }
    WP_BARRIER_END
    return hr;
}

void wp_d3d12_capture_state_save(struct WpD3d12CaptureState* out) {
    if (!out) return;
    for (u32 i = 0; i < (u32)sizeof *out; ++i) ((u8*)out)[i] = 0u;
    out->rootsig_records = __atomic_load_n(&g_rootsig_n, __ATOMIC_RELAXED);
    out->rootsig_seen   = __atomic_load_n(&g_rootsig_seen, __ATOMIC_RELAXED);
    for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
        out->rootsig_refusals[i] =
            __atomic_load_n(&g_rootsig_refusals[i], __ATOMIC_RELAXED);
    }
    out->pso_records    = __atomic_load_n(&g_psos_n, __ATOMIC_RELAXED);
    out->pso_compute    = __atomic_load_n(&g_psos_captured, __ATOMIC_RELAXED);
    out->pso_substitute = wp_pso_substitute_substituted();
    for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i) {
        out->pso_refusals[i] =
            __atomic_load_n(&g_pso_refusals[i], __ATOMIC_RELAXED);
    }
    // The LOG CAPS ARE STATE TOO. A selftest that drove the cap to its ceiling
    // and put it back would be a selftest whose next run wrote nothing - which is
    // a test that quietly stops testing, and the worst kind of silent.
    out->pso_inplace = __atomic_load_n(&g_pso_inplace, __ATOMIC_RELAXED);
    for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT + WP_PSO_REFUSE_COUNT; ++i) {
        out->refuse_logged[i] = gfx_capture_refuse_logged(i);
    }
}

void wp_d3d12_capture_state_restore(const struct WpD3d12CaptureState* in) {
    if (!in) return;
    __atomic_store_n(&g_rootsig_n, in->rootsig_records, __ATOMIC_RELAXED);
    __atomic_store_n(&g_rootsig_seen, in->rootsig_seen, __ATOMIC_RELAXED);
    for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
        __atomic_store_n(&g_rootsig_refusals[i], in->rootsig_refusals[i],
                         __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_psos_n, in->pso_records, __ATOMIC_RELAXED);
    __atomic_store_n(&g_psos_captured, in->pso_compute, __ATOMIC_RELAXED);
    wp_pso_substitute_set_substituted(in->pso_substitute);
    for (u32 i = 0; i < WP_PSO_REFUSE_COUNT; ++i) {
        __atomic_store_n(&g_pso_refusals[i], in->pso_refusals[i],
                         __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_pso_inplace, in->pso_inplace, __ATOMIC_RELAXED);
    for (u32 i = 0; i < WP_ROOTSIG_REFUSE_COUNT + WP_PSO_REFUSE_COUNT; ++i) {
        __atomic_store_n(&g_t_capture_refuse_logged[i], in->refuse_logged[i],
                         __ATOMIC_RELAXED);
    }
    // The scratch POOL too. A test that left a buffer claimed would make every
    // later creation take the in-place path - correct, but slow, and reported as
    // a number nobody can account for.
    for (u32 i = 0; i < WP_PSO_SCRATCH_SLOTS; ++i) {
        __atomic_store_n(&g_pso_scratch_busy[i], 0u, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_pso_inplace_logged, 0u, __ATOMIC_RELAXED);
}

void wp_d3d12_capture_reset_tables(void) {
    gfx_census_lock();
    for (u32 i = 0; i < WP_ROOTSIG_SLOTS; ++i) {
        g_rootsigs[i].rs = WP_NULL;
        for (u32 k = 0; k < (u32)sizeof g_rootsigs[i].info; ++k) {
            ((u8*)&g_rootsigs[i].info)[k] = 0u;
        }
    }
    for (u32 i = 0; i < WP_PSO_SLOTS; ++i) {
        g_psos[i].pso = WP_NULL;
        for (u32 k = 0; k < (u32)sizeof g_psos[i].info; ++k) {
            ((u8*)&g_psos[i].info)[k] = 0u;
        }
    }
    g_rootsig_last = WP_NULL;
    g_pso_last = WP_NULL;
    gfx_census_unlock();
    // THE COUNTERS GO WITH THE ROWS, and leaving them behind would be a lie of
    // the worst kind: an empty table with a non-zero occupancy count reads as
    // "records were dropped" to every summary line that uses it. A test that
    // zeroes the rows and then asserts on a count has to be able to trust the
    // count too.
    __atomic_store_n(&g_rootsig_n, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_psos_n, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_rootsig_full, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_psos_full, 0u, __ATOMIC_RELAXED);
}

// ---------------------------------------------------------------------------
// Patches the device's own vtable. Forward-declared because the CreateDevice hook
// calls it and it is defined below, next to the walkers it uses.
//
// Called from inside gfx_hook_create_device,
// which is the earliest moment a device exists and therefore the only moment
// where every later caller is guaranteed to run after us.
static void gfx_patch_device(void* dev) {
    // Guarded individually, so one refusal does not cost the others: the RTV and
    // DSV hooks are what the census needs, the queue hook is only a count.
    if (gfx_patch_slot(dev, WP_IDX_ID3D12DEVICE_CREATERENDERTARGETVIEW,
                       (void*)&gfx_hook_create_rtv, (void**)&g_real_create_rtv,
                       "ID3D12Device::CreateRenderTargetView")) {
        wp_logf("%shooked ID3D12Device::CreateRenderTargetView (slot %u) - "
                "render-target views are now mapped to their resources",
                WP_GFX_LOG_TAG, (u32)WP_IDX_ID3D12DEVICE_CREATERENDERTARGETVIEW);
    }
    if (gfx_patch_slot(dev, WP_IDX_ID3D12DEVICE_CREATEDEPTHSTENCILVIEW,
                       (void*)&gfx_hook_create_dsv, (void**)&g_real_create_dsv,
                       "ID3D12Device::CreateDepthStencilView")) {
        wp_logf("%shooked ID3D12Device::CreateDepthStencilView (slot %u)",
                WP_GFX_LOG_TAG, (u32)WP_IDX_ID3D12DEVICE_CREATEDEPTHSTENCILVIEW);
    }
    // CreateDescriptorHeap, for the bind-time census and for no other reason. Its
    // D3D12_DESCRIPTOR_HEAP_DESC argument carries the heap's Type and
    // NumDescriptors, which are exactly the two numbers the handle bounds check
    // cannot do without - and getting them from the engine's own call means this
    // module never has to call ID3D12DescriptorHeap::GetDesc, for which no WP_IDX_
    // macro exists and which would therefore require a hand-typed slot index.
    //
    // The absence of this hook is logged rather than treated as fatal, and it is
    // named explicitly because the consequence is specific: a heap this module
    // never saw created has no known descriptor, so every handle naming it is
    // REFUSED. That is a census with fewer lines, never a wrong one.
    if (gfx_patch_slot(dev, WP_IDX_ID3D12DEVICE_CREATEDESCRIPTORHEAP,
                       (void*)&gfx_hook_create_descheap,
                       (void**)&g_real_create_descheap,
                       "ID3D12Device::CreateDescriptorHeap")) {
        wp_logf("%shooked ID3D12Device::CreateDescriptorHeap (slot %u) - each heap's "
                "Type and NumDescriptors are now captured from the engine's own call, "
                "which is what lets a bound handle be bounds-checked",
                WP_GFX_LOG_TAG, (u32)WP_IDX_ID3D12DEVICE_CREATEDESCRIPTORHEAP);
    } else {
        wp_logf("%sCreateDescriptorHeap NOT hooked - heaps created before or "
                "outside this hook have no known NumDescriptors, so every handle "
                "naming one is REFUSED rather than resolved.",
                WP_GFX_LOG_TAG);
    }
    // CreateCommittedResource, for a different reason than the two above: this one
    // is not needed to OBSERVE anything, it is needed so the census never has to
    // ask a resource to describe itself. Where it fires the descriptor arrives from
    // the engine's own call and the refused GetDesc vtable slot is never touched.
    // If it does not install the census still runs and still falls back to GetDesc,
    // so this is an improvement rather than a new dependency, and its absence is
    // logged rather than treated as failure.

    if (gfx_patch_slot(dev, WP_IDX_ID3D12DEVICE_CREATECOMMITTEDRESOURCE,
                       (void*)&gfx_hook_create_committed,
                       (void**)&g_real_create_committed,
                       "ID3D12Device::CreateCommittedResource")) {
        wp_logf("%shooked ID3D12Device::CreateCommittedResource (slot %u) - resource "
                "descriptors are now captured from the engine's own call, so the "
                "census need not read any resource's vtable.",
                WP_GFX_LOG_TAG, (u32)WP_IDX_ID3D12DEVICE_CREATECOMMITTEDRESOURCE);
    } else {
        wp_logf("%sCreateCommittedResource NOT hooked - the census will fall back to "
                "ID3D12Resource::GetDesc for every target, which is the path the "
                "2026-10-01 boot saw refused.", WP_GFX_LOG_TAG);
    }

    // The queue hook is what makes the census reachable at all: without it there
    // is no command list, and without a command list there is no
    // OMSetRenderTargets to observe. Installed last because it is the one whose
    // failure the census reports as an absence rather than as a partial result.
    if (gfx_patch_slot(dev, WP_IDX_ID3D12DEVICE_CREATECOMMANDQUEUE,
                       (void*)&gfx_hook_create_cmdqueue, (void**)&g_real_create_cmdqueue,
                       "ID3D12Device::CreateCommandQueue")) {
        wp_logf("%shooked ID3D12Device::CreateCommandQueue (slot %u)",
                WP_GFX_LOG_TAG, (u32)WP_IDX_ID3D12DEVICE_CREATECOMMANDQUEUE);
    }

    // The two engine-level capture hooks. Installed LAST, after every census
    // hook, so a refusal in either is reported against a census that is already
    // running rather than in a half-patched device. Neither is load-bearing for
    // the census, and their absence is a feature that is off, never a census
    // that is wrong.
    if (gfx_patch_slot(dev, WP_IDX_ID3D12DEVICE_CREATEROOTSIGNATURE,
                       (void*)&gfx_hook_create_rootsig, (void**)&g_real_create_rootsig,
                       "ID3D12Device::CreateRootSignature")) {
        wp_logf("%shooked ID3D12Device::CreateRootSignature (slot %u) - the SERIALIZED "
                "root-signature blob the engine creates is now recorded against the "
                "ID3D12RootSignature the driver returned, which is the identity "
                "D3D12_COMPUTE_PIPELINE_STATE_DESC carries as pRootSignature. WHAT IS "
                "NOT RECORDED: the SDK hands this call a blob, not a "
                "D3D12_ROOT_SIGNATURE_DESC (Windows Kits 10.0.26100.0 "
                "um/d3d12.h:9047), so no per-parameter layout exists at this boundary. "
                "Do not read a parameter count of 0 as an empty root signature.",
                WP_GFX_LOG_TAG, (u32)WP_IDX_ID3D12DEVICE_CREATEROOTSIGNATURE);
    } else {
        wp_logf("%sCreateRootSignature NOT hooked - every compute PSO recorded from "
                "now on names a pRootSignature that resolves to no recorded blob, so a "
                "later substitution cannot check its binding contract. Nothing else is "
                "affected.", WP_GFX_LOG_TAG);
    }
    if (gfx_patch_slot(dev, WP_IDX_ID3D12DEVICE_CREATECOMPUTEPIPELINESTATE,
                       (void*)&gfx_hook_create_compute_pso,
                       (void**)&g_real_create_compute_pso,
                       "ID3D12Device::CreateComputePipelineState")) {
        wp_logf("%shooked ID3D12Device::CreateComputePipelineState (slot %u) - every "
                "compute pipeline the engine builds is now recorded with its container, "
                "shader kind, entry point and pRootSignature. NOTHING IS SUBSTITUTED: "
                "the descriptor and the bytecode are forwarded exactly as the engine "
                "supplied them, and the status returned is the driver's own.",
                WP_GFX_LOG_TAG, (u32)WP_IDX_ID3D12DEVICE_CREATECOMPUTEPIPELINESTATE);
    } else {
        wp_logf("%sCreateComputePipelineState NOT hooked - no compute pipeline the "
                "engine builds is recorded, so there is nothing a substitution could "
                "key on. Capture is off; the game is unaffected.",
                WP_GFX_LOG_TAG);
    }
}

BOOL wp_d3d12_install(void) {
    // Ranges first: the guard needs them before the first slot is touched, and a
    // guard with no ranges refuses everything, which would look like a broken
    // index rather than a broken capture.
    if (__atomic_load_n(&g_ranges_n, __ATOMIC_ACQUIRE) == 0) gfx_capture_ranges();
    u32 rn = __atomic_load_n(&g_ranges_n, __ATOMIC_ACQUIRE);
    if (rn == 0) {
        wp_logf("%sREFUSED - no .text range could be read from the host image or "
                "from d3d12.dll, so the slot-safety guard would refuse every "
                "slot. The census is off rather than unguarded.",
                WP_GFX_LOG_TAG);
        return WP_FALSE;
    }
    wp_logf("%sslot guard armed: a slot pointer is accepted only if VirtualQuery "
            "reports committed, execute-protected MEM_IMAGE memory. %u module "
            ".text range(s) captured as a secondary check, not the decision.",
            WP_GFX_LOG_TAG, rn);

    if (__atomic_exchange_n(&g_installed, 1u, __ATOMIC_ACQ_REL) != 0) return WP_TRUE;

    void** slot = gfx_find_ordinal_iat("d3d12.dll", WP_GFX_D3D12_ORD_CREATE_DEVICE,
                                       WP_GFX_D3D12_IAT_CREATE_DEVICE);
    if (!slot) {
        __atomic_store_n(&g_installed, 0u, __ATOMIC_RELEASE);
        wp_logf("%sREFUSED - d3d12.dll's ordinal %u import slot was not found "
                "at the pinned rva 0x%x. This build's import layout is not the "
                "one this module was written against.",
                WP_GFX_LOG_TAG, (u32)WP_GFX_D3D12_ORD_CREATE_DEVICE,
                WP_GFX_D3D12_IAT_CREATE_DEVICE);
        return WP_FALSE;
    }
    void* prev = wp_iat_write(slot, (void*)&gfx_hook_create_device);
    if (!prev) {
        __atomic_store_n(&g_installed, 0u, __ATOMIC_RELEASE);
        wp_logf("%sREFUSED - the D3D12CreateDevice IAT slot at rva 0x%x could "
                "not be written (gle=%lu)",
                WP_GFX_LOG_TAG, WP_GFX_D3D12_IAT_CREATE_DEVICE, (u32)GetLastError());
        return WP_FALSE;
    }
    g_real_create_device = (WP_CREATE_DEVICE_FN)prev;
    wp_logf("%shooked d3d12.dll!ord#%u (D3D12CreateDevice) at IAT rva 0x%x. No "
            "D3D12 object has been created and none will be until a pass asks "
            "for one.", WP_GFX_LOG_TAG,
            (u32)WP_GFX_D3D12_ORD_CREATE_DEVICE, WP_GFX_D3D12_IAT_CREATE_DEVICE);
    return WP_TRUE;
}

void* wp_gfx_device(void) {
    return (void*)__atomic_load_n((usize*)&g_device, __ATOMIC_ACQUIRE);
}

BOOL wp_gfx_installed(void) {
    return __atomic_load_n(&g_installed, __ATOMIC_ACQUIRE) ? WP_TRUE : WP_FALSE;
}

// ---------------------------------------------------------------------------
// THE DISPATCH PATH.
//
// Built lazily on first use, per device, and NOT FIRED by anything in this wave.
// See the header: the G-buffer formats are unknown until a boot's census reports
// them, and the engine interleaves depth with normals and deinterleaves them in
// its own pass, so no render-target slot maps 1:1 onto a normal target. Building
// this and refusing to fire it is the whole of the design.
// ---------------------------------------------------------------------------

// Root parameter indices, in the order the shared ABI fixes them.
enum {
    WP_GFX_ROOT_SRV_TABLE = 0,   // t0: 4 SRVs
    WP_GFX_ROOT_UAV_TABLE = 1,   // u1..: UAVs at u0
    WP_GFX_ROOT_CBV        = 2    // b0: WpGfxParams
};

// Four SRVs, because the SSS pass declares Texture2D<float4> t_input0[4] and the
// GTAO pass declares a single t_input0 at the same register. One root signature
// covers both: a table of four is a superset of a table of one, and the GTAO
// shader simply never indexes past 0.
#define WP_GFX_SRV_COUNT 4u
#define WP_GFX_UAV_COUNT 2u

// Per-device cached objects. Rebuilt whenever a new device appears, because a
// D3D12 object belongs to the device that made it.
struct WpGfxRuntime {
    void* device;
    void* root_signature;
    void* pso[WP_GFX_PASS_COUNT];
    void* heap_srv;        // shader-visible: SRVs + the CBV
    void* heap_uav;        // shader-visible: UAVs
    void* upload;          // the persistent-upload WpGfxParams buffer
    void* upload_mapped;   // its mapped pointer
    u32   srv_stride;      // GetDescriptorHandleIncrementSize, never a constant
    u32   uav_stride;
    u32   cbv_stride;
    u32   ready;
};
static struct WpGfxRuntime g_rt;

// Resolved from the already-loaded d3d12.dll. The module is a LOAD-TIME
// dependency of the game, so GetModuleHandleA finds it and this module never
// causes a DLL to load - see the note on gfx_capture_ranges.
typedef HRESULT (__stdcall* WP_SERIALIZE_RS_FN)(const struct D3D12_ROOT_SIGNATURE_DESC* desc,
    u32 version, void** out_blob, void** out_err);
static WP_SERIALIZE_RS_FN g_serialize_rs;

static WP_SERIALIZE_RS_FN gfx_resolve_serializer(void) {
    if (g_serialize_rs) return g_serialize_rs;
    HMODULE d3d = GetModuleHandleA("d3d12.dll");
    if (!d3d) return WP_NULL;
    g_serialize_rs = (WP_SERIALIZE_RS_FN)GetProcAddress(d3d, "D3D12SerializeRootSignature");
    return g_serialize_rs;
}

// THE GTAO/SSS CALL-CHAIN TYPEDEFS MOVED TO d3d12.h in wave 36. The four that
// used to sit here - WP_DEV_CREATEROOTSIG_FN, WP_DEV_CREATECOMPUTEPSO_FN,
// WP_DEV_CREATEDESCHEAP_FN and WP_DEV_DESCHINCREMENT_FN - and the six command-list
// ones further down all moved together, for the reason d3d12.h gives: the selftest
// has to drive a stub through the SAME declarations the dispatch path uses, and a
// copy in the test would prove nothing about the real call shape.
//
// MOVED IN ONE PIECE DELIBERATELY. A partial move would leave the test able to
// reach the calls it happens to like and blind to the ones it does not, which is a
// worse failure than having no coverage: the suite would go green while half the
// chain stayed unchecked, and nothing in the output would say which half.
//
// Each one names the slot it goes through in d3d12.h, so a reader can check the
// index against src/generated/w27_vtable_index.h without leaving the file.
// EIGHT parameters, and every one of them is load-bearing. This typedef declared
// six until gate G34 compared it against the real SDK declaration: the two it
// omitted were pOptimizedClearValue and HeapFlags, so the driver would have read
// pAllocationInfo from the register holding the clear value, HeapFlags from the
// slot holding pAllocationInfo, riid from the slot holding HeapFlags, and written
// the created resource through what is actually a pointer to the IID. The rule the
// fix encodes: a forwarded parameter list must match the callee's exactly, because
// one dropped parameter shifts every argument after it. The order below is
// d3d12.h's, not a convenient one.
// THE ORDER BELOW IS d3d12.h:9438'S, AND IT IS NOT A CONVENIENT ONE:
//
//   HRESULT CreateCommittedResource(
//       ID3D12Device *This,                             1
//       const D3D12_HEAP_PROPERTIES *pHeapProperties,   2
//       D3D12_HEAP_FLAGS HeapFlags,                     3   <- a u32
//       const D3D12_RESOURCE_DESC *pDesc,               4
//       D3D12_RESOURCE_STATES InitialResourceState,     5   <- a u32
//       const D3D12_CLEAR_VALUE *pOptimizedClearValue,  6
//       REFIID riidResource,                            7
//       void **ppvResource);                            8
//
// HeapFlags and InitialResourceState are the TWO u32 parameters and they sit
// either side of the descriptor pointer. That is what made the old ordering so
// easy to get wrong: the two scalars are not adjacent, so dropping one does not
// look like dropping a neighbour.
//
// THIS TYPEDEF IS NOT INERT. dev_slot() returns whatever is in slot 27, and
// slot 27 now holds gfx_hook_create_committed. A stale signature here does not
// merely describe the wrong function - it CALLS the hook through it, feeding it
// a descriptor where it reads heap_flags and a flags word where it reads a
// clear-value pointer, and re-scrambling both on the way to the driver. It is
// dormant only while dispatch is unfired, and would fire the moment the GTAO/SSS
// pass is enabled, which is the entire point of that work.
// THIS IS AN ALIAS, NOT A SECOND DECLARATION, and that is the point.
//
// This used to be a byte-for-byte duplicate of the hook's own typedef, which
// is how the same scrambled order existed in two places at once: the hook
// forwarded to the driver wrongly AND the dispatch path cast slot 27 - which
// holds the hook - to a second wrong signature. Two copies of one signature
// will drift, and this pair already had.
//
// dev_slot() returns whatever is in slot 27, and slot 27 is gfx_hook_create_
// committed, so the ONLY correct type to call that slot with is the hook's own.
// Naming it here rather than restating it makes a future reordering impossible
// in this file rather than merely detectable.
typedef WP_DEV_CREATECOMMITTED_HOOK_FN WP_DEV_CREATECOMMITTED_FN;
// THE SDK'S SHAPE (d3d12.h:9054), which is THREE parameters and was declared
// as five. The old list was (dev, buffer, size, dest, index) - `buffer`,
// `size` and `index` are not parameters of this method at all, and the call
// site filled them with (the upload resource, sizeof(WpGfxParams), a slot
// index). So the driver received the RESOURCE where pDesc belongs and the byte
// COUNT where DestDescriptor belongs: a constant-buffer view built from a
// garbage descriptor and written to a garbage handle. This is the same defect
// class as the CreateCommittedResource scramble that crashed the game on
// 2026-10-02, in the one function that has never run.
typedef void (__stdcall* WP_DEV_CREATECBV_FN)(void* dev,
    const struct D3D12_CONSTANT_BUFFER_VIEW_DESC* desc,
    struct D3D12_CPU_DESCRIPTOR_HANDLE dest);
// THE SDK'S SHAPES (d3d12.h:9058 and :9063), which are FOUR and FIVE
// parameters. Both of these used to declare a trailing `u32 index` the entry
// does not have, and both call sites passed the loop counter into it.
//
// That was harmless ONLY by x64 accident: the surplus landed in a register or
// stack slot the callee never reads. "Harmless" is not "correct", and the same
// surplus in CreateConstantBufferView was NOT harmless - there the misplaced
// arguments were in slots 2 and 3, which the callee DOES read, and it described
// nothing. A phantom argument is safe only while it stays last, and nothing
// enforced that. It is removed rather than documented, because a documented
// wrong signature is still a wrong signature.
typedef void (__stdcall* WP_DEV_CREATESRV_FN)(void* dev, void* res,
    const struct D3D12_SRV_DESC* desc, struct D3D12_CPU_DESCRIPTOR_HANDLE dest);
// `counter` is the SDK's pCounterResource, a null ID3D12Resource* when the UAV
// is not append/consume - which is the only form this pass creates.
typedef void (__stdcall* WP_DEV_CREATEUAV_FN)(void* dev, void* res,
    const void* counter, const struct D3D12_UAV_DESC* desc,
    struct D3D12_CPU_DESCRIPTOR_HANDLE dest);
typedef HRESULT (__stdcall* WP_RES_MAP_FN)(void* res, u32 sub, const void* range, void** out);
typedef void (__stdcall* WP_RES_UNMAP_FN)(void* res, u32 sub, const void* range);
typedef HRESULT (__stdcall* WP_DEV_CHECKFEATURE_FN)(void* dev, u32 feature,
    void* data, u32 data_size);

typedef void* (__stdcall* WP_BLOB_PTR_FN)(void* blob);
typedef u64     (__stdcall* WP_BLOB_SIZE_FN)(void* blob);

// These six moved to d3d12.h with the device-side ones above; see the note there
// for why the whole chain moves together rather than in pieces.
//
// WP_CL_DISPATCH_FN is the one to watch. It is the last call in the pass and the
// only one with no out-parameter to betray a mistake: three u32 counts that reach
// the driver in RCX, RDX and R8. A dropped trailing u32 shifts nothing and reads
// as a plausible dispatch - one threadgroup less, no error anywhere. The selftest
// drives it through a stub for exactly that reason.

// ID3D12DescriptorHeap's two handle accessors RETURN THE HANDLE BY VALUE.
//
// The comment above used to read "Both return a handle BY POINTER - the
// out-parameter form is the SDK's". That was false for the branch this module
// compiles. d3d12.h declares the method twice:
//
//     #if defined(_MSC_VER) || !defined(_WIN32)
//         virtual D3D12_CPU_DESCRIPTOR_HANDLE GetCPUDescriptorHandleForHeapStart(void) = 0;  // :5775
//     #else
//         virtual D3D12_CPU_DESCRIPTOR_HANDLE *GetCPUDescriptorHandleForHeapStart(
//             D3D12_CPU_DESCRIPTOR_HANDLE *RetVal) = 0;                                       // :5777
//     #endif
//
// build.sh:72 builds -target x86_64-pc-windows-msvc, so :5775 is the declaration
// the compiler sees and :5777 is dead text for us. Each handle is a struct of
// exactly one SIZE_T (d3d12.h:4466 and :4471; this file asserts the size is 8 at
// :109-110), and under the MSVC x64 ABI a struct of size 1, 2, 4 or 8 bytes is
// returned IN RAX - there is no hidden return buffer at that size. So the correct
// call is `h = f(heap)`, and the old `f(heap, &h)` handed the callee a pointer in
// RDX that it never reads.
//
// The consequence was not subtle. srv_cpu kept its initialiser {ptr = 0}, and
// every descriptor handle in this pass is derived from it by adding a stride, so
// CreateShaderResourceView, CreateUnorderedAccessView and CreateConstantBufferView
// were each given a handle counted from NULL. This is the descriptor path the
// GTAO/SSS work exists to use, and it is dormant only while dispatch is unfired.
//
// THE CONTRAST WITH GetDesc IS THE POINT. That method's 56-byte struct DOES take
// a hidden return buffer - but GetDesc is a virtual MEMBER call, so `this` stays
// in RCX and the destination arrives in RDX. The hand-written order is therefore
// (self, out), NOT (out, self): the "hidden first argument" rule belongs to FREE
// functions. The shipped game settles it, at WWE2K23_x64.exe+0x1b31263:
//
//     141b31263  movq (%rdi), %rax        ; vtable
//     141b31266  leaq 0x98(%rsp), %rdx    ; RDX = the 56-byte destination
//     141b3126e  movq %rdi, %rcx          ; RCX = this
//     141b31271  callq *0x50(%rax)        ; slot 10 = ID3D12Resource::GetDesc
//
// Eight bytes and fifty-six bytes sit on OPPOSITE sides of the MSVC
// return-in-RAX threshold, and both declarations read alike in the header unless
// you notice which branch you are looking at. Getting this one right for the
// OPPOSITE reason that one was wrong is the whole lesson.
// WP_HEAP_CPUH_FN / WP_HEAP_GPUH_FN are declared in d3d12.h, not here: the
// selftest drives a stub through the same declarations, and a second copy would
// be free to drift from this one - which is exactly what happened when this pair
// and the hook's own copy of a signature drifted apart in the first place.

static void* dev_slot(void* dev, u32 index) {
    void** vt = *(void***)dev;
    return vt ? vt[index] : WP_NULL;
}

// The root signature, exactly as the shared ABI fixes it:
//
//   param 0  DESCRIPTOR_TABLE  t0..t3  SRV      COMPUTE
//   param 1  DESCRIPTOR_TABLE  u0..u1  UAV      COMPUTE
//   param 2  CBV               b0               COMPUTE
//
// There is no sampler parameter, at s0 or anywhere. Both shaders fetch with
// Load(), which takes no sampler, and a filtered depth comparison compares
// against something that is not a surface. Adding a fourth parameter would also
// change the signature the shaders were compiled against, and that is the
// shader slice's ABI, not this module's to alter.
//
// Visibility is ALL, not COMPUTE - D3D12_SHADER_VISIBILITY_COMPUTE DOES NOT
// EXIST (the enum's members are ALL, VERTEX, HULL, DOMAIN, GEOMETRY, PIXEL,
// AMPLIFICATION, MESH). Compute-only is the DENY_*_ROOT_ACCESS flags, which is
// why those five words are set: without them the signature would also be legal
// for a graphics shader that declares none of these registers, and this is a
// compute-only signature.
static void gfx_build_root_desc(struct D3D12_ROOT_SIGNATURE_DESC* out,
                                struct D3D12_ROOT_PARAMETER* params,
                                struct D3D12_DESCRIPTOR_RANGE* ranges) {
    ranges[0].RangeType = WP_D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors = WP_GFX_SRV_COUNT;
    ranges[0].BaseShaderRegister = 0;                 // t0
    ranges[0].RegisterSpace = 0;
    ranges[0].OffsetInDescriptorsFromTableStart = 0;

    ranges[1].RangeType = WP_D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    ranges[1].NumDescriptors = WP_GFX_UAV_COUNT;
    ranges[1].BaseShaderRegister = 0;                 // u0
    ranges[1].RegisterSpace = 0;
    ranges[1].OffsetInDescriptorsFromTableStart = 0;

    params[WP_GFX_ROOT_SRV_TABLE].ParameterType = WP_D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[WP_GFX_ROOT_SRV_TABLE].DescriptorTable.NumDescriptorRanges = 1u;
    params[WP_GFX_ROOT_SRV_TABLE].DescriptorTable.pDescriptorRanges = &ranges[0];
    params[WP_GFX_ROOT_SRV_TABLE].ShaderVisibility = WP_D3D12_SHADER_VISIBILITY_ALL;

    params[WP_GFX_ROOT_UAV_TABLE].ParameterType = WP_D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[WP_GFX_ROOT_UAV_TABLE].DescriptorTable.NumDescriptorRanges = 1u;
    params[WP_GFX_ROOT_UAV_TABLE].DescriptorTable.pDescriptorRanges = &ranges[1];
    params[WP_GFX_ROOT_UAV_TABLE].ShaderVisibility = WP_D3D12_SHADER_VISIBILITY_ALL;

    params[WP_GFX_ROOT_CBV].ParameterType = WP_D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[WP_GFX_ROOT_CBV].Descriptor.ShaderRegister = 0;    // b0
    params[WP_GFX_ROOT_CBV].Descriptor.RegisterSpace = 0;
    params[WP_GFX_ROOT_CBV].ShaderVisibility = WP_D3D12_SHADER_VISIBILITY_ALL;

    out->NumParameters = 3u;
    out->pParameters = params;
    out->NumStaticSamplers = 0u;
    out->pStaticSamplers = WP_NULL;
    out->Flags = WP_D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS |
                 WP_D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS |
                 WP_D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS |
                 WP_D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                 WP_D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS;
}

// The blob RANGES, for the selftest. See the declaration in d3d12.h for why this
// exists and why it stops short of exposing the arrays themselves.
//
// The addresses are taken from the SAME symbols the pass passes to the driver, so
// a harness that lands a pointer inside one of these ranges has proved the pass
// handed the driver the real container and not a null or a foreign pointer.
void wp_gfx_dxil_blob_range(u32 which, const u8** out_ptr, u32* out_size) {
    if (out_ptr) *out_ptr = WP_NULL;
    if (out_size) *out_size = 0u;
    if (which == 0u) {
        if (out_ptr)  *out_ptr  = (const u8*)wp_gtao_dxil;
        if (out_size) *out_size = wp_gtao_dxil_size;
    } else if (which == 1u) {
        if (out_ptr)  *out_ptr  = (const u8*)wp_sss_dxil;
        if (out_size) *out_size = wp_sss_dxil_size;
    }
    // An unknown `which` falls through with both zeroed rather than silently
    // repeating whichever branch ran last.
}

// One PSO for one blob. The DESC overload is the ONLY CreateComputePipelineState
// overload this SDK declares on any D3D12 interface - there is no blob overload
// anywhere in d3d12.h - so the blob goes in as D3D12_SHADER_BYTECODE and the call
// is made with a D3D12_COMPUTE_PIPELINE_STATE_DESC. Calling this slot with
// (blob, size, riid, out) would pass the blob pointer where a DESC* is expected
// and the byte count where a REFIID is expected: an immediate fault inside the
// driver, not a failed call.
// NOT static any more, as of wave 36, and that is a deliberate loss of hiding.
// The selftest calls this through its stub device so the assertions run against
// the DESC THIS FUNCTION BUILDS rather than one the test built itself. While it
// was static the harness could prove the blob was real and that a desc carrying it
// survived the call, but nothing here: `pso.CS.pShaderBytecode = dxil` on the
// line below could have been `= WP_NULL` and every check would still have passed.
// A test that cannot reach the code under test is a test of a copy of it.
void* gfx_make_pso(void* dev, void* rs, const u8* dxil, u32 size) {
    if (!dxil || size == 0) return WP_NULL;
    struct D3D12_COMPUTE_PIPELINE_STATE_DESC pso;
    pso.pRootSignature = rs;
    pso.CS.pShaderBytecode = dxil;
    pso.CS.BytecodeLength = size;
    pso.NodeMask = 0;
    pso._pad0 = 0;
    pso.CachedPSO.pCachedBlob = WP_NULL;
    pso.CachedPSO.CachedBlobSizeInBytes = 0;
    pso.Flags = 0;
    void* out = WP_NULL;
    WP_DEV_CREATECOMPUTEPSO_FN fn =
        (WP_DEV_CREATECOMPUTEPSO_FN)dev_slot(dev, WP_IDX_ID3D12DEVICE_CREATECOMPUTEPIPELINESTATE);
    if (!wp_gfx_slot_ptr_ok((void*)fn)) {
        __atomic_add_fetch(&g_t_guard_fail, 1u, __ATOMIC_RELAXED);
        wp_logf("%sGUARD REFUSED ID3D12Device::CreateComputePipelineState - "
                "slot %u holds %p. No pipeline state was created.",
                WP_GFX_LOG_TAG, (u32)WP_IDX_ID3D12DEVICE_CREATECOMPUTEPIPELINESTATE,
                (void*)fn);
        return WP_NULL;
    }
    HRESULT hr = fn(dev, &pso, &WP_IID_ID3D12PipelineState, &out);
    if (hr != WP_D3D12_S_OK || !out) {
        wp_logf("%sREFUSED compute PSO - CreateComputePipelineState returned "
                "0x%08x for a %u-byte DXIL container. The pass is off.",
                WP_GFX_LOG_TAG, (u32)hr, size);
        return WP_NULL;
    }
    return out;
}

// Everything the dispatch needs, made once per device. Any refusal returns
// WP_FALSE with the reason logged; nothing is retried silently and nothing is
// left half-made that a later call would use.
static BOOL gfx_make_runtime(void* dev) {
    if (!dev) return WP_FALSE;
    if (g_rt.ready && g_rt.device == dev) return WP_TRUE;

    // A new device invalidates every object below, so start from a clean slate.
    g_rt.device = WP_NULL;
    g_rt.root_signature = WP_NULL;
    g_rt.pso[WP_GFX_PASS_GTAO] = WP_NULL;
    g_rt.pso[WP_GFX_PASS_SSS] = WP_NULL;
    g_rt.heap_srv = WP_NULL;
    g_rt.heap_uav = WP_NULL;
    g_rt.upload = WP_NULL;
    g_rt.upload_mapped = WP_NULL;
    g_rt.srv_stride = 0;
    g_rt.uav_stride = 0;
    g_rt.cbv_stride = 0;
    g_rt.ready = 0;

    WP_SERIALIZE_RS_FN serialize = gfx_resolve_serializer();
    if (!serialize) {
        wp_logf("%sREFUSED - d3d12.dll!D3D12SerializeRootSignature did not "
                "resolve. The module exports it (verified against the DLL's own "
                "export table), so this means d3d12.dll is not the copy this "
                "build expects. The dispatch path is off.",
                WP_GFX_LOG_TAG);
        return WP_FALSE;
    }

    struct D3D12_DESCRIPTOR_RANGE ranges[2];
    struct D3D12_ROOT_PARAMETER params[3];
    struct D3D12_ROOT_SIGNATURE_DESC desc;
    gfx_build_root_desc(&desc, params, ranges);

    void* blob = WP_NULL;
    void* err_blob = WP_NULL;
    // VERSION_1_1 as a visible argument, not a field buried in a desc.
    HRESULT hr = serialize(&desc, WP_D3D12_ROOT_SIGNATURE_VERSION_1_1, &blob, &err_blob);
    if (hr != WP_D3D12_S_OK || !blob) {
        wp_logf("%sREFUSED root signature - D3D12SerializeRootSignature returned "
                "0x%08x. The three-parameter shared ABI (t0 SRV table of 4, u0 "
                "UAV table, b0 CBV, compute-only) did not serialize.",
                WP_GFX_LOG_TAG, (u32)hr);
        return WP_FALSE;
    }

    // The blob is read through ID3D10Blob's own slots - generated indices, like
    // every other subscript in this file.
    WP_BLOB_PTR_FN  blob_ptr  = (WP_BLOB_PTR_FN)(*(void***)blob)[WP_IDX_ID3D10BLOB_GETBUFFERPOINTER];
    WP_BLOB_SIZE_FN blob_size = (WP_BLOB_SIZE_FN)(*(void***)blob)[WP_IDX_ID3D10BLOB_GETBUFFERSIZE];
    if (!wp_gfx_slot_ptr_ok((void*)blob_ptr) || !wp_gfx_slot_ptr_ok((void*)blob_size)) {
        wp_logf("%sGUARD REFUSED ID3D10Blob - GetBufferPointer holds %p and "
                "GetBufferSize holds %p; at least one is not executable code in "
                "a loaded module. The root signature blob cannot be read.",
                WP_GFX_LOG_TAG, (void*)blob_ptr, (void*)blob_size);
        return WP_FALSE;
    }
    const void* bytes = blob_ptr(blob);
    u64 bytes_n = blob_size(blob);

    void* rs = WP_NULL;
    WP_DEV_CREATEROOTSIG_FN mk_rs =
        (WP_DEV_CREATEROOTSIG_FN)dev_slot(dev, WP_IDX_ID3D12DEVICE_CREATEROOTSIGNATURE);
    if (!wp_gfx_slot_ptr_ok((void*)mk_rs)) {
        wp_logf("%sGUARD REFUSED ID3D12Device::CreateRootSignature - slot %u "
                "holds %p.", WP_GFX_LOG_TAG,
                (u32)WP_IDX_ID3D12DEVICE_CREATEROOTSIGNATURE, (void*)mk_rs);
        return WP_FALSE;
    }
    hr = mk_rs(dev, 0u, bytes, (usize)bytes_n, &WP_IID_ID3D12RootSignature, &rs);
    if (hr != WP_D3D12_S_OK || !rs) {
        wp_logf("%sREFUSED root signature - CreateRootSignature returned 0x%08x "
                "for a %u-byte 1.1 blob.", WP_GFX_LOG_TAG, (u32)hr, (u32)bytes_n);
        return WP_FALSE;
    }
    g_rt.root_signature = rs;

    g_rt.pso[WP_GFX_PASS_GTAO] = gfx_make_pso(dev, rs, wp_gtao_dxil, wp_gtao_dxil_size);
    g_rt.pso[WP_GFX_PASS_SSS]  = gfx_make_pso(dev, rs, wp_sss_dxil, wp_sss_dxil_size);

    // Descriptor heaps. Two heaps rather than one: the SRV table and the UAV
    // table are bound with two SetComputeRootDescriptorTable calls, and separate
    // heaps keep each table contiguous in its own heap, which is what D3D12
    // requires when the ranges come from different descriptors.
    WP_DEV_CREATEDESCHEAP_FN mk_heap =
        (WP_DEV_CREATEDESCHEAP_FN)dev_slot(dev, WP_IDX_ID3D12DEVICE_CREATEDESCRIPTORHEAP);
    WP_DEV_DESCHINCREMENT_FN inc =
        (WP_DEV_DESCHINCREMENT_FN)dev_slot(dev, WP_IDX_ID3D12DEVICE_GETDESCRIPTORHANDLEINCREMENTSIZE);
    if (!wp_gfx_slot_ptr_ok((void*)mk_heap) || !wp_gfx_slot_ptr_ok((void*)inc)) {
        wp_logf("%sGUARD REFUSED - CreateDescriptorHeap holds %p and "
                "GetDescriptorHandleIncrementSize holds %p.",
                WP_GFX_LOG_TAG, (void*)mk_heap, (void*)inc);
        return WP_FALSE;
    }
    // Stride from the driver, never a constant. CBV/SRV and UAV descriptors are
    // NOT the same size on every configuration, and computing an offset by hand
    // is how a descriptor table ends up writing over its neighbour.
    g_rt.srv_stride = inc(dev, WP_D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    g_rt.uav_stride = inc(dev, WP_D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    g_rt.cbv_stride = g_rt.srv_stride;
    if (!g_rt.srv_stride) {
        wp_logf("%sREFUSED - the driver reported a zero descriptor stride.",
                WP_GFX_LOG_TAG);
        return WP_FALSE;
    }

    struct D3D12_DESCRIPTOR_HEAP_DESC hd;
    hd.Type = WP_D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.Flags = WP_D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hd.NodeMask = 0;
    hd.NumDescriptors = WP_GFX_SRV_COUNT + 1u;      // 4 SRV + 1 CBV
    g_rt.heap_srv = mk_heap(dev, &hd, &WP_IID_ID3D12Device, WP_NULL);
    hd.NumDescriptors = WP_GFX_UAV_COUNT;
    g_rt.heap_uav = mk_heap(dev, &hd, &WP_IID_ID3D12Device, WP_NULL);
    if (!g_rt.heap_srv || !g_rt.heap_uav) {
        wp_logf("%sREFUSED - descriptor heap creation failed (srv=%p uav=%p).",
                WP_GFX_LOG_TAG, g_rt.heap_srv, g_rt.heap_uav);
        return WP_FALSE;
    }

    // The upload buffer. 256 bytes, which covers both shaders' 68-byte member
    // layout AND DXC's 116-byte view of it (float unused[5] laid out at
    // 48/64/80/96/112 by the 16-byte array rule). The size comes from
    // sizeof(WpGfxParams) rather than from either figure, so the two cannot drift
    // apart here.
    struct D3D12_HEAP_PROPERTIES hp;
    hp.Type = WP_D3D12_HEAP_TYPE_UPLOAD;
    hp.CPUPageProperty = WP_D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE;
    hp.MemoryPoolPreference = WP_D3D12_MEMORY_POOL_L0;
    hp.CreationNodeMask = 0;
    hp.VisibleNodeMask = 0;

    struct D3D12_RESOURCE_DESC rd;
    rd.Dimension = WP_D3D12_RESOURCE_DIMENSION_BUFFER;
    rd._pad0 = 0;
    rd.Alignment = 0;
    rd.Width = sizeof(struct WpGfxParams);
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = 0;                                    // DXGI_FORMAT_UNKNOWN
    rd.SampleDesc.Count = 1;
    rd.SampleDesc.Quality = 0;
    rd.Layout = 1;                                    // ROW_MAJOR
    rd.Flags = 0;

    WP_DEV_CREATECOMMITTED_FN mk_res =
        (WP_DEV_CREATECOMMITTED_FN)dev_slot(dev, WP_IDX_ID3D12DEVICE_CREATECOMMITTEDRESOURCE);
    if (!wp_gfx_slot_ptr_ok((void*)mk_res)) {
        wp_logf("%sGUARD REFUSED ID3D12Device::CreateCommittedResource - slot "
                "%u holds %p.", WP_GFX_LOG_TAG,
                (u32)WP_IDX_ID3D12DEVICE_CREATECOMMITTEDRESOURCE, (void*)mk_res);
        return WP_FALSE;
    }
    // The arguments are the SDK's, in the SDK's order. There is deliberately NO
    // D3D12_RESOURCE_ALLOCATION_INFO here: this method has no such parameter, and
    // the previous version passed one, which is what made the driver read a
    // 16-byte IID as an allocation request and an output pointer as a set of
    // flags. It also placed &WP_IID_ID3D12Device where the allocation pointer
    // belonged and &g_rt.upload where HeapFlags belonged, so every argument from
    // the third onward was wrong - and the six-parameter form it was matching
    // looked right precisely because the values lined up by coincidence.
    //
    // D3D12_RESOURCE_STATES: 3 is D3D12_RESOURCE_STATE_GENERIC_READ, the
    // documented initial state for a buffer this module only ever reaches
    // through Map. Stated rather than left to a zero, which means COPY_DEST.
    hr = mk_res(dev, &hp, 0u, &rd, 3u /* D3D12_RESOURCE_STATE_GENERIC_READ */,
                WP_NULL, &WP_IID_ID3D12Device, &g_rt.upload);
    if (hr != WP_D3D12_S_OK || !g_rt.upload) {
        wp_logf("%sREFUSED upload buffer - CreateCommittedResource returned "
                "0x%08x for a %u-byte UPLOAD buffer.", WP_GFX_LOG_TAG, (u32)hr,
                (u32)sizeof(struct WpGfxParams));
        return WP_FALSE;
    }

    WP_RES_MAP_FN map_fn = (WP_RES_MAP_FN)(*(void***)g_rt.upload)[WP_IDX_ID3D12RESOURCE_MAP];
    struct D3D12_RANGE no_read;
    no_read.Begin = 0;
    no_read.End = 0;
    // Guarded, like every other foreign vtable call in this path. It was not, and
    // that made it the only unguarded slot in the whole dispatch path - found by
    // tools/w27_check_dispatch_coverage.py, which exists to notice slots the
    // readiness report cannot otherwise see. The guard above covers mk_res, not
    // this: the Map pointer is fetched from the NEW resource's vtable two lines
    // after that guard, and called here. Nothing between the fetch and this call
    // tested it, so a wrapped resource whose Map slot is not a function pointer
    // reached an indirect call.
    if (!wp_gfx_slot_ptr_ok((void*)map_fn)) {
        wp_logf("%sGUARD REFUSED ID3D12Resource::Map - slot %u holds %p.",
                WP_GFX_LOG_TAG, (u32)WP_IDX_ID3D12RESOURCE_MAP, (void*)map_fn);
        return WP_FALSE;
    }
    hr = map_fn(g_rt.upload, 0u, &no_read, &g_rt.upload_mapped);
    if (hr != WP_D3D12_S_OK || !g_rt.upload_mapped) {
        wp_logf("%sREFUSED upload buffer - Map returned 0x%08x.", WP_GFX_LOG_TAG, (u32)hr);
        return WP_FALSE;
    }

    g_rt.device = dev;
    g_rt.ready = 1;
    wp_logf("%sdispatch path built: root signature 1.1 (t0 SRV x%u, u0 UAV x%u, "
            "b0 CBV %u bytes, compute-only), PSOs gtao=%p sss=%p, descriptor "
            "strides srv=%u uav=%u. NOT FIRED - the G-buffer formats are unknown "
            "until a census says so, and the engine interleaves depth with "
            "normals, so no render slot maps 1:1 to a normal target.",
            WP_GFX_LOG_TAG, (u32)WP_GFX_SRV_COUNT, (u32)WP_GFX_UAV_COUNT,
            (u32)sizeof(struct WpGfxParams),
            g_rt.pso[WP_GFX_PASS_GTAO], g_rt.pso[WP_GFX_PASS_SSS],
            g_rt.srv_stride, g_rt.uav_stride);
    return WP_TRUE;
}

// ---------------------------------------------------------------------------
// THE AO RESOLVER.
//
// WHAT IT IS. The one place in this plugin that joins the two halves of the
// evidence the AO pass needs and answers, as a code, whether the pass may fire.
// Only wp_gfx_ao_arm can arm it, and it does so by calling this.
//
// WHY A RESOLVER RATHER THAN A LOOKUP IN THE CALLER. Both inputs are tables
// written by other threads - the namebind snapshot by whichever thread built the
// AO pass, the census by the view-creation and bind-time hooks - and either can
// be half-populated at any moment. One function that reads both under their own
// locks and produces ONE verdict is what makes the four refusal cases mutually
// exclusive and individually reportable. Leaving the order to a caller would
// leave the ORDERING to the caller, and the ordering is the whole content of the
// enum: which cause a reader is shown.
//
// NOTHING HERE GUESSES. No format test promotes a role from a shape, there is no
// "probably the last one that looked right", and there is no baked-in
// name-to-address table. The names are constants because they are MEASURED
// strings from the engine's own call sites (d3d12.h, with RVAs); what they
// resolve to is whatever the engine's hook last saw. The formats come from the
// census row the engine's own CreateCommittedResource call filled in.
// ---------------------------------------------------------------------------

// A census row's slot is USABLE only if it names a real attachment. Both
// sentinels mean "this row names no colour slot" - the creation-time 255 and the
// depth 254 - and a pass cannot claim a slot from either.
static BOOL gfx_slot_is_real(u32 slot) {
    return (slot < WP_GFX_MAX_RT_SLOTS ||
            slot == WP_GFX_CENSUS_SLOT_DEPTH) ? WP_TRUE : WP_FALSE;
}

// The two sources, in the order the shader declares them. One array so no loop
// can put a name and a t-register out of step: t0 bound to the AO output and u0
// bound to the normals is a pass that compiles, runs, and writes the wrong image.
static const char* const k_wp_gfx_ao_src_names[2] = {
    WP_GFX_AO_NAME_NORMALS,
    WP_GFX_AO_NAME_DEPTH
};

// Copies a census row field by field rather than `*out = *in`, so a field a
// later edit adds to WpGfxCensusEntry is a compile-visible omission here instead
// of a silent inclusion. Same discipline as the pre-zeroing at the dispatch's SRV
// table, and for the reason W36-02 recorded.
static void gfx_ao_row_copy(struct WpGfxCensusEntry* out,
                            const struct WpGfxCensusEntry* in) {
    if (!out || !in) return;
    out->resource    = in->resource;
    out->width       = in->width;
    out->height      = in->height;
    out->format      = in->format;
    out->samples     = in->samples;
    out->flags       = in->flags;
    out->dimension   = in->dimension;
    out->mip_levels  = in->mip_levels;
    out->array_size  = in->array_size;
    out->view_format = in->view_format;
    out->slot        = in->slot;
    out->nrtv        = in->nrtv;
    out->kind        = in->kind;
    out->slots_seen  = in->slots_seen;
}

// A cleared row: "nothing measured". slot takes the SENTINEL and not 0, because
// a cleared row reading back slot 0 would look like a resource measured at
// render-target slot zero - the exact confusion WP_GFX_CENSUS_SLOT_NONE exists to
// prevent.
static void gfx_ao_row_clear(struct WpGfxCensusEntry* out) {
    if (!out) return;
    out->resource    = WP_NULL;
    out->width       = 0u;
    out->height      = 0u;
    out->format      = 0u;
    out->samples     = 0u;
    out->flags       = 0u;
    out->dimension   = 0u;
    out->mip_levels  = 0u;
    out->array_size  = 0u;
    out->view_format = 0u;
    out->slot        = WP_GFX_CENSUS_SLOT_NONE;
    out->nrtv        = 0u;
    out->kind        = 0u;
    out->slots_seen  = 0u;
}

// The name table's entry for `name`, or WP_NULL. Case-insensitive, matching
// wp_nr_find and the engine's own CRC-32C-over-the-lowercased-name: a
// case-sensitive comparison here would report a binding the engine plainly holds
// as absent and the pass would refuse a working configuration.
static void* gfx_ao_find_name(const struct WpGfxAoNameRow* names, u32 count,
                              const char* name) {
    if (!names || !name) return WP_NULL;
    for (u32 i = 0; i < count; ++i) {
        if (!names[i].name || !names[i].res) continue;
        // wp_streq_ci IS BOOLEAN: NON-ZERO ON EQUAL, ZERO ON UNEQUAL. Proven by the
        // tree's own pair of checks in selftest.cpp: "streq_ci_equal" expects
        // truthy and "streq_ci_differs" expects falsy, so it is NOT strcmp.
        //
        // This read `== 0`, which selected the first NON-MATCHING row: every
        // lookup returned GBufferNormals' resource whatever name it was asked
        // for, so the depth and AO rows both carried the NORMALS census row and
        // the resolver correctly refused a pass whose inputs it had silently
        // conflated. Every other use in the tree is right - `!wp_streq_ci(..)`
        // and `== 0` mean NOT-equal, `!= 0` means equal - so this was the only
        // inverted site, and it is a LOOKUP that reads as plausible.
        if (wp_streq_ci(names[i].name, name) != 0) return names[i].res;
    }
    return WP_NULL;
}

// Does ANY row hold a real slot? This is the probe that separates "the census is
// not measuring" from "the join is not meeting". Bounded by entry_count, which
// gfx_ao_decide has already clamped to WP_GFX_CENSUS_MAX.
static BOOL gfx_ao_any_real_slot(const struct WpGfxCensusEntry* entries,
                                  u32 entry_count) {
    if (!entries) return WP_FALSE;
    for (u32 i = 0; i < entry_count; ++i)
        if (gfx_slot_is_real(entries[i].slot)) return WP_TRUE;
    return WP_FALSE;
}

// This resource's census row, or a cleared row. The row is CLEARED FIRST so a
// caller after a miss can never read a partial struct - the defect shape W36-02
// recorded about the census summary, where an unfilled field read back as
// whatever was on the stack.
static BOOL gfx_ao_find_row(const struct WpGfxCensusEntry* entries, u32 count,
                            void* res, struct WpGfxCensusEntry* out) {
    gfx_ao_row_clear(out);
    if (!entries || !out || !res) return WP_FALSE;
    for (u32 i = 0; i < count; ++i) {
        if (entries[i].resource != res) continue;
        gfx_ao_row_copy(out, &entries[i]);
        return WP_TRUE;
    }
    return WP_FALSE;
}

// ONE NAME -> RESOURCE -> CENSUS ROW, and the verdict when it does not complete.
//
// THE CREATION-TIME SENTINEL IS TREATED AS NO ROW, deliberately. A row carrying
// slot == WP_GFX_CENSUS_SLOT_NONE describes the resource's FORMAT - it came from
// CreateCommittedResource - but says nothing about which slot any pass binds it
// at, and a slot the pass claims has to have been OBSERVED at a binding. Accepting
// it would let the pass arm on a creation-time row and then report a slot number
// no OMSetRenderTargets was ever seen carrying, which is the precise sentence the
// census exists to prevent.
static u32 gfx_ao_one(const struct WpGfxAoNameRow* names, u32 name_count,
                      const struct WpGfxCensusEntry* entries, u32 entry_count,
                      const char* name, void** out_res,
                      struct WpGfxCensusEntry* out_row) {
    void* res = gfx_ao_find_name(names, name_count, name);
    struct WpGfxCensusEntry row;
    BOOL have = res ? gfx_ao_find_row(entries, entry_count, res, &row) : WP_FALSE;
    if (!res || !have || !gfx_slot_is_real(row.slot)) {
        // THE TWO FAILURES ARE NOT THE SAME VERDICT, and conflating them was the
        // second defect here. A NAME THAT IS ABSENT means the namebind half is
        // missing for this input, which is only the interesting case if the census
        // is demonstrably working - otherwise "the hook did not fire" is the truer
        // sentence. A NAME THAT RESOLVED, but whose census row carries no real
        // slot, is the opposite: the join succeeded and the census cannot describe
        // it. Reporting the first as the second sent a reader to the wrong table,
        // and the creation-time-sentinel case is exactly where that matters - the
        // row is there, it simply never saw a binding.
        if (!res && gfx_ao_any_real_slot(entries, entry_count))
            return WP_GFX_AO_NAME_WITHOUT_CENSUS;
        return WP_GFX_AO_NO_CENSUS_SLOT;
    }
    if (out_res) *out_res = res;
    if (out_row) gfx_ao_row_copy(out_row, &row);
    return WP_GFX_AO_ARMED;
}

// THE DECISION. Both the real resolver and the test seam come through here, so
// they run the SAME comparison - a test with its own copy of the rule would agree
// with a broken implementation by construction, which is the whole reason
// test_bind_census_resolves exists.
static u32 gfx_ao_decide(const struct WpGfxAoNameRow* names, u32 name_count,
                         const struct WpGfxCensusEntry* entries, u32 entry_count,
                         struct WpGfxAoArmed* out) {
    // ---- 1. is there anything to resolve at all? ----------------------------
    //
    // A NULL row, a NULL resource, or a zero count all mean the same thing: the
    // engine bound nothing this module could read. Checked FIRST, because it is
    // the one verdict whose next action differs completely from the rest.
    u32 usable = 0u;
    for (u32 i = 0; i < name_count; ++i)
        if (names && names[i].name && names[i].res) ++usable;
    if (!usable) return WP_GFX_AO_NO_NAMEBIND_DATA;

    if (entry_count > WP_GFX_CENSUS_MAX) entry_count = WP_GFX_CENSUS_MAX;

    // ---- 2. the two sources -------------------------------------------------
    struct WpGfxCensusEntry rows[3];
    void* res[3];
    for (u32 i = 0; i < 3u; ++i) { gfx_ao_row_clear(&rows[i]); res[i] = WP_NULL; }
    for (u32 i = 0; i < 2u; ++i) {
        u32 v = gfx_ao_one(names, name_count, entries, entry_count,
                           k_wp_gfx_ao_src_names[i], &res[i], &rows[i]);
        if (v != WP_GFX_AO_ARMED) return v;
    }

    // ---- 3. the destination -------------------------------------------------
    //
    // Looked up separately because it is bound as a UAV while the sources are
    // read as SRVs, and because it is the engine's OWN output: a pass that wrote
    // to the wrong one would overwrite the engine's AO term rather than merely
    // rendering a wrong image.
    {
        u32 v = gfx_ao_one(names, name_count, entries, entry_count,
                           WP_GFX_AO_NAME_AO_OUT, &res[2], &rows[2]);
        if (v != WP_GFX_AO_ARMED) return v;
    }

    // ---- 4. do the measured descriptors legalise the declared views? ---------
    //
    // NOT A FORMAT HEURISTIC, AND IT PROMOTES NOBODY TO ANY ROLE. Every test is a
    // D3D12 LEGALISATION requirement created by the shader's own declarations,
    // checked against the descriptor the engine's own CreateCommittedResource
    // filled in. There is deliberately NO comparison against an expected
    // DXGI_FORMAT value: the shader declares both sources float4 precisely
    // because their formats are not measurable offline (gtao_cs.hlsl:146-151), so
    // asserting a format here would reintroduce the exact guess this module
    // refuses to make. The measured formats are CARRIED into the arm record for a
    // reader to check, and are not an input to this decision.
    //
    // Each test, and why it is a hard requirement rather than a preference:
    //
    //   * the sources must be TEXTURE2D. t0 is declared Texture2D and t1
    //     Texture2DArray; both are views of a 2D resource, and a BUFFER or 3D
    //     resource backs neither. This is the class the shader calls out as
    //     faulting rather than merely wrong (gtao_cs.hlsl:153-156).
    //   * t1's resource must actually be an ARRAY. LinearDepthTextureArray is
    //     bound to a Texture2DArray and Load()ed with a layer index, which a
    //     single-slice resource cannot back. It is also the check that catches
    //     the two source names being swapped, since GBufferNormals is a plain 2D
    //     target and would fail it.
    //   * samples must be 1 on all three. A multisampled target is a different
    //     view TYPE (Texture2DMS), so neither the Texture2D/Texture2DArray reads
    //     nor the RWTexture2D write can be legalised onto one.
    //   * the destination must carry ALLOW_UNORDERED_ACCESS, or no unordered
    //     access view can be created and there is nothing to write through. The
    //     census records the raw flags word, so this is measured.
    //   * width and height must be non-zero on all three. Zero means the row was
    //     never filled from a real descriptor, and the dispatch would compute a
    //     zero group count - which it already refuses, but the resolver must not
    //     ARM on it either.
    wp_logf("%sPROBE3 n0=%s res0=%p | n1=%s res1=%p | n2=%s res2=%p || Eres %p %p %p",
            WP_GFX_LOG_TAG, k_wp_gfx_ao_src_names[0], res[0], k_wp_gfx_ao_src_names[1], res[1], WP_GFX_AO_NAME_AO_OUT, res[2], entries[0].resource, entries[1].resource, entries[2].resource);
    for (u32 i = 0; i < 2u; ++i) {
        if (rows[i].dimension != WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D)
            return WP_GFX_AO_FORMAT_MISMATCH;
        if (rows[i].samples != 1u) return WP_GFX_AO_FORMAT_MISMATCH;
        if (!rows[i].width || !rows[i].height) return WP_GFX_AO_FORMAT_MISMATCH;
    }
    if (rows[1].array_size < 2u) return WP_GFX_AO_FORMAT_MISMATCH;
    if (rows[2].dimension != WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D)
        return WP_GFX_AO_FORMAT_MISMATCH;
    if (rows[2].samples != 1u) return WP_GFX_AO_FORMAT_MISMATCH;
    if (!rows[2].width || !rows[2].height) return WP_GFX_AO_FORMAT_MISMATCH;
    if (!(rows[2].flags & WP_D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS))
        return WP_GFX_AO_FORMAT_MISMATCH;

    // ---- everything held ---------------------------------------------------
    //
    // Written ONLY on success, which is what makes the header's promise
    // checkable: a caller reading `out` after a refusal gets what it held before,
    // never a partial resolution.
    out->src[0]        = res[0];
    out->src[1]        = res[1];
    out->dst[0]        = res[2];
    out->format_src[0] = rows[0].format;
    out->format_src[1] = rows[1].format;
    out->format_dst[0] = rows[2].format;
    out->slot_src[0]   = rows[0].slot;
    out->slot_src[1]   = rows[1].slot;
    out->slot_dst[0]   = rows[2].slot;
    out->width         = rows[0].width;
    out->height        = rows[0].height;
    return WP_GFX_AO_ARMED;
}

// ---------------------------------------------------------------------------
// STATE. One latch, one arm record, one set of counters. The latch is the whole
// monotone contract; everything else is reporting.
// ---------------------------------------------------------------------------
static volatile u32 g_ao_latch;
static volatile u32 g_ao_last_verdict;
static volatile u32 g_ao_verdict_logged;     // bitmap, one bit per verdict
static volatile u32 g_ao_resolves;
static volatile u32 g_ao_armed_line;
static volatile u32 g_ao_by_verdict[6];

// The call site's own counters, kept SEPARATE because they answer a different
// question: "could the inputs be resolved" and "was a dispatch recorded". Folding
// them together would make a boot where the pass armed but never fired read like
// one where it never armed - opposite next steps.
static volatile u32 g_ao_dispatch_attempts;
static volatile u32 g_ao_dispatches;
static volatile u32 g_ao_dispatch_refused;
static volatile u32 g_ao_dispatch_refused_logged;

// ONE refusal line per verdict for the whole session, and one per distinct
// call-site refusal. A resolver or a dispatch polled every frame at 60 Hz would
// otherwise write sixty identical lines a second, which is the 74 MB defect
// WP_GFX_BIND_REFUSE_LOG_MAX exists to prevent. The COUNTER always moves, so a
// reader is sent to the count and not to the line count - the split
// namebind_throttle_counts_every_refusal pins for nameres.
#define WP_GFX_AO_VERDICT_LOG_MAX 1u
#define WP_GFX_AO_DISPATCH_REFUSE_LOG_MAX 4u

// The frozen resolution. NOT exposed through a pointer: once armed this struct is
// the pass's contract, and a caller must not be able to mutate it or observe it
// mid-write.
static struct WpGfxAoArmed g_ao_armed_rec;

const char* wp_gfx_ao_verdict_name(u32 verdict) {
    switch (verdict) {
    case WP_GFX_AO_ARMED:               return "ARMED";
    case WP_GFX_AO_NO_NAMEBIND_DATA:    return "NO_NAMEBIND_DATA";
    case WP_GFX_AO_NO_CENSUS_SLOT:      return "NO_CENSUS_SLOT";
    case WP_GFX_AO_NAME_WITHOUT_CENSUS: return "NAME_WITHOUT_CENSUS";
    case WP_GFX_AO_FORMAT_MISMATCH:     return "FORMAT_MISMATCH";
    default:                            return "NOT_ARMED";
    }
}

// THE REFUSAL LINE. Written once per verdict, and every line states what the
// OTHER verdicts would have meant - that is what makes the four tellable apart at
// a glance rather than by searching the log.
//
// The four sentences differ because the four CAUSES differ, and a refusal that
// does not say what would have satisfied it is a dead end.
static void gfx_ao_report(u32 verdict) {
    if (verdict > 5u) return;
    __atomic_add_fetch(&g_ao_by_verdict[verdict], 1u, __ATOMIC_RELAXED);
    // ARMED has its own line, written once at the latch transition.
    if (verdict == WP_GFX_AO_ARMED) return;
    u32 bit = 1u << verdict;
    if (__atomic_fetch_or(&g_ao_verdict_logged, bit, __ATOMIC_ACQ_REL) & bit)
        return;
    const char* what;
    switch (verdict) {
    case WP_GFX_AO_NO_NAMEBIND_DATA:
        what = "the engine's binding build at rva 0x1b43fc0 was never observed by "
               "the namebind hook, or every (name, resource) pair it offered was "
               "unreadable and counted in dropped_null / dropped_unreadable / "
               "dropped_unprintable. THIS IS THE HOOK-DID-NOT-FIRE VERDICT and it "
               "is the one thing the other three are not: no required name reached "
               "this module at all, so a census cannot fix it. If the other three "
               "appear in this log, a name DID reach the module and this verdict "
               "is not among them.";
        break;
    case WP_GFX_AO_NO_CENSUS_SLOT:
        what = "a required name DID resolve to a live resource, and the census "
               "does not describe that resource at a real render-target slot - "
               "either it has no census row, or its row carries only the "
               "creation-time sentinel slot=255, which describes the resource's "
               "format but says nothing about which slot any pass binds it at. No "
               "slot was claimed and no dispatch will be recorded. The name side "
               "is fine; look at the census.";
        break;
    case WP_GFX_AO_NAME_WITHOUT_CENSUS:
        what = "the census IS producing real render-target slots for other "
               "resources, so it is working - and the required name still could "
               "not be resolved to one of them. BOTH halves exist and the JOIN "
               "between them is what failed: either the name is not among the live "
               "bindings the hook holds, or the resource it names was reallocated "
               "between the two observations. THIS IS THE ONLY VERDICT THAT MEANS "
               "LOOK AT THE JOIN.";
        break;
    case WP_GFX_AO_FORMAT_MISMATCH:
        what = "both halves resolved and the MEASURED descriptors do not legalise "
               "the views shaders/gtao/gtao_cs.hlsl declares (Texture2D at t0, "
               "Texture2DArray at t1, RWTexture2D at u0): a source is not a 2D "
               "resource, t1 is not an array, something is multisampled, a "
               "descriptor is zero-sized, or the destination lacks "
               "ALLOW_UNORDERED_ACCESS so no UAV can be created. The pass is NOT "
               "armed and WP_FLAG_INPUTS_VERIFIED is NOT set - the plugin will not "
               "tell the shader its inputs are verified when they are not.";
        break;
    default:
        what = "the pass is not armed.";
        break;
    }
    wp_logf("%sAO arm REFUSED (%s) - %s Each of the four verdicts is announced at "
            "most once per session; the counter is the real total, so read the "
            "count and not the line count.", WP_GFX_LOG_TAG,
            wp_gfx_ao_verdict_name(verdict), what);
}

// ---------------------------------------------------------------------------
// THE LIVE HALVES, AS ROWS.
//
// The namebind module deliberately exposes a per-name lookup and no iteration
// order, so the live gather asks for the three names this pass needs rather than
// exporting the snapshot's internals. Cheaper, and a smaller surface.
// ---------------------------------------------------------------------------
#define WP_GFX_AO_ROW_MAX 64u

static u32 gfx_ao_live_names(struct WpGfxAoNameRow* out, u32 cap) {
    u32 n = 0u;
    const char* want[3];
    want[0] = k_wp_gfx_ao_src_names[0];
    want[1] = k_wp_gfx_ao_src_names[1];
    want[2] = WP_GFX_AO_NAME_AO_OUT;
    for (u32 i = 0; i < 3u && n < cap; ++i) {
        void* res = WP_NULL;
        if (!wp_nameres_lookup(want[i], &res) || !res) continue;
        out[n].name = want[i];
        out[n].res  = res;
        ++n;
    }
    return n;
}

// The live census rows, copied under the lock so the decision runs after it is
// dropped. Bounded by the smaller of the cap and WP_GFX_CENSUS_MAX.
static u32 gfx_ao_live_entries(struct WpGfxCensusEntry* out, u32 cap) {
    if (cap > WP_GFX_CENSUS_MAX) cap = WP_GFX_CENSUS_MAX;
    gfx_census_lock();
    u32 n = __atomic_load_n(&g_census_n, __ATOMIC_RELAXED);
    if (n > cap) n = cap;
    for (u32 i = 0; i < n; ++i) gfx_ao_row_copy(&out[i], &g_census[i]);
    gfx_census_unlock();
    return n;
}

u32 wp_gfx_ao_resolve(struct WpGfxAoArmed* out) {
    __atomic_add_fetch(&g_ao_resolves, 1u, __ATOMIC_RELAXED);
    // File scope, not a `static` local inside the function, for the reason
    // nameres.cpp's s_live carries: it is visibly module state rather than a
    // hidden global, and it keeps this frame small on an image with no __chkstk.
    static struct WpGfxAoNameRow names[3];
    static struct WpGfxCensusEntry rows[WP_GFX_AO_ROW_MAX];
    u32 nn = gfx_ao_live_names(names, 3u);
    u32 en = gfx_ao_live_entries(rows, WP_GFX_AO_ROW_MAX);
    u32 v = gfx_ao_decide(names, nn, rows, en, out);
    __atomic_store_n(&g_ao_last_verdict, v, __ATOMIC_RELAXED);
    gfx_ao_report(v);
    return v;
}

// ---------------------------------------------------------------------------
// THE ONE-WAY LATCH.
//
// wp_gfx_ao_arm is the only function in the plugin that can set it. The resolver
// deliberately does not: a caller that wants the verdict without arming can ask
// for it, and the selftest needs exactly that in order to reach all four refusal
// cases without arming.
//
// MONOTONE. Once armed it stays armed: it never re-resolves, never re-reads the
// namebind table, and never changes which resource it reads. The three reasons,
// each a way the alternative is a wrong image rather than a missing one, are on
// the header. In short - a reallocation or a resize makes the engine rebind
// GBufferNormals to a DIFFERENT resource the census may never have described; the
// namebind snapshot is rebuilt on every AO pass build so a name can flicker out
// and back; and a `removed` line is evidence about the PAST, which
// tools/gfx_role_map.py encodes as state=removed being excluded from
// NAMEBIND_LIVE_STATES. This latch agrees with the offline tool on all three.
//
// ONE-WAY MEANS ONE-WAY: there is no wp_gfx_ao_disarm anywhere, and the only way
// to clear the latch is wp_gfx_ao_state_restore, which exists for the selftest
// and says so.
// ---------------------------------------------------------------------------
BOOL wp_gfx_ao_arm(void) {
    // The fast path is one load, not a call into the resolver: a poll every frame
    // must not cost two table scans and two locks once the pass is armed.
    if (__atomic_load_n(&g_ao_latch, __ATOMIC_ACQUIRE)) return WP_TRUE;

    struct WpGfxAoArmed r;
    r.src[0] = WP_NULL; r.src[1] = WP_NULL; r.dst[0] = WP_NULL;
    r.width = 0u; r.height = 0u;
    r.format_src[0] = 0u; r.format_src[1] = 0u; r.format_dst[0] = 0u;
    r.slot_src[0] = WP_GFX_CENSUS_SLOT_NONE;
    r.slot_src[1] = WP_GFX_CENSUS_SLOT_NONE;
    r.slot_dst[0] = WP_GFX_CENSUS_SLOT_NONE;
    if (wp_gfx_ao_resolve(&r) != WP_GFX_AO_ARMED) return WP_FALSE;

    // The record is published BEFORE the latch, with a release store, so a thread
    // observing latch == 1 also observes a fully written record. The other order
    // would let a reader see the latch set and the record still zeroed, which is
    // a pass reading NULL resources - a crash rather than a wrong image.
    g_ao_armed_rec = r;
    // swap 1 -> 2 marks "announced"; the exchange is what makes the line one-shot.
    if (__atomic_exchange_n(&g_ao_armed_line, 2u, __ATOMIC_ACQ_REL) == 0u) {
        wp_logf("%sAO pass ARMED (once, and it never re-resolves) - namebind at "
                "rva 0x1b43fc0 resolved GBufferNormals -> %p (census slot %u), "
                "LinearDepthTextureArray -> %p (slot %u), OutAOBeforeBlurTexture "
                "-> %p (slot %u), all at %ux%u. The DXGI formats %u / %u / %u are "
                "CARRIED FROM THE CENSUS for the record - they were NOT a decision "
                "input and no role was promoted from a shape. The resolution is now "
                "frozen: a reallocation, a resize or a removed binding will NOT "
                "retarget it and will NOT disarm it.",
                WP_GFX_LOG_TAG,
                g_ao_armed_rec.src[0], (u32)g_ao_armed_rec.slot_src[0],
                g_ao_armed_rec.src[1], (u32)g_ao_armed_rec.slot_src[1],
                g_ao_armed_rec.dst[0], (u32)g_ao_armed_rec.slot_dst[0],
                (u32)g_ao_armed_rec.width, (u32)g_ao_armed_rec.height,
                (u32)g_ao_armed_rec.format_src[0],
                (u32)g_ao_armed_rec.format_src[1],
                (u32)g_ao_armed_rec.format_dst[0]);
    }
    __atomic_store_n(&g_ao_latch, 1u, __ATOMIC_RELEASE);
    return WP_TRUE;
}

// ---------------------------------------------------------------------------
// THE PRODUCTION ARM PATH. The contract is on d3d12.h; this is the body.
//
// IT DOES NOT GO AND FIND A COMMAND LIST, and that is the whole of what separates
// this from wp_gfx_ao_dispatch below. Arming reads two tables this module owns
// under two locks this module owns and calls no D3D12 method, so it is safe
// wherever in the engine's frame it runs. Firing needs seven command-list methods
// that overwrite that list's root signature, pipeline state and descriptor heaps,
// and there is no anchor for those. Same module, two questions, two answers.
//
// ONE MODULO AND ONE CALL, AND NO STATE OF ITS OWN - so a reader looking for the
// poll rate finds it in one place instead of inferring it from a counter.
BOOL wp_gfx_ao_poll(u32 binds) {
    // The cadence is tested FIRST, so the overwhelmingly common case - an already
    // armed pass, polled thousands of times a frame - costs a modulo on a value
    // already in a register and never reaches the call at all.
    if (binds % WP_GFX_AO_ARM_POLL_EVERY) return WP_FALSE;
    (void)wp_gfx_ao_arm();
    return WP_TRUE;
}


BOOL wp_gfx_ao_armed(void) {
    return __atomic_load_n(&g_ao_latch, __ATOMIC_ACQUIRE) ? WP_TRUE : WP_FALSE;
}

// A COPY, not a pointer: the stored record is the pass's frozen contract, and a
// pointer would let a caller overwrite it. WP_FALSE - and nothing written - when
// the pass is not armed, so a caller cannot read a resolution nobody agreed to.
BOOL wp_gfx_ao_get(struct WpGfxAoArmed* out) {
    if (!out) return WP_FALSE;
    if (!wp_gfx_ao_armed()) return WP_FALSE;
    if (__atomic_load_n(&g_ao_latch, __ATOMIC_ACQUIRE)) *out = g_ao_armed_rec;
    return WP_TRUE;
}

void wp_gfx_ao_totals(struct WpGfxAoTotals* out) {
    if (!out) return;
    for (u32 i = 0; i < 6u; ++i) out->by_verdict[i] = 0u;
    out->resolves = __atomic_load_n(&g_ao_resolves, __ATOMIC_RELAXED);
    out->armed    = __atomic_load_n(&g_ao_latch, __ATOMIC_RELAXED) ? 1u : 0u;
    for (u32 i = 0; i < 6u; ++i)
        out->by_verdict[i] = __atomic_load_n(&g_ao_by_verdict[i],
                                             __ATOMIC_RELAXED);
    // Lines WRITTEN, derived from the bitmap rather than counted separately, so
    // the two cannot disagree: a verdict that was announced has its bit set, and
    // there is no other way to be announced.
    u32 logged = __atomic_load_n(&g_ao_verdict_logged, __ATOMIC_RELAXED);
    u32 lines = 0u;
    for (u32 i = 1; i < 6u; ++i) if (logged & (1u << i)) ++lines;
    out->verdict_lines = lines;
    out->armed_line = (__atomic_load_n(&g_ao_armed_line, __ATOMIC_RELAXED) == 2u)
                          ? 1u : 0u;
}

void wp_gfx_ao_dispatch_totals(struct WpGfxAoDispatchTotals* out) {
    if (!out) return;
    out->attempts = __atomic_load_n(&g_ao_dispatch_attempts, __ATOMIC_RELAXED);
    out->dispatched = __atomic_load_n(&g_ao_dispatches, __ATOMIC_RELAXED);
    out->refused  = __atomic_load_n(&g_ao_dispatch_refused, __ATOMIC_RELAXED);
    u32 logged = __atomic_load_n(&g_ao_dispatch_refused_logged, __ATOMIC_RELAXED);
    out->refused_lines = (logged < WP_GFX_AO_DISPATCH_REFUSE_LOG_MAX)
                             ? logged : WP_GFX_AO_DISPATCH_REFUSE_LOG_MAX;
}

// ---------------------------------------------------------------------------
// THE CALL SITE.
//
// wp_gfx_dispatch NEEDS FOUR THINGS. Itemised against what this tree has, because
// the temptation here is to fill a gap with a plausible value and every gap below
// has a plausible-looking filler that is worse than having none:
//
//   cmd_list   OBTAINABLE. gfx_hook_omsetrt receives the render thread's own
//              ID3D12GraphicsCommandList* as its first argument, and the object is
//              open for recording at that moment. No engine-level work to obtain
//              the pointer - but see WHERE, below, which is the problem.
//
//   src / dst  OBTAINABLE and MEASURED. wp_gfx_ao_get hands back the three
//              resources the resolver joined, frozen at arm time. These are the
//              engine's own ID3D12Resource pointers, taken from the arguments of
//              rva 0x1b43fc0 - not slot indices, not guesses.
//
//   width/     OBTAINABLE and MEASURED. From the census row for GBufferNormals,
//   height     which came from the engine's own CreateCommittedResource call.
//
//   params     NOT OBTAINABLE. This is the blocker, and the next paragraph is why
//              it is a real one rather than a matter of effort.
// ---------------------------------------------------------------------------
// WHY params IS A REAL BLOCKER. WpGfxParams carries aoRadius, aoIntensity,
// aoFalloff and aoThickness, and this tree has no source for ANY of them: no INI
// key, no config field, no measured constant, nothing. The shader names the gap
// itself - gtao_cs.hlsl:503-507, "aoFalloff and aoThickness are user-controlled
// floats with no validation upstream of them" - and its own gate refuses a
// non-positive radius by writing AO = 1.0, i.e. fully UNOCCLUDED.
//
// So every value reachable from here makes the pass write 1.0 into the engine's
// own AO output target and brighten the scene, and every invented value is an
// unmeasured claim about this game's lighting. Writing one is the wrong-image
// class this module has refused since it was written, and worse than not firing,
// because the log would say ARMED and the screen would be wrong.
//
// THE PARAMS ARE THEREFORE A PARAMETER, not a constant. This function takes them
// from the caller and refuses when they are absent, so the one missing thing is
// visible as a refusal in a boot log instead of hidden inside a literal that
// reads like a measurement. When a config surface for the AO tuning arrives this
// function is already the call site and nothing above it changes.
//
// AND IT DOES NOT GO AND FIND A COMMAND LIST, which is the second half of the
// honesty. There are exactly two places this tree touches one, and neither is a
// legal point to record a compute pass:
//
//   * gfx_hook_omsetrt - the list is open, but this runs in the MIDDLE of the
//     engine setting up its own render pass. wp_gfx_dispatch binds two descriptor
//     heaps, a compute PSO and a compute root signature on that list, and its own
//     source says so at the point where it does: "The heaps must be bound before
//     any descriptor in them is used, and this call clobbers the command list's
//     own heap binding ... That ordering is the caller's contract." Recording here
//     would leave the engine's imminent draw reading OUR heaps: a device removal,
//     not a wrong image.
//
//   * gfx_hook_execlists - the lists there are CLOSED and being submitted.
//     Recording into a closed command list is a usage error.
//
// The correct injection point is the AO graph node's own execution inside the
// engine's renderer - enRenderContextSub_PreDraw_AO, the function at
// 0x1adc75d..0x1adcd51 that contains all four namebind call sites - and this tree
// can neither locate its record-in point within it nor reach it without
// engine-level work that has not been done. Taking the list from omsetrt and
// recording anyway is the device removal above.
//
// WHAT WAS CHECKED BEFORE CONCLUDING THAT, because "it looks unsafe" is not an
// argument and this is the paragraph a later reader will try to overturn:
//
//   * SAVE AND RESTORE IS NOT AVAILABLE. wp_gfx_dispatch would have to put back
//     whatever it displaced, and there is no way to read it: this tree's own
//     research established by exhaustion of the method table
//     (analysis/re/research-gtao/03-dx12-interception.md 4.3) that
//     ID3D12GraphicsCommandList has ZERO state getters. Shadowing every setter the
//     engine uses instead - root signature, PSO, primitive topology, every
//     descriptor table, every root constant / CBV / SRV / sampler - would mean
//     writing six new vtable slots on the game's own command lists, in a module
//     that has already removed a user's device with one wrong slot write
//     (2026-10-01; the note above gfx_hook_omsetrt).
//
//   * AND RESTORING WOULD NOT BE ENOUGH ANYWAY. The SDK is explicit about the one
//     piece of state a shadow cannot reconstruct: "Descriptor table state is
//     undefined at the beginning of a command list and after descriptor heaps are
//     changed on a command list." SetDescriptorHeaps invalidates every table the
//     engine had bound, so the engine's imminent draw would read through tables
//     that no longer describe its descriptors.
//
//   * THE SEPARATE-COMMAND-LIST ROUTE - the one this tree's own research calls the
//     recommended one, and the design Streamline and FSR3 Frame Generation ship -
//     is legal and correctly ordered, and is blocked on something else entirely.
//     It needs a transition barrier on GBufferNormals, LinearDepthTextureArray
//     and OutAOBeforeBlurTexture, and a transition's before-state must match what
//     the engine last transitioned the resource to or "the runtime will drop the
//     call and remove the device". NOTHING IN THIS TREE MEASURES A RESOURCE
//     STATE: the census records width, height, format, samples, flags, dimension,
//     mips, array size, slot and nrtv - not D3D12_RESOURCE_STATE - and no D3D12 API
//     exposes a resource's tracked state. That measurement is the prerequisite, and
//     it is engine-level work this tree has not done.
//
// TWO MORE THINGS THIS BLOCK OWES THE READER, both found while checking the above
// and both independent of the anchor question:
//
//   * THERE IS NO FRAME SOURCE, so "at most once per frame" is not implementable
//     today. There is no Present or Present1 hook and no frame counter anywhere in
//     src/. The arm path is therefore paced in BINDS instead
//     (WP_GFX_AO_ARM_POLL_EVERY), which bounds the poll rate without claiming a
//     frame boundary this module cannot see. When an anchor arrives it owns the
//     per-frame gate and must supply the frame token itself; nothing here can.
//
//   * EVEN WITH AN ANCHOR, THIS PASS CANNOT YET WRITE A CORRECT IMAGE, and the
//     reason is the shader rather than the API. shaders/gtao/gtao_cs.hlsl:476-478
//     stores AO = 1.0 for every pixel and returns whenever WP_FLAG_INPUTS_VERIFIED
//     is clear, and this tree has no measured source for any of aoRadius,
//     aoIntensity, aoFalloff or aoThickness - nor for the projection scale that
//     converts aoRadius into pixels (gtao_cs.hlsl:251, GTAO_FOCAL_PX, an ASSUMED
//     constant the shader itself places behind the same flag). So every reachable
//     params block leaves that flag clear, and the shader would write 1.0 across
//     OutAOBeforeBlurTexture - which is not "no effect": that target is the input
//     the engine's OWN blur, upsample and reinterleave steps consume, so 1.0
//     everywhere is the engine's own HBAO replaced with "no occlusion". Clearing
//     that flag honestly is the deliverable that has to land before the anchor
//     question even matters.
//
// The composite step, writing the AO term back into the engine's lighting output,
// is a separate deliverable per the brief and is not attempted here: this
// function stops at having resolved and armed the inputs.
// ---------------------------------------------------------------------------
BOOL wp_gfx_ao_dispatch(void* cmd_list, const struct WpGfxParams* params) {
    struct WpGfxAoArmed a;
    if (!wp_gfx_ao_get(&a)) {
        // Unarmed. gfx_ao_report has already written the one line naming which of
        // the four it was, so nothing is added: a second line would be a second
        // account of one event. Only the ATTEMPT is counted, because "a dispatch
        // was asked for and declined" and "the pass never ran" are different
        // facts a reader needs to tell apart.
        __atomic_add_fetch(&g_ao_dispatch_refused, 1u, __ATOMIC_RELAXED);
        return WP_FALSE;
    }
    if (!cmd_list || !params) {
        __atomic_add_fetch(&g_ao_dispatch_refused, 1u, __ATOMIC_RELAXED);
        u32 ln = __atomic_add_fetch(&g_ao_dispatch_refused_logged, 1u,
                                    __ATOMIC_RELAXED);
        if (ln <= WP_GFX_AO_DISPATCH_REFUSE_LOG_MAX) {
            wp_logf("%sAO dispatch REFUSED - the pass is ARMED and holds a frozen "
                    "resolution, but this call was given %s. The resources and "
                    "their census slots are resolved and correct; what is missing "
                    "is %s. Nothing was recorded on the command list and no "
                    "descriptor was created. This is NOT a resolution failure - the "
                    "verdict is ARMED - so do not go looking at the census.",
                    WP_GFX_LOG_TAG,
                    cmd_list ? "no params block" : "no command list",
                    cmd_list
                        ? "the WpGfxParams block: aoRadius, aoIntensity, "
                          "aoFalloff and aoThickness have no measured source in "
                          "this tree, and every value available here makes the "
                          "shader write AO=1.0 (fully unoccluded) into the "
                          "engine's own AO target. Inventing one is the "
                          "wrong-image class."
                        : "a command list open for recording. This tree sees one "
                          "only inside OMSetRenderTargets, which is the middle of "
                          "the engine setting up its own render pass and where "
                          "wp_gfx_dispatch's descriptor heaps would clobber the "
                          "engine's; the lists in ExecuteCommandLists are closed.");
        }
        return WP_FALSE;
    }

    struct WpGfxDispatch d;
    d.cmd_list  = cmd_list;
    d.src[0]    = a.src[0];
    d.src[1]    = a.src[1];
    d.src_count = 2u;
    d.dst[0]    = a.dst[0];
    d.dst_count = WP_GFX_AO_UAV_COUNT;
    d.width     = a.width;
    d.height    = a.height;
    d.pass      = WP_GFX_PASS_GTAO;
    d.params    = params;
    // src[2] and src[3] are left as the initialiser set them: the dispatch fills
    // unused SRV slots from slot 0 itself (its own loop reads
    // `i < d->src_count ? d->src[i] : d->src[0]`), so naming a fourth resource
    // here would be a claim about a register the GTAO shader never reads.
    __atomic_add_fetch(&g_ao_dispatch_attempts, 1u, __ATOMIC_RELAXED);
    if (wp_gfx_dispatch(&d)) {
        __atomic_add_fetch(&g_ao_dispatches, 1u, __ATOMIC_RELAXED);
        return WP_TRUE;
    }
    __atomic_add_fetch(&g_ao_dispatch_refused, 1u, __ATOMIC_RELAXED);
    // wp_gfx_dispatch has already logged a specific reason - no device, a guard
    // refusal, a bad group count, a missing descriptor - so nothing is added
    // here. Adding "and it failed" would be a second account of one event, which
    // is the defect the census summary exists not to produce.
    return WP_FALSE;
}

// ---------------------------------------------------------------------------
// THE SELFTEST SEAMS. See d3d12.h for why they exist: this path reads two module
// tables, and a refusal case reachable only through a real engine call is a
// refusal case that cannot be tested at all.
// ---------------------------------------------------------------------------
u32 wp_gfx_ao_test_resolve(const struct WpGfxAoNameRow* names, u32 name_count,
                           const struct WpGfxCensusEntry* entries,
                           u32 entry_count,
                           struct WpGfxAoArmed* out) {
    // A local record, so a test CANNOT arm the real pass by accident: only
    // wp_gfx_ao_arm touches the latch, and a test that armed the live pass would
    // ship a boot where the AO pass fires inside the real game.
    static struct WpGfxAoArmed scratch;
    scratch.src[0] = WP_NULL; scratch.src[1] = WP_NULL; scratch.dst[0] = WP_NULL;
    scratch.width = 0u; scratch.height = 0u;
    scratch.format_src[0] = 0u; scratch.format_src[1] = 0u; scratch.format_dst[0] = 0u;
    scratch.slot_src[0] = WP_GFX_CENSUS_SLOT_NONE;
    scratch.slot_src[1] = WP_GFX_CENSUS_SLOT_NONE;
    scratch.slot_dst[0] = WP_GFX_CENSUS_SLOT_NONE;
    u32 v = gfx_ao_decide(names, name_count, entries, entry_count, &scratch);
    if (v == WP_GFX_AO_ARMED && out) *out = scratch;
    __atomic_store_n(&g_ao_last_verdict, v, __ATOMIC_RELAXED);
    gfx_ao_report(v);
    return v;
}

void wp_gfx_ao_state_save(struct WpGfxAoState* out) {
    if (!out) return;
    // RAW, not the clamped figure wp_gfx_ao_dispatch_totals gives a reader. This
    // copy is restored verbatim, and restoring a clamped 8 over a real 40 would
    // leave the shipped summary under-reporting for the rest of the session.
    out->d.attempts      = __atomic_load_n(&g_ao_dispatch_attempts, __ATOMIC_RELAXED);
    out->d.dispatched    = __atomic_load_n(&g_ao_dispatches, __ATOMIC_RELAXED);
    out->d.refused       = __atomic_load_n(&g_ao_dispatch_refused, __ATOMIC_RELAXED);
    out->d.refused_lines = __atomic_load_n(&g_ao_dispatch_refused_logged,
                                           __ATOMIC_RELAXED);
    wp_gfx_ao_get(&out->armed);
    wp_gfx_ao_totals(&out->t);
    out->latch          = __atomic_load_n(&g_ao_latch, __ATOMIC_ACQUIRE);
    out->last_verdict   = __atomic_load_n(&g_ao_last_verdict, __ATOMIC_RELAXED);
    out->verdict_logged = __atomic_load_n(&g_ao_verdict_logged, __ATOMIC_ACQUIRE);
}

void wp_gfx_ao_state_restore(const struct WpGfxAoState* in) {
    if (!in) return;
    __atomic_store_n(&g_ao_resolves, in->t.resolves, __ATOMIC_RELAXED);
    for (u32 i = 0; i < 6u; ++i)
        __atomic_store_n(&g_ao_by_verdict[i], in->t.by_verdict[i],
                         __ATOMIC_RELAXED);
    // The bitmap first: it is what derives verdict_lines, and restoring the latch
    // first would let a reader see latch == 0 alongside lines already announced.
    __atomic_store_n(&g_ao_verdict_logged, in->verdict_logged, __ATOMIC_ACQ_REL);
    // armed_line is DERIVED from the latch plus whether the announcement was
    // already written, so a restore cannot leave the two disagreeing: 0 = not
    // armed and never announced, 2 = armed and announced, 1 = armed and the
    // announcement is still owed. The third state is real - a session that armed
    // and then had its state snapshotted before the line was written - and
    // dropping it would make a restored armed session announce itself twice.
    __atomic_store_n(&g_ao_armed_line,
                     (!in->latch) ? 0u : (in->t.armed_line ? 2u : 1u),
                     __ATOMIC_RELAXED);
    g_ao_armed_rec = in->armed;
    __atomic_store_n(&g_ao_last_verdict, in->last_verdict, __ATOMIC_RELAXED);
    __atomic_store_n(&g_ao_dispatch_attempts,       in->d.attempts,
                     __ATOMIC_RELAXED);
    __atomic_store_n(&g_ao_dispatches,              in->d.dispatched,
                     __ATOMIC_RELAXED);
    __atomic_store_n(&g_ao_dispatch_refused,        in->d.refused,
                     __ATOMIC_RELAXED);
    __atomic_store_n(&g_ao_dispatch_refused_logged, in->d.refused_lines,
                     __ATOMIC_RELAXED);

    // The DISPATCH counters, restored for the reason d3d12.h gives for carrying
    // them in this struct at all: the census summary prints them, and a test that
    // drove wp_gfx_ao_dispatch without putting them back would ship a boot whose
    // summary reports dispatch attempts this module never made. Before this, the
    // restore moved nothing here and every dispatch test leaked four counters.

    // The latch LAST, with a release store, for the ordering reason the arm path
    // publishes the record first.
    __atomic_store_n(&g_ao_latch, in->latch, __ATOMIC_RELEASE);
}

BOOL wp_gfx_dispatch_ready(void) {
    void* dev = wp_gfx_device();
    if (!dev) return WP_FALSE;
    return (g_rt.ready && g_rt.device == dev) ? WP_TRUE : WP_FALSE;
}

BOOL wp_gfx_group_count(u32 width, u32 height, u32 group_x, u32 group_y,
                        u32* out_x, u32* out_y) {
    // Zero in, zero out. A zero group count would reach Dispatch and either be a
    // no-op or a driver-level error depending on the runtime, and this is the
    // place that decides, so it refuses rather than clamps.
    if (out_x) *out_x = 0;
    if (out_y) *out_y = 0;
    if (!width || !height || !group_x || !group_y) return WP_FALSE;
    // Rounded UP, because the shader bounds-checks every fetch and a rounded-down
    // count leaves the last pixels unwritten - which reads as garbage rather than
    // as off.
    u32 gx = (width + group_x - 1u) / group_x;
    u32 gy = (height + group_y - 1u) / group_y;
    // The 65535 ceiling is D3D12_DISPATCH_MAX_GROUPS_PER_DIMENSION. Dispatching
    // more than that is a documented failure and a plausible outcome on a
    // mis-sized target, so it is refused here rather than discovered on the GPU.
    if (gx > 65535u || gy > 65535u) return WP_FALSE;
    if (out_x) *out_x = gx;
    if (out_y) *out_y = gy;
    return WP_TRUE;
}

// Maps a resource's Dimension onto the matching SRV or UAV view dimension. A
// buffer has an SRV dimension but no 2D UAV one, and a typeless dimension has no
// view at all - both are refusals rather than a default.
static BOOL gfx_srv_dim(u32 dim, u32* out) {
    switch (dim) {
    case WP_D3D12_RESOURCE_DIMENSION_TEXTURE1D:  *out = WP_D3D12_SRV_DIMENSION_TEXTURE1D;  return WP_TRUE;
    case WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D:  *out = WP_D3D12_SRV_DIMENSION_TEXTURE2D;  return WP_TRUE;
    case WP_D3D12_RESOURCE_DIMENSION_TEXTURE3D:  *out = WP_D3D12_SRV_DIMENSION_TEXTURE3D;  return WP_TRUE;
    case WP_D3D12_RESOURCE_DIMENSION_BUFFER:     *out = WP_D3D12_SRV_DIMENSION_BUFFER;     return WP_TRUE;
    default: return WP_FALSE;
    }
}
static BOOL gfx_uav_dim(u32 dim, u32* out) {
    switch (dim) {
    case WP_D3D12_RESOURCE_DIMENSION_TEXTURE1D:  *out = WP_D3D12_UAV_DIMENSION_TEXTURE1D;  return WP_TRUE;
    case WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D:  *out = WP_D3D12_UAV_DIMENSION_TEXTURE2D;  return WP_TRUE;
    case WP_D3D12_RESOURCE_DIMENSION_TEXTURE3D:  *out = WP_D3D12_UAV_DIMENSION_TEXTURE3D;  return WP_TRUE;
    case WP_D3D12_RESOURCE_DIMENSION_BUFFER:     *out = WP_D3D12_UAV_DIMENSION_BUFFER;     return WP_TRUE;
    default: return WP_FALSE;
    }
}

// One dispatch. See the header for why nothing calls this yet.
BOOL wp_gfx_dispatch(const struct WpGfxDispatch* d) {
    if (!d) return WP_FALSE;
    if (!d->cmd_list || !d->params) {
        wp_logf("%sREFUSED dispatch - no command list or no params.", WP_GFX_LOG_TAG);
        return WP_FALSE;
    }
    if (d->pass >= WP_GFX_PASS_COUNT) {
        wp_logf("%sREFUSED dispatch - pass %u is not one of the %u embedded "
                "shaders.", WP_GFX_LOG_TAG, d->pass, (u32)WP_GFX_PASS_COUNT);
        return WP_FALSE;
    }
    if (!d->src_count || d->src_count > WP_GFX_SRV_COUNT ||
        !d->dst_count || d->dst_count > WP_GFX_UAV_COUNT) {
        wp_logf("%sREFUSED dispatch - %u src / %u dst is outside the shared "
                "ABI's %u SRV / %u UAV.", WP_GFX_LOG_TAG, d->src_count,
                d->dst_count, (u32)WP_GFX_SRV_COUNT, (u32)WP_GFX_UAV_COUNT);
        return WP_FALSE;
    }
    u32 gx = 0, gy = 0;
    if (!wp_gfx_group_count(d->width, d->height, 8u, 8u, &gx, &gy)) {
        wp_logf("%sREFUSED dispatch - %ux%u does not yield a legal group count "
                "at 8x8x1.", WP_GFX_LOG_TAG, d->width, d->height);
        return WP_FALSE;
    }
    void* dev = wp_gfx_device();
    if (!dev) {
        wp_logf("%sREFUSED dispatch - no ID3D12Device has been captured, so "
                "there is nothing to create a pipeline state on.", WP_GFX_LOG_TAG);
        return WP_FALSE;
    }
    if (!gfx_make_runtime(dev)) return WP_FALSE;
    void* pso = g_rt.pso[d->pass];
    if (!pso) {
        wp_logf("%sREFUSED dispatch - pass %u has no pipeline state.", WP_GFX_LOG_TAG, d->pass);
        return WP_FALSE;
    }

    void* cl = d->cmd_list;
    // The heaps must be bound before any descriptor in them is used, and this
    // call clobbers the command list's own heap binding - which is why the
    // engine's own descriptors are not read afterwards. That ordering is the
    // caller's contract and is stated here rather than left to be discovered.
    WP_CL_SETHEAPS_FN set_heaps = (WP_CL_SETHEAPS_FN)(*(void***)cl)[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETDESCRIPTORHEAPS];
    WP_CL_SETPSO_FN set_pso = (WP_CL_SETPSO_FN)(*(void***)cl)[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETPIPELINESTATE];
    WP_CL_SETCSRS_FN set_rs  = (WP_CL_SETCSRS_FN)(*(void***)cl)[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTSIGNATURE];
    WP_CL_SETTABLE_FN set_tbl = (WP_CL_SETTABLE_FN)(*(void***)cl)[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTDESCRIPTORTABLE];
    WP_CL_SETCBV_FN set_cbv   = (WP_CL_SETCBV_FN)(*(void***)cl)[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTCONSTANTBUFFERVIEW];
    WP_CL_DISPATCH_FN dispatch_fn = (WP_CL_DISPATCH_FN)(*(void***)cl)[WP_IDX_ID3D12GRAPHICSCOMMANDLIST_DISPATCH];
    if (!wp_gfx_slot_ptr_ok((void*)set_heaps) || !wp_gfx_slot_ptr_ok((void*)set_pso) ||
        !wp_gfx_slot_ptr_ok((void*)set_rs) || !wp_gfx_slot_ptr_ok((void*)set_tbl) ||
        !wp_gfx_slot_ptr_ok((void*)set_cbv) || !wp_gfx_slot_ptr_ok((void*)dispatch_fn)) {
        wp_logf("%sGUARD REFUSED dispatch - the command list's compute slots do "
                "not all hold code in a loaded module. Nothing was recorded.",
                WP_GFX_LOG_TAG);
        return WP_FALSE;
    }

    // Upload the parameters for THIS dispatch alone. Each dispatch writes its own
    // flags, which is what keeps the GTAO meaning of bit 2 (inputs verified) and
    // the SSS meaning of bits 3-4 (half-pass phase) from colliding: the two
    // meanings are never in the same upload.
    //
    // NO BARRIER AROUND THIS, deliberately. g_rt.upload_mapped is the pointer
    // Map() returned for a buffer this module created, and it is non-NULL by the
    // time gfx_make_runtime returned WP_TRUE - so there is nothing here that can
    // fault that the code has not already established. A barrier whose body is
    // pure loads and stores is also a barrier clang DROPS (wpatch.h, "the rule
    // that costs a crash if you forget it"), which would leave a __try in the
    // source that protects nothing while reading as though it did.
    for (usize i = 0; i < sizeof(struct WpGfxParams); ++i) {
        ((u8*)g_rt.upload_mapped)[i] = ((const u8*)d->params)[i];
    }

    // Views. The format comes from the resource itself, never from an
    // assumption - which is the entire reason this path is not fired yet.
    WP_DEV_CREATESRV_FN mk_srv =
        (WP_DEV_CREATESRV_FN)dev_slot(dev, WP_IDX_ID3D12DEVICE_CREATESHADERRESOURCEVIEW);
    WP_DEV_CREATEUAV_FN mk_uav =
        (WP_DEV_CREATEUAV_FN)dev_slot(dev, WP_IDX_ID3D12DEVICE_CREATEUNORDEREDACCESSVIEW);
    WP_DEV_CREATECBV_FN mk_cbv =
        (WP_DEV_CREATECBV_FN)dev_slot(dev, WP_IDX_ID3D12DEVICE_CREATECONSTANTBUFFERVIEW);
    if (!wp_gfx_slot_ptr_ok((void*)mk_srv) || !wp_gfx_slot_ptr_ok((void*)mk_uav) ||
        !wp_gfx_slot_ptr_ok((void*)mk_cbv)) {
        wp_logf("%sGUARD REFUSED dispatch - a view-creation slot does not hold "
                "code in a loaded module.", WP_GFX_LOG_TAG);
        return WP_FALSE;
    }

    // The heap-start handles, from the heaps themselves, through generated
    // indices. The CPU handle addresses every descriptor write below; the GPU
    // handle is what the root signature is bound with.
    //
    // NEITHER is derived from the heap's own pointer. A GPU handle fabricated by
    // casting a heap address would be an address the driver then dereferences,
    // and it fails silently or wrongly rather than loudly.
    //
    // The slot NUMBERS are not written here because typing one is how the wrong
    // value comes to exist: ID3D12DescriptorHeap declares GetDesc BEFORE the two
    // handle accessors, so a derived-from-memory 8/9 is off by one and returns a
    // heap descriptor where a handle is expected - silently, because nothing
    // faults and the descriptors are simply written into the wrong bytes.
    struct D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu;
    srv_cpu.ptr = 0;
    struct D3D12_CPU_DESCRIPTOR_HANDLE uav_cpu;
    uav_cpu.ptr = 0;
    struct D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu;
    srv_gpu.ptr = 0;
    struct D3D12_GPU_DESCRIPTOR_HANDLE uav_gpu;
    uav_gpu.ptr = 0;

    WP_HEAP_CPUH_FN srv_cpu_fn = (WP_HEAP_CPUH_FN)
        (*(void***)g_rt.heap_srv)[WP_IDX_ID3D12DESCRIPTORHEAP_GETCPUDESCRIPTORHANDLEFORHEAPSTART];
    WP_HEAP_GPUH_FN srv_gpu_fn = (WP_HEAP_GPUH_FN)
        (*(void***)g_rt.heap_srv)[WP_IDX_ID3D12DESCRIPTORHEAP_GETGPUDESCRIPTORHANDLEFORHEAPSTART];
    WP_HEAP_CPUH_FN uav_cpu_fn = (WP_HEAP_CPUH_FN)
        (*(void***)g_rt.heap_uav)[WP_IDX_ID3D12DESCRIPTORHEAP_GETCPUDESCRIPTORHANDLEFORHEAPSTART];
    WP_HEAP_GPUH_FN uav_gpu_fn = (WP_HEAP_GPUH_FN)
        (*(void***)g_rt.heap_uav)[WP_IDX_ID3D12DESCRIPTORHEAP_GETGPUDESCRIPTORHANDLEFORHEAPSTART];
    if (!wp_gfx_slot_ptr_ok((void*)srv_cpu_fn) || !wp_gfx_slot_ptr_ok((void*)srv_gpu_fn) ||
        !wp_gfx_slot_ptr_ok((void*)uav_cpu_fn) || !wp_gfx_slot_ptr_ok((void*)uav_gpu_fn)) {
        wp_logf("%sGUARD REFUSED dispatch - a descriptor heap's handle-accessor "
                "slot does not hold code in a loaded module. Nothing was "
                "recorded.", WP_GFX_LOG_TAG);
        return WP_FALSE;
    }
    // The handle comes back IN RAX. There is no out-parameter to pass: the
    // previous form passed &srv_cpu and the callee ignored it, leaving the base
    // handle at zero and every descriptor below counted from NULL.
    srv_cpu = srv_cpu_fn(g_rt.heap_srv);
    srv_gpu = srv_gpu_fn(g_rt.heap_srv);
    uav_cpu = uav_cpu_fn(g_rt.heap_uav);
    uav_gpu = uav_gpu_fn(g_rt.heap_uav);

    // THE FORMAT COMES FROM THE CREATION-TIME MAP. NEVER FROM GetDesc.
    //
    // This block used to declare
    //     typedef void (__stdcall*)(D3D12_RESOURCE_DESC* out, void* self);
    // and call `src_getdesc(&sd, d->src[0])` - the arguments BACKWARDS, which is
    // what crashed the 2026-10-02 boot. The real method is (This, RetVal); the
    // return-size rule that puts a hidden buffer in RCX is about free functions,
    // and for a virtual member MSVC x64 keeps `this` in RCX. The callee was
    // handed a zeroed stack local as `this` and the live G-buffer resource as
    // `RetVal`, and wrote 56 bytes over that resource.
    //
    // So the arguments are not re-ordered - re-ordering is the change that passes
    // every check in this tree and is still wrong, and this is the fourth
    // instance of that shape here. The question is dropped instead: the engine
    // already told us what this resource is, by handing the descriptor to
    // CreateCommittedResource, and gfx_resdesc_find reads it back with no foreign
    // call at all. A resource the map does not hold REFUSES the dispatch rather
    // than guessing a format, because a guessed format is the wrong-image class:
    // the driver accepts the view and the shader reads the wrong bytes.
    // Zeroed field-by-field, not `= {0}`, and deliberately so: gate G33 asserts the
    // set of fields zeroed here equals the set zeroed on `dd` below, because these
    // structs are filled from OUTSIDE this module and a partial answer must read
    // back as zeros rather than as stack. The map either fills all 56 bytes or
    // leaves them, and the pre-zeroing is what makes the second case safe.
    struct D3D12_RESOURCE_DESC sd;
    sd.Dimension = 0; sd._pad0 = 0; sd.Alignment = 0; sd.Width = 0;
    sd.Height = 0; sd.DepthOrArraySize = 0; sd.MipLevels = 0; sd.Format = 0;
    sd.SampleDesc.Count = 0; sd.SampleDesc.Quality = 0; sd.Layout = 0; sd.Flags = 0;
    if (!gfx_resdesc_find(d->src[0], &sd)) {
        wp_logf("%sREFUSED dispatch - the source resource's descriptor is not in "
                "the creation-time map, and this path no longer calls "
                "ID3D12Resource::GetDesc to ask: that call transposed its two "
                "arguments and wrote a descriptor over the live resource "
                "(see the wave-35 entry). No view was created.", WP_GFX_LOG_TAG);
        return WP_FALSE;
    }

    struct D3D12_SRV_DESC srv_desc;
    // FIXED 2026-10-02. This used to read the GetDesc from d->src[0] ONCE, here,
    // and reuse that format for every entry in the table below. `t_input0` is a
    // FOUR-entry SRV table, and depth, normal, colour and a scattering parameter
    // are not the same DXGI format - so slots 1..3 were described with slot 0's
    // format. The driver accepts those views and the shader reads them wrong,
    // which is the "wrong image" class rather than a refusal.
    //
    // The loop below now takes `res` per slot and describes it from its OWN
    // descriptor, and gfx_srv_dim moved inside the loop so a source with no SRV
    // view is refused per entry rather than once on slot 0. `rsd` is pre-zeroed
    // because it is handed to a FOREIGN GetDesc, matching `sd` below.
    //
    // This path has still never executed in-game, so the change is verified by
    // the build and by reading, not by a dispatch. See the G6d block in
    // .unlazy/v0.1/GATES-w27.md.
    srv_desc.ShaderRegister = 0;
    srv_desc.RegisterSpace = 0;
    srv_desc.ViewMask = 0;
    srv_desc.BorderColor[0] = 0.0f; srv_desc.BorderColor[1] = 0.0f;
    srv_desc.BorderColor[2] = 0.0f; srv_desc.BorderColor[3] = 0.0f;
    if (!gfx_srv_dim(sd.Dimension, &srv_desc.ViewDimension)) {
        wp_logf("%sREFUSED dispatch - dimension %u has no SRV view.", WP_GFX_LOG_TAG,
                sd.Dimension);
        return WP_FALSE;
    }
    for (u32 i = 0; i < WP_GFX_SRV_COUNT; ++i) {
        // PER-SLOT descriptor. `res` is this slot's own resource, falling back to
        // slot 0 for the unused entries below - and its format and view
        // dimension are taken from ITS OWN descriptor, not from a GetDesc
        // hoisted out of the loop. See the FIXED note above for why that
        // matters: the table is heterogeneous by construction, and a wrong
        // format here is a wrong image rather than a refusal.
        void* res = (i < d->src_count) ? d->src[i] : d->src[0];
        // PER-SLOT and from the map: this struct used to be filled by a FOREIGN
        // GetDesc call that transposed its two arguments and wrote a descriptor
        // over the live G-buffer resource (wave 35). The map is where the
        // descriptor comes from now, with no foreign call. Pre-zeroed so a
        // resource the map does not hold reads back as zeros, and gfx_srv_dim
        // below refuses a zero dimension - so a miss is a refusal, not a wrong
        // image. Only Format and Dimension are consumed, but the whole struct is
        // zeroed so a future field cannot inherit garbage silently.
        struct D3D12_RESOURCE_DESC rsd;
        rsd.Dimension = 0; rsd._pad0 = 0; rsd.Alignment = 0; rsd.Width = 0;
        rsd.Height = 0; rsd.DepthOrArraySize = 0; rsd.MipLevels = 0; rsd.Format = 0;
        rsd.SampleDesc.Count = 0; rsd.SampleDesc.Quality = 0; rsd.Layout = 0; rsd.Flags = 0;

        (void)gfx_resdesc_find(res, &rsd);
        srv_desc.Format = rsd.Format;
        if (!gfx_srv_dim(rsd.Dimension, &srv_desc.ViewDimension)) {
            wp_logf("%sREFUSED dispatch - SRV slot %u has dimension %u, which has "
                    "no SRV view. Nothing was recorded.", WP_GFX_LOG_TAG, i,
                    (u32)rsd.Dimension);
            return WP_FALSE;
        }
        struct D3D12_CPU_DESCRIPTOR_HANDLE at = srv_cpu;
        at.ptr += (usize)i * (usize)g_rt.srv_stride;
        mk_srv(dev, res, &srv_desc, at);
        // No else branch. Unused table slots still need a descriptor - D3D12
        // requires every descriptor in a bound range to exist, and slot 0 is the
        // convention the SSS shader documents for the one it does not read in a
        // phase - but `res` above already resolves to d->src[0] for those slots,
        // so they take the same per-slot path and get slot 0's own format and
        // view dimension rather than a separately-derived one.

    }

    struct D3D12_RESOURCE_DESC dd;
    dd.Dimension = 0; dd._pad0 = 0; dd.Alignment = 0; dd.Width = 0;
    dd.Height = 0; dd.DepthOrArraySize = 0; dd.MipLevels = 0; dd.Format = 0;
    // Restored: an earlier edit that added the guard below replaced this line
    // instead of inserting before it, silently deleting the initialiser for four
    // fields. `dd` is handed to a FOREIGN GetDesc, and the whole reason these two
    // structs are pre-zeroed is defence against an implementation that writes only
    // part of one - so the fields it declines to write are read back as whatever
    // was on the stack. dd.Dimension then feeds gfx_uav_dim below. `sd` at :2620
    // kept its initialiser throughout; only the destination lost it.
    dd.SampleDesc.Count = 0; dd.SampleDesc.Quality = 0; dd.Layout = 0; dd.Flags = 0;
    // Same rule as the source above, and for the same reason: the descriptor
    // comes from the creation-time map, never from GetDesc. A destination the
    // map does not hold refuses the dispatch rather than guessing a format.
    if (!gfx_resdesc_find(d->dst[0], &dd)) {
        wp_logf("%sREFUSED dispatch - the DESTINATION resource's descriptor is not "
                "in the creation-time map, and this path no longer calls "
                "ID3D12Resource::GetDesc to ask: that call transposed its two "
                "arguments and wrote a descriptor over the live resource (see the "
                "wave-35 entry). No UAV was created.", WP_GFX_LOG_TAG);
        return WP_FALSE;
    }


    struct D3D12_UAV_DESC uav_desc;
    // FIXED 2026-10-02, same shape as the SRV table above and for the same
    // reason: this was hoisted to d->dst[0] and reused for every UAV slot. Lower
    // risk than the SRV case - both UAVs are RWTexture2D<float4> and a caller
    // would normally create them alike - but it was the same assumption, and
    // fixing only the SRV side would have left it in place. The loop below now
    // takes `dres` per slot, describes it from its own pre-zeroed descriptor,
    // and re-runs gfx_uav_dim there, so Format is set per slot and deliberately
    // NOT assigned here.

    uav_desc.ShaderRegister = 0;
    uav_desc.RegisterSpace = 0;
    uav_desc.RegisterIndexToAllocate = 0xFFFFFFFFu;   // append/consumed slots off
    uav_desc._pad0 = 0;
    uav_desc.CounterOffset = 0;
    uav_desc.BorderColor[0] = 0.0f; uav_desc.BorderColor[1] = 0.0f;
    uav_desc.BorderColor[2] = 0.0f; uav_desc.BorderColor[3] = 0.0f;
    uav_desc.StructureByteStride = 0;
    uav_desc.CounterCounterOffset = 0;
    if (!gfx_uav_dim(dd.Dimension, &uav_desc.ViewDimension)) {
        wp_logf("%sREFUSED dispatch - dimension %u has no UAV view.", WP_GFX_LOG_TAG,
                dd.Dimension);
        return WP_FALSE;
    }
    for (u32 i = 0; i < WP_GFX_UAV_COUNT; ++i) {
        // PER-SLOT, same as the SRV table above and for the same reason.
        void* dres = (i < d->dst_count) ? d->dst[i] : d->dst[0];
        // PER-SLOT and from the map, for the same two reasons as above: each UAV
        // needs its OWN format, and the map is where that format comes from
        // without a foreign call. Pre-zeroed so a resource the map does not hold
        // reads back as zeros rather than as stack - and gfx_uav_dim below
        // refuses a zero dimension, so a miss is a refusal and not a wrong view.
        struct D3D12_RESOURCE_DESC drd;
        drd.Dimension = 0; drd._pad0 = 0; drd.Alignment = 0; drd.Width = 0;
        drd.Height = 0; drd.DepthOrArraySize = 0; drd.MipLevels = 0; drd.Format = 0;
        drd.SampleDesc.Count = 0; drd.SampleDesc.Quality = 0; drd.Layout = 0; drd.Flags = 0;
        (void)gfx_resdesc_find(dres, &drd);
        uav_desc.Format = drd.Format;
        if (!gfx_uav_dim(drd.Dimension, &uav_desc.ViewDimension)) {
            wp_logf("%sREFUSED dispatch - UAV slot %u has dimension %u, which has "
                    "no UAV view. Nothing was recorded.", WP_GFX_LOG_TAG, i,
                    (u32)drd.Dimension);
            return WP_FALSE;
        }
        struct D3D12_CPU_DESCRIPTOR_HANDLE at = uav_cpu;
        at.ptr += (usize)i * (usize)g_rt.uav_stride;
        mk_uav(dev, dres, WP_NULL, &uav_desc, at);
        // No else branch, for the same reason as the SRV table: `dres` above
        // already resolves to d->dst[0] for the unused slots, so they take the
        // same per-slot path and get slot 0's own format and view dimension.

    }

    // TWO defects were here, and both are the same shape as the one that
    // crashed the game. First, the argument list: this passed the upload
    // RESOURCE, sizeof(WpGfxParams) and a slot index where the SDK's
    // CreateConstantBufferView (d3d12.h:9054) takes a
    // D3D12_CONSTANT_BUFFER_VIEW_DESC and a destination handle and nothing
    // else, so the driver built a view describing nothing and was handed the
    // number 256 as a descriptor handle.
    //
    // Second, and found only because the first was being fixed: the whole
    // block sat INSIDE the UAV loop above, so this ran once per UAV slot and
    // rewrote the same descriptor handle WP_GFX_UAV_COUNT times. It belongs
    // after the loop's closing brace, which is where it is now.
    //
    // BufferLocation is the MAPPED pointer, not the resource: for a buffer in an
    // UPLOAD heap the GPU address IS the mapped CPU address, and that is the
    // documented idiom rather than a GetGPUVirtualAddress round trip.
    struct D3D12_CPU_DESCRIPTOR_HANDLE cbv_cpu = srv_cpu;
    cbv_cpu.ptr += (usize)WP_GFX_SRV_COUNT * (usize)g_rt.cbv_stride;
    struct D3D12_CONSTANT_BUFFER_VIEW_DESC cbv_desc;
    cbv_desc.BufferLocation = (u64)(usize)g_rt.upload_mapped;
    cbv_desc.SizeInBytes   = (u32)sizeof(struct WpGfxParams);
    cbv_desc._pad0         = 0u;
    mk_cbv(dev, &cbv_desc, cbv_cpu);

    void* heaps[2];
    heaps[0] = g_rt.heap_srv;
    heaps[1] = g_rt.heap_uav;
    set_heaps(cl, 2u, heaps);

    set_pso(cl, pso);
    set_rs(cl, g_rt.root_signature);
    set_tbl(cl, WP_GFX_ROOT_SRV_TABLE, &srv_gpu);
    set_tbl(cl, WP_GFX_ROOT_UAV_TABLE, &uav_gpu);

    // The CBV lives at index WP_GFX_SRV_COUNT in the SRV heap (written above by
    // mk_cbv), so its GPU address is the heap start plus that many strides -
    // strides the DRIVER reported, never a constant.
    struct D3D12_GPU_DESCRIPTOR_HANDLE cbv_gpu;
    cbv_gpu.ptr = srv_gpu.ptr + (u64)WP_GFX_SRV_COUNT * (u64)g_rt.srv_stride;
    set_cbv(cl, WP_GFX_ROOT_CBV, &cbv_gpu);

    dispatch_fn(cl, gx, gy, 1u);
    return WP_TRUE;
}

// ---------------------------------------------------------------------------
// SHUTDOWN-SIDE REPORTING.
//
// The census's counters are the second half of the deliverable, and they are
// printed from the plugin's shutdown path in src/main.cpp. NOT from
// wp_gfx_dispatch, which used to be claimed here and never called this: the
// dispatch path is unfired by design, so a reader who believed the old comment
// would conclude the totals had never been emitted at all. The
// 2026-10-01-w27-census-boot.log archive contains no `census:` line at all,
// which is the same fact observed from the other end.
// A summary line is not decoration: the 2026-09-12 network boot logged 18
// failures and 18 requests that could not be paired, because nothing joined
// them. Here the per-resource lines and the totals are produced by the same
// counters, so "18 resources logged" and "views_seen=412" are one reader's
// account of the same session rather than two unrelated ones.
// ---------------------------------------------------------------------------
void wp_gfx_census_dump(void) {
    // UNCONDITIONAL, AND FIRST, ON PURPOSE. Every other line this function can
    // print is inside an `if`, so a run that reached the end of a session
    // without the census being fed printed NOTHING AT ALL - and "nothing" is
    // indistinguishable from "the dump never ran". That is not hypothetical: on
    // 2026-10-01 this very summary is what caught the false zero described
    // below, and it could have been the run where it was missing instead. The
    // absence of this line is now a fact about the process: wp_gfx_census_dump
    // did not run.
    wp_logf("%scensus summary follows - this line is unconditional, so if it is "
            "absent then wp_gfx_census_dump never ran, which is a different fact "
            "from a quiet session.", WP_GFX_LOG_TAG);

    struct WpGfxCensusTotals t;
    wp_gfx_census_totals(&t);
    // The first field is a WORDING, not a number, and that is the whole point.
    //
    // 2026-10-05: the bind-time census is RESTORED (see gfx_patch_command_list and
    // the hook above it), so g_t_omset has a writer again and the SUSPENDED branch
    // below is no longer taken in a healthy boot. It is KEPT rather than deleted,
    // because it is still the honest wording for the case it names: a boot in which
    // the hook did not install, or installed and never fired. Deleting it would make
    // that boot print a bare 0, which reads as a measurement of a hook that ran and
    // saw nothing - the exact false reading this summary exists to prevent, and the
    // one the 2026-10-01 boot was misread through.
    //
    // The condition is the COUNTER, not a flag kept in step by hand. That is
    // deliberate: a hand-maintained flag is one more thing that can disagree with
    // the code, and the disagreement would be invisible in exactly the boot where it
    // matters. The hook increments this once per real bind, so the wording follows
    // the code by construction.
    char omset[160];
    if (t.omset_calls) {
        wp_format(omset, sizeof(omset),
                  "%u OMSetRenderTargets call(s) - bind-time census ACTIVE",
                  t.omset_calls);
    } else {
        wp_format(omset, sizeof(omset),
                  "OMSetRenderTargets=SUSPENDED (no bind was observed; see the "
                  "\"OMSetRenderTargets NOT hooked\" and \"bind-census REFUSED\" "
                  "lines)");
    }
    // Two DIFFERENT refusal counts, named apart, because they are different
    // events measured at different moments and conflating them produced a false
    // zero. `hook-guard refusal(s)` are slots refused while INSTALLING a hook -
    // that capability is missing for the whole session. `census-slot` refusals
    // are ID3D12Resource GetDesc slots refused while DESCRIBING a resource -
    // the hooks are live and working and one object could not be read through
    // them. The 2026-10-01 summary printed "0" for the second because only the
    // first counter existed, directly under 614,607 lines that each said the
    // guard had refused. Nothing may be described by a number nothing
    // incremented.
    u32 census_refusals =
        __atomic_load_n(&g_t_census_guard_fail, __ATOMIC_RELAXED);
    // WHICH PATH ANSWERED is now reported, because a boot that says only "614,607
    // resolved" cannot distinguish "the map worked" from "GetDesc worked", and those
    // demand opposite next steps: the first means the census is finished, the second
    // means the vtable refusal is still unexplained. Three disjoint counts, so the
    // split is arithmetic rather than an inference.
    u32 from_map = __atomic_load_n(&g_t_from_map, __ATOMIC_RELAXED);
    u32 from_getdesc = __atomic_load_n(&g_t_from_getdesc, __ATOMIC_RELAXED);
    wp_logf("%scensus: %s, %u view creation(s), "
            "%u resolved, %u unresolved, %u distinct resource(s) described, "
            "%u GetDesc failure(s) (%u of them census-slot refusals), "
            "%u hook-guard refusal(s), capped=%u",
            WP_GFX_LOG_TAG, omset, t.views_seen, t.resolved, t.unresolved,
            t.new_resources, t.desc_failures, census_refusals,
            t.guard_failures, t.capped);
    wp_logf("%scensus: descriptor source - %u answered from the creation-time map "
            "(no resource vtable is touched), %u answered by calling "
            // "%u map entr%s%u/%u%s" is FIVE specifiers after the tag - entry count, the
    // singular/plural word, the FILLED count, the CAP, and the cap-reached wording -
    // and the call passed only four arguments. The trailing %s therefore consumed a
    // varargs slot that was never filled and wp_vformat dereferenced whatever
    // register or stack slot happened to be there. That is STATUS_ACCESS_VIOLATION,
    // and it is why this process had died on every single build since the line was
    // written: the fault fires INSIDE the formatter, so the line never reached the
    // log at all and the summary simply ended one line early.
    //
    // It stayed invisible for two reasons worth naming. build.sh accounts on the log,
    // so a crash that truncated the log could not fail the build. And gate G6d, the
    // gate that reads this very summary, is registered ALLOWED TO MISMATCH, so even
    // a visibly shortened summary was not a failure.
    "ID3D12Resource::GetDesc, %u map entr%s%u/%u%s. "
            "THE GETDESC FIGURE IS STRUCTURALLY ZERO. Wave 35 removed that call: "
            "it transposed its two arguments, so the callee read a zeroed stack "
            "local as `this` and wrote 56 bytes over the live resource, vtable "
            "pointer included - which is what crashed the 2026-10-02 boot. A "
            "NON-ZERO value here therefore does not mean 'the guard let one "
            "through'; it means a foreign GetDesc call has been reintroduced and "
            "the resource it was called on may already be corrupted. Treat it as "
            "a fault, not as a measurement. Every resource the engine committed "
            "through the hooked CreateCommittedResource is still described, from "
            "the map above.",
            WP_GFX_LOG_TAG, from_map, from_getdesc,
            g_resdesc_n, (g_resdesc_n == 1u) ? "y, " : "ies, ",
            g_resdesc_n,
            (u32)WP_GFX_RESDESC_SLOTS,
            __atomic_load_n(&g_resdesc_full, __ATOMIC_RELAXED)
                ? " (CAP REACHED - later resources were NOT recorded)" : "");

    // THE BIND-TIME CENSUS, in its own line rather than folded into the totals above.
    //
    // It is separate because the numbers are about a DIFFERENT EVENT. Everything
    // above counts view CREATIONS; this counts BINDS, and a bind that resolved to a
    // resource already counted at creation adds a slot number to it without adding
    // a resource. Folding them together would produce two figures that cannot be
    // reconciled, which is the defect shape this whole summary was written against.
    //
    // The refusals are reported next to the successes deliberately. A reader who
    // sees "1,204 bindings resolved" and no refusal count cannot tell a renderer
    // that bound 1,204 targets from one that bound 40,000 and resolved 1,204 of
    // them - and those demand opposite next steps.
    {
        u32 setheaps = __atomic_load_n(&g_t_setheaps, __ATOMIC_RELAXED);
        u32 resolved = __atomic_load_n(&g_t_bind_resolved, __ATOMIC_RELAXED);
        u32 refused  = __atomic_load_n(&g_t_bind_refused, __ATOMIC_RELAXED);
        u32 nodesc   = __atomic_load_n(&g_t_heap_nodesc, __ATOMIC_RELAXED);
        u32 nobase   = __atomic_load_n(&g_t_heap_nobase, __ATOMIC_RELAXED);
        u32 hn       = __atomic_load_n(&g_heap_n, __ATOMIC_RELAXED);
        u32 hfull    = __atomic_load_n(&g_heap_full, __ATOMIC_RELAXED);
        u32 dmap     = __atomic_load_n(&g_descmap_n, __ATOMIC_RELAXED);
        u32 dfull    = __atomic_load_n(&g_descmap_full, __ATOMIC_RELAXED);
        if (setheaps || resolved || refused) {
            // Each figure is printed as it stands rather than derived from another.
            // A subtraction here would be a second account of the same session, and
            // the one thing this summary exists not to do is offer a reader two
            // accounts that cannot be reconciled - the defect the 2026-09-12
            // network boot had, where 18 requests and 18 failures could not be
            // paired because nothing joined them.
            wp_logf("%scensus: bind-time - %u SetDescriptorHeaps call(s), %u "
                    "descriptor heap(s) bound and recorded, %u of those had no known "
                    "NumDescriptors (%u bind(s) affected), %u had no recoverable CPU "
                    "base (%u bind(s) affected), %u descriptor association(s) "
                    "recorded, %u bind-time target(s) resolved to a real slot, %u "
                    "REFUSED. A refusal is never counted as a resolution and never "
                    "recorded as a target: read the \"bind-census REFUSED\" lines for "
                    "why. The usual causes are a descriptor written before this "
                    "module's view hooks installed, and a heap bound on a command list "
                    "this module never patched.",
                    WP_GFX_LOG_TAG, setheaps, hn, nodesc, nodesc, nobase, nobase,
                    dmap, resolved, refused);
            if (hfull) {
                wp_logf("%scensus: bind-time - the descriptor-heap table reached its "
                        "%u-entry cap, so heaps bound after that were NOT recorded and "
                        "every handle naming one is UNRESOLVED.",
                        WP_GFX_LOG_TAG, (u32)WP_GFX_HEAP_SLOTS);
            }
            // [LOG LINE PARTLY REWRITTEN 2026-10-05, guarded-substitution] An edit
            // meant for the engine-level capture summary above landed here on a
            // stale line anchor while another agent was rewriting this file. It
            // spliced a string fragment and an argument list into THIS statement
            // and removed the closing brace of `if (dfull)`. The tail below is the
            // original text and was not touched; the opening fragment is a
            // RECONSTRUCTION from that tail, so the wording is faithful but is not
            // the original sentence. Marked here rather than left looking chosen,
            // because a confident reconstruction nobody can check is worse than an
            // ugly one that admits itself. Same convention as the wp_dxbc_header
            // note above.
            if (dfull) {
                wp_logf("%scensus: bind-time - the descriptor association table "
                        "reached its %u-entry cap, so handles bound after that name "
                        "descriptors that are MISSING and every binding through one is "
                        "UNRESOLVED. This is a dropped record, not a resolution failure.",
                        WP_GFX_LOG_TAG, (u32)WP_GFX_DESCMAP_SLOTS);
            }
        } else {
            wp_logf("%scensus: bind-time - nothing observed. Either "
                    "OMSetRenderTargets was never hooked, or no command list was "
                    "ever seen. Every target line in this log therefore carries "
                    "slot=%u (WP_GFX_CENSUS_SLOT_NONE) and names no render-target "
                    "slot.",
                    WP_GFX_LOG_TAG, (u32)WP_GFX_CENSUS_SLOT_NONE);
        }
    }
    // THE AO PASS. Unconditional, for the same reason the first line of this
    // function is: "the census summary never mentioned the AO pass" cannot be told
    // apart from "the AO pass was never reached", and it IS reached now -
    // wp_gfx_ao_poll runs from the bind-time hook above, so a boot that resolved
    // nothing still has a verdict to report and this line reports it.
    //
    // ARMED WITH ZERO DISPATCHES IS A REAL STATE AND IS PRINTED AS ONE. That is
    // this tree's state today: the arm path is wired to production, the dispatch
    // call site has no anchor, and those two facts together are the honest state
    // of the feature. Printing them here is what stops the one-shot "AO pass ARMED"
    // line from reading as "the pass is live" - which, with a recorded count of
    // zero printed right beside it, is exactly the misreading this summary exists
    // to prevent.
    //
    // The verdict is looked up by name rather than printed as a number, for the
    // reason wp_gfx_ao_verdict_name exists: an index can be renumbered by an edit
    // and would then print something else while still looking like a verdict.
    {
        struct WpGfxAoDispatchTotals ad;
        wp_gfx_ao_dispatch_totals(&ad);
        wp_logf("%scensus: AO pass - %u resolve attempt(s), last verdict %s, latch "
                "%s. The arm path is polled from the bind-time hook above, so this "
                "module HAS an opinion about the AO inputs in every boot where that "
                "hook is live. DISPATCH: %u attempt(s), %u recorded, %u REFUSED. A "
                "recorded count of 0 with a non-zero attempt count means the call "
                "site was reached and declined; with an attempt count of 0 the pass "
                "is not armed, or has never been armed - different facts, and the "
                "attempt count is what tells them apart.",
                WP_GFX_LOG_TAG,
                __atomic_load_n(&g_ao_resolves, __ATOMIC_RELAXED),
                wp_gfx_ao_verdict_name(
                    __atomic_load_n(&g_ao_last_verdict, __ATOMIC_RELAXED)),
                wp_gfx_ao_armed() ? "SET" : "clear",
                ad.attempts, ad.dispatched, ad.refused);
    }
    // THE ENGINE-LEVEL CAPTURE. Unconditional, for the reason the first line of
    // this function is unconditional: "the summary never mentioned the capture
    // hooks" cannot be told apart from "the capture hooks never fired", and those
    // demand opposite next steps.
    {
        wp_logf("%scensus: engine-level capture - %u CreateRootSignature call(s) "
                "reached the hook, %u root signature(s) captured, %u record(s) held, "
                "%u dropped for want of table space. %u CreateComputePipelineState "
                "call(s) reached the hook, %u compute PSO(s) captured, %u record(s) "
                "held, %u dropped. SUBSTITUTION COUNT: %u, over %u pipeline(s) the "
                "substitution decision was asked about. A zero count with a non-zero "
                "attempt count means the decision ran and declined; with an attempt "
                "count of 0 the opt-in never armed it. Those are different facts and "
                "the attempt count is what tells them apart, so it is printed here "
                "rather than left to be inferred from a zero.",
                WP_GFX_LOG_TAG,
                wp_rootsig_seen(), wp_rootsig_captured(), wp_rootsig_count(),
                wp_rootsig_dropped(),
                wp_pso_seen(), wp_pso_compute_count(), wp_pso_count(),
                wp_pso_dropped(), wp_pso_substitute_count(),
                wp_pso_substitute_attempts());
        // THE JOIN. WHICH PIPELINE BOUND WHICH SIGNATURE, AND WHAT IS IT CALLED.
        //
        // Everything below this line prints root-signature LAYOUTS, and on its own
        // that is 128 anonymous blocks: a reader cannot tell which one belongs to
        // the AO pass, so the boot that produced them would answer none of the
        // questions it was launched to answer. The three fields are already in the
        // record - WpPsoInfo::root_signature is desc->pRootSignature verbatim,
        // entry_point is the substitution identity, and the rootsig block header
        // carries the same `rs` pointer - so the two lists MEET on a value this
        // module printed itself. No inference, no guessing which signature "looks
        // like" an AO one.
        //
        // EVERY HELD PSO, NOT THE COMPUTE ONES ALONE. The kind field is printed
        // rather than used as a filter, because a vertex or graphics pipeline that
        // binds the same root signature as the AO pass is evidence about that
        // signature's sharing, and a filtered list would have thrown it away.
        //
        // KIND 5 IS COMPUTE, and the entry point is the identity a substitution
        // must match for EXACT equality - which is why printing it beside the
        // signature is what makes authoring a replacement shader possible at all.
        {
            // entry_point is char[64] and goes to %s directly. wp_dxil_identify
            // writes it ONLY on a recovered pure C identifier, NUL-terminated, and
            // leaves have_entry FALSE otherwise - so the buffer is either a short
            // printable string or one this print never happens for (the kind and
            // part_count fields above say so). Nothing here walks it.
            u32 printed_pso = 0;
            for (u32 i = 0; i < (u32)WP_PSO_SLOTS; ++i) {
                struct WpPsoInfo p;
                if (wp_pso_at(i, &p) != WP_TRUE) continue;   // hole, not the end
                ++printed_pso;
                wp_logf("%scensus: pso record - slot %u, kind %u%s, entry point \"%s\", "
                        "root signature %p, bytecode %u bytes, node mask 0x%x, "
                        "cached blob %s (%u bytes). MATCH THIS `root signature` POINTER "
                        "against the `root signature` pointer in the header of a rootsig "
                        "layout block below: the "
                        "two meeting on one value is what names the AO pass's binding "
                        "contract. A compute entry point (kind 5) is the only kind a "
                        "replacement AO or SSS shader can be substituted for.",
                        WP_GFX_LOG_TAG, i, p.shader_kind,
                        p.shader_kind == 5u ? " (COMPUTE)" : "",
                        p.entry_point, p.root_signature, p.blob_size,
                        p.node_mask, p.have_cached_blob ? "yes" : "no",
                        p.cached_blob_size);
            }
            wp_logf("%scensus: pso records - %u printed. Zero with a non-zero capture "
                    "count above means the table filled and records were dropped, which "
                    "is a different fault from a walk that found nothing.",
                    WP_GFX_LOG_TAG, printed_pso);
        }

        // THE MEASURED LAYOUTS, ONE BLOCK PER CAPTURED ROOT SIGNATURE.
        //
        // Everything above this point reports COUNTS. Counts cannot author a
        // shader: the whole next step - compile a replacement AO pass against the
        // engine's ACTUAL root signature rather than an assumed t0/t1/u0/b0 - is
        // blocked until the per-parameter registers, spaces, counts and
        // visibilities are written down, and a count of 7 parameters says
        // nothing about any of them. So a boot that captured the signature
        // perfectly would have logged a census that looks complete and answers
        // none of the questions the capture exists to answer.
        //
        // EVERY RECORD, NOT A SAMPLE AND NOT THE FIRST ONE. The interesting
        // signature is whichever one the AO pass binds to, and nothing in this
        // module knows which that is until the pass is named - so a cap or a
        // first-N would systematically omit the one record the reader came for.
        // There are at most WP_ROOTSIG_SLOTS of them, the walk is bounded by
        // that constant, and each block is a handful of lines.
        //
        // THE `root signature` POINTER IS READ STRAIGHT OUT OF g_rootsigs[i],
        // NOT THROUGH wp_rootsig_at. WpRootSigInfo is the LAYOUT - parameters,
        // registers, flags - and carries no key, because a layout is not a
        // signature and a reader who could not tell them apart would be the
        // first to use one as the other. The `rs` field lives beside it in the
        // slot, and this loop already established that slot is occupied, so
        // the read is of a live slot in the same translation unit under the
        // same lock wp_rootsig_at just took and released.
        //
        // WITHOUT THIS POINTER THE JOIN IS NOT A JOIN. The PSO rows above print
        // each pipeline's pRootSignature; this header used to print only a slot
        // number, so the two lists shared no value and the reader was told to
        // match a pointer against a header that did not contain one. A join that
        // cannot be performed is worse than no join, because it costs the reader
        // the whole log.
        {
            u32 printed = 0;
            for (u32 i = 0; i < (u32)WP_ROOTSIG_SLOTS; ++i) {
                struct WpRootSigInfo info;
                if (wp_rootsig_at(i, &info) != WP_TRUE) continue;   // hole, not the end
                ++printed;
                wp_logf("%scensus: rootsig layout record - slot %u, root signature "
                        "%p, %u parameter(s), flags 0x%x%s%s. THIS IS THE MEASURED "
                        "BINDING CONTRACT for the "
                        "root signature the engine returned at this slot; a replacement "
                        "shader must declare exactly these registers and spaces, and "
                        "authoring one against an ASSUMED t0/t1/u0/b0 layout is how a "
                        "pass compiles and then reads the wrong resources.",
                        WP_GFX_LOG_TAG, i, g_rootsigs[i].rs, info.param_count,
                        info.layout_flags,
                        (info.layout_flags & (u32)WP_RSP_F_LAYOUT_UNAVAILABLE)
                            ? " LAYOUT_UNAVAILABLE" : "",
                        (info.layout_flags & (u32)WP_RSP_F_RANGES_SUMMARY)
                            ? " RANGES_SUMMARY" : "");
                if (info.layout_flags & (u32)WP_RSP_F_LAYOUT_UNAVAILABLE) continue;
                for (u32 p = 0; p < info.param_count; ++p) {
                    const struct WpRootSigParam* q = &info.params[p];
                    wp_logf("%s  rootsig slot %u param %u - type %u (%s), register %u, "
                            "space %u, count %u, visibility 0x%x, flags 0x%x%s.",
                            WP_GFX_LOG_TAG, i, p, q->type,
                            wp_rootparam_type_name(q->type),
                            q->base_register, q->register_space, q->count,
                            q->visibility, q->flags,
                            // A descriptor table's register above is its FIRST
                            // range only. Saying so on the line is the difference
                            // between a reader who knows the record is partial and
                            // one who compiles a shader against a truncated table.
                            q->range_count > 1u ? " (FIRST range; this table has more "
                                                 "than one, see wp_rootsig_layout_read)"
                                                 : "");
                }
            }
            wp_logf("%scensus: rootsig layout blocks - %u record(s) printed. A zero "
                    "here with a non-zero capture count above means every record was "
                    "captured but none could be walked; a non-zero count with zero "
                    "captures means the walk itself is unreachable. Different faults, "
                    "opposite fixes.", WP_GFX_LOG_TAG, printed);
        }

        // THE PER-TYPE STATUS ROWS. One row per refusal REASON, printed for every
        // reason whether it fired or not: a row that only appears when it fires
        // cannot answer "did the guard decline, or was the parser never reached",
        // and that is exactly the question a refusal count exists to answer. The
        // counts are per reason rather than aggregate because an aggregate of 3
        // cannot say which of them.
        for (u32 i = 1u; i < WP_ROOTSIG_REFUSE_COUNT; ++i) {
            wp_logf("%scensus: rootsig-capture refusal row: %s %u", WP_GFX_LOG_TAG,
                    wp_rootsig_refuse_name(i), wp_rootsig_refuse_count(i));
        }
        // THE LAYOUT PARSER'S OWN ROWS, and the reason they exist SEPARATELY from
        // the rows above rather than folded into them.
        //
        // WP_ROOTSIG_REFUSE_* is the CAPTURE's table: it says whether the engine's
        // blob was ever identified. It is deliberately silent about a blob that was
        // identified perfectly well and whose root-signature layout this module then
        // declined to read - which is a normal outcome, not a capture failure, and on
        // which the capture deliberately does NOT fail.
        //
        // So one table would print 0 for every row while records went out carrying
        // WP_RSP_F_LAYOUT_UNAVAILABLE, and a reader could not tell "no root
        // signature was ever captured" from "every root signature was captured and
        // none of them could be read" - which are opposite facts with opposite next
        // steps. These rows are what makes that distinguishable, and they are what
        // gfx_log_rootsig_layout_refuse's own sentence promises when it tells the
        // reader the total is in this summary.
        //
        // EVERY REASON AGAIN, fired or not, for the reason given above the
        // rootsig-capture loop: a row that only appears when it fires cannot answer
        // "was the parser never reached".
        for (u32 i = 1u; i < (u32)WP_RS_COUNT; ++i) {
            wp_logf("%scensus: rootsig-layout refusal row: %s %u", WP_GFX_LOG_TAG,
                    wp_rootsig_parse_refusal_name(i), wp_rootsig_parse_refusal_count(i));
        }
        for (u32 i = 1u; i < WP_PSO_REFUSE_COUNT; ++i) {
            wp_logf("%scensus: pso-capture refusal row: %s %u", WP_GFX_LOG_TAG,
                    wp_pso_refuse_name(i), wp_pso_refuse_count_at(i));
        }
        // THE SUBSTITUTION REFUSAL ROWS, printed for every reason whether it fired
        // or not, for the reason the two loops above give. This table is where a
        // reader learns WHICH thing is stopping the substitution: with the count
        // rows above and these reason rows, "armed but not substituting" resolves
        // to a named cause rather than to a shrug.
        for (u32 i = 1u; i < WP_SUB_REFUSE_COUNT; ++i) {
            wp_logf("%scensus: pso-substitute refusal row: %s %u", WP_GFX_LOG_TAG,
                    wp_pso_substitute_refuse_name(i),
                    wp_pso_substitute_refuse_count_at(i));
        }
        // THE LOG BUDGET, stated next to the counts it governs. The rows above are
        // the TRUE totals; the refusal detail LINES in the file are capped, so a
        // reader who counted them must be able to see that they counted fewer
        // events than actually happened. Printing only the rows would leave a
        // reader to conclude the engine refused three times when it refused three
        // thousand - which is the 2026-10-01 defect in its pure form.
        {
            u32 suppressed = wp_capture_refuse_suppressed();
            u32 inplace    = wp_pso_inplace_count();
            wp_logf("%scensus: engine-level capture - %u container(s) exceeded the "
                    "%u-byte scratch and were identified IN PLACE from the engine's "
                    "own bytes rather than from a copy. The parser is specified pure "
                    "and non-mutating, so the answer is the same; the copy exists so a "
                    "future parser cannot WRITE engine memory, and it is never a "
                    "truncation. %u refusal detail line(s) were SUPPRESSED after their "
                    "reason had been written %u times - the per-reason rows above are "
                    "the counts, not the line count.",
                    WP_GFX_LOG_TAG, inplace, (u32)WP_PSO_BLOB_SCRATCH, suppressed,
                    (u32)WP_GFX_CAPTURE_REFUSE_LOG_MAX);
        }
        if (__atomic_load_n(&g_rootsig_full, __ATOMIC_RELAXED)) {
            wp_logf("%scensus: engine-level capture - the root-signature table reached "
                    "its %u-entry cap, so root signatures captured after that are NOT "
                    "recorded and a pRootSignature naming one resolves to nothing. "
                    "That is a dropped record, not a resolution failure.",
                    WP_GFX_LOG_TAG, (u32)WP_ROOTSIG_SLOTS);
        }
        if (__atomic_load_n(&g_psos_full, __ATOMIC_RELAXED)) {
            wp_logf("%scensus: engine-level capture - the compute-PSO table reached its "
                    "%u-entry cap, so pipelines captured after that are NOT recorded. "
                    "That is a dropped record, not a resolution failure.",
                    WP_GFX_LOG_TAG, (u32)WP_PSO_SLOTS);
        }
    }

    // The invariant, asserted rather than assumed. Every view creation is counted
    // in views_seen exactly once and then takes exactly one of three outcomes, so
    // resolved+unresolved MUST equal views_seen, and from_map+from_getdesc MUST NOT
    // exceed it. The map branch once added a SECOND increment of `resolved`,
    // alongside the single one at the end of gfx_census_record_creation, which
    // broke the first identity in a way no compiler and no selftest here can see:
    // the tests exercise pure functions, and this counter is only ever written
    // inside the hook. So the arithmetic is checked at the one place both sides
    // are known.

    if (t.resolved + t.unresolved != t.views_seen ||
        from_map + from_getdesc > t.views_seen) {
        wp_logf("%scensus: INVARIANT VIOLATED - resolved(%u)+unresolved(%u) must "
                "equal views_seen(%u), and from_map(%u)+from_getdesc(%u) must not "
                "exceed it. At least one counter is not moving on the path it is "
                "meant to describe; treat every count in this summary as unproven.",
                WP_GFX_LOG_TAG, t.resolved, t.unresolved, t.views_seen, from_map,
                from_getdesc);
    } else {
        wp_logf("%scensus: invariant holds - all %u view creation(s) are accounted "
                "for, exactly once.", WP_GFX_LOG_TAG, t.views_seen);
    }
    if (t.unresolved) {
        // `unresolved` is not one thing and is not hedged as if it were. It is
        // the sum of exactly two disjoint causes, and both are now counted
        // separately, so the split is arithmetic rather than a guess: the guard
        // refusals are `census_refusals` and a cap drop is whatever
        // `unresolved` has left over. On 2026-10-01 capped=0 and
        // unresolved=614607=GetDesc failures, which identifies the guard as the
        // whole of it - the old "either the guard refused, or the cap" wording
        // obscured exactly that.
        u32 by_cap = t.unresolved - census_refusals;
        wp_logf("%scensus: %u view creation(s) did NOT resolve to a describable "
                "resource. %u of those were a guard refusal on the "
                "ID3D12Resource GetDesc slot; %u were dropped because the census "
                "table was already at its cap. Those resources are NOT "
                "described. Do not read the resource count as the number of "
                "targets the game has.",
                WP_GFX_LOG_TAG, t.unresolved, census_refusals, by_cap);
    }

    if (t.desc_failures) {
        // The refusal detail lines are capped at WP_GFX_REFUSE_LOG_MAX, so this
        // figure - not the number of "census REFUSED" lines above it - is the
        // count. Saying so is the point: a reader who counted lines would
        // otherwise conclude the guard refused 8 times when it refused 614,607.
        u32 logged = __atomic_load_n(&g_t_refuse_logged, __ATOMIC_RELAXED);
        wp_logf("%scensus: %u GetDesc-slot refusal(s). Only the first %u are "
                "written out with the exec-probe verdict and the VirtualQuery "
                "words; the rest are suppressed because a vtable is shared by "
                "every object of its class, so they would repeat verbatim. The "
                "%u above is the real total - read it, not the line count.",
                WP_GFX_LOG_TAG, t.desc_failures,
                logged < WP_GFX_REFUSE_LOG_MAX ? logged : WP_GFX_REFUSE_LOG_MAX,
                t.desc_failures);
    }
    if (t.guard_failures) {
        wp_logf("%scensus: %u slot(s) were refused by the guard. Every refusal "
                "names its slot and the pointer found there; read those lines "
                "first if the census looks incomplete.",
                WP_GFX_LOG_TAG, t.guard_failures);
    }
}
