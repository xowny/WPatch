#!/usr/bin/env python3
"""w27_sig_oracle.py - compare this module's hook typedefs against the SDK.

WHAT IT CATCHES, AND WHAT IT CANNOT
    This is a LAYOUT check. The module's typedefs use `void*` and `usize` rather
    than the SDK's own types, so what is being compared is the shape of a call, not
    its type identity.

      * It WILL catch a return-type slip. `HRESULT` is 4 bytes and `void` is 0, so
        the HRESULT-vs-void defect that produced the 614,607 census run is exactly
        the shape this detects.
      * It WILL catch parameter-count drift.
      * It will NOT catch handle-by-value versus `void**`. On x64 a
        D3D12_CPU_DESCRIPTOR_HANDLE and a pointer are both 8 bytes, which is
        precisely why that defect shipped and reached a running game. Nothing in
        this tool distinguishes them, and nothing in a size-based check ever can.
        What does catch it is the type itself: `usize dest` rather than `void** out`
        makes dereferencing the mistake unrepresentable, which is why the source
        spells it that way.

    Stated plainly because a gate that is understood to catch a class is worth
    keeping, and one that is believed to catch more than it does gets trusted for
    the wrong thing.

WHY THIS EXISTS
    A hook typedef that drifts from the SDK does not fail to compile. It compiles,
    links, installs, and is wrong at run time. The cost was already paid twice:

      * `WP_CREATE_RTV_FN` was declared returning HRESULT where the SDK returns
        void, so the hook read the result of a void function out of an
        uninitialised RAX. The census then ran 614,607 times in the 2026-10-01 boot
        purely because that register happened to read 0, and a build where it read
        anything else would have stopped the census dead and silently. A whole boot
        cycle was consumed by a defect no gate could see.

    * `WP_CENSUS_GETDESC_FN` / `WP_GETDESC_FN` were REMOVED 2026-10-02 (wave 35),
      and THE ENTRY THIS PARAGRAPH CORRECTS WAS ALSO WRONG - which is why it is
      kept here rather than deleted.

      It argued that a 56-byte by-value return takes a hidden first-argument
      buffer, so the correct call was `(out, self)` with `out` in RCX. That
      return-size rule is about FREE functions. For a virtual MEMBER function
      MSVC x64 keeps `this` in RCX and passes the caller's out-pointer in RDX -
      exactly what the shipped game does at WWE2K23_x64.exe+0x1b31263
      (`mov rcx, rdi` / `lea rdx, [rsp+0x98]`). So `(out, self)` was BACKWARDS
      too, and "fixing" the order on 2026-10-01 moved it from one wrong answer
      to the other. The callee was handed a zeroed stack local as `this` and the
      live resource as `RetVal`, and wrote 56 bytes over that resource, vtable
      pointer included - the 2026-10-02 boot crash. Wave 33 corrected a vtable
      subscript on that same line, the guard started passing, and the call ran
      for the first time in this project's history.

      "Confirmed by reading generated assembly" is the sentence that should stop
      a reviewer: it verified a synthetic caller of the by-value form and
      generalised to a member call, where the two disagree.

      THE ORACLE REPORTED THIS DEFECT AND WAS IGNORED, which is the part
      worth remembering.

      It did NOT report these typedefs as correct. `WP_SIG` compares
      `ret_is_void` as well as arity (w27_sig_oracle.cpp:74) and sets `rc = 1`
      when they differ (:86). `ID3D12Resource::GetDesc` returns
      `D3D12_RESOURCE_DESC` by value, so `S::ret_is_void` is false, while both
      typedefs returned `void`, so `O::ret_is_void` is true - they differed, the
      row printed **MISMATCH**, and the TU exited non-zero.

      What it did with that verdict is the actual failure. This wrapper collects
      mismatching lines into `diffs`, PRINTS them, and returns 0 - it fails only
      when the TU does not compile (:277-281, :285-288). That is W29-09's
      judgement, "a blanket automated signature verdict is unsound for this ABI",
      implemented as designed. The consequence is that a correct report nobody
      is required to act on protects nothing: the MISMATCH sat in the log, the
      typedefs stayed, and the next boot crashed.

      The arity the oracle checked was never the problem - both had two
      parameters. It was the RETURN TYPE, and the two sides did not agree; the
      gate had the right answer and no enforcement.

      So the general lesson is not "a signature can be self-consistent and still
      be wrong" - it is that a demoted gate is not coverage, however correct it
      is. The wave-35 fix removes the call rather than trusting either the
      verdict or the argument order.

    G30 already does this for vtable INDICES. This is the same idea on the other
    half of the same declaration.

WHY IT REPORTED RATHER THAN FAILED - AND WHY IT NOW FAILS
    The demotion was reasoned, and the reasoning is preserved below because it is
    what made the tool so persuasive to the next reader. It was also wrong on all
    three counts, and each is now settled by measurement rather than by argument.

      1. REFUTED - and this one caused the crash. `(Out*, This)` was called "the
         ABI-correct way to name a hidden-buffer return". It is not. That rule puts
         the buffer FIRST for FREE functions; GetDesc is a virtual MEMBER call, so
         `this` keeps RCX and the destination arrives in RDX. The shipped game's
         own call site at WWE2K23_x64.exe+0x1b31263 is
             movq (%rdi), %rax / leaq 0x98(%rsp), %rdx / movq %rdi, %rcx
             callq *0x50(%rax)
         so the correct spelling is `(self, out)`. `(Out*, This)` is the
         transposition that wrote 56 bytes over a live resource. Those typedefs
         were deleted in wave 35 and never type-matched anything.
      2. REFUTED - and it had already stopped being true before the demotion was
         written. The phantom trailing `u32 index` was removed from
         WP_DEV_CREATESRV_FN and WP_DEV_CREATEUAV_FN, which have reported OK
         against d3d12.h:9058 and :9063 ever since. `DestViewRange`, the parameter
         this objection was really about, occurs ZERO times in this SDK header.
      3. REFUTED as an ABI claim. `CreateDescriptorHeap` differs only in the return
         type's NAME - SDK `ID3D12DescriptorHeap*`, ours `void*`, one pointer in
         RAX either way - and both sides measure arity 4. It is the single named
         entry in EXEMPT.

    The general principle - "a gate that fires on correct code gets switched off,
    and a switched-off gate protects nothing" - was sound and is why this tool has
    a coverage rule and a rot guard. What it does not license is demoting a gate
    on objections that were never measured. This one was a report for eight waves,
    it printed MISMATCH for the GetDesc return type the whole time, and the game
    crashed on the next boot.

    So the comparison is a CHECKLIST: it forces every hook typedef to be looked at,
    which is exactly how the GetDesc bug was found. Each difference is verified
    against generated assembly by hand before it is called a defect.

    The one thing that DOES fail is the coverage rule below, because that is a fact
    about this repository rather than about the ABI.

COVERAGE IS ENFORCED
    Every `WP_*_FN` typedef in src/d3d12/d3d12.cpp must have a WP_SIG row in the
    oracle TU. A typedef with no row is a FAILURE, not a skip - otherwise adding a
    hook and forgetting to check it would quietly reduce coverage while the tool
    stayed green, which is the failure mode G30 was written to prevent.

USAGE
    python tools/w27_sig_oracle.py
"""
from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLANG = r"C:/Program Files/LLVM/bin/clang.exe"
SDK_DIR = r"C:/Program Files (x86)/Windows Kits/10/Include/10.0.26100.0"
TU = os.path.join(ROOT, "tools", "w27_sig_oracle.cpp")
CPP = os.path.join(ROOT, "src", "d3d12", "d3d12.cpp")
# The module's hook typedefs are spread across three files, and the two overrides
# below exist so a negtest can plant a defect in EITHER one without losing the
# others.
#
# `--hdr` was added in wave 36 and the reason is worth keeping. The GTAO/SSS call
# chain - including WP_CL_DISPATCH_FN, the exact typedef G34b plants a defect into
# - moved out of the .cpp and into d3d12.h. Repointing `--cpp` at the header, which
# was the obvious one-word fix, REPLACED the .cpp slot rather than adding to it, so
# fifteen live typedefs stopped being seen and the gate correctly reported them as
# missing. The seam has to be able to override the header on its own; otherwise
# there is no way to test the header at all.
HDR = os.path.join(ROOT, "src", "d3d12", "d3d12.h")
SRC_HEADERS = [os.path.join(ROOT, "src", "wpatch.h"), HDR]

# `typedef RET (__stdcall* NAME)(args);` - possibly spanning lines. The return type
# may be a POINTER (`void*`), which the first version of this pattern did not allow,
# which silently hid both `void*`-returning typedefs.
#
# It may also be a TAGGED type - `struct D3D12_CPU_DESCRIPTOR_HANDLE` - which is
# TWO tokens where the pattern allowed one. Added 2026-10-02 for
# WP_HEAP_CPUH_FN/WP_HEAP_GPUH_FN, whose correct fix is to return the 8-byte handle
# BY VALUE; with the old pattern the typedef silently stopped being extracted, the
# generated TU named a type that did not exist, and the oracle reported
# ORACLE-FAILED. That is the third time this one pattern has hidden a typedef
# rather than checking it, and each time the symptom was "the TU does not compile".
# The prefix is OPTIONAL, so every string that matched before still matches
# identically - this widens coverage and cannot introduce a new match.
TYPEDEF = re.compile(
    r"typedef\s+((?:(?:struct|union|enum)\s+)?[A-Za-z_][\w:]*\s*\*?)\s*"
    r"\(\s*__stdcall\s*\*\s*(WP_[A-Z0-9_]+_FN)\s*\)"
    r"\s*\(([^;]*?)\)\s*;",
    re.S)

# `typedef WP_OTHER_FN WP_ALIAS_FN;` - an ALIAS, carrying no parameter list of
# its own. Added 2026-10-02: the dispatch path's copy of the
# CreateCommittedResource signature became an alias of the hook's typedef, so
# the two cannot drift apart again. TYPEDEF cannot see an alias, so without this
# the TU's WP_SIG row for the aliased name reads as a name that does not exist,
# and the oracle fails on a change that made the signature STRICTLY safer.
# Resolving it keeps that row verified against the typedef it actually names.
ALIAS = re.compile(r"typedef\s+(WP_[A-Z0-9_]+_FN)\s+(WP_[A-Z0-9_]+_FN)\s*;")

# Not a D3D12 COM signature; the oracle has nothing to say about it.
NOT_D3D12 = {"WP_RTL_PCTOFILEHEADER_FN"}

# Typedefs allowed to differ from the SDK declaration they are checked against,
# each with the reason it is sound. NAMED, never pattern-matched: an exemption that
# nobody can name is an exemption nobody can review.
#
# Every entry here is a TYPE-NAMING difference with an identical ABI. The test is
# not "does it look harmless" - it is "would the generated code behave the same":
# same register in, same register out, same stack.
#
# ---------------------------------------------------------------------------------
# WHAT THIS GATE DOES NOT PROVE. Read this before treating a green G34 as "the
# signatures are right".
#
# FnInfo compares ARITY and a coarse RETURN TRAIT - void / hresult / u32 / u64 /
# ptr - and nothing else. It does NOT compare per-parameter types. So a green G34
# means "every typedef has the SDK's parameter COUNT and a compatible return
# trait". It does not mean `pDesc` and `pResource` are in the right order, that a
# descriptor pointer has not been swapped for a handle, or that two adjacent
# pointer parameters are not transposed. Those are exactly the defects that have
# bitten this module, and the inference "G34 is green, therefore the signature is
# right" is what produced the phantom-stride-index claim in W29-04.
#
# The cheap strengthening, deliberately NOT taken: comparing each parameter
# position's size class (pointer vs scalar) would catch a swapped-descriptor bug
# without false-firing on `void*` vs `ID3D12Resource*`. It is not taken because a
# partially-sound new rule that has never false-fired is still an unproven rule,
# and W29-09 exists as the scar from trusting one. The honest position is that the
# limit is recorded here, not papered over.
#
# TRIED 2026-10-02 (wave 36) AND MEASURED, not assumed. A per-parameter
# pointer-class bitmask (bit N set when parameter N is a pointer) was implemented
# in w27_sig_oracle.cpp, run against the real header, and REVERTED. It false-fired
# on 8 of 30 rows on first contact. Worked example - WP_CL_SETTABLE_FN:
#
#   ours  (void* cl, u32 index, void* gpu_base)      mask 0b101
#   SDK   (UINT, D3D12_GPU_DESCRIPTOR_HANDLE)        mask 0b000
#
# The last argument differs only in class: the SDK passes a one-register-wide
# struct BY VALUE and the module passes a pointer to the heap base it computed
# itself. On x64 those occupy the same register, so the ABI is identical - the
# same deliberate substitution already exempted for WP_CREATE_RTV_FN's `usize
# dest`. Every other false fire had the same shape.
#
# So the rule is unsound as stated: `is_pointer` cannot see the x64 register
# class, and a pointer and a small by-value struct are the SAME class. Making it
# sound means modelling INTEGER-class versus MEMORY-class, which is a larger
# piece of work AND would then be a new rule that has never false-fired - the
# exact condition W29-09 warns about. The revert is the finding. 8 unexplained
# fires on a load-bearing gate is worse than a recorded gap, and "fixing" them
# by re-ordering arguments is the mistake this file already warns against twice.
#
# TWO MORE ATTEMPTS, both measured, both reverted (same day, same conclusion):
#
#   2. exact `sizeof` per position - 6 false fires, down from 8. It correctly
#      accepted WP_CL_SETTABLE_FN / WP_CL_SETCBV_FN / WP_DEV_CREATEUAV_FN, the
#      three whose only difference was pointer-vs-by-value-struct. So `sizeof`
#      IS strictly better than `is_pointer` for the cases that motivated it.
#   3. ABI CLASS only (`sizeof > 8`) - still 6 false fires, NO improvement.
#      PARTLY DIAGNOSED, NOT ruled out. An earlier version of this note claimed
#      the 6 were "not explained by size"; that was WRONG and is corrected
#      here. Three of them ARE a size artifact:
#
#        sizeof(const IID&) == 16, not 8. sizeof(T&) is the size of the
#        REFERENT, and IID is 4+2+2+8. So under a `> 8` rule REFIID buckets
#        MEMORY while our `const WpGuid*` (d3d12.h:967, :969) buckets INTEGER,
#        and the row fails on a spelling difference that is not an ABI one -
#        REFIID is passed in a register. Verified by compiling a probe with the
#        same target triple: sizeof(const IID&)=16, sizeof(void*)=8.
#
#        That fixes exactly 3 rows - WP_DEV_CREATEROOTSIG_FN,
#        WP_DEV_CREATECOMPUTEPSO_FN, WP_CREATE_DEVICE_FN - and the rule would
#        have to classify a reference as POINTER-SIZED rather than by its
#        referent, since that is what the ABI passes.
#
#      GENUINELY UNDIAGNOSED: WP_DEV_CREATECMDQUEUE_FN,
#      WP_DEV_CREATECOMMITTED_FN and WP_DEV_CREATECOMMITTED_HOOK_FN. No
#      reference, no size difference, and no explanation established. They are
#      the leading next hypothesis to test, not a closed question.
#
# So the progression is 8 -> 6 -> 6 and the rule is still unsound. The size of
# a parameter is evidently not the property that separates these rows, and
# finding the property that does is a bigger investigation than this gate is
# worth on its own. Stopped on the stagnation rule rather than shipping a
# load-bearing gate with six unexplained failures.
EXEMPT = {
    "WP_DEV_CREATEDESCHEAP_FN": (
        "SDK returns ID3D12DescriptorHeap*; ours returns void*. One pointer in "
        "RAX either way - the module never names the interface type and the out "
        "pair carries it instead. Identical ABI, different spelling."
    ),
}


def extract_scalars():
    """The project's own scalar/GUID declarations, copied from their real homes.

    COPIED rather than restated: restating `usize` as `unsigned long long` is correct
    only until someone narrows it, and a tool whose whole claim is that it judges the
    shipped declaration must compile the shipped declaration.
    """
    out = []
    wp = open(os.path.join(ROOT, "src", "wpatch.h"), encoding="utf-8").read()
    for name in ("u8", "u16", "u32", "u64", "usize"):
        m = re.search(r"^typedef\s+[^\n;]*\b%s\s*;" % name, wp, re.M)
        if not m:
            raise AssertionError("scalar %s not found in src/wpatch.h" % name)
        out.append(" ".join(m.group(0).split()))
    d3 = open(os.path.join(ROOT, "src", "d3d12", "d3d12.h"), encoding="utf-8").read()
    m = re.search(r"typedef struct WpGuid\s*\{.*?\}\s*WpGuid\s*;", d3, re.S)
    if not m:
        raise AssertionError("WpGuid not found in src/d3d12/d3d12.h")
    out.append(" ".join(m.group(0).split()))
    return out


def resolve_aliases(text, out):
    """Fold `typedef A_FN B_FN;` into `out` so B is checked as A.

    An alias has no signature of its own to extract, so without this it is
    invisible to TYPEDEF and its WP_SIG row reads as a name that does not exist.
    Folding it in means the row is still verified - against the typedef it names,
    which is the whole guarantee an alias offers. Chains are followed, and a
    dangling alias is left out rather than silently mapped to nothing.
    """
    # INVERTED DELIBERATELY. ALIAS yields (target, alias_name), so a plain
    # dict(findall(...)) would be keyed by the TARGET and every lookup would
    # resolve the wrong way round - silently folding nothing, which is exactly
    # what it did until this line was written out.
    alias = {a: t for t, a in ALIAS.findall(text)}
    for name in alias:
        target = alias[name]
        seen = {name}
        while target in alias and target not in seen:
            seen.add(target)
            target = alias[target]
        if target in out:
            out[name] = out[target]
    return out


def _read_all(paths):
    """Concatenate the sources the module's typedefs actually live in.

    ONE FILE IS NOT ENOUGH, and the symptom is the exact one this oracle has now
    produced twice: WP_HEAP_CPUH_FN/WP_HEAP_GPUH_FN moved from d3d12.cpp to
    d3d12.h so the selftest could drive a stub through the same declaration, and
    the extractor - pointed at d3d12.cpp alone - reported the names as
    non-existent. The generated header has always CLAIMED to copy from
    src/wpatch.h, src/d3d12/d3d12.h and src/d3d12/d3d12.cpp; that claim was
    false. Aliases also resolve across the boundary, so the text has to be joined
    before either pass runs.
    """
    if isinstance(paths, str):
        paths = [paths]
    return "\n".join(open(p, encoding="utf-8").read() for p in paths)


def read_typedefs(paths):
    """{name: return_type} for every WP_*_FN typedef in `paths`, aliases included."""
    text = _read_all(paths)
    out = {}
    for ret, name, _args in TYPEDEF.findall(text):
        if name not in NOT_D3D12:
            out[name] = " ".join(ret.split())
    return resolve_aliases(text, out)


def extract_verbatim(paths, names):
    """The exact `typedef ... NAME(...);` text for each name, for re-emission.

    An alias has no text of its own, so it is answered with the text of the
    typedef it names - which is precisely what should be compiled to check it.
    """
    text = _read_all(paths)
    out = {}
    for m in TYPEDEF.finditer(text):
        if m.group(2) in names and m.group(2) not in out:
            out[m.group(2)] = " ".join(m.group(0).split())
    alias = {a: t for t, a in ALIAS.findall(text)}   # inverted; see resolve_aliases
    for name in names:
        if name in out or name not in alias:
            continue
        target = alias[name]
        seen = {name}
        while target not in out and target in alias and target not in seen:
            seen.add(target)
            target = alias[target]
        if target in out:
            # The rename is a whole-token substitution of the TARGET's name, and
            # the target's name appears in its own typedef only - never in the
            # parameter list - so this cannot corrupt the signature.
            out[name] = out[target].replace(target, name)
    return out


def checked_labels(tu_text):
    return set(re.findall(r'WP_SIG\(\s*"([^"]+)"', tu_text))


def classify(lines, exempt):
    """Split WP_SIG output into (fatal, exempted, stale).

    PURE, and deliberately so. main() compiles a TU, runs it and prints; this
    decides. A verdict that cannot be exercised without a compiler, an SDK and a
    temp directory is a verdict nobody will ever test, and an untested verdict is
    how a gate becomes a report again - which is what happened here for eight
    waves. Every branch below is reachable from a list of strings.

    `stale` covers BOTH failure modes of a bad exemption entry: one that names a
    typedef whose signature has since been corrected, and one that names nothing
    at all (a typo, or a typedef deleted). Both leave a hole that a later defect
    can walk into silently, so both fail.
    """
    diffs = []
    for line in lines:
        parts = line.split()
        if len(parts) >= 3 and parts[0] == "WP_SIG" and parts[2] != "OK":
            diffs.append(line)
    fatal, exempted = [], []
    for d in diffs:
        label = d.split()[1]
        (exempted if label in exempt else fatal).append(d)
    stale = [name for name in sorted(exempt)
             if not any(d.split()[1] == name for d in exempted)]
    return fatal, exempted, stale


def main() -> int:
    ap = argparse.ArgumentParser()
    # There is deliberately no --strict flag. It used to exist and do nothing,
    # documented as "report-only by design"; once the gate became hard that left a
    # switch whose NAME promised enforcement the tool did not have, which is the
    # kind of thing that gets run by someone expecting it to bite. Strictness is
    # now unconditional - there is no flag that turns it off.
    ap.add_argument("--hdr", default=HDR,
                    help="the d3d12 header whose typedefs are judged. A SEPARATE "
                         "override from --cpp on purpose: pointing --cpp at the "
                         "header would replace the .cpp slot and hide everything "
                         "still declared there.")
    ap.add_argument("--cpp", default=CPP,
                    help="the module whose typedefs are judged. Exists so a negtest "
                         "can hand this gate a DELIBERATELY WRONG source and require "
                         "a non-zero exit; without it the gate can only ever be seen "
                         "passing.")
    args = ap.parse_args()

    if not os.path.isdir(SDK_DIR):
        print("ORACLE-FAILED: SDK not found at %s" % SDK_DIR)
        return 2
    if not os.path.isfile(TU) or not os.path.isfile(args.cpp):
        print("ORACLE-FAILED: missing %s or %s" % (TU, args.cpp))
        return 2

    srcs = [os.path.join(ROOT, "src", "wpatch.h"), args.hdr, args.cpp]
    typedefs = read_typedefs(srcs)
    if not typedefs:
        print("ORACLE-FAILED: no WP_*_FN typedefs found in %s - the extractor is "
              "broken, and a tool that examines nothing examines nothing" % args.cpp)
        return 2
    checked = checked_labels(open(TU, encoding="utf-8").read())

    missing = sorted(set(typedefs) - checked)
    extra = sorted(checked - set(typedefs))
    if extra:
        print("ORACLE-FAILED: the TU checks names that do not exist in the source: %s"
              % ", ".join(extra))
        return 2
    if missing:
        print("COVERAGE-FAILED: these typedefs have no WP_SIG row in the oracle TU:")
        for m in missing:
            print("  %s" % m)
        print("Add a row. A typedef with no row is unchecked, not exempt.")
        return 1

    verbatim = extract_verbatim(srcs, set(typedefs))
    tmpdir = tempfile.mkdtemp(prefix="wp_sig_oracle_")
    hdr = os.path.join(tmpdir, "w27_our_typedefs.h")
    with open(hdr, "w", encoding="utf-8") as fh:
        fh.write("// GENERATED by tools/w27_sig_oracle.py - do not edit.\n")
        fh.write("// Copied VERBATIM from src/wpatch.h, src/d3d12/d3d12.h and\n")
        fh.write("// src/d3d12/d3d12.cpp so the oracle judges the shipped\n")
        fh.write("// declarations rather than restatements of them.\n")
        fh.write("#pragma once\n")
        fh.write("#include <cstddef>\n")
        for line in extract_scalars():
            fh.write(line + "\n")
        fh.write("\n")
        for name in sorted(verbatim):
            fh.write(verbatim[name] + "\n")

    exe = os.path.join(tmpdir, "sig_oracle.exe")
    cmd = [CLANG, "-target", "x86_64-pc-windows-msvc",
           "-xc++", "-std=c++17", "-fms-extensions",
           "-Wno-ignored-attributes", "-Wno-microsoft-template-shadow",
           "-I%s/um" % SDK_DIR, "-I%s/shared" % SDK_DIR, "-I%s/ucrt" % SDK_DIR,
           "-I" + tmpdir, TU, "-o", exe]
    cp = subprocess.run(cmd, capture_output=True, text=True)
    if cp.returncode != 0:
        print("ORACLE-FAILED: the signature oracle TU did not compile.")
        print(cp.stdout[-3000:])
        print(cp.stderr[-4000:])
        return 2

    rp = subprocess.run([exe], capture_output=True, text=True)
    lines = [l for l in rp.stdout.split("\n") if l.startswith("WP_SIG ")]
    if not lines:
        print("ORACLE-FAILED: the oracle produced no WP_SIG lines")
        print(rp.stdout[-2000:])
        return 2

    diffs = []
    for line in lines:
        parts = line.split()
        label, verdict = parts[1], parts[2]
        ret = typedefs.get(label, "?")
        print("  %-30s %-9s ours returns %s" % (label, verdict, ret))
        if verdict != "OK":
            diffs.append(line)

    # ---- VERDICT ----------------------------------------------------------
    # G34 is a GATE, not a report, as of 2026-10-02. It spent wave 27 to 35 as a
    # checklist and every one of those weeks it was correct: it printed MISMATCH for
    # both GetDesc typedefs' return type, set rc=1 in the TU, and the game crashed on
    # the next boot. A verdict nobody must act on is not coverage, so the only
    # question left is whether strict comparison is SOUND here. W29-09 said no, on
    # three grounds. Two of them are now measurably dead:
    #
    #   (1) `(Out*, This)` can never type-match a by-value return. Those typedefs
    #       were DELETED in wave 35, not renamed. Nothing can mismatch on them.
    #   (2) the descriptor creators pass a surplus stride index. False since before
    #       this wave: the phantom trailing `u32 index` was removed from
    #       WP_DEV_CREATESRV_FN and WP_DEV_CREATEUAV_FN, and the oracle has been
    #       reporting both OK against d3d12.h:9058 and :9063 ever since.
    #   (3) CreateDescriptorHeap arity. Still true, and it is a TYPE-NAMING
    #       difference, not an ABI one - see EXEMPT below.
    #
    # So exactly one row needs an exemption and it gets a written reason. The list
    # is named rather than pattern-matched, and an exemption that stops being NEEDED
    # is itself a failure: a stale exemption is a hole waiting for the next defect
    # to walk into, and it is the way this list would silently rot.
    real, exempted, stale = classify(lines, EXEMPT)

    print("\nsignatures compared: %d" % len(lines))
    print("differing:            %d  (%d exempt, %d fatal)"
          % (len(diffs), len(exempted), len(real)))

    for label, reason in sorted(EXEMPT.items()):
        print("  EXEMPT %-28s %s" % (label, reason))
    for label in stale:
        print("    ^ STALE: %s is exempt but no longer differs, or names nothing. "
              "Delete it, or the hole it leaves grows silently." % label)
        real.append("WP_SIG %s EXEMPTION-STALE" % label)

    if real:
        print("\nSIGNATURE-MISMATCH - the gate FAILS. Each line is a typedef whose "
              "ABI differs from the SDK declaration it is compared against:")
        for d in real:
            print("  %s" % d)
        print("\nDo not re-order the arguments to make the diff go away. On "
              "2026-10-01 that turned one wrong answer into another and the game "
              "crashed anyway. Read the compiled SDK declaration, and prefer "
              "REMOVING a call over guessing its shape.")
        return 1

    print("\nSIGNATURE-GATE-PASS: every WP_*_FN typedef matches the SDK it is "
          "compared against, except the %d named exemption(s) above." % len(EXEMPT))
    return 0


if __name__ == "__main__":
    sys.exit(main())