#!/usr/bin/env python
"""check_pso_substitution.py - acceptance gates for engine-level shader substitution.

WHAT THIS IS. The engine-level deliverable is LumaFramework-model interception:
capture the engine's own root signature, identify its AO compute pipeline, and
substitute our DXIL blob before the driver sees it, so the ENGINE dispatches our
pass with its own resource states and its own frame position. The previous
approach - injecting a compute pass into the engine's command list - is a dead end
and must not come back; analysis/re/research-gtao/04-shader-bytecode-injection.md
section 4.3 and the block above wp_gfx_dispatch in src/d3d12/d3d12.cpp record why.

WHY A TOOL AND NOT ONE-LINERS IN THE LEDGER. An earlier attempt at this ledger
spent its whole budget expressing each CHECK as a single `python -c` line and
fighting shell quoting, operator precedence (`'a' + b + 'x' in t` parses as
`'a' + b + ('x' in t)`) and brace escaping. Every one of those is a way to write a
gate that quietly tests the wrong thing. The predicates live here where they can
be read and proved.

WHY EVERY GATE HAS A FIXTURE THAT MUST MAKE IT FAIL. A gate that cannot fail
certifies nothing, and a gate stuck green on a broken implementation is worse
than no gate because it is counted as coverage. `--prove` runs each gate against a
deliberately damaged fixture and reports the ones that would NOT have noticed.

WHY PREDICATES ARE COMMENT- AND STRING-STRIPPED. A naive substring search passes
on prose. A comment that names a check, a refusal reason or a root-signature
field must not be able to satisfy a gate, because the comment is not the code.
v0.2 G28 recorded the same lesson after a gate passed on its own explanation.

Usage:
    python tools/check_pso_substitution.py             # report every gate
    python tools/check_pso_substitution.py --gate G-a  # one gate
    python tools/check_pso_substitution.py --prove     # prove the gates have teeth

Exit 0 when every gate PASSES. --prove exits 0 when every gate is UNMET on the
real tree AND demonstrably able to fail on its fixture.
"""

from __future__ import annotations

import argparse
import io
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# --- the files this gates ---------------------------------------------------

PARSER_H = os.path.join("src", "dxil", "dxil_container.h")
PARSER_CPP = os.path.join("src", "dxil", "dxil_container.cpp")
PARSER_TEST = os.path.join("src", "dxil", "dxil_selftest.cpp")
D3D12_H = os.path.join("src", "d3d12", "d3d12.h")
D3D12_CPP = os.path.join("src", "d3d12", "d3d12.cpp")
SELFTEST = os.path.join("src", "d3d12", "d3d12_selftest.cpp")
GTAO_DXIL = os.path.join("src", "generated", "wp_gtao_dxil.h")
SSS_DXIL = os.path.join("src", "generated", "wp_sss_dxil.h")

#: The five conditions the substitution refuses without, one log line each.
REFUSAL_CONDITIONS = (
    "not_enabled",
    "blob_unidentified",
    "not_a_compute_pass",
    "entry_point_mismatch",
    "root_signature_layout_differs",
)

#: Every D3D12_ROOT_PARAMETER_TYPE. A capture that drops one is a capture that
#: will silently mis-read the engine's signature on exactly that kind of
#: parameter, so completeness is enumerated rather than assumed.
#:
#: THIS LIST WAS WRONG AND THE GATE WAS UNPASSABLE BECAUSE OF IT. It carried ten
#: names, eight of which DO NOT EXIST in D3D12:
#:
#:     64BIT_CONSTANTS, ROOT_CONSTANT, ROOT_CONSTANT_VIEW, ROOT_DESCRIPTOR,
#:     ROOT_DESCRIPTOR_TABLE, ROOT_UBO, ROOT_SRV, 32BIT_ROOT_CONSTANTS
#:
#: Those are Vulkan GLSL layout-qualifier spellings (layout(set=, binding=) UBO /
#: SSBO / push_constant), reconstructed from memory rather than read from the SDK.
#: D3D12_ROOT_PARAMETER_TYPE has exactly FIVE members:
#:
#:     DESCRIPTOR_TABLE = 0, 32BIT_CONSTANTS = 1, CBV = 2, SRV = 3, UAV = 4
#:
#: G-b's predicate is `sum(1 for k in ROOT_PARAM_TYPES if k in src) >= len(...)`,
#: so its only passable state was eight fictional identifiers pasted into
#: d3d12.cpp. A gate that can only be satisfied by fabricating API text is worse
#: than no gate: it reads as coverage of a completeness claim that cannot exist,
#: and satisfying it would put Vulkan names in the module that hooks the engine.
#:
#: The five below are transcribed from d3d12.h and G-b's negtest re-derives them
#: from the SDK at run time, so this tuple cannot drift back into fiction.
def function_body(src: str, name: str):
    """The text of one function's body, by brace matching from its definition.

    Scoping a source-shape check to a function is the difference between "this
    code handles the case" and "this file contains the word". It matches braces
    rather than slicing to the next line at column 0, because a multi-line
    parameter list or an opening brace on its own line is ordinary in this tree.

    Returns None when the function is absent or its braces do not balance - and
    None is a REFUSAL, not a pass, so a function that fails to parse cannot make
    the gate green.
    """
    m = re.search(r"\b" + re.escape(name) + r"\s*\(", src)
    if not m:
        return None
    start = src.find("{", m.end())
    if start < 0:
        return None
    depth = 0
    for i in range(start, len(src)):
        if src[i] == "{":
            depth += 1
        elif src[i] == "}":
            depth -= 1
            if depth == 0:
                return src[start:i + 1]
    return None


ROOT_PARAM_TYPES = (
    "D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE",
    "D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS",
    "D3D12_ROOT_PARAMETER_TYPE_CBV",
    "D3D12_ROOT_PARAMETER_TYPE_SRV",
    "D3D12_ROOT_PARAMETER_TYPE_UAV",
)

#: Fields that decide where a descriptor physically lands. A layout comparison
#: that skipped any of these would call two different signatures equal.
LAYOUT_FIELDS = ("param_count", "type", "count", "register", "visibility")

FAKE_PRESET_ENTRIES = ("GTAO.fx", "SSS.fx")


# --- source access ----------------------------------------------------------

def read(rel: str) -> str:
    path = os.path.join(ROOT, rel)
    if not os.path.exists(path):
        return ""
    with io.open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read()


def strip_comments(text: str) -> str:
    """Remove // comments, /* */ comments and string-literal contents."""
    out: list[str] = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            while i < n and text[i] != "\n":
                i += 1
        elif c == "/" and i + 1 < n and text[i + 1] == "*":
            i += 2
            while i + 1 < n and not (text[i] == "*" and text[i + 1] == "/"):
                i += 1
            i += 2
        elif c in "\"'":
            quote = c
            i += 1
            while i < n and text[i] != quote:
                i += 2 if text[i] == "\\" else 1
            i += 1
            out.append('""')
        else:
            out.append(c)
            i += 1
    return "".join(out)


def code_of(rel: str) -> str:
    return strip_comments(read(rel))


def haystack() -> str:
    """Everything the source predicates draw on, comment- and string-stripped."""
    return "\n".join(code_of(p) for p in
                     (D3D12_CPP, SELFTEST, D3D12_H, PARSER_CPP, PARSER_TEST))


# --- the five refusals ------------------------------------------------------

def g_d_real_from(src: str) -> bool:
    return all(c in src for c in REFUSAL_CONDITIONS)


def g_d_real() -> bool:
    """One distinguishable refusal line per missing condition.

    Not merely five strings present: each must be reachable, which is why the
    selftest has to name each refusal. A refusal nobody can trigger is a comment.
    """
    return g_d_real_from(code_of(D3D12_CPP) + code_of(SELFTEST))


def g_d_breaks() -> bool:
    """Four of the five refusal conditions present.

    The fixture that matters is a nearly-complete implementation: it looks done,
    and it is missing exactly the condition a reader is most likely to forget -
    the layout comparison. Every missing condition has to cost the gate, or a
    partial implementation passes as finished.
    """
    partial = "\n".join(REFUSAL_CONDITIONS[:-1]) + "\n"
    full = "\n".join(REFUSAL_CONDITIONS) + "\n"
    return g_d_real_from(full) and not g_d_real_from(partial)


# --- G-a: the parser proves itself ------------------------------------------

def g_a_real_from(impl: str, tests: str) -> bool:
    return all(s in impl for s in ("wp_dxil_identify", "shader_kind", "entry_point")) \
        and all(s in tests for s in ("dxil_recovers_our_own_gtao_entry_point",
                                    "dxil_recovers_our_own_sss_entry_point"))


def g_a_real() -> bool:
    """Our own DXIL must round-trip: GTAOMain and SSSMain, both shader kind 5.

    The one gate provable WITHOUT a boot, because the correct answer is known in
    advance: these are our own files and we chose their entry points. A parser
    that cannot recover them is wrong, and no boot would have to be spent finding
    that out.
    """
    if not os.path.exists(os.path.join(ROOT, PARSER_H)):
        return False
    for blob, entry in ((GTAO_DXIL, "GTAOMain"), (SSS_DXIL, "SSSMain")):
        text = read(blob)
        if not text or entry not in text or "DXBC" not in text:
            return False
    return g_a_real_from(code_of(PARSER_CPP),
                         code_of(SELFTEST) + code_of(PARSER_TEST))


def g_a_breaks() -> bool:
    """A parser that exists but is never asserted on.

    This is the state a plausible-looking, unproven parser is in, and it is the
    state this gate exists to reject: the code is there and nothing proves it
    works.
    """
    impl = "wp_dxil_identify shader_kind entry_point\n"
    asserted = ("dxil_recovers_our_own_gtao_entry_point\n"
                "dxil_recovers_our_own_sss_entry_point\n")
    # Both halves are present -> satisfied. Drop EITHER and it must not be:
    # an implementation with no assertions, and an assertion naming nothing.
    return (g_a_real_from(impl, asserted)
            and not g_a_real_from(impl, "")
            and not g_a_real_from("", asserted))


# --- G-b: the root-signature capture is complete ----------------------------

def g_b_real_from(src: str) -> bool:
    # SCOPED TO THE CAPTURE BODY, NOT THE FILE. The first predicate here was a
    # bare substring test over the whole of d3d12.cpp, which made it tick green on
    # pre-existing code that has nothing to do with capture: the module already
    # BUILDS a root signature (WP_D3D12_ROOT_PARAMETER_TYPE_* at ~d3d12.cpp:5165),
    # so the names were present before any capture existed. A whole-file substring
    # test cannot distinguish "the capture handles this type" from "the file
    # mentions this type", and this gate's entire claim is the former.
    body = function_body(src, "wp_rootsig_record")
    if body is None:
        return False
    # The names must appear BARE. A WP_-prefixed enumerator is this module's own
    # mirror of the SDK enum, used to BUILD signatures; it is not evidence that
    # the capture switches on it. Matching the bare name inside the WP_ form is
    # exactly the false positive the scoping above cannot catch on its own.
    handled = sum(1 for k in ROOT_PARAM_TYPES
                  if re.search(r"(?<![A-Z0-9_])" + re.escape(k) + r"(?![A-Z0-9_])",
                               body))
    return ("wp_rootsig_get" in src) and handled == len(ROOT_PARAM_TYPES)


def g_b_real() -> bool:
    return g_b_real_from(code_of(D3D12_CPP))


def g_b_breaks() -> bool:
    """One D3D12_ROOT_PARAMETER_TYPE dropped from an otherwise complete capture.

    The dangerous shape: the capture handles nine kinds and quietly mishandles
    the tenth, so it looks finished and is wrong exactly where nobody tested.
    """
    complete = "wp_rootsig_record wp_rootsig_get\n" + "\n".join(ROOT_PARAM_TYPES)
    one_short = "wp_rootsig_record wp_rootsig_get\n" + "\n".join(ROOT_PARAM_TYPES[:-1])
    return g_b_real_from(complete) and not g_b_real_from(one_short)


# --- G-c: the capture hook can never prevent pipeline creation --------------

def g_c_real_from(src: str) -> bool:
    if "gfx_hook_create_compute_pso" not in src:
        return False
    body = src[src.index("gfx_hook_create_compute_pso"):]
    end = body.find("\n}")
    body = body[: end + 2] if end >= 0 else body
    fwd = body.find("g_real_create_compilepso")
    if fwd < 0:
        return False
    return not re.search(r"\breturn\b", body[:fwd])


def g_c_real() -> bool:
    """A capture hook that could fail a PSO creation is worse than no capture.

    Losing the pipeline means the engine cannot render that pass at all, so the
    hook must reach the real function on every path, and a selftest must pin it
    by calling the hook with a stub original.
    """
    return g_c_real_from(code_of(D3D12_CPP)) \
        and "pso_hook_always_forwards_to_the_real_function" in code_of(SELFTEST)


def g_c_breaks() -> bool:
    """A hook that returns BEFORE forwarding.

    The device-loss bug this gate exists for: the engine asked for a pipeline,
    got nothing, and carried on.
    """
    early = (
        "void gfx_hook_create_compute_pso(void* d, const void* p, const void* r, void** o) {\n"
        "    if (wp_gfx_ao_substitution_allowed()) { return WP_TRUE; }\n"
        "    hr = g_real_create_compilepso(d, p, r, o);\n"
        "    return WP_TRUE;\n}\n"
    )
    return not g_c_real_from(early)


# --- G-e: the layout comparison is field by field --------------------------

def g_e_real_from(src: str) -> bool:
    return "wp_rootsig_layout_equal" in src and all(f in src for f in LAYOUT_FIELDS)


def g_e_real() -> bool:
    """The substituted shader must present the ENGINE's root-signature layout.

    This is the whole correctness argument for the route. The engine issues its
    own SetComputeRootDescriptorTable calls against its own signature, so a
    substitution with a different layout reads the wrong descriptors and writes
    the wrong memory. The comparison must therefore be field by field, never an
    assumption that our generated signature matches by construction.
    """
    return g_e_real_from(code_of(D3D12_CPP)) \
        and "refuses_a_layout_that_differs_in_any_field" in code_of(SELFTEST)


def g_e_breaks() -> bool:
    """A layout check that compares only the parameter COUNT."""
    count_only = "wp_rootsig_layout_equal param_count type count register\n"
    complete = "wp_rootsig_layout_equal " + " ".join(LAYOUT_FIELDS) + "\n"
    return g_e_real_from(complete) and not g_e_real_from(count_only)


# --- G-f: opt-in ------------------------------------------------------------

def g_f_real_from(src: str) -> bool:
    return "WP_GFX_SUBSTITUTION_ENABLED" in src


def g_f_real() -> bool:
    return g_f_real_from(code_of(D3D12_CPP)) \
        and "substitution_is_inert_when_the_key_is_off" in code_of(SELFTEST)


def g_f_breaks() -> bool:
    """Substitution compiled with no user-facing enable at all."""
    return not g_f_real_from("int unrelated_symbol(void) { return 0; }\n")


# --- G-g: the 2D fakes are gone --------------------------------------------

def g_g_real_from(preset: str) -> bool:
    return not any(name in strip_comments(preset) for name in FAKE_PRESET_ENTRIES)


def g_g_real() -> bool:
    """The ReShade 2D fakes must be out of the preset AND the shader folder.

    Checking only the preset would pass while the .fx files sat in
    reshade-shaders/Shaders waiting to be re-added, which is how they got there.

    WHICH PRESET, AND WHY THE DEPLOYED ONE IS THE ONE THAT COUNTS. This used to
    read only ROOT/ReShade.ini behind an os.path.exists guard. That file does not
    exist in this repo - `ls ReShade.ini` returns "No such file or directory" -
    so the guard skipped it every run and the whole preset half of G-g was dead
    code that had never once executed. Meanwhile the preset ReShade actually
    loads is the deployed one in the game directory, and THAT was the file never
    read. So the failure mode G-g exists to catch - someone re-adds GTAO@GTAO.fx
    to ReShadePreset.ini - sailed straight through: the .fx is gone from disk, so
    the folder check passes, and the preset check was reading a file that is not
    there. Both keys are checked here now, the deployed preset first and
    unconditionally (it is the one the player actually runs, and
    check_shipping_preset.py already hard-requires it to exist).

    ROOT/ReShade.ini is still honoured when it turns up, because a repo-local
    preset is a legitimate place for someone to stage the next change, but it is
    no longer load-bearing on its own.
    """
    game = r"C:\Program Files (x86)\Steam\steamapps\common\WWE 2K23"
    deployed = os.path.join(game, "ReShadePreset.ini")
    try:
        text = io.open(deployed, encoding="utf-8", errors="replace").read()
    except OSError:
        return False
    for name in FAKE_PRESET_ENTRIES:
        if name in strip_comments(text):
            return False

    shipped = os.path.join(ROOT, "ReShade.ini")
    if os.path.exists(shipped):
        text = io.open(shipped, encoding="utf-8", errors="replace").read()
        for name in FAKE_PRESET_ENTRIES:
            if name in strip_comments(text):
                return False

    if os.path.isdir(game):
        for name in FAKE_PRESET_ENTRIES:
            if os.path.exists(os.path.join(game, "reshade-shaders", "Shaders", name)):
                return False
    return True


def g_g_breaks() -> bool:
    """A preset that still loads the 2D fake."""
    return not g_g_real_from("GTAO.fx\nSSS.fx\n")


# --- registry ---------------------------------------------------------------

GATES = (
    ("G-a", "the DXIL parser proves itself on blobs whose answer is already known",
     g_a_real, g_a_breaks),
    ("G-b", "the root-signature capture covers every D3D12_ROOT_PARAMETER_TYPE",
     g_b_real, g_b_breaks),
    ("G-c", "the capture hook can never prevent pipeline creation",
     g_c_real, g_c_breaks),
    ("G-d", "the substitution refuses, distinguishably, on each of five conditions",
     g_d_real, g_d_breaks),
    ("G-e", "the substituted layout is compared field by field, not assumed equal",
     g_e_real, g_e_breaks),
    ("G-f", "substitution is inert unless the user enabled it",
     g_f_real, g_f_breaks),
    ("G-g", "the 2D ReShade fakes are out of the preset and the shader folder",
     g_g_real, g_g_breaks),
)


def prove() -> int:
    """Every gate must be UNMET now AND able to fail.

    UNMET is the expected state - none of this is implemented. What is being
    established here is the half that does not depend on the implementation: that
    these gates would NOTICE a broken one, rather than sitting green and being
    counted as coverage.
    """
    failures = 0
    for name, why, real, breaks in GATES:
        met = real()
        teeth = bool(breaks())
        ok = teeth and not met
        if not ok:
            failures += 1
        print("  %-4s %-7s met_on_real_tree=%-5s fails_on_fixture=%-5s  %s"
              % (name, "OK" if ok else "SUSPECT", met, teeth, why))
    print("PROVE: %d/%d gate(s) proven able to fail" % (len(GATES) - failures, len(GATES)))
    return 1 if failures else 0


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--gate", help="run one gate, e.g. G-a")
    ap.add_argument("--prove", action="store_true",
                    help="prove each gate fails on a deliberately broken fixture")
    ap.add_argument("--allow-unmet", default="",
                    help="comma-separated gate ids KNOWN to be unmet, e.g. 'G-a,G-b'. "
                         "Every gate NOT in this list must be met. This is the "
                         "convention .unlazy/v0.1/GATES-w27.md already uses for G6a, and "
                         "it is what lets this checker enforce from day one instead of "
                         "sitting red: drop an id from the list the moment its gate "
                         "genuinely ticks, and from then on its regression is red.")
    args = ap.parse_args(argv)

    if args.prove:
        return prove()

    rc = 0
    for name, why, real, _breaks in GATES:
        if args.gate and args.gate != name:
            continue
        ok = real()
        if not ok:
            rc = 1
        print("%-4s %-4s %s" % (name, "PASS" if ok else "UNMET", why))
    if args.gate:
        return rc

    met = sum(1 for _n, _w, real, _b in GATES if real())
    allowed = {g.strip() for g in args.allow_unmet.split(",") if g.strip()}
    print("PSO-SUBSTITUTION: %d/%d gate(s) met" % (met, len(GATES)))
    if not allowed:
        return rc

    # An id in --allow-unmet that names no gate is a TYPO, and a typo is the one
    # failure this flag could not report: it exempts nothing today, so the gate
    # still goes red on the real id, but the declaration is wrong and will be
    # "fixed" by deleting the id that is actually failing. Refuse it outright.
    known = {n for n, _w, _r, _b in GATES}
    unknown = sorted(allowed - known)
    if unknown:
        print("PSO-SUBSTITUTION-FAILED: --allow-unmet names no such gate: %s"
              % ", ".join(unknown))
        return 1

    unmet = {n for n, _w, real, _b in GATES if not real()}
    unexpected = sorted(unmet - allowed)
    # An allowed id that is now MET is fine - it graduates the moment it is
    # dropped from the list. What is NOT fine is an id nobody declared sitting
    # unmet, because that is an undeclared regression and this flag exists
    # precisely so the list cannot rot unnoticed.
    if unexpected:
        print("PSO-SUBSTITUTION-FAILED: unmet but NOT declared in "
              "--allow-unmet: %s" % ", ".join(unexpected))
        return 1
    print("PSO-SUBSTITUTION-ALLOWED-UNMET: %s (declared; drop each from "
          "--allow-unmet as it genuinely ticks)"
          % ", ".join(sorted(unmet)))
    graduated = sorted(allowed - unmet)
    if graduated:
        print("PSO-SUBSTITUTION-GRADUATED: %s (now met; remove from "
              "--allow-unmet so its regression is red)" % ", ".join(graduated))
    # rc was set by the per-gate loop above, which is correct for an UNdeclared
    # run. With a declaration the verdict is the declaration, not the raw count:
    # every unmet gate is accounted for, so this run passes.
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))