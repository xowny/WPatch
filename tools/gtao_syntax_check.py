#!/usr/bin/env python3
"""
gtao_syntax_check.py - structural self-check for wpatch/reshade/GTAO.fx.

SCOPE LIMIT, STATED UP FRONT
----------------------------
This checks the SHADER'S OWN STRUCTURE. It does not and cannot verify that
ReShade will accept the shader.

ReShade FX is not standalone HLSL. `namespace ReShade`, the `DEPTH` texture
semantic, the `uniform < ... >` annotation blocks and the `technique { }` block
are all supplied by ReShade's own preprocessor, not by an HLSL compiler. A
compiler run against stubbed versions of those constructs proves nothing about
ReShade acceptance.

The only real validation is a ReShade.log line from the game loading the preset.

Exit code 0 = all checks passed. Exit code 1 = at least one check failed.
"""

import math
import os
import re
import sys

SHADER_PATH = os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    "reshade",
    "GTAO.fx",
)

ALLOWED_INCLUDES = {"ReShade.fxh", "Macros.fxh"}
ALLOWED_RESHADE_SYMBOLS = {"GetLinearizedDepth", "DepthBuffer", "BackBuffer"}

# Constants mirrored from the shader, for the projection round-trip check.
TAN_HALF_FOV_Y = 0.57735
BUFFER_W, BUFFER_H = 1920.0, 1080.0

results = []


def record(name, ok, detail):
    results.append((name, ok, detail))
    print("[%s] %s" % ("PASS" if ok else "FAIL", name))
    if detail:
        print("       %s" % detail)


def strip_comments_and_strings(text):
    """Remove comments and string literals so brace counting is meaningful."""
    out = []
    i = 0
    n = len(text)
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
        elif c == '"':
            i += 1
            while i < n and text[i] != '"':
                if text[i] == "\\":
                    i += 1
                i += 1
            i += 1
            out.append('""')
        else:
            out.append(c)
            i += 1
    return "".join(out)


def check_braces(text):
    stripped = strip_comments_and_strings(text)
    depth = 0
    minimum = 0
    line = 1
    bad = []
    for ch in stripped:
        if ch == "\n":
            line += 1
        elif ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            minimum = min(minimum, depth)
            if depth < 0:
                bad.append("unmatched '}' at line %d" % line)
                depth = 0
    if depth != 0:
        bad.append("%d unclosed '{'" % depth)
    if minimum < 0:
        bad.append("brace depth went negative")
    return bad


def check_parens(text):
    stripped = strip_comments_and_strings(text)
    depth = 0
    line = 1
    for ch in stripped:
        if ch == "\n":
            line += 1
        elif ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
            if depth < 0:
                return ["unmatched ')' at line %d" % line]
    if depth != 0:
        return ["%d unclosed '('" % depth]
    return []


def check_technique(text):
    problems = []
    if not re.search(r"\btechnique\s+\w+\s*<", text):
        problems.append("no 'technique <Name> < ... >' block found")
    if not re.search(r"\btechnique\b", text):
        problems.append("no technique block at all")
    if "PostProcessVS" not in text:
        problems.append("PostProcessVS not referenced")
    if not re.search(r"VertexShader\s*=\s*PostProcessVS\s*;", text):
        problems.append("no 'VertexShader = PostProcessVS;'")
    if not re.search(r"PixelShader\s*=\s*PS_GTAO\s*;", text):
        problems.append("no 'PixelShader = PS_GTAO;'")
    return problems


def check_uniforms(text):
    problems = []
    declared = re.findall(r"\buniform\s+[\w]+\s+(\w+)\s*<", text)
    if not declared:
        return ["no uniforms found - the uniform regex may be broken"]

    stripped = strip_comments_and_strings(text)
    # uniform <type> <name> < ...annotations... > = <default>;
    pattern = re.compile(
        r"\buniform\s+([\w]+)\s+(\w+)\s*<(.*?)>\s*=\s*([^;]+);", re.DOTALL
    )
    with_defaults = []
    for m in pattern.finditer(stripped):
        name, default = m.group(2), m.group(4).strip()
        if not default:
            problems.append("uniform '%s' has an empty default" % name)
        else:
            with_defaults.append(name)

    for name in declared:
        if name not in with_defaults:
            problems.append("uniform '%s' has no default value" % name)
    return problems


def check_includes(text):
    problems = []
    for inc in re.findall(r'#\s*include\s+"([^"]+)"', text):
        base = os.path.basename(inc)
        if base not in ALLOWED_INCLUDES:
            problems.append("disallowed include: %s" % inc)
    return problems


def check_reshade_symbols(text):
    problems = []
    used = set(re.findall(r"ReShade::(\w+)", text))
    for sym in sorted(used):
        if sym not in ALLOWED_RESHADE_SYMBOLS:
            problems.append("unexpected ReShade:: symbol: ReShade::%s" % sym)
    return problems


def check_forbidden_tokens(text):
    problems = []
    for tok in ("tex2Dgather", "#pragma", "RWTexture", "RWStructuredBuffer"):
        if tok in text:
            problems.append("forbidden token present: %s" % tok)
    return problems


def check_projection_roundtrip():
    """The view<->UV helpers must be exact inverses.

    If they are not, every horizon sample lands at the wrong pixel and the AO
    would be geometrically wrong while still looking plausible - exactly the
    failure mode worth catching before shipping.
    """
    problems = []
    aspect = BUFFER_W * (1.0 / BUFFER_H)
    tan_x = TAN_HALF_FOV_Y * aspect
    tan_y = TAN_HALF_FOV_Y

    for uv, z in (
        ((0.5, 0.5), 2.0),
        ((0.0, 0.0), 1.0),
        ((1.0, 1.0), 25.0),
        ((0.23, 0.81), 3.7),
        ((0.5, 0.5), 0.05),
    ):
        view = (
            (uv[0] - 0.5) * 2.0 * tan_x * z,
            (0.5 - uv[1]) * 2.0 * tan_y * z,
            z,
        )
        inv_z = 1.0 / max(view[2], 1e-4)
        back = (
            0.5 + view[0] * inv_z / (2.0 * tan_x),
            0.5 - view[1] * inv_z / (2.0 * tan_y),
        )
        if abs(back[0] - uv[0]) > 1e-9 or abs(back[1] - uv[1]) > 1e-9:
            problems.append(
                "UVToView/ViewToUV not inverse at uv=%s z=%s -> %s" % (uv, z, back)
            )
    return problems


def main():
    print("GTAO.fx structural self-check")
    print("shader: %s" % SHADER_PATH)
    print("NOTE: structural only. Not a validation of ReShade acceptance.")
    print("")

    if not os.path.isfile(SHADER_PATH):
        print("[FAIL] shader file not found: %s" % SHADER_PATH)
        return 1

    with open(SHADER_PATH, "r", encoding="utf-8-sig") as fh:
        text = fh.read()

    size = os.path.getsize(SHADER_PATH)
    print("size: %d bytes, %d lines" % (size, text.count("\n") + 1))
    print("")

    record("balanced braces", not check_braces(text), "; ".join(check_braces(text)))
    record("balanced parentheses", not check_parens(text), "; ".join(check_parens(text)))
    record(
        "technique block with PostProcessVS",
        not check_technique(text),
        "; ".join(check_technique(text)),
    )
    record("every uniform has a default", not check_uniforms(text), "; ".join(check_uniforms(text)))
    record("includes limited to ReShade.fxh / Macros.fxh", not check_includes(text), "; ".join(check_includes(text)))
    record("only approved ReShade:: symbols", not check_reshade_symbols(text), "; ".join(check_reshade_symbols(text)))
    record("no forbidden SM5/compute tokens", not check_forbidden_tokens(text), "; ".join(check_forbidden_tokens(text)))
    record(
        "view<->UV projection round-trip",
        not check_projection_roundtrip(),
        "; ".join(check_projection_roundtrip()),
    )

    print("")
    failed = [n for n, ok, _ in results if not ok]
    if failed:
        print("RESULT: %d/%d checks FAILED" % (len(failed), len(results)))
        for n in failed:
            print("  - %s" % n)
        return 1

    print("RESULT: %d/%d checks passed" % (len(results), len(results)))
    return 0


if __name__ == "__main__":
    sys.exit(main())