/* W27 vtable oracle - ask the compiler, do not parse text.
 *
 * WHY THIS EXISTS
 * ---------------
 * 2026-10-01: two hand-written regex parsers over the SDK headers agreed with
 * each other on a WRONG slot count. Both walked the same bytes with the same
 * blind spot - the `#if !defined(_WIN32) / #else / #endif` COM double
 * declaration, which spells ONE method twice because C++ cannot overload on
 * return type (the _WIN32 branch takes the result as an out-parameter and
 * returns a pointer to it) - so they invented a phantom slot, shifted every
 * later index, and their agreement read as confirmation. Parser-vs-parser
 * agreement is not evidence. A parser cannot rule out a class of parser bug.
 *
 * The compiler can, because it actually lays the structs out. This TU includes
 * the real SDK headers and reports what the compiler sees:
 *
 *     sizeof(Vtbl) / sizeof(void*)            -> validates WP_VT_*_TOTAL
 *     offsetof(Vtbl, Method) / sizeof(void*)  -> validates each WP_IDX_*
 *
 * The second form is not optional. A sizeof-only oracle confirms the struct has
 * N entries while leaving every index inside it regex-derived - so a header
 * correct in length and wrong in position would sail straight through. The
 * defect this project actually suffered was a plausible-looking table with
 * entries shifted, so position is the thing that has to be measured.
 *
 * WHY THIS IS C AND NOT C++
 * -----------------------
 * The *Vtbl structs are declared by d3d12.h ONLY on its C-style-interface
 * path, guarded by:
 *
 *     #if defined(_MSC_VER) || !defined(_WIN32)
 *         ... C++ interface: a real class, virtual methods, no Vtbl struct
 *     #else   (the SDK labels this branch "C style interface")
 *         typedef struct ID3D12DeviceVtbl { ... } ID3D12DeviceVtbl;
 *
 * Targeting Windows with a non-MSVC compiler (clang, which is what build.sh
 * uses) takes the #else branch ONLY when the translation unit is C. Compiled
 * as C++ the identifiers simply do not exist - `ID3D12DeviceVtbl` is
 * undeclared and the C++ interface is the only declaration. So this file must
 * be compiled with `-xc`. That is a real constraint, not a stylistic choice,
 * and it is why tools/w27_vtbl_oracle.py drives clang in C mode.
 *
 * tools/w27_vtbl_oracle.py compiles and runs this, compares every line against
 * src/generated/w27_vtable_index.h, and REQUIRES a line for every WP_IDX_*
 * macro it finds there. A macro with no line here fails the gate rather than
 * escaping unchecked - that is what stops coverage decaying as macros are
 * added.
 */

#include <stddef.h>
#include <stdio.h>

#include <d3d10.h>
#include <d3d12.h>

/* Every entry of a COM vtbl is a function pointer of the same size, so both
 * the struct size and each member's offset are exact multiples of
 * sizeof(void *). */
#define WP_SLOTS(T) ((unsigned)(sizeof(T) / sizeof(void *)))
#define WP_SLOT_OF(T, M) ((unsigned)(offsetof(T, M) / sizeof(void *)))

#define WP_EMIT_TOTAL(T) \
  printf("WP_VTBL_TOTAL %s %u\n", #T, WP_SLOTS(T))

/* The macro name is spelled exactly as it is in w27_vtable_index.h so the
 * checker can require a 1:1 correspondence rather than pattern-matching. */
#define WP_EMIT_IDX(MACRO, T, M) \
  printf("WP_VTBL_IDX %s %u\n", MACRO, WP_SLOT_OF(T, M))

int main(void) {
  /* ---- struct sizes: the WP_VT_*_TOTAL values ---- */
  WP_EMIT_TOTAL(ID3D12DeviceVtbl);
  WP_EMIT_TOTAL(ID3D12CommandQueueVtbl);
  WP_EMIT_TOTAL(ID3D12GraphicsCommandListVtbl);
  WP_EMIT_TOTAL(ID3D12ResourceVtbl);
  WP_EMIT_TOTAL(ID3D12DescriptorHeapVtbl);
  WP_EMIT_TOTAL(ID3D10BlobVtbl);

  /* ---- per-method offsets: every WP_IDX_* value ---- */
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_GETNODECOUNT", ID3D12DeviceVtbl, GetNodeCount);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATECOMMANDQUEUE", ID3D12DeviceVtbl, CreateCommandQueue);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATECOMMANDALLOCATOR", ID3D12DeviceVtbl, CreateCommandAllocator);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATEGRAPHICSPIPELINESTATE", ID3D12DeviceVtbl, CreateGraphicsPipelineState);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATECOMPUTEPIPELINESTATE", ID3D12DeviceVtbl, CreateComputePipelineState);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATEROOTSIGNATURE", ID3D12DeviceVtbl, CreateRootSignature);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATEDESCRIPTORHEAP", ID3D12DeviceVtbl, CreateDescriptorHeap);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_GETDESCRIPTORHANDLEINCREMENTSIZE", ID3D12DeviceVtbl, GetDescriptorHandleIncrementSize);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CHECKFEATURESUPPORT", ID3D12DeviceVtbl, CheckFeatureSupport);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATESHADERRESOURCEVIEW", ID3D12DeviceVtbl, CreateShaderResourceView);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATEUNORDEREDACCESSVIEW", ID3D12DeviceVtbl, CreateUnorderedAccessView);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATECONSTANTBUFFERVIEW", ID3D12DeviceVtbl, CreateConstantBufferView);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATERENDERTARGETVIEW", ID3D12DeviceVtbl, CreateRenderTargetView);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATEDEPTHSTENCILVIEW", ID3D12DeviceVtbl, CreateDepthStencilView);
  WP_EMIT_IDX("WP_IDX_ID3D12DEVICE_CREATECOMMITTEDRESOURCE", ID3D12DeviceVtbl, CreateCommittedResource);

  WP_EMIT_IDX("WP_IDX_ID3D12COMMANDQUEUE_EXECUTECOMMANDLISTS", ID3D12CommandQueueVtbl, ExecuteCommandLists);
  WP_EMIT_IDX("WP_IDX_ID3D12COMMANDQUEUE_GETDESC", ID3D12CommandQueueVtbl, GetDesc);

  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_GETTYPE", ID3D12GraphicsCommandListVtbl, GetType);
  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_OMSETRENDERTARGETS", ID3D12GraphicsCommandListVtbl, OMSetRenderTargets);
  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETDESCRIPTORHEAPS", ID3D12GraphicsCommandListVtbl, SetDescriptorHeaps);
  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETPIPELINESTATE", ID3D12GraphicsCommandListVtbl, SetPipelineState);
  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTSIGNATURE", ID3D12GraphicsCommandListVtbl, SetComputeRootSignature);
  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTDESCRIPTORTABLE", ID3D12GraphicsCommandListVtbl, SetComputeRootDescriptorTable);
  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTCONSTANTBUFFERVIEW", ID3D12GraphicsCommandListVtbl, SetComputeRootConstantBufferView);
  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTSHADERRESOURCEVIEW", ID3D12GraphicsCommandListVtbl, SetComputeRootShaderResourceView);
  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_SETCOMPUTEROOTUNORDEREDACCESSVIEW", ID3D12GraphicsCommandListVtbl, SetComputeRootUnorderedAccessView);
  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_DISPATCH", ID3D12GraphicsCommandListVtbl, Dispatch);
  WP_EMIT_IDX("WP_IDX_ID3D12GRAPHICSCOMMANDLIST_CLOSE", ID3D12GraphicsCommandListVtbl, Close);

  WP_EMIT_IDX("WP_IDX_ID3D12RESOURCE_MAP", ID3D12ResourceVtbl, Map);
  WP_EMIT_IDX("WP_IDX_ID3D12RESOURCE_UNMAP", ID3D12ResourceVtbl, Unmap);
  WP_EMIT_IDX("WP_IDX_ID3D12RESOURCE_GETDESC", ID3D12ResourceVtbl, GetDesc);

  WP_EMIT_IDX("WP_IDX_ID3D12DESCRIPTORHEAP_GETCPUDESCRIPTORHANDLEFORHEAPSTART", ID3D12DescriptorHeapVtbl, GetCPUDescriptorHandleForHeapStart);
  WP_EMIT_IDX("WP_IDX_ID3D12DESCRIPTORHEAP_GETGPUDESCRIPTORHANDLEFORHEAPSTART", ID3D12DescriptorHeapVtbl, GetGPUDescriptorHandleForHeapStart);

  WP_EMIT_IDX("WP_IDX_ID3D10BLOB_GETBUFFERPOINTER", ID3D10BlobVtbl, GetBufferPointer);
  WP_EMIT_IDX("WP_IDX_ID3D10BLOB_GETBUFFERSIZE", ID3D10BlobVtbl, GetBufferSize);

#undef WP_EMIT_IDX
#undef WP_EMIT_TOTAL
  return 0;
}