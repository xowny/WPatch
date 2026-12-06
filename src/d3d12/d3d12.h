// WPatch - D3D12 interposition: device capture, render-target census, and the
// compute-dispatch path the GTAO and SSS passes bind against.
//
// WHY THIS FILE DECLARES ITS OWN D3D12 TYPES
// ===========================================
//
// The plugin is freestanding. build.sh links KERNEL32 and USER32 and nothing
// else, and it cannot include <d3d12.h> even if it wanted to: that header is C++
// with COM macros throughout and this image has no CRT for any of it. So the
// structures this module passes across the ABI boundary are declared here, at
// their SDK offsets, and EVERY offset and size is pinned by a compile-time
// assertion in d3d12.cpp (WP_GFX_ASSERT_SIZE / WP_GFX_ASSERT_OFFSET). That turns
// "I believe this struct is 48 bytes" into a build failure rather than a driver
// reading a field nobody verified.
//
// The vtable SLOT NUMBERS are a different matter and are deliberately absent
// here. They live in src/generated/w27_vtable_index.h, parsed from the SDK's own
// MIDL <Iface>Vtbl structs by tools/w27_vtable_index.py and checked against the
// COMPILER by tools/w27_vtbl_oracle.py (gate G30), which includes the real SDK
// headers and reads back what the compiler laid out -
// sizeof(Vtbl)/sizeof(void*) for each WP_VT_*_TOTAL and
// offsetof(Vtbl, Method)/sizeof(void*) for each WP_IDX_*.
//
// The compiler is the pin, NOT the generator's own controls. G30 exists because
// on 2026-10-01 eight structural controls all re-ran the same parser that
// produced the wrong indices, so they agreed with it and read as coverage the
// suite did not have. src/d3d12/ contains no hand-typed slot index: every
// subscript is a WP_IDX_* macro - that hand-typing check is still gate G2
// (tools/w27_check_generated.py), a real gate, just not what pins the NUMBERS.
//
// WHAT THE CENSUS IS FOR
// ======================
//
// The DXGI formats of this game's G-buffer targets are not statically
// recoverable. The name pools in WWE2K23_x64.exe are flat NUL-separated char
// arrays - measured 613 printable / 219 NUL / 0 other bytes - and a DXGI_FORMAT
// is an integer that would have landed in that zero bucket. Nothing offline can
// answer it. One live boot can: this module watches what the engine actually
// binds. Until it has, no shader may be dispatched at a guessed format, which is
// why wp_gfx_dispatch below is complete, guarded, and not fired.
#ifndef WPATCH_D3D12_H
#define WPATCH_D3D12_H

#include "../wpatch.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef float f32;

// ---- GUID -------------------------------------------------------------------
// A GUID is four u32-equivalent words on the wire: Data1, Data2, Data3 are
// scalars, Data4 is eight bytes. The scalars are declared u32 so the struct is
// exactly the SDK's 16 bytes regardless of this build's integer widths; the
// host compiler would lay a `u32 Data1` and a `u16 Data1` out identically here,
// and asserting sizeof catches the case where it would not.
typedef struct WpGuid {
    u32 Data1;
    u16 Data2;
    u16 Data3;
    u8  Data4[8];
} WpGuid;

// ---------------------------------------------------------------------------
// The SDK-derived PODs, at their SDK offsets.
// Values read from Include/10.0.26100.0/{um/d3d12.h,um/d3dcommon.h}.
// ---------------------------------------------------------------------------

typedef i32 HRESULT;
typedef u32 DXGI_FORMAT;

#define WP_D3D12_S_OK   ((HRESULT)0)
#define WP_D3D12_E_FAIL ((HRESULT)0x80004005u)

// The IIDs this module passes out. From DEFINE_GUID in um/d3d12.h and
// um/d3dcommon.h. IID_ID3D10Blob is what ID3DBlob is - d3dcommon.h says
// `typedef ID3D10Blob ID3DBlob` - and D3D12SerializeRootSignature hands one back,
// so its two accessors are reached through ID3D10Blob's vtable.
//
// The device IID is corroborated by something outside this repo's own tables: it
// is the riid in the game's own ReShade log on every D3D12CreateDevice call
// (189819F1-1DB6-4B57-BE54-1821339B85F7, analysis/boots/2026-09-12-0750-
// reshade.log). That is why the CreateDevice hook can CHECK the riid it was
// handed rather than trusting that it was called for the reason we wanted.
extern const WpGuid WP_IID_ID3D12Device;
extern const WpGuid WP_IID_ID3D12RootSignature;
extern const WpGuid WP_IID_ID3D12PipelineState;
extern const WpGuid WP_IID_ID3D10Blob;

// D3D12_RESOURCE_DIMENSION
enum {
    WP_D3D12_RESOURCE_DIMENSION_UNKNOWN   = 0,
    WP_D3D12_RESOURCE_DIMENSION_BUFFER    = 1,
    WP_D3D12_RESOURCE_DIMENSION_TEXTURE1D = 2,
    WP_D3D12_RESOURCE_DIMENSION_TEXTURE2D = 3,
    WP_D3D12_RESOURCE_DIMENSION_TEXTURE3D = 4
};

// D3D12_RESOURCE_FLAGS. Only the values the census reasons about are named; the
// raw word is logged regardless, so a flag this table has never heard of is
// still visible in the log rather than lost.
enum {
    WP_D3D12_RESOURCE_FLAG_NONE                      = 0x0,
    WP_D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET       = 0x1,
    WP_D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL       = 0x2,
    WP_D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS    = 0x4,
    WP_D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE      = 0x8,
    WP_D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER       = 0x10,
    WP_D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS = 0x20,
    WP_D3D12_RESOURCE_FLAG_RAYTRACING_ACCELERATION_STRUCT = 0x100
};

// D3D12_FORMAT_SUPPORT1 bits the census asks about; D3D12_FEATURE.
#define WP_D3D12_FORMAT_SUPPORT1_SHADER_LOAD   0x100u
#define WP_D3D12_FORMAT_SUPPORT1_RENDER_TARGET 0x4000u
#define WP_D3D12_FEATURE_FORMAT_SUPPORT         3

// D3D12_DESCRIPTOR_HEAP_*, D3D12_HEAP_TYPE, D3D12_CPU_PAGE_PROPERTY,
// D3D12_MEMORY_POOL.
enum {
    WP_D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV    = 0,
    WP_D3D12_DESCRIPTOR_HEAP_FLAG_NONE           = 0x0,
    WP_D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE = 0x1,
    WP_D3D12_HEAP_TYPE_DEFAULT = 1,
    WP_D3D12_HEAP_TYPE_UPLOAD  = 2,
    WP_D3D12_CPU_PAGE_PROPERTY_UNKNOWN       = 0,
    WP_D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE = 2,
    WP_D3D12_MEMORY_POOL_UNKNOWN = 0,
    WP_D3D12_MEMORY_POOL_L0      = 1
};

// D3D12_ROOT_*, D3D12_DESCRIPTOR_RANGE_TYPE, D3D12_SRV/UAV_DIMENSION,
// D3D_ROOT_SIGNATURE_VERSION, D3D12_ROOT_SIGNATURE_FLAGS.
//
// NOTE ON VISIBILITY, and it is a real trap: D3D12_SHADER_VISIBILITY_COMPUTE
// DOES NOT EXIST. The enum's members are ALL, VERTEX, HULL, DOMAIN, GEOMETRY,
// PIXEL, AMPLIFICATION, MESH - measured, 0 occurrences of
// "SHADER_VISIBILITY_COMPUTE" in d3d12.h. A compute shader is always visible to
// a root signature; compute-ONLY is expressed with the DENY_*_ROOT_ACCESS flags
// below instead. Those carry the _ROOT_ACCESS suffix; the short names do not
// exist either.
enum {
    WP_D3D12_SHADER_VISIBILITY_ALL = 0,
    WP_D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE = 0,
    WP_D3D12_ROOT_PARAMETER_TYPE_CBV              = 2,
    WP_D3D12_DESCRIPTOR_RANGE_TYPE_SRV = 0,
    WP_D3D12_DESCRIPTOR_RANGE_TYPE_UAV = 1,
    WP_D3D12_ROOT_SIGNATURE_FLAG_NONE                            = 0x0,
    WP_D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS   = 0x2,
    WP_D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS     = 0x4,
    WP_D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS   = 0x8,
    WP_D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS = 0x10,
    WP_D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS    = 0x20,
    WP_D3D12_SRV_DIMENSION_UNKNOWN          = 0,
    WP_D3D12_SRV_DIMENSION_BUFFER           = 1,
    WP_D3D12_SRV_DIMENSION_TEXTURE1D        = 2,
    WP_D3D12_SRV_DIMENSION_TEXTURE1DARRAY   = 3,
    WP_D3D12_SRV_DIMENSION_TEXTURE2D        = 4,
    WP_D3D12_SRV_DIMENSION_TEXTURE2DARRAY   = 5,
    WP_D3D12_SRV_DIMENSION_TEXTURE2DMS      = 6,
    WP_D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY = 7,
    WP_D3D12_SRV_DIMENSION_TEXTURE3D        = 8,
    WP_D3D12_UAV_DIMENSION_BUFFER          = 1,
    WP_D3D12_UAV_DIMENSION_UNKNOWN         = 0,
    WP_D3D12_UAV_DIMENSION_TEXTURE1D       = 2,
    WP_D3D12_UAV_DIMENSION_TEXTURE1DARRAY  = 3,
    WP_D3D12_UAV_DIMENSION_TEXTURE2D       = 4,
    WP_D3D12_UAV_DIMENSION_TEXTURE2DARRAY  = 5,
    WP_D3D12_UAV_DIMENSION_TEXTURE3D       = 8,
    WP_D3D12_ROOT_SIGNATURE_VERSION_1_0 = 0x1,
    WP_D3D12_ROOT_SIGNATURE_VERSION_1_1 = 0x2
};

struct D3D12_SAMPLE_DESC { u32 Count; u32 Quality; };

struct D3D12_RESOURCE_DESC {
    u32 Dimension;          // D3D12_RESOURCE_DIMENSION
    u32 _pad0;              // UINT64 Alignment forces 8-byte alignment
    u64 Alignment;
    u64 Width;
    u32 Height;
    u16 DepthOrArraySize;
    u16 MipLevels;
    u32 Format;            // DXGI_FORMAT
    struct D3D12_SAMPLE_DESC SampleDesc;
    u32 Layout;             // D3D12_TEXTURE_LAYOUT
    u32 Flags;              // D3D12_RESOURCE_FLAGS
};

struct D3D12_RESOURCE_ALLOCATION_INFO { u64 SizeInBytes; u64 Alignment; };

struct D3D12_HEAP_PROPERTIES {
    u32 Type;                 // D3D12_HEAP_TYPE
    u32 CPUPageProperty;
    u32 MemoryPoolPreference;
    u32 CreationNodeMask;
    u32 VisibleNodeMask;
};

struct D3D12_DESCRIPTOR_HEAP_DESC {
    u32 Type;                 // D3D12_DESCRIPTOR_HEAP_TYPE
    u32 NumDescriptors;
    u32 Flags;                // D3D12_DESCRIPTOR_HEAP_FLAGS
    u32 NodeMask;
};

struct D3D12_CPU_DESCRIPTOR_HANDLE { usize ptr; };
struct D3D12_GPU_DESCRIPTOR_HANDLE { u64  ptr; };

struct D3D12_RANGE { usize Begin; usize End; };

struct D3D12_SHADER_BYTECODE { const void* pShaderBytecode; usize BytecodeLength; };

struct D3D12_CACHED_PIPELINE_STATE { const void* pCachedBlob; usize CachedBlobSizeInBytes; };

struct D3D12_COMPUTE_PIPELINE_STATE_DESC {
    void*   pRootSignature;
    struct D3D12_SHADER_BYTECODE CS;
    u32     NodeMask;
    u32     _pad0;
    struct D3D12_CACHED_PIPELINE_STATE CachedPSO;
    u32     Flags;
};

// The root-signature description, at version 1.0.
//
// WHY 1.0 SHAPES AND NOT 1.1: the module serializes with
// D3D12SerializeRootSignature, which takes a D3D12_ROOT_SIGNATURE_DESC and the
// version as two separate arguments, so the 1.1 we want is visible in the call
// rather than buried in a desc field. The sibling export,
// D3D12SerializeVersionedRootSignature, takes a
// D3D12_VERSIONED_ROOT_SIGNATURE_DESC with the version inside it; both are
// exported by d3d12.dll and either produces the same blob. This one was chosen
// for the smaller ABI surface.
//
// There is deliberately NO SAMPLER range anywhere in this file. Both shaders
// fetch with Load(), which takes no sampler, and a filtered depth comparison
// compares against something that is not a surface. A sampler range here would
// be a fourth root parameter the shaders do not declare.
struct D3D12_DESCRIPTOR_RANGE {
    u32 RangeType;                       // D3D12_DESCRIPTOR_RANGE_TYPE
    u32 NumDescriptors;
    u32 BaseShaderRegister;
    u32 RegisterSpace;
    u32 OffsetInDescriptorsFromTableStart;
};

struct D3D12_ROOT_DESCRIPTOR_TABLE {
    u32 NumDescriptorRanges;
    u32 _pad0;
    const struct D3D12_DESCRIPTOR_RANGE* pDescriptorRanges;
};

struct D3D12_ROOT_CONSTANTS  { u32 ShaderRegister; u32 RegisterSpace; u32 Num32BitValues; };
struct D3D12_ROOT_DESCRIPTOR { u32 ShaderRegister; u32 RegisterSpace; };

struct D3D12_ROOT_PARAMETER {
    u32 ParameterType;                   // D3D12_ROOT_PARAMETER_TYPE
    u32 _pad0;
    union {
        struct D3D12_ROOT_DESCRIPTOR_TABLE DescriptorTable;
        struct D3D12_ROOT_CONSTANTS  Constants;
        struct D3D12_ROOT_DESCRIPTOR Descriptor;
    };
    u32 ShaderVisibility;                // D3D12_SHADER_VISIBILITY
};

struct D3D12_ROOT_SIGNATURE_DESC {
    u32 NumParameters;
    u32 _pad0;
    const struct D3D12_ROOT_PARAMETER* pParameters;
    u32 NumStaticSamplers;
    u32 _pad1;
    const void* pStaticSamplers;         // D3D12_STATIC_SAMPLER_DESC*
    u32 Flags;                           // D3D12_ROOT_SIGNATURE_FLAGS
};

// The two view descriptors, read at CreateRenderTargetView /
// CreateDepthStencilView to learn which resource a view names. Their Format is
// the VIEW's format and can differ from the resource's, so the census logs both
// rather than assuming one from the other.
struct D3D12_TEX1D_ARRAY_RTV { u32 MipSlice; u32 ArraySize; };
struct D3D12_TEX2D_RTV        { u32 MipSlice; u32 PlaneSlice; };
struct D3D12_TEX2D_ARRAY_RTV  { u32 MipSlice; u32 PlaneSlice; u32 ArraySize; };
struct D3D12_TEX2DMS_RTV      { u32 MipSlice; u32 PlaneSlice; };
struct D3D12_TEX2D_DSV        { u32 MipSlice; };
struct D3D12_TEX2D_ARRAY_DSV  { u32 MipSlice; u32 PlaneSlice; u32 ArraySize; };
struct D3D12_TEX2DMS_DSV      { u32 MipSlice; u32 PlaneSlice; };

struct D3D12_RENDER_TARGET_VIEW_DESC {
    u32 Format;                          // DXGI_FORMAT
    u32 ViewDimension;                   // D3D12_RTV_DIMENSION
    union {
        u32 _pad[3];
        struct D3D12_TEX1D_ARRAY_RTV Texture1DArray;
        struct D3D12_TEX2D_RTV        Texture2D;
        struct D3D12_TEX2D_ARRAY_RTV  Texture2DArray;
        struct D3D12_TEX2DMS_RTV      Texture2DMS;
    };
};

struct D3D12_DEPTH_STENCIL_VIEW_DESC {
    u32 Format;                          // DXGI_FORMAT
    u32 ViewDimension;                   // D3D12_DSV_DIMENSION
    u32 Flags;                           // D3D12_DSV_FLAGS
    union {
        u32 _pad[3];
        struct D3D12_TEX2D_DSV       Texture2D;
        struct D3D12_TEX2D_ARRAY_DSV Texture2DArray;
        struct D3D12_TEX2DMS_DSV     Texture2DMS;
    };
};

// D3D12_COMMAND_QUEUE_DESC. Four UINTs, 16 bytes on x64. It appears here only so
// the CreateCommandQueue hook's signature can name it; not one field is read,
// which is the honest description of this module's relationship to the queue.
// Passed through untouched.
struct D3D12_COMMAND_QUEUE_DESC {
    u32 Type;                 // D3D12_COMMAND_QUEUE_TYPE
    u32 Flags;                // D3D12_COMMAND_QUEUE_FLAGS
    u32 Priority;
    u32 NodeMask;
};

struct D3D12_FEATURE_DATA_FORMAT_SUPPORT {
    u32 Format;                          // DXGI_FORMAT
    u32 Support1;                        // D3D12_FORMAT_SUPPORT1
    u32 Support2;                        // D3D12_FORMAT_SUPPORT2
};

// SRV/UAV view descriptors for the dispatch path. Both are created from a
// resource whose format is already known - the census log is where that comes
// from - so the view dimension is chosen from the resource's own Dimension
// rather than guessed.
// D3D12_CONSTANT_BUFFER_VIEW_DESC, from d3d12.h:3532. Present because the
// dispatch path creates a CBV over its own upload buffer and the struct was
// never declared here - which is how the CBV call came to pass a RESOURCE
// pointer where this belongs. See the note at the call site.
struct D3D12_CONSTANT_BUFFER_VIEW_DESC {
    u64 BufferLocation;                  // D3D12_GPU_VIRTUAL_ADDRESS
    u32 SizeInBytes;
    u32 _pad0;                           // 12 bytes of members, 16 with padding
};
struct D3D12_SRV_DESC {
    u32 Format;
    u32 ViewDimension;                   // D3D12_SRV_DIMENSION
    u32 ShaderRegister;
    u32 RegisterSpace;
    u32 ViewMask;                        // D3D12_SHADER_REMAINDER
    f32 BorderColor[4];
};

struct D3D12_UAV_DESC {
    u32 Format;
    u32 ViewDimension;                   // D3D12_UAV_DIMENSION
    u32 ShaderRegister;
    u32 RegisterSpace;
    u32 RegisterIndexToAllocate;
    u32 _pad0;
    u64 CounterOffset;
    f32 BorderColor[4];
    u64 StructureByteStride;
    u64 CounterCounterOffset;
};

// The shared constant buffer. 256 bytes.
//
// WHY 256 AND NOT 68: the members below total 68 bytes. DXC lays constant
// buffer arrays out so no element straddles a 16-byte boundary, so the trailing
// float[5] occupies 48/64/80/96/112 and the shader-side cbuffer is 116 bytes -
// confirmed by dxc -Fre on both compiled blobs, not by reading the HLSL. 256
// covers that with room to spare and D3D12 rounds the binding up to a 16-byte
// multiple anyway. Any comment calling this buffer "68 bytes" is wrong: 68 is
// the member size, 116 is the shader's view, 256 is the allocation.
//
// LAYOUT IS FROZEN. shaders/gtao/gtao_cs.hlsl and shaders/sss/sss_cs.hlsl
// declare this struct field-for-field and read it by offset. A mismatch here is
// silent corruption, not a compile error, so it must not be reordered, padded,
// renamed or extended on one side only. Every offset is pinned by
// WP_GFX_ASSERT_OFFSET in d3d12.cpp.
struct WpGfxParams {
    u32 frameIndex;
    u32 width;
    u32 height;
    u32 flags;           // bit0 pass enabled, bit1 debug dump, bit2 inputs
                         // verified, bits 3-4 the SSS half-pass phase
    f32 aoRadius;
    f32 aoIntensity;
    f32 aoFalloff;
    f32 aoThickness;
    f32 sssStrength;
    f32 sssRadiusScale;
    f32 sssProfile;
    f32 exposure;
    f32 unused[5];       // must be left zero by the C++ side
    u8  reserved[188];   // 68 bytes of members + 188 = 256
};

// The shared flag word. Mirrors the #defines in both .hlsl files; the shader
// side is the authority and this is the runtime's copy of the same numbers.
#define WP_GFX_FLAG_PASS_ENABLED     0x1u
#define WP_GFX_FLAG_DEBUG_DUMP       0x2u
#define WP_GFX_FLAG_INPUTS_VERIFIED  0x4u
#define WP_GFX_SSS_PHASE_MASK        0x18u
#define WP_GFX_SSS_PHASE_SHIFT       3u
#define WP_GFX_SSS_PHASE_HORIZONTAL  0u
#define WP_GFX_SSS_PHASE_VERTICAL    1u

// ---- the census's own vocabulary -------------------------------------------
// The log prefix. Every line this module writes starts with exactly this, so a
// boot log's census can be picked out without knowing anything else about the
// module - which is what gate G6a's literal "gfx:" grep does.
#define WP_GFX_LOG_TAG "gfx: "

// Distinct resources the census will describe. Bounded because the table is BSS
// and because a reader needs the total to be knowable: past this the census SAYS
// SO in the log rather than truncating silently. A writer that quietly logs
// fewer events than it observed is the failure class this project has paid for
// repeatedly. 256 sits well above a plausible G-buffer + post chain at one
// resolution; a boot that reaches it is a boot whose log says so.
#define WP_GFX_CENSUS_MAX 256u

// THERE IS NO WP_GFX_VIEW_MAP HERE ANY MORE, and nothing should reintroduce
// one. There was a 2048-entry view -> resource table, written at every view
// creation and read only by the bind-time census inside the OMSetRenderTargets
// hook. That hook was suspended on 2026-10-01 - binding the 4-argument
// OMSetRenderTargets pointer overload to slot 46, which is the 5-argument
// descriptor-handle overload, forwarded a stack-garbage depth descriptor and
// removed the user's device. The census runs at view-CREATION time, where the
// engine hands over the ID3D12Resource as an argument, so there is no reverse
// lookup left to serve. The bind-time census is back as of 2026-10-05 and it
// resolves DESCRIPTOR HANDLES, not view pointers - see the note on
// WP_GFX_CENSUS_SLOT_NONE below for why those are different tables. The
// reasoning is in full in d3d12.cpp, at the NO VIEW MAP comment.

// Threading, stated per structure because it is not uniform.
//   * The handle -> resource association table is written ONLY from the view-creation
//     hooks and read only from the bind-time hook, both under g_census_lock. The
//     bind hook runs on whatever thread submitted the pass, which is NOT guaranteed
//     to be the one that created the view, so the lock is what makes the pair safe
//     rather than a stated ordering that happens to hold today.
//   * The census table is written from inside the view-creation hooks and from
//     inside the bind-time hook, and read by nothing except the summary.
//   * Every counter is atomic regardless, because the summary can be printed
//     from the install thread while the render thread is still recording.
enum {
    WP_GFX_VIEW_RTV = 0,
    WP_GFX_VIEW_DSV = 1
};

// The `slot` value a census line carries when the target was observed at VIEW
// CREATION rather than at a bind. There is no pass at creation, so there is no
// render-target slot, and the honest encoding is a sentinel rather than a 0 that
// would read as "bound to the first target". 255 is safe because D3D12 permits
// at most 8 simultaneous render targets (D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT),
// so a real bound slot is always 0..7. The selftest asserts that invariant, so
// widening it here fails loudly instead of silently colliding.
//
// 2026-10-05: THE BIND-TIME CENSUS IS BACK, and it needs a lookup this module did
// not have while the hook was suspended. It is NOT the view map, and the
// distinction is the whole point:
//
//   the deleted view map    keyed on the ID3D12RenderTargetView POINTER
//   what the bind path has  keyed on the CPU DESCRIPTOR HANDLE, which is what
//                           OMSetRenderTargets actually receives
//
// WHY A DESCRIPTOR HANDLE CANNOT SIMPLY BE READ. A D3D12_CPU_DESCRIPTOR_HANDLE
// carries no resource pointer. The CPU side of a render-target descriptor is
// D3D12_RENDER_TARGET_VIEW_DESC - format, view dimension, mip, plane, array - and
// the resource association lives inside the driver. So no amount of reading the
// descriptor recovers which resource it names. The ONE place user mode is told
// is CreateRenderTargetView / CreateDepthStencilView, which receive the resource
// AND the destination handle together as arguments. That pairing is what the
// table in d3d12.cpp records, and it is the whole reason a bind-time hook can
// resolve a handle at all.
//
// WHY IT IS NOT A RING BUFFER, which the deleted map was. A ring turns "we
// missed the creation" into "we resolved it to whichever view last took this
// slot" - a plausible wrong answer, later attributed to a shader. Here a miss is
// a miss: the handle is absent, the census records nothing, and the refusal is
// logged.
//
// WHY THE VIEW-POINTER MAP STAYS GONE even now that a reader exists. Nothing
// reads a view POINTER any more: the bind hook receives a handle, the dispatch
// path receives resources. Re-adding it would be a table written 614,607 times a
// session for zero readers - the exact cost the deletion removed.
#define WP_GFX_CENSUS_SLOT_NONE 255u

// The `slot` value a bind-time census line carries when the target was the
// DEPTH-STENCIL attachment of that call rather than a colour target.
//
// WHY 254 AND NOT "8". D3D12 has exactly one depth-stencil attachment per pass,
// and it is not in the render-target slot space at all, so any value in 0..7
// would be a false statement about which colour slot it is. 8 is out of range
// but reads as "a ninth render target", which is also false. 254 sits beside the
// 255 creation sentinel - both mean "this line names no colour slot" - while
// staying distinct from it, so a reader can still tell a bind-time depth line
// from a creation-time line.
//
// The selftest asserts 254 > 7 and 254 != WP_GFX_CENSUS_SLOT_NONE, so widening
// the sentinel range fails loudly instead of colliding with a real slot.
#define WP_GFX_CENSUS_SLOT_DEPTH 254u

// D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT. Named because it is what makes every
// "a real bound slot is 0..7" claim in this file true, and because the bind hook
// clamps the engine's count to it rather than trusting it. An unbounded walk
// over a count the engine supplies, inside a hook, on the render thread, is this
// module's most dangerous line; the clamp is what makes it safe.
#define WP_GFX_MAX_RT_SLOTS 8u

// D3D12_CLEAR_VALUE is DECLARED BUT NEVER READ here, and that is the whole reason
// this is an incomplete type rather than a struct definition. It is the 4th
// parameter of ID3D12Device::CreateCommittedResource, which this module passes
// straight through from the engine's call to the real method; not one field of it
// is inspected. Declaring it opaque keeps the parameter's position in the signature
// honest - which is the only thing about it that has to be right - without
// claiming a layout nothing here verifies.
struct D3D12_CLEAR_VALUE;

// ---- the creation-time descriptor map ----------------------------------------
// WHY THIS EXISTS, in one sentence: the census used to ask every resource to
// describe itself through ID3D12Resource::GetDesc, and the 2026-10-01 boot found
// that vtable slot refused 614,607 times, so the map takes the descriptor from the
// engine's OWN CreateCommittedResource call instead and no resource vtable is read
// at all on the common path.
//
// These are visible to the selftest rather than file-static because that test runs
// in-process at init (src/selftest.cpp) and must be able to restore what it wrote -
// a test that leaves entries behind biases the very boot it is meant to measure.
// WHY AN OPEN-ADDRESSED TABLE AND NOT AN ARRAY WITH A LINEAR SCAN.
//
// The obvious shape - an array plus a dedup loop - is a trap at this scale. The
// 2026-10-01 boot recorded 614,607 view creations. A linear scan over even a few
// thousand entries is billions of comparisons spread across a session, ON THE
// RENDER THREAD, inside a hook that runs per frame. The first version of this map
// was 512 entries with a linear scan, which is cheap; raising the cap to a number
// a real renderer could actually reach made that untenable, so the scan is gone
// rather than the cap pushed back down to a value that lies.
//
// A WpGfxResDesc is 64 bytes (8 for the pointer, 56 for the descriptor). The slot
// count is a power of two, so the index is a mask rather than a division and the
// probe sequence is a wraparound add; 32768 slots is 2 MiB of BSS, nothing beside
// a 60 MB game image, and untouched until the engine creates a resource. An empty
// slot is one whose `resource` is NULL, so the table needs no occupancy array and
// no initialisation pass.
//
// 32768 is chosen to be unreachable by construction rather than by guess: an entry
// exists only for a DISTINCT resource address, so the count is bounded by live
// resources plus recycled addresses, and a renderer holding tens of thousands of
// simultaneously live D3D12 resources would be reporting a memory problem of its
// own. If a boot does fill it, the summary says CAP REACHED and names both
// numbers - the cap is stated, never absorbed.
#ifndef WP_GFX_RESDESC_SLOTS
#define WP_GFX_RESDESC_SLOTS 32768u
#endif
struct WpGfxResDesc { void* resource; struct D3D12_RESOURCE_DESC desc; };
extern struct WpGfxResDesc g_resdesc[WP_GFX_RESDESC_SLOTS];
extern volatile u32 g_resdesc_n;
// Set when a record could not be placed, which for an open-addressed table means a
// probe visited every slot. Reported in the census summary, because a table that
// silently stops accepting makes a later resource look like one the engine had not
// just created - which reads as a GetDesc count rather than as a lost record.
extern volatile u32 g_resdesc_full;
// Records a descriptor the ENGINE declared. Returns WP_TRUE only when this was a
// NEW entry, WP_FALSE when it replaced one the map already held - so a caller can
// tell "a resource appeared" from "a resource was resized", which are different
// facts about the renderer. Re-recording never grows the table, so a resource
// recreated at a recycled address cannot fill it with one resource described many
// times.
BOOL gfx_resdesc_record(void* resource, const struct D3D12_RESOURCE_DESC* desc);
// WP_TRUE means `out` was filled from the map and NO foreign call was made - the
// caller must then not touch that resource's vtable at all.
BOOL gfx_resdesc_find(void* resource, struct D3D12_RESOURCE_DESC* out);
// WHAT ADDRESS REUSE DOES, and why no Release hook is needed. A resource freed and
// a different one allocated at the same address is the obvious way for this map to
// serve a stale descriptor and have the census record the wrong format - a wrong
// answer that looks like a real finding rather than an error.
//
// It is handled by construction rather than by invalidation. The map is written in
// exactly one place: inside the CreateCommittedResource hook, which is reached only
// through the ID3D12Device vtable slot - the ONLY way to create a committed
// resource. So any resource reusing a recorded address necessarily goes through
// record() again, and record() REPLACES the entry on a pointer match rather than
// appending. A resource created before the hook installed is simply absent, which
// is a miss and correctly falls back to GetDesc.
//
// So the entry for an address is always the descriptor of the CURRENT occupant, and
// no invalidation hook is needed. Hooking ID3D12Resource::Release to erase would
// instead ADD a write to a second foreign vtable - the exact class of risk this
// module has already been bitten by twice (the OMSetRenderTargets arity, and the
// CreateCommittedResource arity). Correctness here comes from the create path
// already being hooked, not from a second one being added.
//
// A consequence worth stating: the map is authoritative for what this process saw
// being CREATED. It is not a cache of live objects, so it cannot report a resource
// as freed - and the census never needs to.
//
// Removes one resource by pointer, leaving a tombstone so probe chains stay
// intact. Exists for the selftest, which runs in-process at init and MUST put the
// table back exactly as it found it - and under open addressing it cannot do that
// by slot index, because the slots it wrote are scattered among the engine's.
 BOOL gfx_resdesc_erase(void* resource);

// ---- the descriptor -> resource map (bind-time census) ------------------------
// WHY A DESCRIPTOR HANDLE IS NOT SELF-DESCRIBING, which is the fact the whole
// bind-time path turns on. D3D12_CPU_DESCRIPTOR_HANDLE is one SIZE_T: the address
// of a descriptor inside its heap. Nothing in it, and nothing in the descriptor it
// points at, names the resource the descriptor was written from - the CPU side of
// a render-target descriptor is D3D12_RENDER_TARGET_VIEW_DESC (format, dimension,
// mip, plane), and the GPU descriptor holds only a driver-private address. So a
// bind-time hook that received nothing but handles could produce a census of
// integers, which is worse than no census: it looks like data.
//
// The association is stated exactly once, by the engine, in the view-creation
// calls - CreateRenderTargetView(pResource, pDesc, DestDescriptor) and its depth
// sibling. This table records that pairing, so the bind hook can turn the handle
// it is handed back into the resource the engine named when the descriptor was
// written.
//
// WHY IT IS SAFE TO KEEP AFTER THE VIEW MAP WAS DELETED. The deleted map was a
// 2048-entry RING keyed on the view POINTER, and the reason it was deleted is
// stated at its own comment above: a ring answers "we missed the creation" with
// "whichever view last took this slot", which is a plausible wrong answer. This is
// open-addressed, keyed on the descriptor handle, written in exactly one place,
// and never ages out an entry - so a miss is a miss and is reported as one.
//
// Capacity: one entry per DESCRIPTOR, not per view. A descriptor is written once
// and then read for the rest of the session; the engine's 614,607 view creations in
// the 2026-10-01 boot wrote far fewer distinct descriptors, and even 32768 entries
// is only 768 KiB of BSS against a 60 MB game image. Over the cap, the census says
// so rather than silently dropping the newest bindings - a boot that hits it is a
// boot whose log names the cap.
#ifndef WP_GFX_DESCMAP_SLOTS
#define WP_GFX_DESCMAP_SLOTS 32768u
#endif

// 24 bytes: 8 for the handle, 8 for the resource, 4 for the view format, 4 for the
// kind. The size is asserted in d3d12.cpp so it cannot drift silently.
//
// 24, NOT 32. An earlier version of this comment and its assertion both said 32,
// which the compiler rejected: the members sum to 24 and 8-byte alignment adds no
// tail padding. The assert is what caught the wrong figure, which is the entire
// reason it exists. It is recorded here so the number is not "corrected" back.
struct WpGfxDescEntry {
    usize handle;       // D3D12_CPU_DESCRIPTOR_HANDLE::ptr - 0 means empty
    void* resource;     // what the engine named when it wrote this descriptor
    u32   view_format;  // the VIEW's DXGI_FORMAT
    u32   kind;         // WP_GFX_VIEW_RTV / WP_GFX_VIEW_DSV
};

// Not file-static: the selftest runs in-process at init and must be able to see
// what it wrote so it can put the table back, exactly as with g_resdesc above.
extern struct WpGfxDescEntry g_descmap[WP_GFX_DESCMAP_SLOTS];
extern volatile u32 g_descmap_n;
// Set once a probe visited every slot, i.e. a record could not be placed. Reported
// in the census summary, because a table that silently stops accepting makes every
// later binding look unresolvable - which reads as a resolution failure rather
// than as a lost record.
extern volatile u32 g_descmap_full;

// Records the pairing the engine stated at view creation. WP_TRUE means a NEW entry
// was placed; WP_FALSE means the handle was already known and its resource
// REPLACED the old one. Re-recording is what keeps the entry honest when the engine
// reuses a descriptor slot for a different resource, which is what a resize does.
BOOL gfx_desc_record(usize handle, void* resource, u32 view_format, u32 kind);

// WP_TRUE means `out` was filled. A miss is a MISS and must be reported as one by
// the caller: the handle belongs to a descriptor this module never saw written,
// and the honest answer is "unresolved", never "probably the last one".
BOOL gfx_desc_find(usize handle, struct WpGfxDescEntry* out);

// Test-only: remove one handle, leaving a tombstone so probe chains stay intact.
// Same reason as gfx_resdesc_erase - the selftest must put the table back exactly
// as it found it, and under open addressing it cannot do that by slot index.
BOOL gfx_desc_erase(usize handle);

struct WpGfxCensusEntry {
    void* resource;
    u32   width;
    u32   height;
    u32   format;        // DXGI_FORMAT of the RESOURCE - the authoritative field
    u32   samples;       // SampleDesc.Count
    u32   flags;         // D3D12_RESOURCE_FLAGS, raw
    u32   dimension;     // D3D12_RESOURCE_DIMENSION, raw
    u32   mip_levels;
    u32   array_size;    // DepthOrArraySize
    u32   view_format;   // the VIEW's format, which can differ from above
    u32   slot;          // render-target slot index at the binding that named it
    u32   nrtv;          // how many render targets that call bound
    u32   kind;          // WP_GFX_VIEW_RTV / WP_GFX_VIEW_DSV
    // WHICH SLOTS THIS RESOURCE HAS BEEN SEEN BOUND AT, as a bitmask: bit i for
    // render-target slot i (0..7), bit 8 for the depth-stencil attachment
    // (WP_GFX_CENSUS_SLOT_DEPTH). Zero means "seen only at creation".
    //
    // WHY THIS IS HERE AND NOT A SECOND TABLE. A census line is emitted once per
    // NEW (resource, slot) pair, which is what lets a reader see which targets are
    // co-bound - the only thing a slot number can settle. Tracking that needs the
    // set of slots a resource has occupied, and this word is where it lives: the
    // struct had a pad_ field, it is the same size, and a parallel per-resource
    // table would need its own lock, its own cap and its own failure mode.
    //
    // IT IS ALSO WHAT BOUNDS THE LOG. Without it, a resource whose slot alternates
    // between two values re-emits on every change - every frame - which is the
    // 74 MB defect the GetDesc refusal cap exists to prevent, in a new place.
    // With it, a resource emits at most 9 lines ever: eight colour slots and depth.
    u32   slots_seen;
 };

// The census line, as a pure function, so the selftest can pin the exact shape
// a reader parses with no D3D12 device anywhere. `out` is always terminated
// when out_n > 0; the return is bytes written excluding that terminator, and 0
// when out_n is 0.
u32 wp_gfx_census_line(const struct WpGfxCensusEntry* e, char* out, u32 out_n);

// The DXGI_FORMAT name for a numeric format, or "UNKNOWN" when the SDK does not
// name it. The NUMBER is what the log carries as the authoritative field; the
// name is there so a person reading a boot log does not have to know that 28 is
// R8G8B8A8_UNORM.
const char* wp_gfx_format_name(u32 format);

// The D3D12_RESOURCE_FLAGS word as names, comma separated, unknown bits
// preserved as hex.
//
// This is not a convenience - it is the question the census exists to answer for
// the injection decision. D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE MUST be used
// with D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL; Microsoft states it as a hard
// restriction, not a recommendation ("Must be used with
// D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL", ne-d3d12-d3d12_resource_flags).
//
// So DENY_SRV implies depth-stencil, and NO colour resource can carry it - not a
// render target, and not a plain sampled texture or a UAV either. An earlier
// version of this comment said "every RASTERISED target", which is true but
// needlessly weak: read narrowly it implies a plain texture is a third case to
// check, and it is not one. Colour targets are SRV-readable on the flag word
// alone, and only a DEPTH target can force a copy instead. The log still records
// the whole flag word, so this stays checkable rather than assumed.
//
// Two consequences for the copy path a depth target may force, from the same
// page: ALLOW_DEPTH_STENCIL cannot be combined with ALLOW_UNORDERED_ACCESS or
// ALLOW_SIMULTANEOUS_ACCESS and cannot be used on a BUFFER, so such a resource is
// never UAV-readable; and CopyTextureRegion must copy a WHOLE SUBRESOURCE to or
// from a depth-stencil-flagged resource. That last one decides the SHAPE of the
// fallback: an R32_FLOAT conversion under DENY_SRV is viable, but only as a
// whole-subresource CopyTextureRegion - a subrect copy is illegal.
const char* wp_gfx_flags_name(u32 flags);

// ---- the slot-safety guard --------------------------------------------------
// WHY THE CHECK IS MODULE-RELATIVE AND NOT "INSIDE THE GAME EXE"
//
// The obvious reading of this guard - the pointer already in the slot must lie
// inside WWE2K23_x64.exe's .text - is false for D3D12, and implementing it
// literally is not conservative, it is simply broken. An ID3D12Device's vtable
// entries are code in d3d12.dll (a d3d12core forwarding shim on this machine)
// or in the driver; they are never in the game image. A guard written that way
// refuses every legitimate slot, the census never runs, and the log can then
// only ever report that the device was not captured - which gate G6a already
// calls a failure rather than a pass.
//
// So the guard tests what it is actually for. Its purpose: a wrong vtable index
// would overwrite an unrelated method pointer in a LIVE vtable the game is
// already calling, and that crashes on the game's next call to it. The signature
// of that mistake is a slot that does not hold a plausible method pointer - it
// holds a data pointer, a thunk into an unrelated module, or nothing at all.
// wp_gfx_slot_ptr_ok therefore accepts a non-null pointer landing in the .text of
// a LOADED module (the host exe first, d3d12.dll second) and refuses everything
// else, logging the slot number and the pointer it found.
//
// A pure form taking explicit ranges, so the selftest can drive a known-good and
// a known-bad pointer with no device and no modules involved:
//   known-good: a pointer inside `good`
//   known-bad:  NULL, one byte below `good`, exactly at its end, a stack
//               address, and a pointer inside a different range
// Both bounds are half-open - low inclusive, high exclusive - so the test is
// exactly "lies inside".
struct WpGfxRange { usize lo; usize hi; };

// MEMORY_BASIC_INFORMATION, declared here because this image is freestanding and
// includes no <windows.h>. The layout is the Windows 10 2004+ / Windows 11 one,
// where a WORD PartitionId sits between AllocationProtect and RegionSize - that
// word is why an older copy of this struct is 46 bytes and silently returns the
// WRONG State/Protect/Type, which would turn the guard into a coin toss. The
// size is asserted below rather than assumed, so a future layout change breaks
// the build instead of the guard.
typedef struct WpGfxMemoryBasicInformation {
    void*  BaseAddress;
    void*  AllocationBase;
    DWORD  AllocationProtect;
    u16    PartitionId;   // WORD; u16 because this tree has no WORD typedef
    usize  RegionSize;
    DWORD  State;
    DWORD  Protect;
    DWORD  Type;
} WpGfxMemoryBasicInformation;

// The three MEM_* values the guard tests, spelled out because this tree has no
// <windows.h>. Stated where they are used so they cannot drift with a header.
#define WP_GFX_MEM_COMMIT  0x1000u
#define WP_GFX_MEM_IMAGE   0x1000000u
#define WP_GFX_MEM_PRIVATE 0x20000u

// The probe behind wp_gfx_ptr_is_exec. `out` receives the VirtualQuery result
// (zeroed if the query failed) and `why` a literal naming the first test that
// refused - so a refusal can be logged as a diagnosis rather than a verdict.
// Both out-params are optional.
BOOL wp_gfx_ptr_exec_probe(const void* fn, WpGfxMemoryBasicInformation* out,
                           const char** why);
BOOL wp_gfx_ptr_is_exec(const void* fn);


BOOL wp_gfx_ptr_in_ranges(const void* fn, const struct WpGfxRange* ranges, u32 count);

// The live form of the slot guard.
// Primary test is wp_gfx_ptr_is_exec (VirtualQuery: committed + execute-protected);
// the captured range list is a secondary check kept because the installer logs it
// and the selftest drives wp_gfx_ptr_in_ranges.
//
// The two-module list this replaced is why the 2026-10-01 boot refused every
// device hook: the driver had put the vtable code in a third module, about 0x1000
// past the two the guard had cached, so the refusal read as a slot-index
// disagreement rather than a missing range.
//
// NOTE ITS LIMIT, because it is the obvious next mistake: a pointer in the
// WRONG slot is still executable code, so this cannot by itself tell slot N from
// slot M. It is necessary, not sufficient. wp_gfx_ptr_is_exec is declared once,
// beside the probe it wraps, above - do not re-declare it here.
BOOL wp_gfx_slot_ptr_ok(const void* fn);

// How many of the ID3D12Device slots the GTAO/SSS pass must reach before it can
// create a pipeline and record a dispatch pass the slot guard. Writes the number
// of slots it considered into *out_total (may be NULL). Returns 0 for a null
// device or one with no vtable - there is no device, so no slot is reachable,
// which is a real answer rather than an error.
//
// This is the classification the boot-time readiness report prints, separated
// from the printing so it can be driven by a synthetic object in the selftest.
// It reads a vtable and asks the guard a question; it makes no D3D12 call.
u32 wp_gfx_dispatch_slots_ready(void* dev, u32* out_total);

// The command-list half of the same question: how many of the eight
// ID3D12GraphicsCommandList slots wp_gfx_dispatch calls - Dispatch, the compute
// root setters, SetPipelineState, SetDescriptorHeaps - pass the guard. Separate
// from the device half on purpose: an interposing layer wraps command lists
// before it wraps devices, because injecting work means recording into them, so
// a reachable device says nothing about a reachable list. Same contract as
// wp_gfx_dispatch_slots_ready, and for the same reason - it reads a vtable and
// makes no D3D12 call, so a synthetic object drives it.
u32 wp_gfx_dispatch_cl_slots_ready(void* cl, u32* out_total);

// The ranges the live guard consults and how many there are, so the installer
// can log them and the selftest can assert the host image's range was captured.
u32 wp_gfx_ranges(const struct WpGfxRange** out);

// ---- lifecycle --------------------------------------------------------------
// Installs the D3D12CreateDevice IAT hook. WP_TRUE when the slot was found and
// written. Creates NO D3D12 object at all: everything else is made lazily on
// first use, because this runs from the install path and a D3D12 call under the
// loader lock is a deadlock waiting for a reboot.
BOOL wp_d3d12_install(void);

// The captured device, or NULL. Reading it is how a boot log says whether the
// census had anything to census.
void* wp_gfx_device(void);

// Whether wp_d3d12_install succeeded. Distinct from the device pointer on
// purpose: the IAT hook going in and the device arriving are two different
// events, and "the hook is installed but no device has been created yet" is a
// real state that must not be reported as a failure - the game creates the device
// long after its plugins load.
BOOL wp_gfx_installed(void);

// Prints the census summary. The per-resource lines and the totals come from the
// same counters, so a reader can reconcile "N resources logged" against
// "views_seen=M" rather than having two unrelated accounts of one session - the
// defect the 2026-09-12 network boot had, where 18 requests and 18 failures could
// not be paired because nothing joined them.
//
// Called from the plugin's shutdown path in src/main.cpp, and from nowhere else -
// the install path does not call it, and wp_gfx_dispatch never has. Never from a
// hook body either: this logs several lines, and a hook body that logs is a hook
// body that can be entered while the log's own lock is held.
void wp_gfx_census_dump(void);

// The census, as counters. Separate from the per-resource entries because a
// reader needs both, and a sum over the entries cannot answer "how many bindings
// did we see" - the defect shape where 18 calls produced 17 lines.
struct WpGfxCensusTotals {
    u32 omset_calls;         // OMSetRenderTargets calls observed
    u32 views_seen;          // view pointers named across those calls
    u32 desc_failures;       // GetDesc calls the guard or the driver refused
    u32 resolved;            // of those, a describable resource was obtained
    u32 unresolved;          // of those, GetDesc or the census cap refused it
    u32 guard_failures;      // slots refused by wp_gfx_slot_ptr_ok
    u32 new_resources;       // distinct resources described
    u32 capped;              // 1 once WP_GFX_CENSUS_MAX has been reached
};
void wp_gfx_census_totals(struct WpGfxCensusTotals* out);
// Test-only: put the census counters back to a snapshot taken with
// wp_gfx_census_totals. The d3d12 selftests run IN-PROCESS inside the real
// game, so a test that moves a counter and does not restore it ships a wrong
// census summary in every session - and that summary is what G6d reads.
void wp_gfx_census_restore_counters(const struct WpGfxCensusTotals* s);
// The creation-time census entry point. Exposed, not static, for ONE reason:
// the selftest drives it with a synthetic resource whose vtable slot 10 is a
// stub, to pin the invariant that the census NEVER calls through a vtable slot
// taken from an object this module did not create. That branch only runs inside
// a hook, and a pure-function test cannot reach it - which is how the
// 2026-10-02 crash shipped behind 407 passing selftests and a green gate run.
void gfx_census_record_creation(void* resource, u32 view_format, u32 kind);

// The concurrency-critical half of the creation-time census, exposed so the
// selftest can drive it from several threads at once.
//
// It is ONE atomic read-modify-publish of the census table: dedup by resource,
// cap test, append, and advance the published count only after the entry is
// complete. Keeping it separate from the GetDesc call is deliberate - the lock
// must not be held across a call into the driver, and a seam that could not be
// hammered without a real device would be a seam that proves nothing.
//
// return:  1  a new entry was published (caller emits)
//          2  an existing entry's view format changed (caller re-emits)
//          3  an existing entry was seen at a render-target slot it had not
//             occupied before, so its slot and nrtv were updated (caller re-emits)
//          0  a duplicate resource; nothing published
//         -1  the table is capped; nothing published
//
// Return 3 exists for the bind-time census and is not optional. Without it an
// existing row deduped a real binding away, so a resource already described at
// creation kept slot=255 for the whole session - the bind-time census would have
// run and written nothing, which reads identically to not having run at all. It
// fires at most once per (resource, slot) pair, so it cannot become a per-frame log.
int wp_gfx_census_publish(const struct WpGfxCensusEntry* e);

// TEST-ONLY SEAM: save and restore the census table's observable state.
//
// The concurrency selftest drives wp_gfx_census_publish from several threads,
// which necessarily fills the table with synthetic entries that are not views.
// Those entries would break the production invariants the totals checks assert -
// new_resources <= resolved, resolved + unresolved <= views_seen - and no choice
// of test ordering removes that, only hides it until someone reorders the file.
//
// So the state a test disturbs is state it can put back. Saving and restoring is
// exact, not approximate: the test host runs these serially with no other
// writer live, so nothing can arrive between the two calls.
struct WpGfxCensusState {
    u32 n;               // published entries
    u32 resolved;        // views resolved to a describable resource
    u32 unresolved;      // views this module declined or failed to resolve
    u32 views_seen;      // view creations observed
};
void wp_gfx_census_state_save(struct WpGfxCensusState* out);
void wp_gfx_census_state_restore(const struct WpGfxCensusState* in);

// ---------------------------------------------------------------------------
// THE RESOLVER'S READ SIDE OF THE CENSUS.
//
// WHY A LOOKUP BY RESOURCE AND NOT BY SLOT. The arming path joins on the
// resource POINTER: the namebind hook produces name -> resource, and the
// question is whether THAT resource is one the census describes. Indexing the
// census by slot instead would answer a different and worse question - "is
// something at slot 2" - which is the shape every earlier attempt at this
// failed in, because nine full-resolution R11G11B10_FLOAT targets are
// indistinguishable by slot (nameres.h, opening note) and a slot number says
// nothing about which resource holds it until the descriptor says so.
//
// The census is a flat array with a published count, so the scan is bounded by
// WP_GFX_CENSUS_MAX and a miss is a MISS. There is no "probably the last one":
// gfx_desc_find's comment on that applies verbatim here, and the reason is the
// same - a wrong answer here is a compute pass bound to the wrong G-buffer
// target, which is the expensive failure this module has been refusing to make
// since it was written.
//
// Takes the census lock for the duration, because the table is published by the
// view-creation hooks and the bind-time hook on the render thread. Copying the
// entry out under the lock rather than handing back a pointer is deliberate: the
// caller runs after the lock is dropped, and the row it is reasoning about may
// be overwritten the moment it does.
BOOL wp_gfx_census_find(void* resource, struct WpGfxCensusEntry* out);

// THE HOST'S VOTE ON WHETHER THE CONCURRENCY STRESS MAY RUN.
//
// The stress publishes synthetic entries into the live census table, and
// WP_GFX_CENSUS_MAX is 256 while the stress contributes order 190 of them, so a
// run inside the game would let fake resource pointers push the real render
// targets past the cap before they were ever described. Only a host that knows
// no real device is being observed may set this.
//
// It is an explicit opt-in rather than a heuristic because nothing in-process
// discriminates the two hosts at the point the selftest runs: the in-game run
// happens inside wp_init, before the d3d12 patch installs the
// D3D12CreateDevice IAT hook, so g_device is still NULL there exactly as it is
// in the test host. A flag the host sets is the only honest signal available.
void wp_gfx_census_allow_stress(int allow);
int  wp_gfx_census_stress_allowed(void);

// ---- compute dispatch -------------------------------------------------------
// Which embedded blob a dispatch binds. Both share one root signature; they
// differ only in the PSO and in what the shader reads out of the shared cbuffer.
enum {
    WP_GFX_PASS_GTAO = 0,
    WP_GFX_PASS_SSS  = 1,
    WP_GFX_PASS_COUNT
};

// One dispatch. `src` are ID3D12Resource* the pass reads - four of them because
// the SSS pass needs scene colour, linear depth, the per-region mask and the
// horizontal half-pass's output, while GTAO needs one. `dst` are the resources it
// writes. `params` is the shared WpGfxParams, uploaded for this call alone.
//
// NOT FIRED BY ANYTHING IN THIS WAVE, and that is the design rather than an
// omission. The format of every G-buffer target is unknown until a boot's census
// says so. Dispatching a compute pass at an unobserved slot is the expensive
// failure: it compiles, it runs, and it writes garbage, or reads a target that is
//
// THE INTERLEAVING OBJECTION WAS MEASURED AND IS WRONG, and it was carrying half
// the justification for leaving this unfired. It said the engine "INTERLEAVES depth
// and normals and deinterleaves them in an explicit pass, so no render slot maps
// 1:1 onto a normal target anyway". `analysis/re/NR-CALLSITES.md` disassembled all
// four call sites of the engine's binding build (rva 0x1b43fc0) and resolved their
// string arguments: the AO graph node at 0x1adca2f binds `GBufferNormals`
// (0x316f568) and `LinearDepthTextureArray` (0x316f578) as TWO SEPARATE RESOURCES.
// There is no packed scene texel. The shaders were re-bound to that measured
// two-SRV contract, and gate G42 now holds them to it.
//
// So the only thing still keeping this unfired is the resource POINTER each name
// resolves to at runtime, which no static reading produces. That is what the next
// boot is for. wp_gfx_dispatch is complete, guarded, refuses loudly - and the
// caller that picks the anchor node arrives holding a census log.
struct WpGfxDispatch {
    void* cmd_list;                  // ID3D12GraphicsCommandList*
    void* src[4];
    u32   src_count;
    void* dst[2];
    u32   dst_count;
    u32   width;                     // render target width in pixels
    u32   height;
    u32   pass;                      // WP_GFX_PASS_*
    const struct WpGfxParams* params;
};

// Group count for a dispatch at an 8x8x1 thread group. Pure, and exposed
// because the rule it applies - a zero group count is REFUSED, not clamped - is
// the kind of thing the selftest should pin. group_x/group_y may be reduced from
// 8 to model a shader that chose a different shape. WP_FALSE, with 0s written,
// when width or height is 0 or a group size is 0: that is a refusal, not a value.
BOOL wp_gfx_group_count(u32 width, u32 height, u32 group_x, u32 group_y,
                        u32* out_x, u32* out_y);

// Builds the shared root signature, both PSOs, the two descriptor heaps and the
// upload buffer, on first use, and caches them per device. WP_FALSE with a logged
// reason on any refusal. Never called from a DllMain path.
//
// WHY NOTHING CALLS THIS YET - the comment in d3d12.cpp points here for the
// reason, so it belongs here. Wiring a compute pass is gate G10, and G10 is
// deliberately unclosed: the pass needs the engine's real G-buffer formats, and
// a pass bound to a guessed format renders a wrong image rather than none. So
// this entry point has no production caller today. The selftest is its only
// caller, and it exercises every refusal path against synthetic arguments.
//
// That is also what the dispatch-readiness report at device capture is FOR. It
// measures whether the slots this function would call are reachable BEFORE
// anything calls it - a preflight on a path with no caller, not a claim that a
// pass ran. It exists so that when G10 is wired, whether it can work at all is
// already known from a boot rather than discovered from a black screen.
BOOL wp_gfx_dispatch(const struct WpGfxDispatch* d);

// Whether the dispatch path is usable: a device is captured and the per-device
// objects exist. Cheap, safe to call from anywhere.
BOOL wp_gfx_dispatch_ready(void);

// ---------------------------------------------------------------------------
// THE AO RESOLVER: WHAT THE PASS NEEDS, AND WHY EACH THING IS A REFUSAL.
//
// The AO pass needs three resources, and it can only be given them by NAME -
// never by slot, never by format, never by shape. Each name below is the string
// the engine itself passed to the binding build at rva 0x1b43fc0, and every RVA
// is the .rdata address that string was measured at. These are citations, not
// addresses: the resolver passes the string to wp_nameres_lookup and the engine's
// own hook decides what it currently means.
//
//   t0  "GBufferNormals"          rva 0x316f568  arg2 at site 0x1adca2f
//   t1  "LinearDepthTextureArray" rva 0x316f578  arg4 at site 0x1adca2f
//   u0  "OutAOBeforeBlurTexture"  rva 0x316f590  arg6 at site 0x1adca2f
//
// WHY THESE THREE AND NOT THE OTHER THREE NAMES. rva 0x1b43fc0 is called from
// four sites (NR-CALLSITES.md section 1) and they bind six distinct names between them.
// Sites 0x1adcb27 / 0x1adcbe4 / 0x1adcca5 all bind InColor / LinearDepthTexture
// / OutColor - the composite and blur half of the chain. Site 0x1adca2f is the
// only one that binds GBufferNormals, and section 5 records that it is also the only
// one whose resA is the +0x28 field, which is an independent confirmation that
// this is the AO graph node's own binding rather than one of the others. The
// shader's contract is the same three, in the same order (gtao_cs.hlsl:164-166):
// t0 Texture2D<float4> GBufferNormals, t1 Texture2DArray<float4>
// LinearDepthTextureArray, u0 RWTexture2D<float4> OutAOBeforeBlurTexture. So the
// names and the shader were derived independently and agree.
//
// u1 IS NOT IN THE TABLE. t_output1 is the debug dump, guarded behind
// WP_FLAG_DEBUG_DUMP, and the flag is never set on this path - so the pass
// supplies one UAV, not two. That is why WP_GFX_AO_UAV_COUNT is 1 and not 2, and
// why the resolver asserts it rather than leaving it to the caller: the dispatch
// fills unused UAV slots from dst[0], so a second entry would be the AO target
// written a second time under a register the shader never reads.
#define WP_GFX_AO_NAME_NORMALS "GBufferNormals"
#define WP_GFX_AO_NAME_DEPTH   "LinearDepthTextureArray"
#define WP_GFX_AO_NAME_AO_OUT  "OutAOBeforeBlurTexture"

// u0 only. See the note above - t_output1 is the debug dump and is not armed.
#define WP_GFX_AO_UAV_COUNT 1u

// WHY THE REFUSAL IS AN ENUM AND NOT A LOG LINE. A boot log line is prose: it
// can be read but not branched on, and the selftest runs inside the game with
// no log to read. The resolver therefore RETURNS a code, logs the prose, and the
// tests assert on the code. Every value below is a distinct fact about the world,
// and the four refusal cases are ordered so the first one that applies is the one
// a reader is told - a later, downstream symptom is never reported in place of
// the upstream cause that produced it.
//
// The four required refusals map to WP_GFX_AO_REFUSE_* as follows, and each is
// separately reachable and separately testable:
//
//   NO_NAMEBIND_DATA  the hook produced no live binding at all. The difference
//                     between this and the next is the whole point: this says
//                     THE HOOK DID NOT FIRE, the next says the hook fired and
//                     still could not be used.
//   NO_CENSUS_SLOT    the name resolved to a resource the census does not
//                     describe at a real render-target slot - either it has no
//                     census row, or its row carries only the creation-time
//                     sentinel. Either way there is no measured slot, and the
//                     pass cannot claim one.
//   NAME_WITHOUT_CENSUS
//                     the census has a real slot for the resource and the
//                     resolver still could not name it. Distinguished from the
//                     two above because it is the only one of the three where
//                     both halves of the join exist and the failure is in the
//                     join itself.
//   FORMAT_MISMATCH   both halves resolved and the formats disagree with what
//                     the pass's declared view types require.
//
// ARMED is not a failure and is not a log line per frame: it is announced once,
// because a 60 Hz pass would otherwise write sixty identical lines a second,
// which is the same 74 MB defect the refusal caps exist to prevent.
enum {
    WP_GFX_AO_NOT_ARMED = 0,
    WP_GFX_AO_NO_NAMEBIND_DATA,
    WP_GFX_AO_NO_CENSUS_SLOT,
    WP_GFX_AO_NAME_WITHOUT_CENSUS,
    WP_GFX_AO_FORMAT_MISMATCH,
    WP_GFX_AO_ARMED
};

// The stable name of a verdict, for the log line and for a test that asserts on
// the string rather than the number - a number can be renumbered by an edit and
// would then make the test pass for the wrong reason.
const char* wp_gfx_ao_verdict_name(u32 verdict);

// WHAT AN ARMED RESOLUTION LOOKS LIKE. The resources are COPIED OUT of the two
// hooks' tables at arm time, not held as pointers into them, for the same reason
// wp_gfx_census_find copies: the tables are rebuilt on other threads. A pass that
// re-read `src[0]` each frame could be handed a different resource than the one
// it armed on, which is precisely the retargeting this whole path exists to
// prevent - so the values are frozen at arm time and never re-resolved.
struct WpGfxAoArmed {
    void* src[2];        // t0 GBufferNormals, t1 LinearDepthTextureArray
    void* dst[1];        // u0 OutAOBeforeBlurTexture
    u32   width;         // from the CENSUS entry for src[0], never from a probe
    u32   height;
    u32   format_src[2]; // measured, carried for the log; not a decision input
    u32   format_dst[1];
    u32   slot_src[2];   // the census slot each was measured at
    u32   slot_dst[1];
};

// THE RESOLVER. Runs the join once per attempt and returns one of the verdicts
// above. It does NOT arm anything itself: arming is one-way and is performed by
// wp_gfx_ao_arm, which is the only function in the plugin that may set it.
//
// IT IS PURE WITH RESPECT TO ARMING but not with respect to the hooks: it reads
// whatever the namebind and census tables hold at the moment it runs. A caller
// that wants the verdict without arming can call it and then choose not to arm.
//
// WP_GFX_AO_ARMED means both conditions held. Any other value means the pass must
// not fire, and `out` is untouched - a caller that reads `out` after a refusal
// gets the previous contents rather than a half-written resolution, which is why
// the tests can assert on `out` being stable across a refusal.
u32 wp_gfx_ao_resolve(struct WpGfxAoArmed* out);

// THE ONE-WAY LATCH. WP_TRUE once the pass is armed, WP_FALSE otherwise.
//
// MONOTONE, AND WHY IT HAS TO BE. Once armed it stays armed: it never re-resolves,
// never re-reads the namebind table, and never changes which resource it reads.
// Three separate reasons, and each is a way the alternative is a wrong image
// rather than a missing one:
//
//   * a resolution change, a device reset or a target reallocation makes the
//     engine rebind GBufferNormals to a DIFFERENT resource. Re-resolving would
//     silently retarget a running pass onto a buffer it was never measured
//     against, and the census may not have described the new one at all.
//   * the namebind snapshot is rebuilt on every AO pass build, so a name can
//     leave and come back between two frames. Treating that as "unarm" makes the
//     pass stutter, and treating it as "re-resolve" is the retargeting above.
//   * a `removed` line is evidence about the PAST. tools/gfx_role_map.py
//     excludes state=removed from NAMEBIND_LIVE_STATES for exactly this reason,
//     and this latch agrees with it: a removal never disarms and never re-arms.
//
// So the latch is a single compare-and-swap and its result is the whole answer.
// A caller polling it every frame gets WP_TRUE forever once it first returns
// WP_TRUE, and the stored resolution never changes underneath it.
BOOL wp_gfx_ao_arm(void);

// ---------------------------------------------------------------------------
// WHERE THE ARM PATH IS DRIVEN FROM, AND WHY IT IS NOT A DISPATCH.
//
// wp_gfx_ao_arm has exactly one production caller - wp_gfx_ao_poll - and this
// block is that caller's contract.
//
// IT POLLS THE RESOLVER; IT DOES NOT FIRE THE PASS. The two are deliberately
// separate. Arming reads two tables this module owns, under two locks this module
// owns, and calls no D3D12 method whatsoever - so it is safe to run on the render
// thread inside a hook. Firing calls seven ID3D12GraphicsCommandList methods that
// overwrite that list's root signature, pipeline state and descriptor heaps, which
// is a different question with a different answer; see the block above
// wp_gfx_ao_dispatch for why there is no anchor for it today.
//
// CADENCE, AND WHY IT IS COUNTED IN BINDS RATHER THAN IN FRAMES. The latch fast
// path is one acquire load, so a poll AFTER arming costs that load and nothing
// else. The cost that has to be bounded is the other side: while the pass is NOT
// armed, every call runs wp_gfx_ao_resolve, which is two table scans and two
// locks (the census spinlock and the namebind lock). At the rate this module's own
// bind hook records - its comment says "a couple of dozen times a frame" - that is
// thousands of locked scans a second, on the game's render thread, forever, for a
// decision that cannot change faster than the namebind snapshot it reads.
//
// A frame count would be the obvious pacer and THIS TREE HAS NO FRAME SOURCE:
// there is no Present or Present1 hook, and no counter anywhere in src/ that a
// bind could be attributed to a frame of. So the caller passes its bind counter
// and the period is a bound on the poll RATE. Naming it a frame would be a
// precision this module has not earned.
#define WP_GFX_AO_ARM_POLL_EVERY 64u

// The production arm path, called from the bind-time census hook.
//
// `binds` is the caller's running count of observed binds. It is PASSED IN rather
// than read from a module global for two reasons: the cadence then holds no state
// a test can leak, and it cannot disagree with the counter the census summary
// prints.
//
// WP_TRUE on the binds that actually polled, WP_FALSE on the ones the cadence
// skipped, so a caller - or a test - can read the decision rather than infer it.
//
// THERE IS NO CALL TO wp_gfx_ao_dispatch HERE, and adding one would be a device
// removal rather than a wrong image. Do not add it until the anchor that paragraph
// describes exists.
BOOL wp_gfx_ao_poll(u32 binds);

// Whether the pass is armed. Cheap, lock-free, safe from anywhere.
BOOL wp_gfx_ao_armed(void);

// The frozen resolution. WP_FALSE when the pass is not armed, in which case
// nothing is written - so a caller cannot read a resolution that was never
// agreed. Returns a COPY: the stored struct is what stays monotone.
BOOL wp_gfx_ao_get(struct WpGfxAoArmed* out);

// The verdict last returned by wp_gfx_ao_resolve, and how many times the
// resolver has been asked. The counters always move; only the WRITING of the
// per-verdict line is one-shot, for the 74 MB reason above. A reader who counts
// lines would otherwise be told the pass was refused four times when it was
// refused four million times.
struct WpGfxAoTotals {
    u32 resolves;            // calls to wp_gfx_ao_resolve
    u32 armed;               // 1 once the latch is set, forever after
    u32 by_verdict[6];       // indexed by the enum above; NO_NAMEBIND_DATA..ARMED
    u32 verdict_lines;       // refusal lines actually WRITTEN (one per verdict)
    u32 armed_line;          // the single ARMED announcement, 0 or 1
};

// THE CALL SITE. The one function in the plugin that calls wp_gfx_dispatch for
// the AO pass, and the only caller the resolver's result feeds.
//
// THE TWO ARGUMENTS ARE DELIBERATELY PARAMETERS, and the reason is written out
// at length in d3d12.cpp beside the body: `cmd_list` and `params` are the two
// inputs this tree can supply a pointer for but not a VALUE for, and inventing
// either would be the wrong-image class. A NULL for either is a REFUSAL with its
// own log line, so the missing input is visible in a boot log instead of hidden
// inside a literal that looks like a measurement.
//
// It refuses when the pass is not armed, without logging a second explanation -
// gfx_ao_report has already written the one line naming which of the four verdicts
// it was, and a second line would be a second account of one event.
//
// Returns whatever wp_gfx_dispatch returned, so the caller can distinguish
// "recorded" from "declined" without a second query.
BOOL wp_gfx_ao_dispatch(void* cmd_list, const struct WpGfxParams* params);

// The dispatch call site's counters, kept beside the resolver's and for the same
// reason: "the inputs resolved" and "a dispatch was recorded" are different
// questions, and a boot where the pass armed but never fired must not read like
// one where it never armed.
struct WpGfxAoDispatchTotals {
    u32 attempts;            // calls to wp_gfx_ao_dispatch
    u32 dispatched;          // that wp_gfx_dispatch accepted
    u32 refused;             // that it did not, for any reason
    u32 refused_lines;       // refusal lines actually WRITTEN (capped)
};
void wp_gfx_ao_dispatch_totals(struct WpGfxAoDispatchTotals* out);

void wp_gfx_ao_totals(struct WpGfxAoTotals* out);

// The whole observable state, for the selftest. Same reason as
// wp_gfx_census_state_save and wp_nameres_state_save: the suite runs IN-PROCESS
// inside the real game, and a test that leaves the AO pass armed behind ships a
// boot where the pass fires for real. This is not theoretical - arming is
// monotone and by design cannot be undone through the normal API.
struct WpGfxAoState {
    struct WpGfxAoArmed armed;
    struct WpGfxAoTotals t;
    // The DISPATCH counters ride along with the rest, and the reason is the same
    // one that put WpGfxAoTotals here: the census summary prints them, so a test
    // that moved them and did not put them back would ship a boot whose summary
    // reports dispatch attempts this module never made - and "the pass fired" is
    // the single most consequential number in the log. Before this field the
    // restore left all four moved, which is a silent leak from every test that
    // touches wp_gfx_ao_dispatch.
    struct WpGfxAoDispatchTotals d;
    u32 latch;               // 0/1
    u32 last_verdict;
    u32 verdict_logged;      // bitmap, one bit per verdict already announced
};
void wp_gfx_ao_state_save(struct WpGfxAoState* out);
void wp_gfx_ao_state_restore(const struct WpGfxAoState* in);

// TEST-ONLY: drive the resolver against INJECTED name bindings and census rows,
// with no hooks and no game. The two inputs the real resolver reads are passed
// in explicitly so every refusal case is reachable on a machine with no GPU -
// the same reason the bind-census tests drive gfx_bind_test_* rather than a hook.
//
// `names` is the live name->resource map the namebind hook would be holding:
// `name_count` entries of (name, resource). `entries` is the census table:
// `entry_count` rows. Both are COPIED into the test's own state and the real
// tables are untouched, so a test can never move a counter the shipped census
// summary reports.
struct WpGfxAoNameRow { const char* name; void* res; };
u32 wp_gfx_ao_test_resolve(const struct WpGfxAoNameRow* names, u32 name_count,
                           const struct WpGfxCensusEntry* entries,
                           u32 entry_count,
                           struct WpGfxAoArmed* out);

// ---- selftest ---------------------------------------------------------------
// This module's checks, called from the existing harness in src/selftest.cpp.
// Same contract as wp_selftest_run: returns the number of FAILURES and writes
// the number that ran to *ran, so the harness adds both to its own totals and
// build.sh's "summary == logged PASS lines" accounting stays exact.
i32 wp_d3d12_selftest_run(i32* ran);

// The CreateCommittedResource hook and the slot it forwards to, exposed so the
// selftest can pin the FORWARDING ORDER. Both were static until the 2026-10-02
// boot crash, which was a reordered parameter list that every arity check
// passed: the count was right and the order was not. These two symbols are what
// let a test see the order at all.
//
// The signature below is the SDK's (Windows Kits 10.0.26100.0 d3d12.h:9438) and
// is written out independently of the one in d3d12.cpp on purpose - a test that
// reused the production typedef would agree with it by construction and could
// never fail.
struct D3D12_HEAP_PROPERTIES;
struct D3D12_RESOURCE_DESC;
struct D3D12_CLEAR_VALUE;

typedef i32 HRESULT;
typedef HRESULT (__stdcall* WP_DEV_CREATECOMMITTED_HOOK_FN)(
    void* dev,
    const struct D3D12_HEAP_PROPERTIES* heap, u32 heap_flags,
    const struct D3D12_RESOURCE_DESC* desc, u32 initial_state,
    const struct D3D12_CLEAR_VALUE* clear,
    const struct WpGuid* riid, void** out);

HRESULT __stdcall gfx_hook_create_committed(void* dev,
    const struct D3D12_HEAP_PROPERTIES* heap, u32 heap_flags,
    const struct D3D12_RESOURCE_DESC* desc, u32 initial_state,
    const struct D3D12_CLEAR_VALUE* clear,
    const struct WpGuid* riid, void** out);
extern WP_DEV_CREATECOMMITTED_HOOK_FN g_real_create_committed;

// Wave 36. These two live HERE rather than in d3d12.cpp because the selftest has
// to drive a stub through the SAME declarations the dispatch path uses - a copy
// in the test would prove nothing about the real call shape.
//
// They return the handle BY VALUE. d3d12.h declares the method twice:
//
//     #if defined(_MSC_VER) || !defined(_WIN32)
//         virtual D3D12_CPU_DESCRIPTOR_HANDLE GetCPUDescriptorHandleForHeapStart(void) = 0;  // :5775
//     #else
//         virtual D3D12_CPU_DESCRIPTOR_HANDLE *GetCPUDescriptorHandleForHeapStart(
//             D3D12_CPU_DESCRIPTOR_HANDLE *RetVal) = 0;                                       // :5777
//     #endif
//
// build.sh builds -target x86_64-pc-windows-msvc, so :5775 is what the compiler
// sees and :5777 is dead text for us. Each handle is one SIZE_T - 8 bytes, size-
// asserted in d3d12.cpp - and the MSVC x64 ABI returns a struct of size 1/2/4/8
// IN RAX, with no hidden buffer at that size. Declared (heap, out) these matched
// the branch we do not compile; the callee ignored the pointer, the base handle
// kept its initialiser {ptr = 0}, and every descriptor in the pass was written
// from NULL.
//
// THE CONTRAST WITH GetDesc IS THE POINT: its 56-byte struct DOES take a hidden
// buffer, so that one needs the out-pointer. Eight bytes and fifty-six bytes are
// on opposite sides of the same threshold and the declarations read alike.
typedef struct D3D12_CPU_DESCRIPTOR_HANDLE (__stdcall* WP_HEAP_CPUH_FN)(void* heap);
typedef struct D3D12_GPU_DESCRIPTOR_HANDLE (__stdcall* WP_HEAP_GPUH_FN)(void* heap);

// Wave 36, continued. The GTAO/SSS call chain lived entirely in d3d12.cpp, which
// put it out of reach of the selftest for the same reason the two accessors above
// did - and that reason was written down when the accessors moved, then not acted
// on for the eight remaining calls. The pass had ten typed entry points and no way
// to exercise any of them in a build.
//
// They are here now, for the reason above: a stub driven through THESE declarations
// is the only thing that can show the dispatch path calls what it claims to call.
// A copy in the test would prove nothing about the real call shape.
//
// MOVED IN ONE PIECE. A partial move leaves the suite able to reach the calls it
// happens to like and blind to the rest, and it goes green either way.
//
// DEVICE SIDE - ID3D12Device slots 11 (CreateComputePipelineState), 14
// (CreateDescriptorHeap), 15 (GetDescriptorHandleIncrementSize) and 16
// (CreateRootSignature). Indices are the WP_IDX_* macros in
// src/generated/w27_vtable_index.h; they are not repeated here as literals.
//
// CORRECTED 2026-10-05: this line read "slots 8 (CreateRootSignature)". Slot 8 is
// CreateCommandQueue. 16 is CreateRootSignature, and G30 compiles that macro
// against the SDK every build - so the prose, not the code, was the defect. It is
// kept in the record because a slot number written in a comment is read by
// people who do not run the gate, and this one was wrong for several waves.
typedef HRESULT (__stdcall* WP_DEV_CREATEROOTSIG_FN)(void* dev, u32 node_mask,
    const void* blob, usize blob_size, const WpGuid* riid, void** out);
typedef HRESULT (__stdcall* WP_DEV_CREATECOMPUTEPSO_FN)(void* dev,
    const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* desc, const WpGuid* riid, void** out);
typedef void* (__stdcall* WP_DEV_CREATEDESCHEAP_FN)(void* dev,
    const struct D3D12_DESCRIPTOR_HEAP_DESC* desc, const WpGuid* riid, void** out);
typedef u32 (__stdcall* WP_DEV_DESCHINCREMENT_FN)(void* dev, u32 heap_type);

// COMMAND-LIST SIDE - ID3D12GraphicsCommandList. The setters take the heap, PSO,
// root-signature, table and CBV this pass binds, then Dispatch issues it.
//
// WP_CL_DISPATCH_FN IS THE ONE THAT NEEDS A TEST MOST. It is the last call in the
// pass and the only one with no out-parameter to betray a mistake: three u32
// threadgroup counts reach the driver in RCX, RDX and R8. Drop the trailing z and
// nothing shifts, nothing errors, and the pass silently dispatches one slice short
// - a wrong frame rather than a crash, which is the failure a boot cannot show you.
typedef void (__stdcall* WP_CL_SETHEAPS_FN)(void* cl, u32 n, void* const* heaps);
typedef void (__stdcall* WP_CL_SETPSO_FN)(void* cl, void* pso);
typedef void (__stdcall* WP_CL_SETCSRS_FN)(void* cl, void* rs);
typedef void (__stdcall* WP_CL_SETTABLE_FN)(void* cl, u32 index, void* gpu_base);
typedef void (__stdcall* WP_CL_SETCBV_FN)(void* cl, u32 index, void* gpu);
typedef void (__stdcall* WP_CL_DISPATCH_FN)(void* cl, u32 x, u32 y, u32 z);

// Wave 36. The two DXIL blobs are `static const` in d3d12.cpp ON PURPOSE - one copy
// per translation unit, no externs, no link-time symbol - and that same linkage
// hid them from the selftest. The harness could prove CreateComputePipelineState's
// CALL SHAPE while never proving that real bytecode reaches it, which is the half
// that matters: d3d12.cpp:22-30 says a pass running against the wrong bytecode is
// worse than no pass, and a NULL pShaderBytecode produces a wrong frame rather than
// an error.
//
// This exposes the ADDRESS RANGE and nothing else. That is deliberately less than
// making the arrays extern: the harness needs to prove a pointer LANDS INSIDE a
// real blob, not to read one, and widening the linkage to get that would undo the
// property the static declaration exists to provide.
//
// which: 0 = the GTAO blob, 1 = the SSS blob. Out-params are written only when
// non-NULL, and an unknown `which` zeroes both rather than leaving the previous
// caller's values in place.
void wp_gfx_dxil_blob_range(u32 which, const u8** out_ptr, u32* out_size);

// Wave 36, and this one exists because the harness's own limit was named rather
// than glossed. test_gtao_chain_shapes was building its own
// D3D12_COMPUTE_PIPELINE_STATE_DESC from the blob accessor and asserting on that
// - which proves the blob is real, reachable and a desc carrying it survives the
// call. It does NOT prove gfx_make_pso builds the desc that way. That function
// was `static` and untested, so changing its `pso.CS.pShaderBytecode = dxil` to
// `= WP_NULL` would have left every one of those checks green.
//
// Exposing it lets the harness call the REAL constructor through the stub and
// assert on the desc the real function produced. That is the difference between
// testing the assembly and testing a copy of the assembly.
//
// dev is a device whose CreateComputePipelineState slot the harness controls;
// rs is passed straight through into pRootSignature. Returns WP_NULL and logs on
// any refusal, exactly as it did before this declaration existed.
void* gfx_make_pso(void* dev, void* rs, const u8* dxil, u32 size);

// ---- the bind-time census, exposed for the selftest --------------------------
// The same argument as every other seam in this file: these functions only ever run
// inside a hook body, and a pure-function test cannot reach a branch that only runs
// inside a hook. The 2026-10-02 crash shipped behind 407 passing selftests and a
// green gate run for exactly that reason - nothing called the path.
//
// So the harness drives the REAL resolution with synthetic heaps and handles, and
// no D3D12 device, no driver and no d3d12.dll are involved: a heap record is a plain
// struct this module fills in, and a descriptor handle is a number.

// Installs a heap record directly, bypassing the CreateDescriptorHeap hook and the
// heap's own CPU-base accessor. This is what lets the test supply a KNOWN base and
// count with no foreign object to call.
//
// Test-only, and it can be wrong in a way production cannot - which is why it is not
// used by the hook: production derives these numbers from the driver. Its value is
// that a test can place a handle exactly on a boundary (base, base+stride,
// base+num*stride) and check what the bounds check does there.
BOOL gfx_bind_test_heap(void* heap, usize cpu_base, u32 num, u32 type, u32 stride);

// Turns a handle into its recorded (resource, view_format, kind). The function the
// census's whole correctness rests on, so it is the one the test drives rather than
// a reimplementation of it. `out_index` receives the descriptor index.
BOOL gfx_bind_test_resolve(usize handle, struct WpGfxDescEntry* out, u32* out_index);

// The bind-time census record itself: resolves, bounds-checks and publishes through
// the EXISTING wp_gfx_census_publish. Returns WP_TRUE when a census row was written
// or updated, WP_FALSE on any refusal - so a test can assert that a refusal wrote
// NOTHING rather than inferring it from the absence of a log line.
BOOL gfx_bind_test_record(usize handle, u32 slot, u32 nrtv);

// The counters the bind path moves, so the test can assert a refusal is COUNTED and
// then put every one of them back. In-process inside the real game, so a counter
// left moved becomes a wrong number in the shipped census summary.
struct WpGfxBindTotals {
    u32 omset_calls;
    u32 setheaps_calls;
    u32 resolved;
    u32 refused;
    u32 heaps;
    u32 desc_entries;
};
void wp_gfx_bind_totals(struct WpGfxBindTotals* out);
void wp_gfx_bind_restore(const struct WpGfxBindTotals* s);

// Test-only: drop every heap and descriptor-association record this module holds.
// The harness fills both with synthetic entries and must leave the live tables as
// it found them, or it ships a census in which the engine's own descriptors have
// been overwritten by the test's.
void wp_gfx_bind_reset_tables(void);

// ===========================================================================
// ENGINE-LEVEL PASS CAPTURE: what the ENGINE creates, read at its own call
// sites. CAPTURE ONLY - nothing here substitutes, and nothing here may.
//
// WHY IT IS CAPTURE-ONLY, stated once so a later reader does not have to infer
// it: the approach this replaces injected a compute dispatch into the engine's
// own command list. ID3D12GraphicsCommandList has ZERO state getters, so that
// route either clobbers engine state or faults. The route taken here is the one
// that works - intercept the ENGINE'S OWN pipeline creation, so the engine
// dispatches our pass with its own resource states, descriptor heaps and frame
// position. Substitution is a separate slice and must not appear here.
//
// ---------------------------------------------------------------------------
// WHAT CreateRootSignature ACTUALLY RECEIVES - READ THIS BEFORE USING THE
// PARAMETER FIELDS BELOW. It is the one place this section departs from the
// brief it was written to, and it departs because the SDK says so.
//
// [FACT] Windows Kits 10.0.26100.0 um/d3d12.h:9047:
//
//     virtual HRESULT STDMETHODCALLTYPE CreateRootSignature(
//         _In_  UINT nodeMask,
//         _In_reads_(blobLengthInBytes)  const void *pBlobWithRootSignature,
//         _In_  SIZE_T blobLengthInBytes,
//         _In_  REFIID riid,
//         _COM_Outptr_ void **ppRootSignature) = 0;
//
// It takes an ALREADY-SERIALIZED blob, not a D3D12_ROOT_SIGNATURE_DESC. There
// is no pParameters array at this boundary, therefore no per-parameter type,
// descriptor count, base register, visibility or flags to read. Those are
// reachable only from a desc, and the device API never shows one.
//
// WHAT WAS CONSIDERED AND REJECTED, because the alternative looks attractive
// and is wrong:
//
//   * Parse the serialized-root-signature part of the blob. That WOULD recover
//     the layout, and the blocker is no longer that the format is unknown. It is
//     not unknown: see the CORRECTION below, measured on this machine against
//     Microsoft's own serializer. The reader is simply not written yet, and
//     writing one from the specification and calling the result "measured" is
//     the fabrication this repo exists to refuse.
//   * Call ID3D12RootSignature::GetRootSignatureBlob. There is no WP_IDX_*
//     macro for that interface (generated/w27_vtable_index.h covers only the
//     interfaces WPatch interposes), so it would mean a hand-typed slot index -
//     forbidden by gate G3b, and for good reason.
//
// CORRECTION 2026-10-05: the sentence this paragraph replaced called it "a
// MEASURED statement about the API rather than a missing feature". THAT WAS
// WRONG, and wrong in the direction that mattered. The API DOES expose the
// layout - through the blob it was handed. What was missing was a READER in this
// module, which is a missing feature; calling it an API limit would have closed
// the very question the capture exists to reopen.
//
// So the flag stays set today, because src/dxil/ has no RTS0 reader yet, and it
// is cleared the moment one exists. The container facts ARE measured and ARE
// recorded: they identify the root signature, and they are what a substitution
// slice keys on.
// ===========================================================================

// The DXBC container header. [FACT] LLVM's DXContainer.html and
// microsoft/DirectXShaderCompiler include/dxc/DxilContainer/DxilContainer.h:
//   0x00 magic[4] "DXBC" | 0x04 digest[16] | 0x14 Version (u16 major, u16
//   minor) | 0x18 ContainerSizeInBytes | 0x1C PartCount | 0x20 PartOffset[]
// NOTE that the magic is DXBC even for a DXIL container - they share it - so the
//
// [2026-10-05 CONFIRMED ON THIS MACHINE, not merely cited] tools/rootsig_oracle.cpp
// calls D3D12SerializeRootSignature - a pure function in d3d12.dll, needing no
// device, adapter or GPU - and its output agrees with the layout above field for
// field. gtao.dxil: ContainerSizeInBytes at 0x18 = 0x2174 = 8564, the file's exact
// size; PartCount at 0x1C = 7, yielding SFI0/ISG1/OSG1/PSV0/STAT/HASH/DXIL.
// sss.dxil: 0x4734 = 18228, also exact. The serialized root signature: size 216,
// PartCount 1.
//
// THE FOURCC IS 'RTS0', AND THIS FILE PREVIOUSLY SAID 'SHDR'. That correction was
// itself wrong about half of what it claimed, so BOTH notes stand here: the one
// below and the second measurement further down. The second supersedes the first.
// Neither is deleted, because a reader who finds only one of them believes it -
// and the first one alone would have them refusing every blob this runtime emits.
//
// WHY THAT WAS WORTH MEASURING RATHER THAN READING. The commonly-cited layout
// WITHOUT the version and size fields - magic, digest, PartCount, PartOffset[] -
// reads PartCount from 0x14, which holds Version. On a 7-part DXIL container
// Version is 1, so such a reader sees exactly ONE part, 'SFI0', and never finds
// 'DXIL': a silent wrong answer, not a refusal. On the one-part root-signature
// container it reads 1, is accidentally right, then reads offsets[0] from 0x18
// where ContainerSizeInBytes lives - 216, the end of a 216-byte blob - and is
// caught. The single-part case HIDES the mistake and the multi-part case does not,
// which is why one-part-only testing would have shipped a parser that silently
// mis-reads every DXIL container the module also parses.
//
//
// [2026-10-05, SECOND MEASUREMENT - the first note here was wrong twice] A reader
// written to the SHDR brief would ALSO miss a 1.1 blob the engine produced,
// because BOTH versions carry 'RTS0' when they come out of d3d12.dll:
//
//   D3D12SerializeRootSignature         1.0 -> 108 bytes, part[0] = RTS0
//   D3D12SerializeVersionedRootSignature 1.0 -> 108 bytes, part[0] = RTS0
//   D3D12SerializeVersionedRootSignature 1.1 -> 112 bytes, part[0] = RTS0
//
// Identical container version (major 1, minor 0 at 0x14/0x16) in all three. The
// four extra bytes in the 1.1 blob are the per-range Flags word that
// D3D12_DESCRIPTOR_RANGE1 adds and D3D12_DESCRIPTOR_RANGE does not have - which
// is the entire reason 1.1 exists. 'SHDR' is what the DXC COMPILER emits for
// 1.1, not what this runtime's serializer emits. Both are true and they are
// different producers, so a reader that accepts only SHDR is wrong about
// anything d3d12.dll hands it.
//
// WHY D3D12SerializeRootSignature REFUSES 1.1, now with its own words. Its 4th
// parameter is ID3DBlob** ppErrorBlob - the compiler's error text - and passing
// NULL there throws that away. Requesting it returns:
//
//     D3DSerializeRootSignature: unsupported root signature version (2)
//
// so it is a stated limitation of THAT EXPORT, not a property of root signatures
// and not a probe artifact - the sibling Versioned export produces 1.1 fine.
// The earlier note in this file called it a probe artifact risk and declined to
// claim it either way; that caution was right and it has now been settled.
//
// WHICH VERSION THE ENGINE PASSES is still unknown, and answering that is exactly
// what the CreateRootSignature capture is for. Until a boot answers it, a reader
// that accepts 'RTS0' at EITHER version is correct for anything this runtime emits,
// so acceptance is NOT gated on the version being 1.0.
//
// 'SHDR' IS NOT SPECIAL-CASED FOR THE ENGINE'S BECAUSE. It is what the DXC
// compiler emits for 1.1 - a different producer - and the reader accepts it
// because that producer exists, not as a guess about d3d12.dll. No branch is added
// on the strength of a fourcc this runtime never emits.
//
// WHICH MEANS THE UNSUPPORTED-VERSION REFUSAL MUST CARRY THE NUMBER. "The root
// signature version is unsupported" is not an answer a reader can act on; the same
// sentence naming the version it actually saw is, and the engine's version is
// genuinely unknown until a boot. So the version word is read back out of the blob
// for that one refusal and printed. The blob's own CONTAINER version cannot stand in
// for it: all three measured blobs are 1.0 there, including the 1.1 one.
#define WP_DXBC_HEADER_BYTES 32u

struct WpDxbcInfo {
    u32 container_size;      // header field @0x18
    u32 part_count;          // header field @0x1C
    u16 version_major;       // header field @0x14, low half
    u16 version_minor;       // header field @0x14, high half
};

// Pure, allocation-free, no globals: the header read the selftest drives
// directly. WP_FALSE for a short blob, a wrong magic, or a header whose own
// ContainerSizeInBytes / PartCount cannot be consistent with `size` - each of
// which is a REFUSAL with its own counter rather than a value guessed at.
BOOL wp_dxbc_header(const u8* blob, u32 size, struct WpDxbcInfo* out);

// ---- THE MEASURED LAYOUT --------------------------------------------------
//
// THE SERIALIZED BLOB IS NOW READ. wp_rootsig_parse_layout locates the
// signature part ("RTS0" or "SHDR") inside the container the engine passed
// and fills a WpRootSigInfo from it. On success WP_RSP_F_LAYOUT_UNAVAILABLE is
// NOT set and param_count is the blob's own NumParameters; on refusal the flag
// IS set, param_count stays 0, and `refusal` carries the parser's own
// distinct code - so "the layout is not available" now means "the parser
// refused", and never "nobody looked".
//
// WHY THE PARSER ITSELF LIVES IN src/dxil/. It is pure, allocation-free and
// has no dependency on this module, so it is testable with no device, no
// driver and no d3d12.dll, and the version-dependent payload sizes it reads
// are cited where they are defined rather than restated here. The full layout
// - every descriptor range, every static sampler - is available through
// wp_rootsig_layout_read; WpRootSigInfo is the projection the census and the
// substitution decision need, not the whole truth.
BOOL wp_rootsig_parse_layout(const u8* blob, u32 size, struct WpRootSigInfo* out,
                             u32* refusal);

// The full layout, as the parser measured it. Same blob, same rules, no
// projection and no loss: this is what a substitution must compare when a
// record carries WP_RSP_F_RANGES_SUMMARY. Returns WP_FALSE and sets *refusal on
// a refusal, exactly as wp_rootsig_parse_layout does.
BOOL wp_rootsig_layout_read(const u8* blob, u32 size,
                            struct WpRootSigLayout* out, u32* refusal);

// Stable text for a layout refusal. Never NULL, never a shared string, and a
// catch-all for any code outside the enumeration - which is what the selftest
// asserts pairwise-distinct.
const char* wp_rootsig_parse_refusal_name(u32 refusal);

// How many times each layout refusal has fired. ALWAYS MOVED, never merely
// logged: the census summary's per-reason rows read these, and a refused
// capture that reported zero is the 2026-10-01 defect all over again.
u32 wp_rootsig_parse_refusal_count(u32 code);
// THE DXIL IDENTIFICATION RECORD IS NOT DECLARED HERE, and its absence is
// deliberate. `struct WpDxilInfo` and `wp_dxil_identify` belong to
// src/dxil/dxil_container.h, which is self-contained (it includes only
// ../wpatch.h) and owns the type. Two definitions of one tag across translation
// units are an ODR violation whose symptom - a field read at the wrong offset -
// is invisible in review and fatal in the game, and that header says so at the
// top of its own file. This header used to carry a copy; it does not, and the
// only place in this module that calls the parser includes that header instead.
#define WP_ROOTSIG_MAX_PARAMS 16u

enum {
    // SET ONLY WHEN THE LAYOUT PARSER REFUSED, and NOT when the API withheld it.
    // The device API hands over a serialized blob, and the layout IS in it - the
    // CreateRootSignature capture reads it through wp_rootsig_parse_layout, so a
    // record that arrives without this flag carries the engine's own
    // NumParameters and every parameter's type, register, register space,
    // visibility and count. With it set, the layout was NOT read, and the
    // parser's own distinct code says why (counted by
    // wp_rootsig_parse_refusal_count, named by wp_rootsig_parse_refusal_name) -
    // so "the layout is unavailable" means "this module declined", never
    // "nobody looked".
    //
    // KEPT SET ON EVERY OTHER REFUSAL PATH TOO, including a faulted read. A
    // record is built before anything is known about the blob, so the default is
    // absence and the flag is cleared only by a parse that succeeded. That is
    // the safe direction: a field silently keeping its default would read as a
    // measurement, and param_count 0 with no flag would read as "this root
    // signature declares nothing", which is a false claim about the engine.
    WP_RSP_F_LAYOUT_UNAVAILABLE = 0x1u,
    // param_count was clamped to WP_ROOTSIG_MAX_PARAMS.
    WP_RSP_F_PARAM_OVERFLOW      = 0x2u,
    // AT LEAST ONE DESCRIPTOR TABLE CARRIES MORE THAN ONE RANGE, so the
    // per-parameter register and count fields below are that table's FIRST
    // RANGE only, and a field-by-field comparison of two WpRootSigInfo
    // records is NOT by itself a statement that the two signatures bind the
    // same descriptors. A substitution that needs that statement reads the
    // ranges through wp_rootsig_layout_read instead.
    //
    // Set rather than not set, because the failure it prevents is the exact
    // one this record exists to prevent: a three-descriptor table read as a
    // one-descriptor one, which is a wrong frame rather than an error.
    WP_RSP_F_RANGES_SUMMARY     = 0x4u
};

struct WpRootSigParam {
    u32 type;                 // D3D12_ROOT_PARAMETER_TYPE, verbatim
    u32 count;                // descriptor count / 32-bit constant count
    // NAMED base_register, NOT `register`. The shared interface specified
    // `register`, which is a C++ storage-class keyword and cannot be a member
    // name - the type as specified does not compile. The field carries exactly
    // the value the specification asked for.
    u32 base_register;        // base shader register
    u32 visibility;           // D3D12_SHADER_VISIBILITY, verbatim
    u32 flags;                // WP_RSP_F_* summary of this parameter
    // REGISTER SPACE, which the agreed prefix had no field for and which decides
    // where a descriptor physically lands as much as the register does: t7 in
    // space 0 and t7 in space 1 are different resources. Two signatures that
    // differ only here are different binding contracts.
    u32 register_space;
    // For D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, how many
    // D3D12_DESCRIPTOR_RANGE records the blob carries. range_count > 1 means
    // `count`, `base_register` and `register_space` above describe the FIRST
    // range only, and WP_RSP_F_RANGES_SUMMARY is set on the record. 0 for every
    // other parameter type, which is what a table-less parameter reads as.
    u32 range_count;
};

struct WpRootSigInfo {
    u32 param_count;
    struct WpRootSigParam params[WP_ROOTSIG_MAX_PARAMS];
    // ---- extension, after the agreed prefix, so a reader written against the
    // agreed prefix keeps its offset for param_count ----
    u32 layout_flags;         // WP_RSP_F_*
    u32 blob_size;            // bytes the engine passed as pBlobWithRootSignature
    u32 part_count;           // container PartCount
    u16 version_major;
    u16 version_minor;
    u8  magic[4];             // measured "DXBC" when the container was accepted
    u8  sha8[8];              // digest of the whole serialized blob
};

// EVERY REFUSAL GETS ITS OWN CODE AND ITS OWN NAME. There is no generic
// "failed": a refusal path loses one feature, and a generic line cannot say
// which. wp_rootsig_refuse_name is pure and is what the selftest asserts
// pairwise-distinct.
enum {
    WP_ROOTSIG_REFUSE_NONE = 0,
    WP_ROOTSIG_REFUSE_NO_ORIGINAL,   // no original entry point was ever stored
    WP_ROOTSIG_REFUSE_CALL_FAILED,   // the engine's CreateRootSignature failed
    WP_ROOTSIG_REFUSE_NULL_OBJECT,   // it succeeded but wrote no interface pointer
    WP_ROOTSIG_REFUSE_NO_BLOB,       // pBlobWithRootSignature was NULL or zero-length
    WP_ROOTSIG_REFUSE_SHORT,         // shorter than the 32-byte container header
    WP_ROOTSIG_REFUSE_MAGIC,         // not a DXBC container
    WP_ROOTSIG_REFUSE_HEADER,        // header fields disagree with the size
    WP_ROOTSIG_REFUSE_PART_OFFSETS,  // a part offset lies outside the container
    WP_ROOTSIG_REFUSE_FAULT,         // the capture faulted; the barrier caught it
    WP_ROOTSIG_REFUSE_COUNT
};
const char* wp_rootsig_refuse_name(u32 code);

struct WpPsoInfo {
    void* root_signature;     // desc->pRootSignature, verbatim
    u32   blob_size;          // desc->CS.BytecodeLength
    u32   node_mask;          // desc->NodeMask
    u32   pso_flags;          // desc->Flags
    u32   cached_blob_size;   // desc->CachedPSO.CachedBlobSizeInBytes
    BOOL  have_cached_blob;
    u32   shader_kind;        // from wp_dxil_identify; Compute == 5
    u32   part_count;
    u16   version_major;
    u16   version_minor;
    // THE SUBSTITUTION IDENTITY, AND THE RULE A SUBSTITUTION SLICE MUST OBEY.
    //
    // This is the whole point of the record: two compute shaders differ by this
    // string and by nothing else a caller can see. A later slice that decides to
    // substitute MUST compare it for EXACT EQUALITY over the whole NUL-terminated
    // name. Containment is not acceptable here - it also accepts "GTAOMain2",
    // "NotGTAO" and "GTAODepth", and a shader substituted against a name it is
    // not renders the wrong image with nothing in any log to say so.
    //
    // EQUALITY IS SAFE BECAUSE THE PARSER REFUSES ANYTHING ELSE. wp_dxil_identify
    // requires a recovered entry point to be a PURE C IDENTIFIER - ASCII letters,
    // digits and underscore, not starting with a digit - and returns
    // WP_DXIL_ENTRY_NAME_NOT_IDENT with have_entry left FALSE otherwise. A
    // decorated form ("main.hlsl", "C:/foo/bar.hlsl") therefore never arrives to
    // be compared at all.
    //
    // THE TWO RULES ARE COUPLED, and this is the sentence to carry into the next
    // slice: if the parser's identifier check is ever relaxed so decorated names
    // can come back, the exact-equality predicate becomes the ONLY thing standing
    // between a decorated name and a substitution decision. Relax them together,
    // never one without the other - relaxing the check alone turns a refusal into
    // a silently wrong name. The selftest capture_pso_the_recovered_entry_point_
    // is_a_bare_identifier pins the precondition from this side.
    char  entry_point[64];
    u8    magic[4];
    u8    sha8[8];
};

enum {
    WP_PSO_REFUSE_NONE = 0,
    WP_PSO_REFUSE_NO_ORIGINAL,
    WP_PSO_REFUSE_CALL_FAILED,
    WP_PSO_REFUSE_NULL_OBJECT,
    WP_PSO_REFUSE_NULL_DESC,
    WP_PSO_REFUSE_NULL_BYTECODE,
    WP_PSO_REFUSE_SHORT,
    WP_PSO_REFUSE_MAGIC,
    WP_PSO_REFUSE_PARSE,      // the container magic was right and it still did not parse
    WP_PSO_REFUSE_FAULT,
    WP_PSO_REFUSE_COUNT
};
const char* wp_pso_refuse_name(u32 code);

// ---- the record/get pairs ----------------------------------------------------
// Record is keyed by the interface pointer the driver returned, because that is
// the only identity the engine itself ever uses: D3D12_COMPUTE_PIPELINE_STATE_DESC
// carries `pRootSignature`, not anything that indexes this module's tables.
// wp_rootsig_get returns the MOST RECENT record, which is the one the census
// summary reports and the one a substitution decision starts from.
void wp_rootsig_record(const struct WpRootSigInfo* sig, void* returned_root_sig);
BOOL wp_rootsig_get(struct WpRootSigInfo* out);
BOOL wp_rootsig_find(void* root_sig, struct WpRootSigInfo* out);

// THE INDEXED WALK, for the census summary. wp_rootsig_find answers "what was
// this root signature" and needs a key this module only learns by hooking a call;
// it cannot answer "list every layout you captured", which is what the summary
// needs and what makes a captured-but-unread layout recoverable at all. See the
// definition for why a NULL slot is skipped rather than treated as the end.
//
// WP_FALSE for an index past the end, and for an empty slot - so the caller
// counts the successful ones rather than assuming contiguity.
BOOL wp_rootsig_at(u32 index, struct WpRootSigInfo* out);
void wp_pso_record_compute(const u8* blob, u32 size, const void* desc,
                           void* returned_pso);
BOOL wp_pso_find(void* pso, struct WpPsoInfo* out);

// THE INDEXED WALK, for the census join. wp_pso_find needs a pipeline pointer
// this module only learns by hooking a call, so it cannot enumerate; and the
// join that tells a reader WHICH root signature belongs to WHICH shader - the
// step that makes a replacement shader authorable - needs every held record.
// WP_FALSE past the end and for an empty slot, so callers count successes rather
// than assuming contiguity. See wp_rootsig_at for why a hole is not the end.
BOOL wp_pso_at(u32 index, struct WpPsoInfo* out);

u32 wp_rootsig_count(void);      // records currently held
// INVOCATIONS, not successes. A hook that never fires and a hook that fires and
// always refuses print the same captured count and demand opposite next steps,
// and only this one tells them apart - the same rule the "OMSetRenderTargets
// SUSPENDED" wording follows.
u32 wp_rootsig_seen(void);       // CreateRootSignature calls that reached the hook
u32 wp_pso_seen(void);           // CreateComputePipelineState calls that reached it
u32 wp_rootsig_captured(void);   // successful captures, monotonic
u32 wp_pso_count(void);          // records currently held
// Captures LOST to a full table. A dropped record is not a capture, and the
// 2026-10-01 census summary - which described 614,607 refusals with a count of 0
// - is what this counter exists so that class cannot recur unnoticed.
u32 wp_rootsig_dropped(void);
u32 wp_pso_dropped(void);

// LOG-VOLUME ACCOUNTING, because the two refusal lines most likely to fire once
// per pipeline are exactly the two an engine with thousands of PSOs produces,
// and an unbounded instrument is a defect even when it is correct.
//
//   * wp_pso_inplace_count - containers larger than one scratch buffer, handed
//     to the parser IN PLACE rather than refused. Refusing would lose a shader we
//     could have named; a truncated copy would produce a confidently wrong entry
//     point. Both are worse than reading the engine's own bytes.
//   * wp_capture_refuse_suppressed - refusal detail lines that were counted but
//     NOT written, because the reason had already been written its cap. THE COUNT
//     ALWAYS MOVES; ONLY THE WRITING IS CAPPED. A reader who counts log lines
//     must never be told those lines ARE the count.
u32 wp_pso_inplace_count(void);
u32 wp_capture_refuse_suppressed(void);
// Detail lines written-or-eligible per refusal reason, indexed over the rootsig
// and pso tables together (0..WP_ROOTSIG_REFUSE_COUNT-1 root-signature, from
// there compute-PSO). Exposed so the cap arithmetic is OBSERVABLE: a cap a test
// cannot read is a cap that can be wrong silently.
u32 wp_capture_refuse_log_count(u32 code);

// The three counters the shared interface names. wp_pso_substitute_count is
// STRUCTURALLY ZERO for this whole slice and stays declared, because a reader
// told "there is no substitution here" only by reading the source is a reader
// who will assume there is one in the next revision.
u32 wp_pso_compute_count(void);
u32 wp_pso_substitute_count(void);
u32 wp_pso_refuse_count(void);

// Per-reason refusal counters, so the census summary can print one status row
// per refusal TYPE rather than one aggregate number that hides which of them
// fired.
u32 wp_rootsig_refuse_count(u32 code);
u32 wp_pso_refuse_count_at(u32 code);

// The whole observable state, for the selftest. wp_d3d12_selftest_run executes
// IN-PROCESS inside the real game, so whatever a test leaves behind is what the
// shipped census summary reports - a test that poisons the thing it tests is
// worse than no test.
struct WpD3d12CaptureState {
    u32 rootsig_records;
    u32 rootsig_seen;
    u32 rootsig_refusals[WP_ROOTSIG_REFUSE_COUNT];
    u32 pso_records;
    u32 pso_compute;
    u32 pso_substitute;
    u32 pso_refusals[WP_PSO_REFUSE_COUNT];
    // The LOG-VOLUME counters live here too, and they must: a selftest drives
    // every refusal path, and a cap left at its ceiling would silently suppress
    // the next test's lines - which is a test that stops proving anything rather
    // than one that fails.
    u32 pso_inplace;
    u32 refuse_logged[WP_ROOTSIG_REFUSE_COUNT + WP_PSO_REFUSE_COUNT];
};
void wp_d3d12_capture_state_save(struct WpD3d12CaptureState* out);
void wp_d3d12_capture_state_restore(const struct WpD3d12CaptureState* in);
// Drops every table entry, so a test that fills them cannot leave synthetic rows
// in a shipped census.
void wp_d3d12_capture_reset_tables(void);

// ---- the two hooks, and the slots they forward to ---------------------------
// Both are plain declarations rather than WP_*_FN typedefs ON PURPOSE: the
// signature typedefs they forward through already exist and are pinned against
// the SDK by gate G34 (tools/w27_sig_oracle.cpp:96-97). Introducing a second
// spelling of either one would be a second thing to drift.
//
// CreateRootSignature is slot 16 and CreateComputePipelineState is slot 11 in
// src/generated/w27_vtable_index.h. Slot 8 is CreateCommandQueue; a brief that
// calls CreateRootSignature slot 8 has confused the two, and the generated
// header is the authority.
extern WP_DEV_CREATEROOTSIG_FN   g_real_create_rootsig;
extern WP_DEV_CREATECOMPUTEPSO_FN g_real_create_compute_pso;

HRESULT __stdcall gfx_hook_create_rootsig(void* dev, u32 node_mask,
    const void* blob, usize blob_size, const WpGuid* riid, void** out);
HRESULT __stdcall gfx_hook_create_compute_pso(void* dev,
    const struct D3D12_COMPUTE_PIPELINE_STATE_DESC* desc,
    const WpGuid* riid, void** out);

#ifdef __cplusplus
}
#endif

#endif // WPATCH_D3D12_H