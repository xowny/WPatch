#!/usr/bin/env python
"""WPatch - generate COM vtable slot indices from the Windows SDK headers.

WHY THIS SCRIPT EXISTS

    WPatch interposes D3D12 by swapping entries in a COM object's vtable. To
    swap entry N you must know N, and getting N wrong does not degrade a
    feature - it overwrites an unrelated method pointer in a live vtable the
    game is already calling, and the game crashes on the next call to it.

    Those indices are NOT hand-typed here. This script parses the SDK's
    MIDL-generated `typedef struct <Iface>Vtbl { ... }` bodies and emits each
    method's slot number in the order the entries appear.

    Two facts about the generated header make this exact rather than heuristic:

      * the Vtbl structs are ALREADY FLATTENED. ID3D12GraphicsCommandListVtbl
        literally lists GetPrivateData, GetDevice and GetType inline, so there is
        no base-interface folding to do and no BASE map to get wrong. Each
        struct's own entry order IS the whole vtable.

      * every entry is preceded by an unambiguous
        `DECLSPEC_XFGVIRT(Iface, MethodName)` line, which names the method
        without depending on MIDL's spacing around STDMETHODCALLTYPE (which is
        `( STDMETHODCALLTYPE *Name )( `). The XFGVIRT name is authoritative; the
        STDMETHODCALLTYPE capture is only a fallback.

    Same discipline as tools/w27_addr_table.py: numbers that feed runtime code
    are computed from a source of truth, never transcribed.

SCOPE AND LIMITS - read before trusting a number

    These indices describe the SDK we parse. The RUNTIME vtable belongs to the
    driver, and the two agree only if the running OS ships the same D3D12
    version. wp_d3d12_install() is therefore REQUIRED to run the slot-safety
    guard before overwriting anything: the pointer already in slot n must lie
    inside the game image's .text, or the patch is refused and logged. That
    turns a wrong index from a crash into a no-op.

USAGE

    python tools/w27_vtable_index.py --sdk "C:/Program Files (x86)/Windows Kits/10/Include/10.0.26100.0" \
        --hdr src/generated/w27_vtable_index.h
"""
from __future__ import annotations

import argparse
import os
import re
import sys

# The interfaces WPatch interposes, and the methods it needs the slot of.
#
# Only methods the BASE interface actually declares are listed. ID3D12GraphicsCommandList1
# adds SetComputeShaderResourceView / SetComputeUnorderedAccessView and the
# RSSetCompute* family; WPatch deliberately binds through the root-signature
# methods on the base interface instead, so it never has to QueryInterface its
# way up to the newer interface on a command list the engine created.
WANT = {
    "ID3D12Device": [
        "GetNodeCount",
        "CreateCommandQueue",
        "CreateCommandAllocator",
        "CreateGraphicsPipelineState",
        "CreateComputePipelineState",
        "CreateRootSignature",
        "CreateDescriptorHeap",
        "GetDescriptorHandleIncrementSize",
        "CheckFeatureSupport",
        "CreateShaderResourceView",
        "CreateUnorderedAccessView",
        "CreateConstantBufferView",
        # The census hooks the two view-creation calls rather than walking an
        # RTV interface, because ID3D12RenderTarget does not exist in this SDK.
        # Reading pResource and Format out of the descriptor the ENGINE passed
        # is also strictly better data than GetDesc alone: a view's DXGI format
        # can differ from its resource's.
        "CreateRenderTargetView",
        "CreateDepthStencilView",
        "CreateCommittedResource",
    ],
    "ID3D12CommandQueue": [
        "ExecuteCommandLists",
        # A plain name, and no disambiguator. GetDesc LOOKS like a return-type
        # overload here - the SDK spells it twice under one name - but those are
        # the two branches of `#if !defined(_WIN32) / #else / #endif`, and only
        # the _WIN32 branch compiles. XFGVIRT names the method once, so there is
        # exactly one slot to find and nothing to disambiguate. The earlier
        # '@RETTYPE' machinery existed to choose between two slots that were
        # never both real; it was removed rather than kept as decoration.
        "GetDesc",
    ],
    "ID3D12GraphicsCommandList": [
        "GetType",
        "OMSetRenderTargets",
        # Mandatory before any SetComputeRoot*DescriptorTable call: the heaps
        # backing our own descriptors have to be bound first.
        "SetDescriptorHeaps",
        "SetPipelineState",
        "SetComputeRootSignature",
        "SetComputeRootDescriptorTable",
        "SetComputeRootConstantBufferView",
        "SetComputeRootShaderResourceView",
        "SetComputeRootUnorderedAccessView",
        "Dispatch",
        "Close",
    ],
    # ID3D12Resource is needed to read a render target's descriptor. There is
    # deliberately NO ID3D12RenderTarget entry: that interface does not exist in
    # this SDK (verified across every header under the version directory) and it
    # is not needed - D3D12_RENDER_TARGET_VIEW_DESC already carries a direct
    # pointer to the resource it views, so the census reads
    # pRenderTargetDescriptor[i].pResource->GetDesc() directly instead of walking
    # an RTV interface. One fewer interface to get right, and it matches the
    # descriptor the engine actually handed the driver.
    "ID3D12Resource": [
        "Map",
        "Unmap",
        # Overloaded on return type: slot 10 returns D3D12_RESOURCE_DESC by
        # value, slot 11 takes it as an out-parameter and returns a pointer to
        # it. Two #if/#else spellings of one declaration, one name. The census
        # wants the by-value form - it reads the struct into its own storage and
        # is not handed a pointer it would have to treat as the caller's.
        "GetDesc",
    ],
    # Descriptor heaps hand out CPU and GPU descriptor handles. Fabricating the
    # GPU handle by casting the heap pointer would invent an address the driver
    # then dereferences, so both are read through the interface instead.
    "ID3D12DescriptorHeap": [
        # Both looked like return-type overloads and are not. The SDK spells
        # each one twice inside `#if !defined(_WIN32) / #else / #endif`, with
        # the _WIN32 branch taking the handle as an out-parameter; only that
        # branch compiles, and XFGVIRT names the method once, so each resolves
        # to a single slot. No disambiguator is needed or wanted here.
        "GetCPUDescriptorHandleForHeapStart",
        "GetGPUDescriptorHandleForHeapStart",
    ],
    # ID3D10Blob is how a serialized root signature is read back: the serializer
    # hands out an ID3DBlob and its bytes come from these two. Listed for the
    # same reason every other interface is - a typed vtable index at the call
    # site is precisely what this generator exists to prevent.
    "ID3D10Blob": [
        "GetBufferPointer",
        "GetBufferSize",
    ],
}

# Slots structurally pinned by the interface hierarchy, used as self-test
# Every interface that inherits ID3D12Object starts with its seven members -
# QueryInterface(0) AddRef(1) Release(2) GetPrivateData(3) SetPrivateData(4)
# SetPrivateDataInterface(5) SetName(6) - so the first method any of those
# interfaces declares itself is pinned at slot 7.
#
#   ID3D12Device           inherits ID3D12Object only  -> GetNodeCount = 7
#   ID3D12GraphicsCommandList adds GetDevice then GetType -> 7 and 8
#   ID3D12CommandQueue     adds GetDevice              -> 7
#
# These four are asserted by the generator rather than assumed, so a change in
# SDK shape fails the run instead of shipping shifted indices.
CONTROLS = [
    ("ID3D12Device", "GetNodeCount", 7),
    ("ID3D12GraphicsCommandList", "GetDevice", 7),
    ("ID3D12GraphicsCommandList", "GetType", 8),
    ("ID3D12CommandQueue", "GetDevice", 7),
    # ID3D12Resource declares GetDevice(7) Map(8) Unmap(9) then GetDesc(10): a
    # fourth pinned index, and the one the render-target census depends on.
    # Not disambiguated, and it must not be. GetDesc LOOKS like a return-type
    # overload here - the SDK spells it twice - but those are the two branches
    # of one `#if !defined(_WIN32) / #else / #endif`, and only the _WIN32 branch
    # compiles. XFGVIRT names the method once, so this is a plain single slot.
    ("ID3D12Resource", "GetDesc", 10),
    # The LAST declared method of each interface must land on the last slot.
    # ID3D12GraphicsCommandList ends with ExecuteIndirect (its 60th entry),
    # ID3D12CommandQueue with GetDesc, ID3D12Resource with GetHeapProperties.
    # Expressed as TOTAL - 1 rather than as a literal so the invariant survives
    # the SDK gaining a method. If the parser ever drops or invents an entry,
    # these fail first.
    ("ID3D12GraphicsCommandList", "ExecuteIndirect", None),  # TOTAL - 1
    # RESTORED 2026-10-01. This control had been REMOVED on a false claim: it
    # was thought that "slot 19 is a GetDesc overload, so no unique name
    # expresses last slot here". Slot 19 did not exist - it was the phantom the
    # `#if/#else` double declaration put in the parse. ID3D12CommandQueue really
    # has 19 slots and GetDesc really is the last of them, so the invariant
    # applies to this interface exactly as it always did.
    ("ID3D12CommandQueue", "GetDesc", None),  # TOTAL - 1
    # ID3D12Resource::GetHeapProperties keeps the same invariant.
    ("ID3D12Resource", "GetHeapProperties", None),  # TOTAL - 1
]

VTBL_STRUCT_RE = re.compile(r"typedef\s+struct\s+([A-Za-z_]\w*Vtbl)\s*\{")
XFGVIRT_RE = re.compile(r"DECLSPEC_XFGVIRT\(\s*[A-Za-z_]\w*\s*,\s*([A-Za-z_]\w*)\s*\)")


def _brace_body(text: str, open_idx: int) -> str:
    depth, j = 0, open_idx
    while j < len(text):
        if text[j] == "{":
            depth += 1
        elif text[j] == "}":
            depth -= 1
            if depth == 0:
                return text[open_idx:j]
        j += 1
    return text[open_idx:]


def parse_interfaces(headers) -> dict:
    """iface name -> [method names in exact vtable order].

    DRIVEN BY DECLSPEC_XFGVIRT, AND THAT IS THE WHOLE POINT.

    Several vtbl structs spell ONE method twice, guarded by a preprocessor
    conditional, because C++ cannot overload on return type:

        DECLSPEC_XFGVIRT(ID3D12Resource, GetDesc)
        #if !defined(_WIN32)
            D3D12_RESOURCE_DESC  ( *GetDesc )(This);
        #else
            D3D12_RESOURCE_DESC *( *GetDesc )(This, D3D12_RESOURCE_DESC *RetVal);
        #endif

    Only the `#else` branch compiles on Windows. A parser that reads raw text
    and counts entry POINTERS sees both and invents a slot that does not exist,
    then shifts every index after it. That is not hypothetical: it produced
    CreateCommittedResource=29 (truly 27), GetCPUDescriptorHandleForHeapStart=10
    (truly 9) and GetGPUDescriptorHandleForHeapStart=12 (truly 10), plus four
    wrong WP_VT_*_TOTAL values.

    DECLSPEC_XFGVIRT is emitted EXACTLY ONCE per method and sits OUTSIDE the
    conditional, so counting those gives the true slot list directly - no
    preprocessor evaluation required, and no branch can be double-counted.
    """
    text = ""
    for fn in headers:
        with open(fn, "r", encoding="utf-8", errors="replace") as fh:
            text += fh.read() + "\n"

    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)

    out = {}
    for m in VTBL_STRUCT_RE.finditer(text):
        iface = m.group(1)[: -len("Vtbl")]
        body = _brace_body(text, m.end() - 1)
        names = XFGVIRT_RE.findall(body)
        # A vtbl with no DECLSPEC_XFGVIRT at all is not one this SDK spells
        # that way; refusing it is better than emitting an empty slot list that
        # would resolve every WANT entry as "not present".
        if not names:
            continue
        out[iface] = names
    return out


def names(order):
    return list(order)


def resolve(order, spec):
    """(index, error) for one WANT entry against a parsed vtable.

    Duplicates are REFUSED. XFGVIRT names are unique by construction - the
    pairs that looked like return-type overloads were preprocessor branches of
    ONE method, and counting them as two was what broke this generator - so a
    duplicate here means the SDK really does declare two methods under one
    name, and taking the first match would be a silent guess.
    """
    hits = [i for i, m in enumerate(order) if m == spec]
    if not hits:
        return None, f"{spec} not present in the SDK vtable"
    if len(hits) > 1:
        return None, (f"AMBIGUOUS {spec} occurs at slots {hits}; first-match "
                      f"would be a silent guess")
    return hits[0], None


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--sdk", required=True, help="Windows Kits Include/<ver> directory")
    ap.add_argument("--hdr", required=True, help="header to write")
    a = ap.parse_args()

    candidates = [
        os.path.join(a.sdk, "um", "d3d12.h"),
        os.path.join(a.sdk, "shared", "d3d12.h"),
        os.path.join(a.sdk, "um", "d3dcommon.h"),
        os.path.join(a.sdk, "shared", "d3dcommon.h"),
    ]
    files = [f for f in candidates if os.path.isfile(f)]
    if not files:
        print(f"FAIL no d3d headers under {a.sdk}")
        return 2

    parsed = parse_interfaces(files)
    if "ID3D12GraphicsCommandList" not in parsed:
        print(f"FAIL ID3D12GraphicsCommandList not parsed "
              f"({len(parsed)} vtbl structs seen) - header layout changed")
        return 2

    fails = []
    lines = [
        "// GENERATED by tools/w27_vtable_index.py - DO NOT EDIT.",
        "//",
        "// COM vtable slot numbers for the D3D12 interfaces WPatch interposes.",
        "// Parsed from the Windows SDK's MIDL <Iface>Vtbl structs, which are",
        "// already flattened: each struct's own entry order is the whole vtable,",
        "// and each entry is named by its DECLSPEC_XFGVIRT line.",
        "//",
        "// Correct for the SDK version parsed at generation time. The runtime",
        "// vtable belongs to the driver, so wp_d3d12_install() MUST run the",
        "// slot-safety guard before overwriting: the pointer already in the slot",
        "// has to lie inside the game image's .text, or the patch is refused and",
        "// logged rather than applied.",
        "",
        "#ifndef WPATCH_GENERATED_W27_VTABLE_INDEX_H",
        "#define WPATCH_GENERATED_W27_VTABLE_INDEX_H",
        "",
    ]

    resolved = {}
    for iface, wanted in WANT.items():
        order = parsed.get(iface)
        if not order:
            fails.append(f"{iface} not parsed at all")
            continue
        up = iface.upper()
        lines.append(f"// {iface}: {len(order)} slots")
        for spec in wanted:
            # THE ONLY PLACE A WRONG-SLOT MACRO IS PRODUCED. resolve() refuses a
            # name that matches more than one entry, so the header cannot
            # silently take a first match. This guard was defined but never
            # called for most of a session - a safety mechanism that existed
            # only in the file, which is worse than having none. It then earned
            # its keep: when the parser was briefly reverted to counting entry
            # pointers, the `#if/#else` phantoms tripped it with
            # "AMBIGUOUS GetDesc occurs at slots [10, 11]" and no bad header
            # was written.
            idx, err = resolve(order, spec)
            if err:
                fails.append(f"{iface}::{err}")
                continue
            # `spec` IS the method name - it is used verbatim in the macro and
            # in resolved[]. It used to be "Method@RETTYPE" with the suffix
            # stripped here; nothing carries a "@" any more.
            macro = spec
            resolved[(iface, macro)] = idx
            lines.append(f"#define WP_IDX_{up}_{macro.upper()} {idx}")
        lines.append(f"#define WP_VT_{up}_TOTAL {len(order)}")
        lines.append("")

    # `want is None` means "must be the last slot", i.e. TOTAL - 1. Stating the
    # invariant that way keeps it true if the SDK ever gains a method, rather
    # than hard-coding a number that would go stale and still look checked.
    for iface, method, want in CONTROLS:
        order = parsed.get(iface, [])
        got, err = resolve(order, method)
        if err:
            fails.append(f"control method {iface}::{method}: {err}")
            continue
        expect = (len(order) - 1) if want is None else want
        if got != expect:
            fails.append(f"control {iface}::{method} expected slot {expect}, got {got}")

    # The old range check here was `0 <= order.index(m) < len(order)` over
    # anything already known to be `in order` - true by construction, so it could
    # never fire. resolve() returning an int index makes that failure mode
    # structurally impossible, so the check was deleted rather than repaired.

    # THE HEADER IS WRITTEN ONLY WHEN NOTHING FAILED. It used to be written
    # first with the failures printed afterwards, so a run that CAUGHT a wrong
    # index still left that wrong index in the header the module compiles
    # against - the gate went red while the artifact carried the defect. A
    # generator that reports a failure must not also publish it.
    lines.append("#endif // WPATCH_GENERATED_W27_VTABLE_INDEX_H")

    print(f"parsed_vtbl_structs={len(parsed)}")
    print(f"  WANT entries resolved: {len(resolved)} of "
          f"{sum(len(v) for v in WANT.values())}")
    for iface in WANT:
        order = parsed.get(iface, [])
        print(f"  {iface}: {len(order)} slots")
    for iface, method, want in CONTROLS:
        order = parsed[iface]
        got, _ = resolve(order, method)
        expect = (len(order) - 1) if want is None else want
        print(f"  control {iface}::{method} expected {expect} got {got}"
              f" {'OK' if got == expect else 'MISMATCH'}")

    if fails:
        for f in fails:
            print(f"FAIL {f}")
        print(f"HEADER-NOT-WRITTEN: {a.hdr} left untouched ({len(fails)} failure(s))")
        return 1

    with open(a.hdr, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(lines) + "\n")
    print(f"written={a.hdr}")
    print("VTABLE-INDEX-OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())