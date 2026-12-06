#!/usr/bin/env python3
"""scan.py - the focused searches the audits keep needing, on top of rva.py.

WHY THIS EXISTS
---------------
rva.py answers questions about an ADDRESS. Every audit in this project starts from
the other end: a string, a subsystem name, or a suspicion that two functions are
the same code. Answering those with rva.py alone means the same four-step dance
every time (find the string -> get its rva -> get its xrefs -> work out which
function each site is in -> disassemble it), retyped slightly differently in a
dozen scratch scripts. Those scripts are how the corpus grew three competing
xref maps.

So the four steps live here once, as three commands that print a labelled answer
rather than raw addresses:

  anchor   string -> rva -> every reference, grouped by kind, each attributed to
           the function that contains it. This is how subsystem code is found in
           an image with no symbols: the code that names a thing at run time is
           the code that implements it.
  callers  function start -> every direct call, every tail-jump, and every
           indirect call that reaches it through a pointer slot (vtable dispatch).
           The distinction matters: the audit corpus repeatedly found behaviour
           that is "vtable-only reachable", which is invisible to a direct-call
           search and looks like dead code.
  dupfuncs functions -> clusters of identical bodies, by content hash over the
           .pdata range. A copy-paste family is a maintainability finding with
           static proof, and it is also how a patch that must be applied to "all
           N copies" gets its N.

Every command prints the exact rva.py-derivable facts it used, so its output can
be re-checked by hand. Output is sorted and has no timestamps.

usage:
  bash tools/py.sh tools/scan.py anchor --str "common_create_save_slot"
  bash tools/py.sh tools/scan.py anchor --str deadZone --dis
  bash tools/py.sh tools/scan.py callers --rva 0xdecc80
  bash tools/py.sh tools/scan.py dupfuncs --min 64 --top 20
  bash tools/py.sh tools/scan.py funcstat --min 4096
"""
import argparse
import hashlib
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rva as R  # noqa: E402


def _attrs(img, idx, target, kind, dis, max_sites):
    """Print the reference census for one target. Returns the site count."""
    precise = idx["code_rip"].get(target, [])
    raw = idx["code_rip_raw"].get(target, [])
    imm = idx["code_imm"].get(target, [])
    ptr = idx["data_ptr"].get(target, [])
    funcs = R.pdata_functions(img)
    shown = 0
    if kind in ("all", "code"):
        for label, sites in (("rip", precise), ("imm", imm)):
            if not sites:
                continue
            print("    %s (%d)" % (label, len(sites)))
            for s in sites[:max_sites]:
                hit = R.find_function(funcs, s)
                where = ("fn 0x%x" % hit[0]) if hit else "gap (no .pdata entry)"
                print("      0x%08x  %s" % (s, where))
                if dis:
                    for ln in R.disasm_lines(img, s, 32, 3):
                        print("        %s" % ln)
                shown += 1
    if kind in ("all", "ptr"):
        if ptr:
            print("    ptr (%d)  [table slots holding this address]" % len(ptr))
            for s in ptr[:max_sites]:
                print("      0x%08x" % s)
                if dis:
                    for ln in R.disasm_lines(img, s, 32, 3):
                        print("        %s" % ln)
            shown += 1
    if kind in ("all", "code") and not precise and raw:
        print("    rip: 0 decoded, but %d raw-byte candidate(s) exist - the "
              "decoded sweep desynced here, so treat 'no code refs' as unproven"
              % len(raw))
    return len(precise) + len(imm) + len(ptr)


def cmd_anchor(img, a):
    """String -> rva -> every reference, attributed to containing functions."""
    idx, src = R.load_xref_index(img, a.cache)
    print("# xref index from %s" % src)
    rc = 0
    for text in a.str:
        found = []
        for sec in (".rdata", ".data", "_RDATA"):
            s = img.section(sec)
            if s is None:
                continue
            buf = img.blob[s["raw"]:s["raw"] + s["rsize"]]
            pat = text.encode("latin1")
            i = buf.find(pat)
            while i >= 0:
                found.append((s["va"] + i, sec))
                i = buf.find(pat, i + 1)
        if not found:
            print("== %r: NOT PRESENT as plain bytes in any data section" % text)
            rc = 1
            continue
        for r, sec in found:
            print("== %r at rva 0x%x (%s)" % (text, r, sec))
            n = _attrs(img, idx, r, a.kind, a.dis, a.max)
            print("   -> %d decoded/imm/ptr reference(s)" % n)
            if n == 0:
                print("   -> no static reference: this string is reachable only "
                      "from data, or from code the sweeps cannot see")
    return rc


def cmd_callers(img, a):
    """Who reaches this function: direct calls, tail jumps, and pointer slots."""
    rva = R.to_rva(img, *R.parse_addr(a.rva))
    idx, src = R.load_xref_index(img, a.cache)
    funcs = R.pdata_functions(img)
    hit = R.find_function(funcs, rva)
    print("# xref index from %s" % src)
    print("# target rva 0x%x%s" % (rva, (" in fn 0x%x..0x%x" % (hit[0], hit[1]))
                                  if hit else " (no .pdata entry)"))
    imm = idx["code_imm"].get(rva, [])
    ptr = idx["data_ptr"].get(rva, [])
    direct, tail = [], []
    for s in imm:
        ln = R.disasm_lines(img, s, 16, 1)
        if not ln:
            direct.append(s)
            continue
        (tail if ("jmp" in ln[0].split()[1] or " jmp " in ln[0]) else direct).append(s)
    print("direct call/jmp sites: %d" % len(direct))
    for s in direct[:a.max]:
        h = R.find_function(funcs, s)
        print("  0x%08x  from fn %s" % (s, ("0x%x" % h[0]) if h else "gap"))
        if a.dis:
            for ln in R.disasm_lines(img, s, 16, 1):
                print("    %s" % ln)
    print("tail-jump sites: %d" % len(tail))
    for s in tail[:a.max]:
        print("  0x%08x" % s)
    print("pointer slots holding this address (vtable/dispatch reachability): %d"
          % len(ptr))
    for s in ptr[:a.max]:
        owner = img.section_of(s)
        print("  0x%08x  (%s)" % (s, owner["name"] if owner else "?"))
    if not (direct or tail or ptr):
        print("# NO reference of any kind found. Before reporting this as dead code:")
        print("#   run `rva.py xrefs --rva 0x%x --kind raw` and check the raw channel,"
              % rva)
        print("#   and remember a value computed at run time (computed jump, VM bytecode")
        print("#   operand, script binding) has no static reference at all.")
    return 0


def cmd_dupfuncs(img, a):
    """Cluster .pdata functions by body hash - the copy-paste families."""
    funcs = R.pdata_functions(img)
    text = img.section(".text")
    byhash = {}
    for start, end, _ in funcs:
        size = end - start
        if size < a.min or size > a.max:
            continue
        if start < text["va"] or end > text["va"] + text["vsize"]:
            continue
        body = img.read_rva(start, size)
        if body is None or len(body) != size:
            continue
        h = hashlib.sha1(body).hexdigest()
        byhash.setdefault((h, size), []).append(start)
    clusters = [(size, sorted(v)) for (h, size), v in byhash.items()
                if len(v) > 1]
    clusters.sort(key=lambda sv: (-len(sv[1]), sv[1][0]))
    total_sites = sum(len(v) for _, v in clusters)
    print("# functions with a .pdata entry and size in [%d, %d]: %d"
          % (a.min, a.max, sum(len(v) for v in byhash.values())))
    print("# identical-body clusters: %d, covering %d function(s)"
          % (len(clusters), total_sites))
    if a.size_waste:
        print("# duplicate bytes beyond the first copy of each cluster: %d"
              % sum((len(v) - 1) * size for size, v in clusters))
    for size, v in clusters[:a.top]:
        print("  %d copies x %d bytes: %s"
              % (len(v), size, ", ".join("0x%x" % s for s in v[:a.per])))
    return 0


def cmd_funcstat(img, a):
    """The size distribution of .pdata functions, and the outliers."""
    funcs = R.pdata_functions(img)
    sizes = sorted((e - s, s) for s, e, _ in funcs)
    print("# %d functions; total %d bytes" % (len(funcs), sum(x[0] for x in sizes)))
    print("# smallest %d, largest %d, median %d"
          % (sizes[0][0], sizes[-1][0], sizes[len(sizes) // 2][0]))
    big = [x for x in sizes if x[0] >= a.min]
    print("# %d function(s) at or above %d bytes" % (len(big), a.min))
    for size, start in sorted(big, reverse=True)[:a.top]:
        print("  0x%08x  %8d bytes" % (start, size))
    return 0


def main():
    ap = argparse.ArgumentParser(prog="scan.py")
    ap.add_argument("--exe", default=R.DEFAULT_EXE)
    ap.add_argument("--cache", default=R.CACHE_DEFAULT)
    sub = ap.add_subparsers(dest="cmd")

    p = sub.add_parser("anchor")
    p.add_argument("--str", action="append", required=True)
    p.add_argument("--kind", default="all", choices=("all", "code", "ptr"))
    p.add_argument("--dis", action="store_true")
    p.add_argument("--max", type=int, default=8)

    p = sub.add_parser("callers")
    p.add_argument("--rva", required=True)
    p.add_argument("--dis", action="store_true")
    p.add_argument("--max", type=int, default=12)

    p = sub.add_parser("dupfuncs")
    p.add_argument("--min", type=int, default=64)
    p.add_argument("--max", type=int, default=1 << 20)
    p.add_argument("--top", type=int, default=20)
    p.add_argument("--per", type=int, default=8)
    p.add_argument("--size-waste", action="store_true")

    p = sub.add_parser("funcstat")
    p.add_argument("--min", type=int, default=4096)
    p.add_argument("--top", type=int, default=20)

    a = ap.parse_args()
    if not a.cmd:
        print(__doc__)
        return 2
    img = R.Image(a.exe)
    return {"anchor": cmd_anchor, "callers": cmd_callers,
            "dupfuncs": cmd_dupfuncs, "funcstat": cmd_funcstat}[a.cmd](img, a)


if __name__ == "__main__":
    sys.exit(main())
