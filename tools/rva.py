#!/usr/bin/env python3
"""rva.py - the static-analysis map for the pinned game executable.

WHAT THIS IS FOR
----------------
Every finding this project files has to be re-derivable by someone else, from the
shipped exe, with one command. Before this file that was not true: the analysis
corpus grew a dozen ad-hoc scripts (analysis/scratch/leascan.py, disrva.py,
scan*.py) that each hardcoded their own RVA->offset arithmetic, their own idea of
which section a byte lives in, and - in one case - the wrong image base. Two of
them hardcoded the *Steam install* path, so pointing them at a different copy of
the same build silently analysed a different file. A finding whose derivation
command cannot be run is not evidence.

So: one tool, one PE reader, one address grammar, all of it deterministic (no
timestamps anywhere in the output, so two runs diff clean).

THE ADDRESS GRAMMAR, WHICH IS THE ONE THING TO GET RIGHT
--------------------------------------------------------
The game image has ImageBase 0x140000000 and its .text section maps at
virtual address 0x1000 from file offset 0x600 - a delta of 0xA00. That 0xA00 is
NOT the whole story and assuming it is how the previous generation of scripts went
wrong: every section has its own delta (.rdata 0x1600, .data 0x2000, .pdata
0x1366000), and .data is larger in virtual space (0x148be84) than in the file
(0x128000), so its tail is BSS with no file bytes behind it at all. Writing to
"file offset = RVA - 0xA00" for a .data address therefore reads the wrong bytes
without erroring - the worst possible failure for a tool whose output is used to
assert expected bytes before a patch writes.

Addresses on the command line accept an explicit tag and are otherwise inferred:

    va:0x141a4abd0   a full virtual address (>= ImageBase is also read as a VA)
    rva:0x1a4abd0    an RVA, i.e. VA - ImageBase
    off:0x1a4a1d0    a raw file offset

Inference rule: a bare value >= ImageBase is a VA, anything smaller is an RVA.
`off:` is never inferred - a file offset that happens to pass for an RVA would be
the same silent-wrong-bytes bug in a new costume.

FUNCTIONS COME FROM .pdata, NOT FROM A GUESS
--------------------------------------------
"Which function is this byte in" is answered from the exception directory, which
carries a RUNTIME_FUNCTION (StartRVA, EndRVA, UnwindRVA) for every non-leaf
function in a 64-bit image. That is exact and it is already in the file. The
analysis corpus's func_index.json points at per-function JSON files that are NOT
on disk; anything that needed a function boundary had to be re-derived. It does
not any more. Leaf functions legitimately have no .pdata entry (nothing to
unwind), so `fn` falls back to a backward scan for the usual padding boundary and
says in its output which of the two it used - an inferred start is labelled as one.

XREFS: A REAL DISASSEMBLY SWEEP, CACHED, WITH A RAW-BYTE SECOND OPINION
---------------------------------------------------------------------
`xrefs` needs instruction boundaries, so it disassembles .text with capstone.
That is done in TWO passes, and the reason is measured, not theoretical:

  * PER-FUNCTION. .pdata gives the exact start of every non-leaf function, so
    each one is decoded from its own first byte. This matters because a plain
    linear sweep from the top of .text desynchronises: it drifts a few bytes into
    a real instruction and then decodes a plausible-looking stream that misses
    the real ones. Measured 2026-09-14 against the corpus's own hand-built lea map
    (analysis/scratch/ov_lea_xrefs.json, 155,231 sites): a single linear sweep
    missed 10 of them, and 3 of those 10 sit INSIDE a .pdata function
    (0x1cfcd94 in 0x1cfcd90..0x1cfcdb3, 0xa2af76 in 0xa2af70..0xa2b014, 0xc37539
    in 0xc37530..0xc375c9). Decoding per function removes that class of miss.
  * GAP SWEEP. Bytes of .text not covered by any .pdata range are swept with
    skipdata on - leaf functions have nothing to unwind and are absent from the
    directory. skipdata also keeps the sweep alive over 0xcc padding and jump
    tables instead of stopping at the first byte it cannot decode.

Both passes together still cannot promise completeness - a function the linker
placed with no unwind data, decoded from a gap, can desync the same way. So a
raw-byte scan for the RIP-relative addressing forms runs as well and is kept as a
SEPARATE channel, never merged into the precise one:

    code/rip      a real instruction operand (capstone, per-function)
    code/rip_raw  a raw-byte match of the shape `opcode modrm=00/101 disp32`
                  (found by searching for the mod=00/rm=101 ModRM byte class, which
                  is the addressing form itself rather than a list of opcodes).
                  Both the field position and the address the disp32 is relative
                  to are exact; what is unknown is whether the match is a real
                  instruction, so a raw-only hit is a candidate, reported on its
                  own line and never counted with the precise hits.
    code/imm      an immediate or rel32 branch that lands in the image
    data/ptr      an 8-byte little-endian image pointer in .rdata/.data - the
                  shape a vtable slot or a table's string pointer takes, which no
                  code sweep can see

A count of zero from `xrefs` is only meaningful because `selftest` proves the same
code path finds references that are known to exist, and shows the raw channel
catching the sites the precise sweep is documented to have missed.

The xref index is cached at analysis/scratch/rva_xref_cache.json (~73 MB of JSON
for this image) keyed by the exe's sha256. It is derived data, regenerable with
`rm` plus any command that needs it, and nothing depends on it being present.

usage:
  bash tools/py.sh tools/rva.py selftest
  bash tools/py.sh tools/rva.py sections
  bash tools/py.sh tools/rva.py info
  bash tools/py.sh tools/rva.py imports
  bash tools/py.sh tools/rva.py map 0x141a4abd0 0x1a4abd0 off:0x1a4a1d0
  bash tools/py.sh tools/rva.py hex --rva 0x1a4acd0 --len 48
  bash tools/py.sh tools/rva.py bytes --rva 0x1a4acd0 --len 8 --c WP_MY_EXPECTED
  bash tools/py.sh tools/rva.py dis --rva 0x1a4acd0 --len 64
  bash tools/py.sh tools/rva.py fn --rva 0x1a4acd0
  bash tools/py.sh tools/rva.py funcs --near 0x1a4acd0
  bash tools/py.sh tools/rva.py find --hex "48 8d 05 11 22 33 44"
  bash tools/py.sh tools/rva.py strrefs --str "Chainsaw"
  bash tools/py.sh tools/rva.py xrefs --rva 0x31694c0 --kind all

`--exe` overrides the target; the default is the handover copy under
D:/DESKTOP/wwe23-mf/ (byte-identical to the Steam install's copy - both are
sha256 5f299830ab7d5b92..., verified 2026-09-14). The sha256 is printed by `info`
and by `selftest` so a result can be tied to an artifact.
"""
import argparse
import hashlib
import json
import os
import re
import struct
import sys

import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_64

DEFAULT_EXE = r"D:\DESKTOP\wwe23-mf\WWE2K23_x64.exe"
CACHE_DEFAULT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                             "..", "analysis", "scratch", "rva_xref_cache.json")

# Sections searched for 8-byte image pointers (the "data/ptr" xref kind). .text
# is excluded on purpose: a qword in .text that happens to equal an in-image
# address is far more often an immediate operand of some instruction than a
# pointer slot, and the code sweep already covers immediates properly.
PTR_SECTIONS = (".rdata", ".data", "_RDATA")


# ------------------------------------------------------------------ PE loading
class Image(object):
    def __init__(self, path):
        self.path = path
        self.pe = pefile.PE(path, fast_load=True)
        self.base = self.pe.OPTIONAL_HEADER.ImageBase
        self.image_size = self.pe.OPTIONAL_HEADER.SizeOfImage
        with open(path, "rb") as f:
            self.blob = f.read()
        self.sha256 = hashlib.sha256(self.blob).hexdigest()
        self.sections = []
        for s in self.pe.sections:
            name = s.Name.rstrip(b"\x00").decode("latin1")
            self.sections.append({
                "name": name,
                "va": s.VirtualAddress,
                "vsize": max(s.Misc_VirtualSize, s.SizeOfRawData),
                "raw": s.PointerToRawData,
                "rsize": s.SizeOfRawData,
                "delta": s.VirtualAddress - s.PointerToRawData,
            })

    def section(self, name):
        for s in self.sections:
            if s["name"] == name:
                return s
        return None

    def section_of(self, rva):
        for s in self.sections:
            if s["va"] <= rva < s["va"] + s["vsize"]:
                return s
        return None

    def rva_to_off(self, rva):
        """File offset for an RVA, or None when there are no bytes behind it.

        The None case is real and load-bearing: .data reserves 0x148be84 bytes of
        virtual space but only ships 0x128000 in the file, so the tail of .data is
        zero-initialised at load and has no file bytes. Returning an offset there
        would read whatever the next section happens to be - silently.
        """
        s = self.section_of(rva)
        if s is None:
            return None
        delta = rva - s["va"]
        if delta >= s["rsize"]:
            return None
        return s["raw"] + delta

    def read_rva(self, rva, n):
        off = self.rva_to_off(rva)
        if off is None:
            return None
        return self.blob[off:off + n]

    def off_to_rva(self, off):
        for s in self.sections:
            if s["raw"] <= off < s["raw"] + s["rsize"]:
                return s["va"] + (off - s["raw"])
        return None

    def va_to_rva(self, va):
        return va - self.base

    def in_image(self, va):
        return self.base <= va < self.base + self.image_size


# --------------------------------------------------------------- address parse
def parse_addr(text):
    """-> (kind, value). kind is 'va', 'rva' or 'off'. Raises ValueError."""
    t = text.strip().lower()
    for tag in ("va:", "rva:", "off:"):
        if t.startswith(tag):
            return tag[:-1], int(t[len(tag):], 16)
    v = int(t, 16)
    return ("va" if v >= 0x140000000 else "rva"), v


def to_rva(img, kind, value):
    if kind == "rva":
        return value
    if kind == "va":
        return value - img.base
    off = value
    rva = img.off_to_rva(off)
    if rva is None:
        raise ValueError("file offset 0x%x is not inside any section" % off)
    return rva


def fmt_rva(rva):
    return "0x%x" % rva


# ------------------------------------------------------------ function ranges
def pdata_functions(img):
    """[(start_rva, end_rva, unwind_rva)] from the .pdata exception directory.

    A 64-bit image carries a RUNTIME_FUNCTION for every function that can raise,
    i.e. every non-leaf one. Exact boundaries, already in the file - no guesswork
    and no dependence on a Ghidra export that is not on disk.
    """
    s = img.section(".pdata")
    if s is None:
        return []
    out = []
    n = s["rsize"] // 12
    for i in range(n):
        off = s["raw"] + i * 12
        start, end, unwind = struct.unpack_from("<III", img.blob, off)
        if start == 0 and end == 0:
            continue
        out.append((start, end, unwind))
    out.sort()
    return out


def find_function(funcs, rva):
    """(start, end, source) containing rva, or None. source is 'pdata'."""
    lo, hi = 0, len(funcs)
    while lo < hi:
        mid = (lo + hi) // 2
        if funcs[mid][0] <= rva:
            lo = mid + 1
        else:
            hi = mid
    i = lo - 1
    while i >= 0:
        start, end, _ = funcs[i]
        if start <= rva < end:
            return (start, end, "pdata")
        if end <= rva:
            # .pdata entries for adjacent functions can be out of order when a
            # function is split into fragments; walk back a bounded way rather
            # than assuming the first entry that ends before rva is decisive.
            if funcs[i][0] + 0x4000 < rva:
                break
        i -= 1
    return None


def infer_function_start(img, rva):
    """Backward scan for the padding boundary a compiler leaves before a function.

    Only used when .pdata has no entry, which is correct for a leaf function: a
    leaf with no prologue and no unwind data is genuinely absent from .pdata. The
    result is a heuristic and every caller labels it as one.
    """
    text = img.section(".text")
    if text is None or not (text["va"] <= rva < text["va"] + text["vsize"]):
        return None
    off = img.rva_to_off(rva)
    lo = max(img.rva_to_off(text["va"]), off - 0x2000)
    i = off - 1
    while i > lo:
        b = img.blob[i]
        if b in (0xCC, 0xC3, 0x90):
            # A run of padding, or a ret, marks the end of the previous body.
            j = i
            while j > lo and img.blob[j] in (0xCC, 0x90):
                j -= 1
            start = j + 1
            if i - j >= 1 or img.blob[j] == 0xC3:
                return img.off_to_rva(start)
        i -= 1
    return text["va"]


# ------------------------------------------------------------------ xref index
# The ModRM byte values with mod=00 and rm=101 - the encoding that means "the
# memory operand is RIP-relative" for ANY opcode that takes a ModRM at all.
# Searching for this byte class instead of an opcode table is what makes the raw
# channel complete: an opcode list can only ever cover the opcodes somebody
# remembered (a first draft of this file listed 20 and missed 27% of the
# decoded RIP-relative instructions - SSE, AVX and cmov forms it had no entry
# for), whereas the addressing form itself is fixed by the ISA.
_MODRM_RIP_VALUES = [v for v in range(256) if (v & 0xC7) == 0x05]
# The 4 bytes after the ModRM are checked by LOOKAHEAD, not consumed. Consuming
# them makes the scanner skip real sites: Python's finditer advances past the whole
# match, so a ModRM byte sitting within those 4 bytes of another one is never
# examined. Measured 2026-09-14: the consuming form reported 762,245 raw hits and
# missed 10,754 of the 475,892 targets the decoded sweep saw - all of them pairs
# of RIP-relative instructions packed close together (e.g. the lea at 0x2d48b9 was
# skipped because a ModRM-shaped byte at 0x2d48b7 had already swallowed it).
# Matching one byte and looking ahead keeps every candidate.
_RIP_OPERAND = re.compile(
    b"[" + b"".join(b"\\x%02x" % v for v in _MODRM_RIP_VALUES) + b"](?=....)",
    re.DOTALL)


def _sweep_range(md, img, start_rva, length, code_rip, code_imm, binfo):
    """Decode [start_rva, +length) and record the references it contains.

    Returns the number of real instructions decoded (the SKIPDATA pseudo-
    instructions are not counted).
    """
    data = img.read_rva(start_rva, length)
    if not data:
        return 0
    n = 0
    for ins in md.disasm(data, binfo + start_rva):
        # In SKIPDATA mode capstone emits a `.byte` pseudo-instruction for every
        # byte it could not decode, and asking that pseudo-instruction for its
        # operands raises CS_ERR_SKIPDATA rather than returning an empty list. Its
        # id is 0; skipping on that keeps the sweep going through 0xcc padding and
        # jump-table data instead of dying on the first one.
        if ins.id == 0:
            continue
        n += 1
        for op in ins.operands:
            if op.type == 3:  # X86_OP_MEM
                if op.mem.base == 41 and op.mem.index == 0:  # RIP
                    tva = ins.address + ins.size + op.mem.disp
                    if img.in_image(tva):
                        code_rip.setdefault(tva - binfo, []).append(
                            ins.address - binfo)
            elif op.type == 2:  # X86_OP_IMM
                v = op.imm & 0xFFFFFFFFFFFFFFFF
                if img.in_image(v):
                    code_imm.setdefault(v - binfo, []).append(
                        ins.address - binfo)
    return n


def _raw_rip_scan(img, text):
    """Yield (modrm_rva, target_rva) for every raw RIP-relative addressing form.

    The disp32 follows the ModRM immediately, so the field position is exact for
    any opcode, and no decoding is needed to find the operand. The address the
    displacement is measured from is the END OF THE WHOLE INSTRUCTION, and that is
    the one thing a byte pattern cannot know: bytes may follow the disp32. Two
    shapes account for every case measured in this image (2026-09-14):

        imm8  after disp32   `0f c2 35 <disp32> <imm8>`    cmpps
                             `66 0f 3a 44 15 <disp32> <imm8>`  pclmulqdq
                             and the 4-byte VEX forms         base + 1
        imm32 after disp32   `c7 05 <disp32> <imm32>`      mov dword [rip+d], imm32
                             `48 c7 05 <disp32> <imm32>`   mov qword [rip+d], imm32
                             (a 66-prefixed c7 is imm16)      base + 4

    Assuming no immediate left 10,180 of the decoded sweep's 475,892 targets
    unreachable from the raw channel (all imm8 forms); covering imm8 alone still
    left 6,565 (all the `c7 05` imm32 stores). So the candidate set is the base
    plus 0, 1, 2 and 4 bytes - every immediate width an instruction can carry
    after its displacement. This is a deliberate widening of a channel that is
    already labelled as candidates: it costs some false positives and buys the one
    property the channel exists for, which is that it never goes quiet on a target
    the decoded sweep can see. A wrong candidate only shows up if that stray
    address is itself queried.

    What the raw channel still cannot know is whether the match is a real
    instruction at all - a byte pattern inside another instruction's displacement
    has the same shape. That is why these are reported on their own line and never
    counted with the decoded hits.
    """
    buf = img.blob[text["raw"]:text["raw"] + text["rsize"]]
    base = text["va"]
    for m in _RIP_OPERAND.finditer(buf):
        p = m.start() + 1                       # disp32 starts after the ModRM
        disp, = struct.unpack_from("<i", buf, p)
        end = base + p + 4                      # byte after the disp32
        site = base + m.start()
        for imm in (0, 1, 2, 4):
            yield site, end + imm + disp


def build_xref_index(img, log=sys.stderr):
    """Build the reference index for the channels described up top.

    Returns a dict with target_rva -> sorted list of site RVAs for each of:
      'code_rip', 'code_rip_raw', 'code_imm', 'data_ptr'
    plus the recipe metadata ('funcs_decoded', 'gap_bytes', 'exe_sha256').
    """
    md = Cs(CS_ARCH_X86, CS_MODE_64)
    md.detail = True
    md.skipdata = True

    code_rip = {}
    code_rip_raw = {}
    code_imm = {}
    text = img.section(".text")
    binfo = img.base

    # Pass 1: each .pdata function decoded from its own first byte.
    funcs = pdata_functions(img)
    covered_end = text["va"]
    nfunc = 0
    for start, end, _ in funcs:
        if start < text["va"] or start >= text["va"] + text["vsize"]:
            continue
        start = max(start, covered_end) if start < covered_end else start
        end = min(end, text["va"] + text["vsize"])
        if end <= start:
            continue
        _sweep_range(md, img, start, end - start, code_rip, code_imm, binfo)
        nfunc += 1
        if end > covered_end:
            covered_end = end

    # Pass 2: sweep the gaps .pdata does not cover. Without this, every leaf
    # function in the image is invisible to the index, and "no xrefs" would be a
    # statement about the notation rather than about the code.
    gaps = []
    cursor = text["va"]
    for start, end, _ in funcs:
        if start > cursor:
            gaps.append((cursor, min(start, text["va"] + text["vsize"])))
        cursor = max(cursor, end)
    if cursor < text["va"] + text["vsize"]:
        gaps.append((cursor, text["va"] + text["vsize"]))
    gap_bytes = 0
    for gs, ge in gaps:
        if ge <= gs:
            continue
        gap_bytes += ge - gs
        _sweep_range(md, img, gs, ge - gs, code_rip, code_imm, binfo)

    # Pass 3: the raw-byte corroboration channel.
    for modrm_rva, target in _raw_rip_scan(img, text):
        if img.in_image(binfo + target):
            code_rip_raw.setdefault(target, []).append(modrm_rva)

    data_ptr = {}
    for name in PTR_SECTIONS:
        s = img.section(name)
        if s is None:
            continue
        blob = img.blob
        off = s["raw"]
        end = off + s["rsize"] - 7
        while off < end:
            v, = struct.unpack_from("<Q", blob, off)
            if img.in_image(v):
                rva = s["va"] + (off - s["raw"])
                data_ptr.setdefault(v - binfo, []).append(rva)
            off += 8

    for m in (code_rip, code_rip_raw, code_imm, data_ptr):
        for k in m:
            m[k] = sorted(set(m[k]))

    return {"exe_sha256": img.sha256, "image_base": img.base,
            "funcs_decoded": nfunc, "gap_bytes": gap_bytes,
            "code_rip": code_rip, "code_rip_raw": code_rip_raw,
            "code_imm": code_imm, "data_ptr": data_ptr}


def load_xref_index(img, cache_path, build_ok=True):
    want = img.sha256
    keys = ("code_rip", "code_rip_raw", "code_imm", "data_ptr")
    if cache_path and os.path.exists(cache_path):
        try:
            with open(cache_path, "r") as f:
                data = json.load(f)
            if data.get("exe_sha256") == want and "code_rip_raw" in data:
                for k in keys:
                    data[k] = {int(a): [int(b) for b in v]
                               for a, v in data[k].items()}
                return data, "cache"
        except Exception:
            pass
    if not build_ok:
        return None, "missing"
    print("rva: building the xref index from the exe (one off, ~60s) ...",
          file=sys.stderr)
    data = build_xref_index(img)
    if cache_path:
        try:
            d = os.path.dirname(os.path.abspath(cache_path))
            if d and not os.path.isdir(d):
                os.makedirs(d)
            with open(cache_path, "w") as f:
                json.dump(data, f, sort_keys=True)
        except Exception as e:
            print("rva: could not write the cache (%s); continuing" % e,
                  file=sys.stderr)
    return data, "built"


# -------------------------------------------------------------------- commands
def cmd_sections(img, a):
    print("# exe %s" % img.path)
    print("# sha256 %s" % img.sha256)
    print("# image_base 0x%x  image_size 0x%x" % (img.base, img.image_size))
    print("%-9s %-10s %-11s %-10s %-11s %-9s %s"
          % ("name", "rva", "vsize", "file_off", "raw_size", "delta", "file-backed"))
    for s in img.sections:
        backed = "yes" if s["rsize"] > 0 else "no"
        if s["vsize"] > s["rsize"]:
            backed += " (virt 0x%x > raw 0x%x: tail is BSS, no file bytes)" \
                      % (s["vsize"], s["rsize"])
        print("%-9s 0x%08x 0x%08x 0x%08x 0x%08x 0x%08x %s"
              % (s["name"], s["va"], s["vsize"], s["raw"], s["rsize"],
                 s["delta"], backed))
    return 0


def cmd_info(img, a):
    oh = img.pe.OPTIONAL_HEADER
    print("exe        %s" % img.path)
    print("sha256     %s" % img.sha256)
    print("size       %d bytes (file)" % len(img.blob))
    print("machine    0x%x" % img.pe.FILE_HEADER.Machine)
    print("image_base 0x%x" % img.base)
    print("entrypoint rva 0x%x (va 0x%x)" % (oh.AddressOfEntryPoint,
                                             img.base + oh.AddressOfEntryPoint))
    print("image_size 0x%x" % img.image_size)
    print("sections   %d" % len(img.sections))
    funcs = pdata_functions(img)
    if funcs:
        print("functions  %d with a .pdata RUNTIME_FUNCTION entry "
              "(non-leaf; leaf functions have nothing to unwind and are absent)"
              % len(funcs))
        print("fn coverage rva 0x%x .. 0x%x" % (funcs[0][0], max(f[1] for f in funcs)))
    print("timestamp  0x%x (PE header; not a build clock we rely on)"
          % img.pe.FILE_HEADER.TimeDateStamp)
    nd, ni = 0, 0
    pe = pefile.PE(img.path)
    if hasattr(pe, "DIRECTORY_ENTRY_IMPORT"):
        for e in pe.DIRECTORY_ENTRY_IMPORT:
            ni += len(e.imports)
            nd += 1
    print("imports    %d DLL(s), %d symbol(s)" % (nd, ni))
    if hasattr(pe, "DIRECTORY_ENTRY_EXPORT"):
        print("exports    %d (an exe normally exports nothing)"
              % len(pe.DIRECTORY_ENTRY_EXPORT.symbols))
    else:
        print("exports    none")
    return 0


def cmd_imports(img, a):
    pe = pefile.PE(img.path, fast_load=False)
    if not hasattr(pe, "DIRECTORY_ENTRY_IMPORT"):
        print("# no import directory")
        return 0
    for e in pe.DIRECTORY_ENTRY_IMPORT:
        print("%s  (%d)" % (e.dll.decode("latin1"), len(e.imports)))
        for imp in e.imports:
            nm = imp.name.decode("latin1") if imp.name else "ordinal %d" % imp.ordinal
            if a.filter and a.filter.lower() not in nm.lower():
                continue
            print("    %-46s iat rva 0x%x" % (nm, imp.address - img.base))
    return 0


def cmd_exports(img, a):
    pe = pefile.PE(img.path, fast_load=False)
    if not hasattr(pe, "DIRECTORY_ENTRY_EXPORT"):
        print("# no export directory")
        return 0
    for s in pe.DIRECTORY_ENTRY_EXPORT.symbols:
        print("0x%x  %s" % (s.address, s.name.decode("latin1") if s.name else "(ordinal)"))
    return 0


def cmd_map(img, a):
    for text in a.addrs:
        kind, value = parse_addr(text)
        rva = to_rva(img, kind, value)
        sec = img.section_of(rva)
        off = img.rva_to_off(rva)
        print("%-14s -> rva 0x%-10x va 0x%-11x section %-8s file_off %s"
              % (text, rva, img.base + rva,
                 sec["name"] if sec else "(not mapped)",
                 ("0x%x" % off) if off is not None else "none (BSS - no file bytes)"))
    return 0


def cmd_hex(img, a):
    rva = to_rva(img, *parse_addr(a.rva))
    data = img.read_rva(rva, a.len)
    if data is None:
        print("# rva 0x%x has no file bytes (BSS or outside the image)" % rva)
        return 1
    print("# rva 0x%x file_off 0x%x len %d" % (rva, img.rva_to_off(rva), len(data)))
    for i in range(0, len(data), 16):
        row = data[i:i + 16]
        hexs = " ".join("%02x" % b for b in row)
        asc = "".join(chr(b) if 32 <= b < 127 else "." for b in row)
        print("0x%08x  %-47s  |%s|" % (rva + i, hexs, asc))
    return 0


def cmd_bytes(img, a):
    rva = to_rva(img, *parse_addr(a.rva))
    data = img.read_rva(rva, a.len)
    if data is None:
        print("# rva 0x%x has no file bytes" % rva)
        return 1
    hexs = " ".join("%02x" % b for b in data)
    if a.c:
        # Verbatim paste form for the expected[]/replacement[] windows an
        # installer asserts against. Emitted as bytes, not as a comment, so the
        # value in the patch is the value this tool read.
        print("static const u8 %s[] = {" % a.c)
        for i in range(0, len(data), 12):
            row = data[i:i + 12]
            print("    " + " ".join("0x%02x," % b for b in row))
        print("}; // %d byte(s) at rva 0x%x" % (len(data), rva))
        print("// plain: %s" % hexs)
    else:
        print(hexs)
    return 0


def disasm_lines(img, rva, length, count=None):
    data = img.read_rva(rva, length)
    if data is None:
        return []
    md = Cs(CS_ARCH_X86, CS_MODE_64)
    md.detail = True
    out = []
    for ins in md.disasm(data, img.base + rva):
        note = ""
        for op in ins.operands:
            if op.type == 3 and op.mem.base == 41 and op.mem.index == 0:
                t = ins.address + ins.size + op.mem.disp
                note += "   ; -> %s" % (("rva 0x%x" % (t - img.base))
                                        if img.in_image(t) else "va 0x%x" % t)
            elif op.type == 2 and (ins.mnemonic.startswith("j") or ins.mnemonic == "call"):
                t = op.imm & 0xFFFFFFFFFFFFFFFF
                note += "   ; -> %s" % (("rva 0x%x" % (t - img.base))
                                        if img.in_image(t) else "va 0x%x" % t)
        raw = " ".join("%02x" % b for b in ins.bytes)
        out.append("0x%08x  %-28s %-9s %s%s"
                   % (ins.address - img.base, raw, ins.mnemonic, ins.op_str, note))
        if count and len(out) >= count:
            break
    return out


def cmd_dis(img, a):
    rva = to_rva(img, *parse_addr(a.rva))
    lines = disasm_lines(img, rva, a.len, a.count)
    if not lines:
        print("# nothing decoded at rva 0x%x (no file bytes, or not code)" % rva)
        return 1
    print("# rva 0x%x  (%d instruction(s))" % (rva, len(lines)))
    for ln in lines:
        print(ln)
    return 0


TERMINATORS = ("ret", "retn", "ud2", "int3", "hlt")


def cmd_fn(img, a):
    rva = to_rva(img, *parse_addr(a.rva))
    funcs = pdata_functions(img)
    hit = find_function(funcs, rva)
    if hit:
        start, end, src = hit
    else:
        start = infer_function_start(img, rva)
        end = min(start + a.max, start + 0x4000)
        src = "INFERRED (no .pdata entry: leaf function, or padding scan)"
    if start is None:
        print("# rva 0x%x is not in a function and no boundary could be inferred" % rva)
        return 1
    length = min(end - start, a.max)
    print("# function rva 0x%x .. 0x%x  (%d bytes)  boundary source: %s"
          % (start, end, end - start, src))
    lines = disasm_lines(img, start, length)
    for ln in lines:
        print(ln)
    print("# %d instruction(s); query was rva 0x%x" % (len(lines), rva))
    return 0


def cmd_funcs(img, a):
    funcs = pdata_functions(img)
    if a.near is not None:
        rva = to_rva(img, *parse_addr(a.near))
        hit = find_function(funcs, rva)
        if not hit:
            print("# rva 0x%x has no .pdata entry" % rva)
        else:
            print("# rva 0x%x is inside function 0x%x .. 0x%x (%d bytes)"
                  % (rva, hit[0], hit[1], hit[1] - hit[0]))
    if a.count:
        print("# %d RUNTIME_FUNCTION entries in .pdata" % len(funcs))
    if a.near is None and not a.count:
        for s, e, u in funcs[:a.limit]:
            print("0x%08x 0x%08x  %6d bytes  unwind rva 0x%x" % (s, e, e - s, u))
        print("# %d entries total" % len(funcs))
    return 0


def cmd_strings(img, a):
    """Dump (rva, string) for every printable run, one per line, TAB separated.

    The anchor-hunting primitive: subsystem code in this image is found by the
    strings it names at run time, and a plain grep over the exe cannot tell you
    WHERE a string is or whether anything references it. Output is
    `rva<TAB>section<TAB>text` sorted by rva, so two runs diff clean and it can be
    piped into grep.
    """
    n = 0
    for sec in (a.section.split(",") if a.section else [".rdata", ".data", "_RDATA"]):
        if img.section(sec) is None:
            continue
        for rva, text in scan_strings(img, sec):
            if a.min and len(text) < a.min:
                continue
            if a.filter and a.filter.lower() not in text.lower():
                continue
            print("0x%x	%s	%s" % (rva, sec, text))
            n += 1
    print("# %d string(s)" % n)
    return 0


def cmd_find(img, a):
    if a.hex:
        pat = bytes(int(b, 16) for b in a.hex.replace(",", " ").split())
        for s in img.sections:
            if a.section and s["name"] != a.section:
                continue
            buf = img.blob[s["raw"]:s["raw"] + s["rsize"]]
            i = buf.find(pat)
            while i >= 0 and i < len(buf):
                print("rva 0x%x  (%s + 0x%x)" % (s["va"] + i, s["name"], i))
                i = buf.find(pat, i + 1)
        return 0
    if a.str:
        pat = a.str.encode("latin1")
        hits = 0
        for s in img.sections:
            if a.section and s["name"] != a.section:
                continue
            buf = img.blob[s["raw"]:s["raw"] + s["rsize"]]
            i = buf.find(pat)
            while i >= 0:
                hits += 1
                print("rva 0x%x  (%s + 0x%x)" % (s["va"] + i, s["name"], i))
                i = buf.find(pat, i + 1)
        if not hits:
            print("# %r not found as a plain C string in the image" % a.str)
        return 0
    print("find: need --hex or --str")
    return 2


def scan_strings(img, section=".rdata"):
    """Yield (rva, text) for NUL-terminated printable ASCII runs >= 4 bytes."""
    s = img.section(section)
    if s is None:
        return
    buf = img.blob[s["raw"]:s["raw"] + s["rsize"]]
    start = None
    for i, b in enumerate(buf):
        if 32 <= b < 127:
            if start is None:
                start = i
        else:
            if start is not None and i - start >= 4:
                yield s["va"] + start, buf[start:i].decode("latin1")
            start = None
    if start is not None and len(buf) - start >= 4:
        yield s["va"] + start, buf[start:].decode("latin1")


def cmd_strrefs(img, a):
    idx, src = load_xref_index(img, a.cache)
    print("# string %r" % a.str)
    found = []
    for sec in (".rdata", ".data", "_RDATA"):
        if img.section(sec) is None:
            continue
        s = img.section(sec)
        buf = img.blob[s["raw"]:s["raw"] + s["rsize"]]
        pat = a.str.encode("latin1")
        i = buf.find(pat)
        while i >= 0:
            found.append((s["va"] + i, sec))
            i = buf.find(pat, i + 1)
    if not found:
        print("# %r is not present as plain bytes in any data section" % a.str)
        print("# (engine strings live in Oodle-compressed .cak containers and are")
        print("#  not in the exe; a plaintext miss is not a code finding)")
        return 1
    for rva, sec in found:
        print("string rva 0x%x (%s)  file_off 0x%x" % (rva, sec, img.rva_to_off(rva)))
        _report_refs(img, idx, rva, "all", src, indent="    ")
    return 0


def _report_refs(img, idx, target_rva, kind, src, indent=""):
    precise = idx["code_rip"].get(target_rva, [])
    raw = idx["code_rip_raw"].get(target_rva, [])
    groups = []
    if kind in ("all", "code", "rip"):
        groups.append(("code/rip (RIP-relative operand, decoded)", precise))
    if kind in ("all", "raw"):
        groups.append(("code/rip_raw (raw-byte match; site is an estimate)",
                       raw))
    if kind in ("all", "code", "imm"):
        groups.append(("code/imm (immediate or rel32 branch)",
                       idx["code_imm"].get(target_rva, [])))
    if kind in ("all", "data", "ptr"):
        groups.append(("data/ptr (8-byte image pointer)",
                       idx["data_ptr"].get(target_rva, [])))
    total = sum(len(v) for _, v in groups)
    print("%s# xrefs to rva 0x%x: %d site(s) [index from %s; %d decoded, %d raw]"
          % (indent, target_rva, total, src, len(precise), len(raw)))
    funcs = pdata_functions(img) if total else []
    for label, sites in groups:
        if not sites:
            continue
        print("%s  %s: %d" % (indent, label, len(sites)))
        for site in sites:
            hit = find_function(funcs, site) if funcs else None
            where = ("in fn 0x%x" % hit[0]) if hit else "in .text (no .pdata entry)"
            if label.startswith("data/ptr"):
                where = "in a data section"
            print("%s    0x%08x  %s" % (indent, site, where))
    if kind in ("all", "code", "rip") and precise:
        # The precise sweep is the trustworthy channel, so a raw hit it did not
        # confirm is worth naming rather than hiding: it is either a real
        # instruction the sweep desynced past, or a mid-instruction coincidence.
        extra = [s for s in raw if s not in precise]
        if extra:
            print("%s  # %d raw-byte hit(s) the decoded sweep did NOT confirm at "
                  "that exact site: %s" % (indent, len(extra),
                                           ", ".join("0x%x" % s for s in extra[:8])))
    return total


def cmd_xrefs(img, a):
    if a.str:
        return cmd_strrefs(img, a)
    rva = to_rva(img, *parse_addr(a.rva))
    idx, src = load_xref_index(img, a.cache)
    n = _report_refs(img, idx, rva, a.kind, src)
    if img.section_of(rva) and img.section_of(rva)["name"] != ".text":
        print("# note: rva 0x%x lives in %s; data/ptr hits are table slots, "
              "code/rip hits are the code that reads them"
              % (rva, img.section_of(rva)["name"]))
    return 0 if n else 0


def cmd_selftest(img, a):
    """Prove the tool can find things, because a zero result is otherwise silence.

    Every check below is against a reference that is known to exist and is not
    derived from the same code path being tested: the PE header values come from
    the file's own header, the string's location comes from a raw bytes.find, and
    the xref counts are against a site the corpus already documented.
    """
    ok = 0
    bad = 0

    def chk(name, cond, detail=""):
        nonlocal ok, bad
        if cond:
            ok += 1
            print("selftest PASS %s%s" % (name, (" " + detail) if detail else ""))
        else:
            bad += 1
            print("selftest FAIL %s%s" % (name, (" " + detail) if detail else ""))

    print("# exe %s" % img.path)
    print("# sha256 %s" % img.sha256)
    chk("sha256_is_the_handover_artifact",
        img.sha256 == "5f299830ab7d5b92433fbd5ac78f03397047bff2b76d0f89918aff31ebd35eb4",
        img.sha256[:16])
    chk("image_base_is_0x140000000", img.base == 0x140000000)
    text = img.section(".text")
    chk("text_delta_is_0xa00", text is not None and text["delta"] == 0xA00,
        "delta 0x%x" % (text["delta"] if text else 0))
    rdata = img.section(".rdata")
    chk("rdata_delta_is_0x1600", rdata is not None and rdata["delta"] == 0x1600,
        "delta 0x%x" % (rdata["delta"] if rdata else 0))
    # .data ships fewer raw bytes than it reserves: the round-trip check must fail
    # there, and a tool that returned an offset anyway would be reading whatever
    # follows the section.
    data = img.section(".data")
    tail = data["va"] + data["rsize"] + 0x100 if data else 0
    chk("bss_tail_has_no_file_bytes",
        data is not None and img.rva_to_off(tail) is None)
    # Round-trip a handful of section starts through both directions.
    rt = all(img.off_to_rva(img.rva_to_off(s["va"])) == s["va"]
             for s in img.sections if s["rsize"] > 0)
    chk("rva_off_roundtrip_all_sections", rt)
    # The 0xA00 shortcut must NOT be what the tool uses for a non-.text section,
    # which is the bug this file exists to make impossible.
    chk("non_text_delta_differs_from_text", rdata is not None and text is not None
        and rdata["delta"] != text["delta"])

    funcs = pdata_functions(img)
    chk("pdata_yields_plausible_function_count", len(funcs) > 100000,
        "%d functions" % len(funcs))
    # A function range from .pdata must map back into .text.
    if funcs:
        s0, e0, _ = funcs[0]
        chk("pdata_first_function_is_inside_text",
            text["va"] <= s0 < text["va"] + text["vsize"] and e0 > s0,
            "0x%x..0x%x" % (s0, e0))

    # Known-good string, located by raw search, then xref-counted. This is the
    # check that proves the xref machinery is not blind.
    idx, src = load_xref_index(img, a.cache)
    print("# xref index source: %s (functions decoded %d, gap bytes swept %d)"
          % (src, idx.get("funcs_decoded", -1), idx.get("gap_bytes", -1)))
    hits = [r for r, t in scan_strings(img, ".rdata") if t == "Play_Chainsaw"]
    chk("string_scan_finds_a_known_rdata_string", len(hits) == 1,
        "%d hit(s) at %s" % (len(hits), ", ".join("0x%x" % h for h in hits)))
    if hits:
        n_ptr = len(idx["data_ptr"].get(hits[0], []))
        # AU1's target: the Wwise event name string is reached through a pointer
        # table, not by a RIP-relative load, so this is really a check on the
        # data/ptr channel - which is the only channel that can see it.
        chk("name_string_has_a_pointer_reference", n_ptr > 0,
            "string rva 0x%x held by %d pointer slot(s)" % (hits[0], n_ptr))
    total_rip = sum(len(v) for v in idx["code_rip"].values())
    # 475,874 was the measured count when this tool was written (2026-09-14, this
    # exe, per-function pass + gap sweep). The bound is a blindness check, not a
    # contract: it only has to fail if the sweep stops finding anything.
    chk("xref_index_has_substantial_coverage", total_rip > 400000,
        "%d RIP-relative refs indexed" % total_rip)

    # The documented desync: a plain linear sweep from the top of .text missed
    # these three sites, and each one really is a RIP-relative instruction inside a
    # .pdata function (see `fn --rva` on each: lea rax,[rip+..] at 0x1cfcd94,
    # lea rdx,[rip+..] at 0xa2af76, and the third likewise). The per-function pass
    # must have decoded all three, at those exact sites - this is the check that
    # the fix for the measured bug is still in place.
    all_precise = set()
    for v in idx["code_rip"].values():
        all_precise.update(v)
    for rva in (0x1cfcd94, 0xa2af76, 0xc37539):
        hit = find_function(pdata_functions(img), rva)
        chk("per_function_pass_decoded_site_0x%x" % rva, rva in all_precise,
            "in fn %s" % (("0x%x..0x%x" % (hit[0], hit[1])) if hit else "none"))

    # The raw channel has to see every TARGET the decoded channel sees. It cannot
    # be compared site-by-site: a decoded site is an instruction start and a raw
    # site is the ModRM byte, which are different addresses in the same
    # instruction by construction. A missing TARGET would mean the raw channel is
    # blind to a whole addressing form, and a zero from it would then be worthless.
    missing_tgt = set(idx["code_rip"]) - set(idx["code_rip_raw"])
    chk("raw_channel_sees_every_decoded_target", not missing_tgt,
        "%d target(s) decoded but not raw%s"
        % (len(missing_tgt),
           (": " + ", ".join("0x%x" % t for t in sorted(missing_tgt)[:6]))
           if missing_tgt else ""))

    # The index must be reconstructible: a target it names must really be named by
    # an instruction at the site it reports.
    sample_ok = True
    for tgt, sites in list(idx["code_rip"].items())[:200]:
        site = sites[0]
        ln = disasm_lines(img, site, 15, 1)
        if not ln or ("rva 0x%x" % tgt) not in ln[0]:
            sample_ok = False
            print("#  mismatch: target 0x%x claimed at site 0x%x -> %s"
                  % (tgt, site, ln[0] if ln else "(undecodable)"))
            break
    chk("reported_xref_sites_rederive", sample_ok,
        "first 200 RIP targets re-decoded at their reported sites")

    print("selftest: %d passed, %d failed" % (ok, bad))
    return 0 if bad == 0 else 1


# ------------------------------------------------------------------------ main
def main():
    ap = argparse.ArgumentParser(
        prog="rva.py", description="static-analysis map for the pinned game exe",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", default=DEFAULT_EXE)
    ap.add_argument("--cache", default=CACHE_DEFAULT,
                    help="xref index cache (delete to force a rebuild)")
    sub = ap.add_subparsers(dest="cmd")

    sub.add_parser("sections")
    sub.add_parser("info")
    p = sub.add_parser("imports"); p.add_argument("--filter")
    sub.add_parser("exports")
    p = sub.add_parser("map"); p.add_argument("addrs", nargs="+")
    p = sub.add_parser("hex")
    p.add_argument("--rva", required=True); p.add_argument("--len", type=lambda x: int(x, 0), default=64)
    p = sub.add_parser("bytes")
    p.add_argument("--rva", required=True)
    p.add_argument("--len", type=lambda x: int(x, 0), required=True)
    p.add_argument("--c")
    p = sub.add_parser("dis")
    p.add_argument("--rva", required=True)
    p.add_argument("--len", type=lambda x: int(x, 0), default=256)
    p.add_argument("--count", type=lambda x: int(x, 0))
    p = sub.add_parser("fn")
    p.add_argument("--rva", required=True)
    p.add_argument("--max", type=lambda x: int(x, 0), default=0x4000)
    p = sub.add_parser("funcs")
    p.add_argument("--near"); p.add_argument("--count", action="store_true")
    p.add_argument("--limit", type=int, default=20)
    p = sub.add_parser("strings")
    p.add_argument("--section", help="comma-separated; default .rdata,.data,_RDATA")
    p.add_argument("--min", type=int, default=4)
    p.add_argument("--filter")
    p = sub.add_parser("find")
    p.add_argument("--hex"); p.add_argument("--str"); p.add_argument("--section")
    p = sub.add_parser("strrefs")
    p.add_argument("--str", required=True)
    p = sub.add_parser("xrefs")
    p.add_argument("--rva"); p.add_argument("--str")
    p.add_argument("--kind", default="all",
                   choices=("all", "code", "rip", "raw", "imm", "data", "ptr"))
    sub.add_parser("selftest")

    a = ap.parse_args()
    if not a.cmd:
        print(__doc__)
        return 2
    if not os.path.exists(a.exe):
        print("rva: the target exe does not exist: %s" % a.exe)
        print("rva: pass --exe with the pinned copy; do not let this tool silently")
        print("     analyse a different build.")
        return 2
    img = Image(a.exe)
    fn = {
        "sections": cmd_sections, "info": cmd_info, "imports": cmd_imports,
        "exports": cmd_exports, "map": cmd_map, "hex": cmd_hex,
        "bytes": cmd_bytes, "dis": cmd_dis, "fn": cmd_fn, "funcs": cmd_funcs,
        "find": cmd_find, "strings": cmd_strings,
        "strrefs": cmd_strrefs, "xrefs": cmd_xrefs,
        "selftest": cmd_selftest,
    }[a.cmd]
    try:
        return fn(img, a)
    except ValueError as e:
        print("rva: %s" % e)
        return 2


if __name__ == "__main__":
    sys.exit(main())
