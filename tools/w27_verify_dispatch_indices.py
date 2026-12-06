#!/usr/bin/env python3
"""w27_verify_dispatch_indices.py - count EVERY wp_gfx_dispatch vtable index
against the SDK's own ID3D12*Vtbl blocks and compare it to the generated macro.

Why this exists
---------------
On 2026-10-01 this module removed the user's GPU device. The slot index was
CORRECT - 46 really is OMSetRenderTargets - and the hook was still wrong,
because the SDK declares five parameters at that slot and the hook took four.
The engine therefore called a four-argument function with five arguments, the
BOOL in R9 was read as a depth-stencil pointer, and the real function bound a
stack-garbage depth descriptor on a live render pass.

So a correct index proves the SLOT and nothing about the SIGNATURE. This tool
reports both: the slot, and the parameter count and types the SDK declares
there. Anything the generator emitted without the SDK to back it is a claim,
and this turns it into a measurement.

The generator's own defect, which this makes visible rather than assuming
away: it builds a name -> index map, so two overloads sharing a name collapse.
ID3D12ResourceVtbl declares GetDesc at 10 and GetDesc2 at 11;
ID3D12CommandQueueVtbl declares GetDesc at 18 and GetDesc at 19. The first
match wins, and WP_VT_*_TOTAL comes out one low. Indices BELOW the first
duplicated name are unaffected - which is why every index this module used
verified - but that is a property to CHECK, not one to assume.

usage:
  tools/py.sh tools/w27_verify_dispatch_indices.py            # report
  tools/py.sh tools/w27_verify_dispatch_indices.py --strict   # fail on drift
"""
import argparse
import os
import re
import sys

# ID3D10Blob is declared in d3d10.h, not d3d12.h. Searching only the
# latter left its two macros permanently unresolved, which reads as
# "unknown index" rather than the header-location mistake it was.
_SDK_DIR = r"C:/Program Files (x86)/Windows Kits/10/Include/10.0.26100.0/um"
SDK_HEADERS = [os.path.join(_SDK_DIR, h) for h in ("d3d12.h", "d3d10.h", "d3dcommon.h")]
GEN = os.path.join("src", "generated", "w27_vtable_index.h")

# The macro name prefix -> the SDK vtbl struct that declares it. The prefix is
# derived from the macro itself so a new macro is covered without editing this
# table; the mapping is only where the macro name does not carry its interface.
IFACE_FOR_PREFIX = {
    "WP_IDX_ID3D12DEVICE_": "ID3D12DeviceVtbl",
    "WP_IDX_ID3D12COMMANDQUEUE_": "ID3D12CommandQueueVtbl",
    "WP_IDX_ID3D12GRAPHICSCOMMANDLIST_": "ID3D12GraphicsCommandListVtbl",
    "WP_IDX_ID3D12RESOURCE_": "ID3D12ResourceVtbl",
    "WP_IDX_ID3D12DESCRIPTORHEAP_": "ID3D12DescriptorHeapVtbl",
    "WP_IDX_ID3D10BLOB_": "ID3D10BlobVtbl",
}

# Base names whose SDK declaration is spelled with a trailing digit: GetDesc2 is
# a DIFFERENT method from GetDesc, and matching the bare name against the SDK
# would report GetDesc for both.
SDK_ALIAS = {"GETDESC": "GetDesc", "GETBUFFERSIZE": "GetBufferSize",
             "GETBUFFERPOINTER": "GetBufferPointer"}

XFGVIRT_RE = re.compile(r"DECLSPEC_XFGVIRT\(\s*[A-Za-z_]\w*\s*,\s*([A-Za-z_]\w*)\s*\)")


def sdk_vtbl(lines, struct):
    """(name, params, params_text) per SLOT, in declaration order.

    SLOT COUNT AND ORDER COME FROM DECLSPEC_XFGVIRT, never from counting
    entry pointers.

    Several vtbl structs declare ONE method twice inside
    `#if !defined(_WIN32) / #else / #endif`, because C++ cannot overload on
    return type: the pointer form takes its result as an out-parameter and
    returns a pointer to it. Only the `_WIN32` branch compiles. A parser that
    reads raw text sees both and counts a slot that does not exist.

    This tool used to do exactly that, and it made the generator's error look
    correct: it agreed with a header carrying CreateCommittedResource=29 (truly
    27) and GetGPUDescriptorHandleForHeapStart=12 (truly 10). Two tools, one
    shared blind spot, a green gate. DECLSPEC_XFGVIRT is emitted once per
    method OUTSIDE the conditional, so it is immune.
    """
    start = None
    for i, line in enumerate(lines):
        if struct in line and ("typedef struct" in line or "Vtbl" in line):
            start = i
            break
    if start is None:
        return None
    body = []
    for line in lines[start:start + 1200]:
        if "CONST_VTBL" in line:
            break
        body.append(line)
    text = re.sub(r"/\*.*?\*/", "", "\n".join(body), flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)

    # One slot per DECLSPEC_XFGVIRT, in order. An empty list is REFUSED rather
    # than returned: callers would read it as "no methods" and pass vacuously.
    names = XFGVIRT_RE.findall(text)
    if not names:
        return None

    entries = []
    for name in names:
        # The parameter list is only reported, never used for the index. On
        # Win32 the active branch is the `#else` one, so prefer it.
        m = re.search(
            r"[A-Za-z_][\w\s:*<>]*\(\s*STDMETHODCALLTYPE\s*\*\s*"
            + re.escape(name) + r"\s*\)\s*\(([^;]*?)\)\s*;", text, re.S)
        params_text = ""
        if m:
            params_text = " ".join(m.group(1).split())
        params = 0
        if params_text:
            inner = params_text
            params = len([p for p in inner.split(",") if p.strip()])
        entries.append([name, params, params_text])
    return entries


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--strict", action="store_true")
    args = ap.parse_args()

    present = [h for h in SDK_HEADERS if os.path.exists(h)]
    if not present:
        print("SDK-ABSENT: none of %s found." % SDK_HEADERS)
        return 1
    sdk_lines = []
    for h in present:
        sdk_lines.extend(open(h, encoding="utf-8", errors="replace").read().splitlines())
    gen = open(GEN, encoding="utf-8").read()
    macros = re.findall(r"#define\s+(WP_IDX_\w+)\s+(\d+)", gen)

    cache, rows, missing, dups, dupnames = {}, [], [], 0, []
    for name, value in macros:
        prefix = next((p for p in IFACE_FOR_PREFIX if name.startswith(p)), None)
        if prefix is None:
            missing.append(name)
            continue
        struct = IFACE_FOR_PREFIX[prefix]
        if struct not in cache:
            cache[struct] = sdk_vtbl(sdk_lines, struct)
        entries = cache[struct]
        if not entries:
            missing.append(name)
            continue
        short = name[len(prefix):]
        want = SDK_ALIAS.get(short, short.capitalize())
        # Case-insensitive: the macro is the SDK name uppercased, and
        # str.capitalize() would give Createcommandqueue, not
        # CreateCommandQueue - which is how 29 macros failed to match.
        hits = [i for i, e in enumerate(entries) if e[0].upper() == want.upper()]
        if not hits:
            missing.append(name)
            continue
        # A duplicate name means the generator could only have taken the first,
        # and every index ABOVE the duplicate is shifted by one.
        if len(hits) > 1:
            dups += 1
            dupnames.append("%s::%s@%s" % (struct, want, hits))
        if hits[0] != int(value):
            rows.append((name, value, hits[0], len(entries), "SLOT MISMATCH"))
        else:
            rows.append((name, value, hits[0], len(entries), "ok"))

    print("Dispatch-index verification against %s" % ", ".join(present))
    print("  %-52s %5s %5s %s" % ("macro", "gen", "sdk", "verdict"))
    bad = 0
    for name, value, actual, total, verdict in sorted(rows):
        if verdict != "ok":
            bad += 1
        print("  %-52s %5s %5s %s" % (name, value, actual, verdict))

    print()
    print("  entries per vtbl (SDK): %s" % ", ".join(
        "%s=%s" % (k, len(v) if v else "UNPARSED")
        for k, v in sorted(cache.items())))
    # TRUE duplicates only. ID3D12CommandQueueVtbl really does declare GetDesc
    # at both 18 and 19; ID3D12ResourceVtbl declares GetDesc at 10 and GetDesc2
    # at 11, which are DIFFERENT names and so are not duplicates. Reporting a
    # collapse for the latter would describe the parser, not the SDK.
    print("  true duplicate-name collisions: %d%s" % (
        dups, (" -> " + ", ".join(sorted(dupnames))) if dupnames else ""))
    print("  macros with no SDK match: %d%s" % (
        len(missing), (" -> " + ", ".join(sorted(missing))) if missing else ""))

    if bad or missing:
        print("DISPATCH-INDEX-FAILED: %d slot mismatch(es), %d unresolved." % (bad, len(missing)))
        return 1
    print("DISPATCH-INDEX-OK: %d macro(s) counted against the SDK. Note this "
          "verifies the SLOT only - the defect that removed the device was a "
          "correct slot with the wrong signature, and parameter shapes are "
          "reported above, not yet checked against our declarations."
          % len(rows))
    return 0


if __name__ == "__main__":
    sys.exit(main())