#!/usr/bin/env python3
"""
sss_syntax_check.py - structural self-check for wpatch/reshade/SSS.fx.

SCOPE LIMIT, STATED UP FRONT
----------------------------
This checks the SHADER'S OWN STRUCTURE. It does not and cannot verify that
ReShade will accept the shader.

ReShade FX is not standalone HLSL. `namespace ReShade`, the `DEPTH` texture
semantic, the `uniform < ... >` annotation blocks and the `technique { }` block
are all supplied by ReShade's own preprocessor, not by an HLSL compiler. A
compiler run against stubbed versions of those constructs proves nothing about
ReShade acceptance. This is even more true of the multi-pass forms (RenderTarget
ping-pong, ComputeShader/DispatchSize) that SSS.fx deliberately does not use.

The only real validation is a ReShade.log line from the game loading the preset.

Exit code 0 = all checks passed. Exit code 1 = at least one check failed.
"""

import os
import re
import sys

SHADER_PATH = os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    "reshade",
    "SSS.fx",
)

ALLOWED_INCLUDES = {"ReShade.fxh", "Macros.fxh"}
ALLOWED_RESHADE_SYMBOLS = {"GetLinearizedDepth", "DepthBuffer", "BackBuffer"}

# Constant mirrored from the shader, for the projection check.
TAN_HALF_FOV_Y = 0.57735
BUFFER_W, BUFFER_H = 1920.0, 1080.0

# Per-pixel fetch budget published in the header: (name, search steps, taps/radius).
COST_PRESETS = [("Low", 2, 4), ("Medium", 4, 8), ("High", 8, 12)]

# 5 guard fetches (1 centre + 4 probes) + 1 centre colour read.
COST_BASE_FETCHES = 6

RESOLUTIONS = [
    ("1920x1080", 1920 * 1080),
    ("2560x1440", 2560 * 1440),
    ("3840x2160", 3840 * 2160),
]

# Uniforms the design depends on. The skin gate is the difference between SSS and
# a general screen-space blur, so its absence is a regression, not a nicety.
REQUIRED_UNIFORMS = [
    "iSSSQuality",
    "fSSSScatterRadius",
    "fSSSColor",
    "fSSSIntensity",
    "fSSSThicknessScale",
    "fSSSThicknessReference",
    "fSSSTanHalfFovY",
    "fSSSSkinTone",
    "fSSSSkinTolerance",
    "iSSSSearchSteps",
    "iSSSTapsPerRadius",
    "bSSSDebugThickness",
    "bSSSDebugMask",
]

results = []
SHADER_TEXT = ""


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


def uniform_declarations(text):
    """Map every uniform name to its declared default, comments/strings removed."""
    stripped = strip_comments_and_strings(text)
    pattern = re.compile(
        r"\buniform\s+([\w]+)\s+(\w+)\s*<(.*?)>\s*=\s*([^;]+);", re.DOTALL
    )
    return {m.group(2): m.group(4).strip() for m in pattern.finditer(stripped)}


def normalise_literal(s):
    """Canonicalise a numeric literal so formatting is not read as a mismatch.

    "1.0", "1.00" and "1" are the same value written three ways, and the header
    table is prose while the declaration is code, so they will not always be
    spelled identically.
    """
    s = s.replace(" ", "")

    def canon(match):
        whole = match.group(1)
        frac = (match.group(2) or "").rstrip("0")
        return whole + ("." + frac if frac else "")

    return re.sub(r"(\d+)(?:\.(\d+))?", canon, s)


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
    if not re.search(r"\btechnique\s+SSS\s*<", text):
        problems.append("no 'technique SSS < ... >' block found")
    if "PostProcessVS" not in text:
        problems.append("PostProcessVS not referenced")
    if not re.search(r"VertexShader\s*=\s*PostProcessVS\s*;", text):
        problems.append("no 'VertexShader = PostProcessVS;'")
    if not re.search(r"PixelShader\s*=\s*PS_SSS\s*;", text):
        problems.append("no 'PixelShader = PS_SSS;'")
    if os.path.basename(SHADER_PATH) != "SSS.fx":
        problems.append("file name and technique name disagree")
    return problems


def check_uniforms(text):
    problems = []
    declared = re.findall(r"\buniform\s+[\w]+\s+(\w+)\s*<", text)
    if not declared:
        return ["no uniforms found - the uniform regex may be broken"]

    actual = uniform_declarations(text)
    for name in declared:
        if name not in actual:
            problems.append("uniform '%s' has no default value" % name)
        elif not actual[name]:
            problems.append("uniform '%s' has an empty default" % name)

    # Every uniform must carry a ui_tooltip naming what it does AND its limits.
    for name in declared:
        block = re.search(
            r"\buniform\s+[\w]+\s+%s\s*<(.*?)>\s*=" % re.escape(name), text, re.DOTALL
        )
        if block and "ui_tooltip" not in block.group(1):
            problems.append("uniform '%s' has no ui_tooltip" % name)
    return problems


def check_required_uniforms(text):
    """Every uniform the design depends on must actually be present."""
    problems = []
    declared = set(re.findall(r"\buniform\s+[\w]+\s+(\w+)\s*<", text))
    for name in REQUIRED_UNIFORMS:
        if name not in declared:
            problems.append("required uniform '%s' is missing" % name)
    return problems


def check_defaults_block(text):
    """The DEFAULTS block must exist and agree with the real declarations.

    The header claims a single auditable table of defaults. If that table drifts
    from the code it is worse than no table, because it reads as authoritative.
    So it is checked, not trusted.

    The table is parsed OUT OF THE SHADER'S OWN COMMENT BLOCK. An earlier version
    compared the shader against a constant copied into this file, and a mutation
    test caught exactly why that is worthless: a comment-only drift passed, because
    the checker was only testing its own copy.
    """
    problems = []
    actual = uniform_declarations(text)

    if "DEFAULTS - THE SINGLE AUDITABLE SOURCE OF TRUTH" not in text:
        problems.append("no auditable DEFAULTS block found in the header")

    # Rows in the table are indented 3 spaces; the surrounding prose is indented
    # 1. Anchoring on that keeps prose lines out of the parsed set.
    documented = {}
    in_block = False
    for line in text.splitlines():
        if "DEFAULTS - THE SINGLE AUDITABLE SOURCE OF TRUTH" in line:
            in_block = True
            continue
        if in_block:
            if not line.startswith("//"):
                break
            m = re.match(r"//\s{3}(\w+)\s+(\S.*?)\s*$", line)
            if m:
                documented[m.group(1)] = m.group(2).strip()

    if not documented:
        problems.append("the DEFAULTS block lists no uniform defaults")
        return problems

    for name, want in documented.items():
        if name not in actual:
            problems.append("DEFAULTS block names '%s', which is not a uniform" % name)
            continue
        # A scalar cell may carry a trailing rationale ("0.25   metres"), so cut
        # at the first run of whitespace. A vector cell is ONE token despite its
        # internal spaces, so it must be taken whole - splitting first truncated
        # it to "(1.00," and reported a false mismatch.
        if want.startswith("float3("):
            value = want[: want.index(")") + 1]
        elif want.startswith("("):
            value = "float3" + want[: want.index(")") + 1]
        else:
            value = want.split()[0] if want else ""
        got = actual[name]
        if normalise_literal(got) != normalise_literal(value):
            problems.append(
                "DEFAULTS block says %s = %s but the declaration says %s"
                % (name, value, got)
            )

    for name in actual:
        if name not in documented:
            problems.append("uniform '%s' is absent from the DEFAULTS block" % name)
    return problems


def check_includes(text):
    problems = []
    for inc in re.findall(r'#\s*include\s+"([^"]+)"', text):
        if os.path.basename(inc) not in ALLOWED_INCLUDES:
            problems.append("disallowed include: %s" % inc)
    return problems


def check_reshade_symbols(text):
    problems = []
    for sym in sorted(set(re.findall(r"ReShade::(\w+)", text))):
        if sym not in ALLOWED_RESHADE_SYMBOLS:
            problems.append("unexpected ReShade:: symbol: ReShade::%s" % sym)
    return problems


def check_forbidden_tokens(text):
    """Reject what ReShade FX cannot do here, plus the explicitly banned access.

    'DepthBuffer' is tolerated in ALLOWED_RESHADE_SYMBOLS only because this repo's
    comment prose names it. Reading it in CODE would bypass every RESHADE_DEPTH_*
    global definition, so code is checked separately.

    Multi-pass and compute forms are rejected too: SSS.fx is deliberately
    single-pass (see its header on verification risk), so RenderTarget= /
    ComputeShader appearing here means the stated design changed without the
    stated reasoning changing with it.
    """
    problems = []
    for tok in ("tex2Dgather", "#pragma", "RWTexture", "RWStructuredBuffer"):
        if tok in text:
            problems.append("forbidden token present: %s" % tok)

    stripped = strip_comments_and_strings(text)
    if "ReShade::DepthBuffer" in stripped:
        problems.append(
            "reads ReShade::DepthBuffer directly, bypassing the RESHADE_DEPTH_* globals"
        )
    for tok in ("RenderTarget", "ComputeShader", "DispatchSize", "storage2D"):
        if tok in stripped:
            problems.append(
                "multi-pass/compute construct '%s' present, but SSS.fx is "
                "deliberately single-pass" % tok
            )
    return problems


def check_projection(text):
    """The shipped UVToView must be linear in depth, centred, and isotropic.

    This shader is one-directional - it reconstructs view space from UV and never
    needs the inverse - so there is no round-trip to perform. What matters instead
    are the three errors that would still LOOK plausible while placing the
    thickness estimate at the wrong pixels: a swapped or flipped axis, a missing
    depth term, and an off-centre origin.
    """
    problems = []
    uv_to_view = re.search(
        r"float3\s+UVToView\s*\([^)]*\)\s*\{\s*return\s+float3\((.*?)\);",
        text,
        re.DOTALL,
    )
    if not uv_to_view:
        return ["could not locate the UVToView body"]

    body = uv_to_view.group(1)
    # (uv.x - 0.5) * AX * tanHalfFovX * zMetric
    ax = re.search(
        r"\(uv\.x\s*-\s*0\.5\)\s*\*\s*([\d.]+)\s*\*\s*tanHalfFovX\s*\*\s*zMetric", body
    )
    # (0.5 - uv.y) * AY * tanHalfFovY * zMetric
    ay = re.search(
        r"\(0\.5\s*-\s*uv\.y\)\s*\*\s*([\d.]+)\s*\*\s*tanHalfFovY\s*\*\s*zMetric", body
    )
    if not ax or not ay:
        return ["UVToView does not have the expected form; check it by hand"]

    # An unequal scale shears the reconstructed view frame, making the thickness
    # distance wrong by a per-axis factor.
    if ax.group(1) != ay.group(1):
        problems.append(
            "UVToView scales x by %s but y by %s - the projection must be isotropic"
            % (ax.group(1), ay.group(1))
        )

    # A view->UV helper here would be dead code carried over from GTAO.fx.
    if re.search(r"float2\s+ViewToUV\s*\(", text):
        problems.append("ViewToUV is defined but never used - dead code")

    sx, sy = float(ax.group(1)), float(ay.group(1))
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
            (uv[0] - 0.5) * sx * tan_x * z,
            (0.5 - uv[1]) * sy * tan_y * z,
            z,
        )

        if view[2] != z:
            problems.append("UVToView does not preserve depth at uv=%s" % (uv,))

        if uv == (0.5, 0.5):
            if abs(view[0]) > 1e-12 or abs(view[1]) > 1e-12:
                problems.append("UVToView does not map screen centre to view origin")
            continue

        # uv in [0,1] spans view x in [-tan*z, +tan*z] with sx == 2.0, so the
        # expected edge value is sx/2 * tan * z. Asserting against the shader's own
        # parsed scale rather than a literal keeps this correct if sx ever changes.
        ex = 0.5 * sx * tan_x * z
        ey = 0.5 * sy * tan_y * z
        if abs(uv[0] - 1.0) < 1e-12 and abs(view[0] - ex) > 1e-9:
            problems.append(
                "UVToView right edge is %g, expected +%g" % (view[0], ex))
        if abs(uv[0] - 0.0) < 1e-12 and abs(view[0] + ex) > 1e-9:
            problems.append(
                "UVToView left edge is %g, expected -%g" % (view[0], ex))
        if abs(uv[1] - 0.0) < 1e-12 and abs(view[1] - ey) > 1e-9:
            problems.append(
                "UVToView top edge is %g, expected +%g" % (view[1], ey))
        if abs(uv[1] - 1.0) < 1e-12 and abs(view[1] + ey) > 1e-9:
            problems.append(
                "UVToView bottom edge is %g, expected -%g" % (view[1], ey))
    return problems


def check_skin_gate(text):
    """The chroma gate must exist, be reachable, and be applied before the taps.

    Two failure modes are checked separately because they look identical on screen:
    the gate not existing, and the gate existing but being applied after the scatter
    taps, where it would still pay full cost for pixels it then discards.

    The gate stands in for the engine's *_translucency masks, which ReShade cannot
    bind. Without it the effect is a general screen-space blur across every thin
    surface in the frame.
    """
    problems = []
    stripped = strip_comments_and_strings(text)

    if not re.search(r"float\s+SkinGate\s*\(", stripped):
        return ["no SkinGate function in the shader body"]

    if "SkinGate(linearScene)" not in stripped:
        problems.append("SkinGate is defined but never called on the centre colour")

    gate_at = stripped.find("SkinGate(linearScene)")
    scatter_at = stripped.find("ScatterAtRadius(texcoord")
    if gate_at != -1 and scatter_at != -1 and gate_at > scatter_at:
        problems.append("SkinGate is applied after the scatter taps, not before")

    # A debug view showing the gate alone must exist, so it can be eyeballed
    # before the blend is trusted.
    if "bSSSDebugMask" not in stripped:
        problems.append("no debug view exposing the skin mask")

    # The gate must be able to fully reject, or nothing is gated at all.
    if "return 0.0;" not in stripped:
        problems.append("SkinGate can never return zero - nothing is actually gated")

    # The gate must reach the final intensity, not merely be computed.
    if not re.search(r"intensity\s*=\s*saturate\(fSSSIntensity\)[^;]*\*\s*gate", stripped):
        problems.append("the skin gate does not scale the final intensity")
    return problems


def check_gamma_handling(text):
    """The blur must run on linear light and re-encode on output.

    The swapchain is DXGI_FORMAT_R8G8B8A8_UNORM carrying sRGB-encoded values
    (ReShade.log:66). Averaging encoded values directly decays perceptually wrong
    and drifts toward mud, which reads as a broken shader rather than a subtle one.
    """
    problems = []
    stripped = strip_comments_and_strings(text)

    for fn in ("SrgbToLinear", "LinearToSrgb"):
        if not re.search(r"float3\s+%s\s*\(" % fn, stripped):
            problems.append("no %s transfer function defined" % fn)

    ps = re.search(r"void\s+PS_SSS\s*\(.*?\n\}", stripped, re.DOTALL)
    if not ps:
        problems.append("could not locate the PS_SSS body")
        return problems
    body = ps.group(0)

    # The per-tap decode lives in ScatterAtRadius, where the back buffer is read.
    scatter = re.search(
        r"float3\s+ScatterAtRadius\s*\(.*?\n\}", stripped, re.DOTALL | re.MULTILINE
    )
    if not scatter:
        problems.append("could not locate the ScatterAtRadius body")
        return problems
    if not re.search(r"accum\s*\+=\s*SrgbToLinear\(", scatter.group(0)):
        problems.append("scatter taps are not decoded to linear before accumulating")

    # The centre sample is seeded into that accumulator, so it must be decoded too.
    if not re.search(r"SrgbToLinear\s*\(\s*scene\.rgb\s*\)", body):
        problems.append("centre colour is not decoded to linear")

    if not re.search(r"color\s*=\s*float4\(\s*LinearToSrgb\(", body):
        problems.append("output colour is not re-encoded before writing")

    # The blend itself must happen in linear, not on encoded values.
    if not re.search(r"lerp\(\s*linearScene\s*,\s*scattered", body):
        problems.append("the combine is not performed on linear values")

    return problems


def check_no_compiled_scale(text):
    """Scale-affecting values must be uniforms, not compiled-in constants.

    GTAO.fx:21 sets the rule: changing anything that affects cost or scale must be a
    uniform change, never a shader edit. For SSS a wrong projection scale multiplies
    the thickness metric and therefore the blur radius directly, so a compiled-in FOV
    constant would make the effect unrecoverable without editing the source.
    """
    problems = []
    stripped = strip_comments_and_strings(text)

    for macro in ("SSS_TAN_HALF_FOV_Y", "SSS_THICKNESS_REFERENCE"):
        if re.search(r"#define\s+%s\b" % macro, stripped):
            problems.append(
                "%s is a compiled-in #define; it must be a uniform so it can be "
                "corrected without editing the shader" % macro
            )

    for uni in ("fSSSTanHalfFovY", "fSSSThicknessReference"):
        if not re.search(r"\buniform\s+float\s+%s\s*<" % uni, stripped):
            problems.append("scale parameter %s is not exposed as a uniform" % uni)
    return problems


def check_channel_ordering(text):
    """red > green > blue must hold for the shipped radius ratios.

    The shader enforces the ordering structurally at runtime; this checks the
    constants actually shipped, so a bad edit is caught statically too.
    """
    problems = []
    ratios = re.findall(r"#define SSS_RADIUS_[RGB] \(([\d.]+)\)", text)
    if len(ratios) != 3:
        problems.append("could not read all three SSS_RADIUS_* constants")
        return problems

    r, g, b = (float(v) for v in ratios)
    if not (r > g > b):
        problems.append("channel radii are not strictly descending: %s" % ratios)
    for chan, v in zip("RGB", ratios):
        if float(v) <= 0.0:
            problems.append("channel radius %s = %s is not positive" % (chan, v))

    stripped = strip_comments_and_strings(text)

    definition = re.search(r"float3\s+EnforceChannelOrdering\s*\(", stripped)
    calls = len(re.findall(r"(?<!float3\s)\bEnforceChannelOrdering\s*\(", stripped))
    if not definition:
        problems.append("no channel-ordering enforcement defined in the shader body")
    if calls < 1:
        problems.append("EnforceChannelOrdering is defined but never called")

    # The enforcement must actually clamp each channel against the one above it.
    # Without these two min() lines the helper degenerates into an identity
    # function and the red > green > blue ordering is enforced by nothing but the
    # constants - which is exactly what the structural guarantee exists to prevent.
    # A mutation test caught that deleting them went unreported.
    if not re.search(r"ratios\.y\s*=\s*min\(\s*ratios\.y\s*,\s*ratios\.x\s*\)", stripped):
        problems.append("no min(ratios.y, ratios.x) clamp - green is not bounded by red")
    if not re.search(r"ratios\.z\s*=\s*min\(\s*ratios\.z\s*,\s*ratios\.y\s*\)", stripped):
        problems.append("no min(ratios.z, ratios.y) clamp - blue is not bounded by green")
    return problems


def check_cost_model(text):
    """Recompute the header's fetch budget from the loop structure.

    The predecessor shipped 1440p's pixel count under a 4K label, so every published
    figure is recomputed here from the loop bounds, including the 3840x2160 pixel
    count itself:

      guard           5  = 1 centre depth + 4 neighbourhood probes
      thickness       S  = depth-search steps, 1 fetch each
      centre colour   1  = the back-buffer read for this pixel
      scatter taps    6T = 3 radii x T taps x (1 depth reject + 1 colour)
                     ---
                       = 6 + S + 6T

    The far fade, the skin gate and the gamma decode are excluded because each
    reuses values already fetched; the shader states this in its own comments.
    """
    problems = []

    if RESOLUTIONS[2][1] != 8294400:
        problems.append("3840x2160 pixel count is not 8294400")

    per_pixel = {}
    for name, steps, taps in COST_PRESETS:
        expect = COST_BASE_FETCHES + steps + 6 * taps
        per_pixel[name] = expect
        # The header writes the arithmetic out in full, e.g.
        #   Low     S= 2, T= 4  ->  6 + 2 + 24 =  32 fetches/pixel
        # so only the preset name, the loop bounds and the final figure are pinned.
        pattern = r"^\s*%s\s+S=\s*%d,\s*T=\s*%d\s*->[^\n]*?=\s*%d fetches/pixel" % (
            re.escape(name), steps, taps, expect,
        )
        if not re.search(pattern, text, re.MULTILINE):
            problems.append(
                "header does not state %s as %d fetches/pixel" % (name, expect)
            )

    # Parse the header's resolution table. Row form:
    #   1920x1080    2,073,600   ~66M       ~120M       ~178M
    row_re = re.compile(
        r"^[ \t]*(\d+x\d+)[ \t]+([\d,]+)[ \t]+~(\d+)M[ \t]+~(\d+)M[ \t]+~(\d+)M[ \t]*$",
        re.MULTILINE,
    )
    rows = {m.group(1): m.groups()[1:] for m in row_re.finditer(text)}

    for res, px in RESOLUTIONS:
        if res not in rows:
            problems.append("header cost table has no row for %s" % res)
            continue
        px_text, *figures = rows[res]

        if int(px_text.replace(",", "")) != px:
            problems.append(
                "header says %s is %s pixels, actual is %d" % (res, px_text, px)
            )

        for (name, _, _), fig in zip(COST_PRESETS, figures):
            exact = per_pixel[name] * px
            if abs(int(fig) * 1000000 - exact) > exact * 0.01:
                problems.append(
                    "header %s/%s says ~%sM but %d fetches/px x %d px = %d"
                    % (name, res, fig, per_pixel[name], px, exact)
                )

    # And the published fetches-per-second line, at 60 Hz.
    gs = re.search(r"Medium is (.*?)G fetches per second", text, re.DOTALL)
    if not gs:
        problems.append("header publishes no Medium fetches-per-second line")
        return problems

    published = [float(v) for v in re.findall(r"~([\d.]+)", gs.group(1))]
    expected = [per_pixel["Medium"] * px * 60 / 1e9 for _, px in RESOLUTIONS]
    if len(published) != len(expected):
        problems.append(
            "header G/s line has %d values, expected %d"
            % (len(published), len(expected))
        )
        return problems

    for (res, _), want, got in zip(RESOLUTIONS, expected, published):
        if abs(want - got) > want * 0.01:
            problems.append(
                "header G/s for %s says ~%.1f but computes %.2f" % (res, got, want)
            )
    return problems


def main():
    global SHADER_TEXT

    print("SSS.fx structural self-check")
    print("shader: %s" % SHADER_PATH)
    print("NOTE: structural only. Not a validation of ReShade acceptance.")
    print("")

    if not os.path.isfile(SHADER_PATH):
        print("[FAIL] shader file not found: %s" % SHADER_PATH)
        return 1

    with open(SHADER_PATH, "r", encoding="utf-8-sig") as fh:
        text = fh.read()
    SHADER_TEXT = text

    print("size: %d bytes, %d lines" % (os.path.getsize(SHADER_PATH), text.count("\n") + 1))
    print("")

    checks = [
        ("balanced braces", lambda: check_braces(text)),
        ("balanced parentheses", lambda: check_parens(text)),
        ("technique block with PostProcessVS", lambda: check_technique(text)),
        ("every uniform has a default and a tooltip", lambda: check_uniforms(text)),
        ("all required uniforms present", lambda: check_required_uniforms(text)),
        ("DEFAULTS block matches declarations", lambda: check_defaults_block(text)),
        ("includes limited to ReShade.fxh / Macros.fxh", lambda: check_includes(text)),
        ("only approved ReShade:: symbols", lambda: check_reshade_symbols(text)),
        (
            "no forbidden tokens; no raw DepthBuffer read; still single-pass",
            lambda: check_forbidden_tokens(text),
        ),
        (
            "view reconstruction linear, centred and isotropic",
            lambda: check_projection(text),
        ),
        ("skin gate defined, called and applied pre-tap", lambda: check_skin_gate(text)),
        ("linear-light blur with sRGB re-encode", lambda: check_gamma_handling(text)),
        ("scale parameters are uniforms, not defines", lambda: check_no_compiled_scale(text)),
        (
            "per-channel radius ordering red > green > blue",
            lambda: check_channel_ordering(text),
        ),
        ("header cost model matches loop structure", lambda: check_cost_model(text)),
    ]

    for name, fn in checks:
        problems = fn()
        record(name, not problems, "; ".join(problems))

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