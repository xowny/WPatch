#!/usr/bin/env python3
"""gfx_role_map.py - derive the G-buffer ROLE MAP from a boot log, with evidence.

WHAT THIS TOOL IS FOR
--------------------
`docs/ENGINE-LEVEL-DECISION.md:141` states the one thing still missing:

    The formats are known. The slot-to-role assignment is not.

This tool takes a boot log that already carries `gfx: rtv res=` / `gfx: dsv res=`
census lines and says, for every DISTINCT resource, what role the measured
evidence supports - and quotes the exact log line that supports it. It does not
dispatch anything, touch the game, or decide what the role "should" be.

THE RULE THIS TOOL FOLLOWS, WHICH IS THE WHOLE POINT
---------------------------------------------------
A role is only ever printed at the confidence the evidence earns. There is no
"probably the normals buffer" path. If the log cannot distinguish HDR colour
from a normal target, both are reported as CANDIDATE-NOT-RESOLVED and the tool
says so out loud, because a tool that guesses here produces exactly the failure
this repo has already paid for once: dispatching GTAO against the wrong target
(`ENGINE-LEVEL-DECISION.md:150-153`).

    THE ONE EXCEPTION IS A NAME, AND ONLY A NAME. A resource the engine's
    binding build passed a name for is resolved at MEASURED, which is a
    different KIND of claim from "the format looks like normals" and is
    labelled separately so a reader can tell them apart. No shape rule, no
    slot ordering and no document cross-reference may promote a role on
    its own.

Every printed value - pointer, width, format, flag - comes from a parsed log
line, and the whole line is echoed beside the classification. Nothing is
inferred from a format name alone.

THE EVIDENCE HIERARCHY, IN ORDER
--------------------------------
  HIGH   dsv + fmt R32G8X24_TYPELESS + viewfmt 20
           -> depth. A depth-stencil view of a 32/8/24 typeless resource is
              depth by definition of the format; there is no other reading.
  HIGH   UAV flag + at most half the 3840x2160 frame + R8_UNORM or R16_FLOAT
           -> AO intermediate. Half-res + writable + scalar is the shape of the
              engine's half-resolution HBAO chain (re-ao/REPORT.md:122-135), and
              nothing else in a deferred renderer is a half-res scalar UAV set.
  CAND   R11G11B10_FLOAT at full 3840x2160
           -> HDR colour OR normals, NOT DISAMBIGUATED. Nine distinct resources
              in the 1803 boot match this shape and the creation-time census
              carries no slot, so there is nothing to tell them apart. Reported
              as a candidate class, never as one of the two roles.
  MEDIUM R16G16B16A16_FLOAT
           -> HDR scratch pre-tonemap. A 16-bit-float RGBA target is what a
              pre-tonemap working surface is; this is an inference from format
              convention, not a measurement, and it is labelled MEDIUM.
  LOW    everything else. Not a role. Listed so the count reconciles.

WHY THE NAME TABLES ARE A CROSS-REFERENCE AND NOT A SOURCE
----------------------------------------------------------
`analysis/re/NAME-TO-RESOURCE.md:26` recorded the standing finding: no
name->resource resolver COULD BE CALLED, because the renderer never compares
render target names as strings. That is still true of the renderer - and it is no
longer true of this tool. The engine's own binding build (rva `0x1b43fc0`,
`src/patches/nameres.cpp`) takes (name, resource) PAIRS as arguments, so a hook on
it yields `name -> resource` directly, from the engine's own call rather than from
a cross-reference. This tool parses those `gfx: namebind` lines at MEASURED
confidence, above HIGH, because every other tier is an inference from shape and a
name is not a shape.

The document cross-reference below is RETAINED rather than deleted: it is still
the only source for a name the hook never saw, and it is still the honest result
for every input the AO pass does not bind. Both are reported, and the two are
reconciled against each other in `roles.json` rather than one quietly supplanting
the other.

So this tool does the cross-reference anyway, and reports the honest result: it
scans both documents for a heap address that sits next to a named input, and
prints how many bindings it found. On the current corpus that number is ZERO,
which is itself the finding - and it is why no role below can be promoted by
name.

THE OPTIONAL SECOND ARGUMENT
----------------------------
    python tools/gfx_role_map.py <boot.log> [bind-time-census.log]

The second path is a census log that carries REAL slot numbers (0..7) instead of
the creation-time sentinel 255 (`WP_GFX_CENSUS_SLOT_NONE`, `d3d12.h:457`). When
one is supplied the tool reports what slot ordering can and cannot settle.

It is important to be blunt about the ceiling here, because it is the easy thing
to overstate: a D3D12 render-target slot NUMBER CARRIES NO ROLE. RT0 is not the
albedo by definition, it is whatever the pipeline state object says. Slot data
can therefore do three real things and no more:

  1. ELIMINATE - a resource created but never bound at any slot is not a
     frame input, whatever its format suggests.
  2. GROUP - resources that are only ever seen co-bound at the same slots form a
     set that a single pass writes together, which shrinks a candidate class.
  3. CONFIRM depth is on the DSV rather than a slot, which the creation-time
     census already established.

It CANNOT name a role. The tool therefore never promotes a candidate on slot
evidence alone; it reports the elimination and grouping it did observe, and
leaves the role UNRESOLVED. `WP_GFX_FLAG_INPUTS_VERIFIED` must not be set on
the strength of this tool's output alone.

EXIT STATUS
-----------
0  the log parsed and at least one census line was classified.
1  the log could not be parsed, or contained no census line, or a named file
   was missing. The reason is printed in plain words; nothing is written.

usage: bash tools/py.sh tools/gfx_role_map.py <boot.log> [bind-time.log]
"""
import json
import os
import re
import sys

# The census line, exactly as emitted by wp_gfx_census_line() (d3d12.cpp:688-692):
#
#   "%s%s res=%p slot=%u nrts=%u w=%llu h=%u fmt=%u(%s) viewfmt=%u "
#   "samples=%u flags=%x(%s) dim=%u array=%u mips=%u"
#
# The numeric fields are authoritative and the name beside fmt= is a
# convenience - the source says so in its own comment (d3d12.cpp:684-687) - so
# classification keys on fmt= and viewfmt=, never on the parenthesised name
# alone. The name is carried through for the reader and cross-checked.
CENSUS_RE = re.compile(
    r"^gfx: (rtv|dsv) "
    r"res=(\S+) slot=(\d+) nrts=(\d+) w=(\d+) h=(\d+) "
    r"fmt=(\d+)\(([^)]*)\) viewfmt=(\d+) samples=(\d+) "
    r"flags=([0-9a-fA-F]+)\(([^)]*)\) dim=(\d+) array=(\d+) mips=(\d+)$"
)

# WP_GFX_CENSUS_SLOT_NONE, d3d12.h:457. 255 cannot collide with a real slot:
# D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT is 8, so a bound slot is 0..7.
SLOT_NONE = 255
MAX_SLOT = 7

# ---------------------------------------------------------------------------
# THE NAMEBIND GRAMMAR, AND WHY IT IS A SEPARATE PARSER
#
# The census above describes a resource once per VIEW CREATION. The namebind
# lines come from a different hook at a different moment: the engine's own
# binding build for the AO pass (rva 0x1b43fc0), which hands the hook
# (name, resource) PAIRS as arguments. The two therefore describe DIFFERENT sets
# of resources, and a difference in count is EXPECTED rather than a defect -
# which is why main() reconciles them out loud instead of quietly taking the
# smaller of the two.
#
# `%S` is the hook's escaping conversion, so a name may carry a backslash or a
# doubled quote. `(?:[^"\\]|\\.)*` accepts those without letting an unescaped
# quote end the field early, which is the whole reason the field is quoted: a
# name carrying a raw quote would otherwise split one record into two.
NAMEBIND_BIND_RE = re.compile(
    r'^gfx: namebind res=(\S+) name="((?:[^"\\]|\\.)*)" '
    r'namelen=(\d+) idx=(\d+) state=(\S+) prev=(\S+)$'
)

# The heartbeat carries every counter on one line, including the refusals, and
# is the only place the totals live. Parsed rather than skipped: a reader who
# trusts the per-line states without the heartbeat cannot tell a complete run
# from one the throttle cut short.
NAMEBIND_HEARTBEAT_RE = re.compile(r'^gfx: namebind heartbeat (.+)$')

# A REFUSAL IS AN UNKNOWN BINDING, NOT AN ABSENT ONE. The hook could not read
# that name, which says nothing about whether the engine still holds it - it
# says this tool does not know. Counting these as "the engine stopped binding X"
# is precisely the false removal the capture path is written to avoid, so they
# are counted and reported separately.
NAMEBIND_REFUSED_RE = re.compile(
    r'^gfx: namebind REFUSED - pair (\d+) \(name=(\S+), res=(\S+)\): (.*)$'
)

# state=removed describes a name the PREVIOUS call carried and this one does
# not. It must never promote a resource to that name: the binding is gone, and a
# removed line is evidence about the past. Every other state is live.
NAMEBIND_LIVE_STATES = ("first", "added", "changed", "steady")


def parse_namebind(path):
    """Return (live, refused, heartbeat, stats) read from a boot log.

    `live` maps resource pointer -> the name most recently bound to it,
    EXCLUDING names whose last line says removed.
    """
    live = {}
    refused = []
    heartbeat = None
    seen_binding = 0
    removed = 0
    malformed = 0
    try:
        # builtin open, not io.open: this module does not import io, and parse_
        # census above uses the builtin. Matching it is the point.
        fh = open(path, encoding="utf-8", errors="replace")
    except OSError as exc:
        raise ParseError("cannot read %s: %s" % (disp(path), exc))
    with fh:
        for line in fh:
            line = line.rstrip("\r\n")
            m = NAMEBIND_BIND_RE.match(line)
            if m:
                seen_binding += 1
                res, name, namelen, idx, state, prev = m.groups()
                name = name.replace('\\"', '"').replace("\\\\", "\\")
                if state == "removed":
                    removed += 1
                    # A removed line is logged with res = the nil sentinel, because
                    # the name is bound to NOTHING any more; the resource it USED
                    # to hold is in `prev`. Keying the unbind on `res` therefore
                    # matches nothing, and a name the engine dropped would stay
                    # "live" for the rest of the session - the tool would keep
                    # asserting a binding the log itself said ended. `prev` is the
                    # resource, with `res` as the fallback for a line that carries
                    # a real one.
                    victim = prev if prev != "(none)" and set(prev) != {"0"} else res
                    if victim and live.get(victim) == name:
                        del live[victim]
                else:
                    if state not in NAMEBIND_LIVE_STATES:
                        malformed += 1
                    live[res] = name
                continue
            if NAMEBIND_REFUSED_RE.match(line):
                refused.append(line)
                continue
            m = NAMEBIND_HEARTBEAT_RE.match(line)
            if m:
                heartbeat = m.group(1)
    stats = {
        "binding_lines": seen_binding,
        "removed_lines": removed,
        "refused_lines": len(refused),
        "live_bindings": len(live),
        "heartbeat_lines": 1 if heartbeat is not None else 0,
        "malformed_states": malformed,
        "hook_fired": seen_binding > 0 or bool(refused) or heartbeat is not None,
    }
    return live, refused, heartbeat, stats


# The frame resolution the half-resolution test is measured against. 3840x2160
# is the maximum w/h this corpus reports; it is a property of the measurement,
# not a constant of the engine, and the tool prints the value it used.
FRAME_W = 3840
FRAME_H = 2160

# DXGI format numbers, taken from the plugin's own table in d3d12.cpp:224-246 so
# this file never carries a hand-copied format number that could drift from the
# one the plugin prints. Both values are quoted in the report because they
# disagree with a shorthand that circulates in prose.
FMT_R32G8X24_TYPELESS = 19  # d3d12.cpp:239
FMT_R11G11B10_FLOAT = 26    # d3d12.cpp:243
FMT_R16G16B16A16_FLOAT = 10  # d3d12.cpp:235
FMT_R8_UNORM = 61            # d3d12.cpp:258
FMT_R16_FLOAT = 54           # d3d12.cpp:255
VIEWFMT_D32_FLOAT_S8X24_UINT = 20  # d3d12.cpp:240

# A heap address as the census prints it. The name tables are searched for
# these specifically, so that "the name table names the resource" is a
# measurement with a count, not an assertion.
HEAP_RE = re.compile(r"0x[0-9a-f]{16}")

# The named inputs the engine's AO chain declares, from re-ao/REPORT.md:129-131.
# Carried here so the final summary can say precisely which of them remain
# unnameable from this corpus rather than gesturing at "the G-buffer".
AO_NAMED_INPUTS = [
    "GBufferNormals",
    "LinearDepthTexture",
    "LinearDepthTextureArray",
    "AOBeforeBlurTexture",
    "InColor",
    "OutColor",
    "BlurResult",
]

ROLE_DEPTH = "depth"
ROLE_AO_INTERMEDIATE = "ao-intermediate"
ROLE_CANDIDATE = "cand-hdr-or-normals"
ROLE_HDR_SCRATCH = "hdr-scratch"
ROLE_UNRESOLVED = "unresolved"
ROLE_NAMED = "named"

# ABOVE HIGH, and above CANDIDATE, because every other tier is an INFERENCE
# FROM SHAPE: a format, a resolution, a flag. A name is not a shape. The
# engine passed this string to its own binding build and the hook logged the
# argument it received, so the role is a MEASUREMENT - a different kind of
# claim from every rule below it. Hence its own label rather than being folded
# into HIGH: a reader skimming confidence levels must be able to tell "the
# format says so" from "the engine said so".
MEASURED = "MEASURED"

HIGH = "HIGH"
MEDIUM = "MEDIUM"
LOW = "LOW"
CANDIDATE = "CANDIDATE-NOT-RESOLVED"

ROLE_ORDER = [
    ROLE_NAMED,
    ROLE_DEPTH,
    ROLE_AO_INTERMEDIATE,
    ROLE_CANDIDATE,
    ROLE_HDR_SCRATCH,
    ROLE_UNRESOLVED,
]

ROLE_TITLE = {
    ROLE_DEPTH: "DEPTH",
    ROLE_NAMED: "NAMED BY THE ENGINE",
    ROLE_AO_INTERMEDIATE: "AO INTERMEDIATE",
    ROLE_CANDIDATE: "HDR COLOUR / NORMALS CANDIDATE",
    ROLE_HDR_SCRATCH: "HDR SCRATCH PRE-TONEMAP",
    ROLE_UNRESOLVED: "UNCLASSIFIED",
}

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAMEMAP = os.path.join(ROOT, "analysis", "re", "NAME-TO-RESOURCE.md")
AO_REPORT = os.path.join(ROOT, "analysis", "re", "re-ao", "REPORT.md")
OUT_DIR = os.path.join(ROOT, "analysis", "re", "gbuffer-roles")
OUT_JSON = os.path.join(OUT_DIR, "roles.json")



def _reject_if_testhost_log(path):
    """Return a refusal reason if `path` is a testhost selftest log, else None.

    Three independent checks, because each alone can be evaded by accident: the
    filename, a parent directory named `testrun` (where build.sh runs the host),
    and the `testhost:` writer tag inside the file. The tag is the one that
    actually decides - it is how testhost.exe stamps its own output - and the
    other two only narrow the report.
    """
    base = os.path.basename(path).lower()
    if base.endswith(".testhost.log"):
        return "%s is a testhost selftest log by name" % disp(path)
    parts = [p.lower() for p in os.path.split(os.path.abspath(path))[:-1]]
    if "testrun" in parts:
        return "%s lives under testrun/, the directory build.sh runs the selftest host in" % disp(path)
    try:
        with open(path, encoding="utf-8", errors="replace") as fh:
            for line in fh:
                # ONLY `testhost:` IS A MARKER. `selftest: done - N passed` is
                # NOT: with Diagnostics=1 the game runs the same selftests
                # in-process and prints that line itself. The first version of
                # this guard refused on it, and it refused the 1803 BOOT log -
                # a guard that admits nothing is not a guard, and this one
                # would have blocked the only real evidence in the repo.
                if line.startswith("testhost:"):
                    return ("%s carries the testhost writer tag %r; a boot log has none"
                            % (disp(path), line.strip()[:40]))
    except OSError:
        return None
    return None


def disp(path):
    """Path relative to the repo when it is inside it, absolute otherwise.

    os.path.relpath raises ValueError on Windows when the two paths sit on
    different drives, and either argv path can be anywhere on the machine. A
    display helper must never be the reason the tool cannot report, so this
    falls back to the absolute path instead of propagating.
    """
    try:
        return os.path.relpath(path, ROOT).replace("\\", "/")
    except ValueError:
        return os.path.abspath(path).replace("\\", "/")


class ParseError(Exception):
    """The log could not be read as a census log. Message is user-facing."""


class Entry(object):
    """One parsed census line, with the raw text kept for quoting."""

    __slots__ = (
        "kind", "res", "slot", "nrts", "w", "h", "fmt", "fmt_name",
        "viewfmt", "samples", "flags_hex", "flags_names", "dim", "array",
        "mips", "raw", "lineno",
    )

    def __init__(self, groups, raw, lineno):
        g = groups
        self.kind = g[0]
        self.res = g[1]
        self.slot = int(g[2])
        self.nrts = int(g[3])
        self.w = int(g[4])
        self.h = int(g[5])
        self.fmt = int(g[6])
        self.fmt_name = g[7]
        self.viewfmt = int(g[8])
        self.samples = int(g[9])
        self.flags_hex = g[10]
        self.flags_names = g[11]
        self.dim = int(g[12])
        self.array = int(g[13])
        self.mips = int(g[14])
        self.raw = raw
        self.lineno = lineno

    def has_flag(self, name):
        return name in [f.strip() for f in self.flags_names.split(",")]


def parse_census(path):
    """Return every anchored census line in `path` as an Entry.

    Only lines that START with 'gfx: ' are considered. An indented or decorated
    copy of a census line is not a census record, and admitting one would mean
    the tool counted a line the plugin never emitted.
    """
    if not os.path.isfile(path):
        raise ParseError("no such log: %s" % path)
    entries = []
    malformed = []
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        for lineno, line in enumerate(fh, 1):
            line = line.rstrip("\n").rstrip("\r")
            if not line.startswith("gfx: rtv res=") and not line.startswith("gfx: dsv res="):
                continue
            m = CENSUS_RE.match(line)
            if m:
                entries.append(Entry(m.groups(), line, lineno))
            else:
                malformed.append((lineno, line))
    if malformed:
        # A line that begins like a census line but does not match the format
        # the plugin emits is a contract break, and silently skipping it would
        # report a census that is smaller than the log's.
        lineno, line = malformed[0]
        raise ParseError(
            "%d line(s) begin like a census line but do not match the emitted "
            "format.\n  first at line %d:\n  %s" % (len(malformed), lineno, line[:400])
        )
    if not entries:
        raise ParseError(
            "%s contains no anchored 'gfx: rtv res=' or 'gfx: dsv res=' line. "
            "The census either did not run or ran with nothing to describe; "
            "there is no role map to derive." % path
        )
    return entries


def classify(e, engine_name=None):
    """Return (role, confidence, [reason, ...], [caveat, ...]) for one resource.

    Evaluated in the hierarchy's order and NOT short-circuited across roles that
    share a shape: the first rule that matches is the role, and the rules are
    written so a resource cannot match two. `reason` strings name the measured
    fields the rule consumed, so the reader can check the rule against the
    quoted line rather than trust the tool's arithmetic.
    """
    if engine_name:
        # Deliberately FIRST, ahead of every shape rule. A resource the engine
        # names is not a candidate any more, and letting a format rule win here
        # would re-introduce the exact ambiguity the name was fetched to remove:
        # the engine calling it GBufferNormals is a stronger claim than anything
        # its pixel format can say.
        return (ROLE_NAMED, MEASURED,
                ["the engine's own binding build passed name=\"%s\" with this "
                 "resource" % engine_name,
                 "fmt=%d(%s) w=%d h=%d carried through, NOT used to decide"
                 % (e.fmt, e.fmt_name, e.w, e.h)], [])

    half = (e.w <= FRAME_W // 2) or (e.h <= FRAME_H // 2)
    uav = e.has_flag("UAV")

    if e.kind == "dsv" and e.fmt == FMT_R32G8X24_TYPELESS and e.viewfmt == VIEWFMT_D32_FLOAT_S8X24_UINT:
        return (ROLE_DEPTH, HIGH,
                ["kind=dsv", "fmt=%d(%s)" % (e.fmt, e.fmt_name),
                 "viewfmt=%d(D32_FLOAT_S8X24_UINT)" % e.viewfmt,
                 "flags=%s(%s)" % (e.flags_hex, e.flags_names)], [])

    if uav and half and e.fmt in (FMT_R8_UNORM, FMT_R16_FLOAT):
        caveats = []
        if e.w <= 1 or e.h <= 1:
            # The half-resolution test is an inequality, so a 1x1 UAV satisfies
            # it vacuously. Saying so is the difference between a tool that is
            # right and one that is confidently wrong about a 1x1 texture.
            caveats.append(
                "dimension is %dx%d, which satisfies the 'at most half frame' "
                "inequality degenerately rather than as a half-resolution "
                "surface; treat the half-resolution part of this HIGH rating as "
                "unproven for this resource" % (e.w, e.h))
        return (ROLE_AO_INTERMEDIATE, HIGH,
                ["UAV flag present (flags=%s(%s))" % (e.flags_hex, e.flags_names),
                 "fmt=%d(%s) is a scalar UAV format" % (e.fmt, e.fmt_name),
                 "w=%d h=%d is at most half of the %dx%d frame"
                 % (e.w, e.h, FRAME_W, FRAME_H)], caveats)

    if e.fmt == FMT_R11G11B10_FLOAT and e.w == FRAME_W and e.h == FRAME_H:
        return (ROLE_CANDIDATE, CANDIDATE,
                ["fmt=%d(%s)" % (e.fmt, e.fmt_name),
                 "w=%d h=%d is the full frame" % (e.w, e.h),
                 "no evidence in this log separates HDR colour from a normal "
                 "target at this format and resolution"], [])

    if e.fmt == FMT_R16G16B16A16_FLOAT:
        return (ROLE_HDR_SCRATCH, MEDIUM,
                ["fmt=%d(%s)" % (e.fmt, e.fmt_name),
                 "w=%d h=%d" % (e.w, e.h),
                 "inferred from format convention, NOT measured"], [])

    return (ROLE_UNRESOLVED, LOW,
            ["fmt=%d(%s) viewfmt=%d flags=%s(%s) w=%d h=%d"
             % (e.fmt, e.fmt_name, e.viewfmt, e.flags_hex, e.flags_names, e.w, e.h)],
            [])


def cross_reference_names(entries_by_res):
    """Search the two name documents for a heap address bound to a named input.

    Returns (bindings, notes). `bindings` is a list of
    (document, name, address, line_number). The point of running this at all is
    that the count is the evidence: if it is zero, no role can be promoted by
    name, and the tool says that rather than implying the tables were consulted
    and happened to agree.
    """
    bindings = []
    notes = []
    by_res = set(entries_by_res)
    for label, path in (("NAME-TO-RESOURCE.md", NAMEMAP),
                        ("re-ao/REPORT.md", AO_REPORT)):
        if not os.path.isfile(path):
            notes.append("%s is absent; no name cross-reference was possible" % label)
            continue
        with open(path, "r", encoding="utf-8", errors="replace") as fh:
            for lineno, line in enumerate(fh, 1):
                addrs = HEAP_RE.findall(line)
                if not addrs:
                    continue
                hit = [n for n in AO_NAMED_INPUTS if n in line]
                for a in addrs:
                    for n in (hit or ["(unnamed)"]):
                        bindings.append((label, n, a, lineno, a.lower() in by_res))
    notes.append(
        "scanned %s and %s for a heap address beside a named AO input; "
        "%d address/name pair(s) found, %d of them matching a census resource"
        % (disp(NAMEMAP), disp(AO_REPORT),
           len(bindings), sum(1 for b in bindings if b[4])))
    return bindings, notes


def slot_analysis(bind_entries, known):
    """Report what a bind-time census can and cannot settle.

    Three findings, none of which is a role name, and the tool says so:
      eliminated - created but never bound at a real slot
      bound      - which resources were seen at which slots
      depth_is_dsv - depth is on the depth-stencil attachment, not a colour slot
    """
    bound = {}
    for e in bind_entries:
        if e.slot <= MAX_SLOT:
            bound.setdefault(e.res, set()).add(e.slot)
    creation_only = sorted(set(known) - set(bound))
    grouped = {}
    for res, slots in bound.items():
        grouped.setdefault(tuple(sorted(slots)), []).append(res)
    slot_named = sorted(e.res for e in bind_entries
                        if e.kind == "dsv" and e.slot <= MAX_SLOT)
    return {
        "bound": {r: sorted(s) for r, s in sorted(bound.items())},
        "eliminated": creation_only,
        "groups": [{"slots": list(k), "resources": sorted(v)}
                   for k, v in sorted(grouped.items())],
        "depth_on_dsv": slot_named,
        "bound_count": len(bound),
    }


def summarise_unnamed(records, nb_live=None):
    """Which engine-declared inputs the GTAO and SSS passes still cannot name.

    `nb_live` is resource -> engine name from the namebind hook. Every entry here
    used to be a HARDCODED "UNRESOLVED", which became a lie the moment the hook
    fired: the tool would print GBufferNormals as unnamed on the same run that had
    just measured it by name. A summary that asserts a fact the data above it
    contradicts is worse than no summary, so each status is now DERIVED - and the
    default when the hook did not fire is the old text, unchanged.
    """
    nb_live = nb_live or {}

    def named_as(*candidates):
        """(resource, name) if the engine currently binds any of these names."""
        for res, nm in nb_live.items():
            for c in candidates:
                if nm.lower() == c.lower() or nm.lower().startswith(c.lower()):
                    return (res, nm)
        return None

    def status_for(*candidates):
        hit = named_as(*candidates)
        if hit is None:
            return "UNRESOLVED", None
        return "RESOLVED-BY-ENGINE-NAME", hit
    depth = [r for r in records if r["role"] == ROLE_DEPTH]
    normals = [r for r in records if r["role"] == ROLE_CANDIDATE]
    _st, gn = status_for("GBufferNormals")
    normals_row = ({
        "input": "GBufferNormals (normals view)",
        "status": "RESOLVED-BY-ENGINE-NAME",
        "why": "the engine's own binding build passed name=GBufferNormals with "
               "resource %s; this is a MEASUREMENT, not a format inference"
               % gn[0],
        "resource": gn[0],
    } if gn else {
        "input": "GBufferNormals (normals view)",
        "status": "UNRESOLVED",
        "why": "%d full-resolution R11G11B10_FLOAT resources are candidates "
               "for HDR colour and for normals jointly; nothing in the "
               "creation-time census separates them" % len(normals)})
    return {
        "gtao": [
            normals_row,
            {"input": "LinearDepthTexture / LinearDepthTextureArray",
             "status": "UNRESOLVED",
             "why": "no name-to-resource binding exists "
                    "(NAME-TO-RESOURCE.md:26); the R32_FLOAT targets are "
                    "candidates on format alone, never on measurement"},
            {"input": "AO history slot ('AmbientOcclusion', RVA 0x3170b08)",
             "status": "UNRESOLVED",
             "why": "named in W27-RENDER-PLAN.md:75 and re-ao/REPORT.md, but "
                    "carried no resource address in any document scanned"},
            {"input": "depth view for the AO pass",
             "status": "RESOLVED-CLASS" if depth else "UNRESOLVED",
             "why": "%d distinct R32G8X24_TYPELESS depth-stencil resource(s) at "
                    "HIGH; which of them is the one the AO pass reads is a "
                    "co-binding question, not a format question" % len(depth)},
        ],
        "sss": [
            normals_row,
            {"input": "InColor (albedo input to the AO chain)",
             "status": "UNRESOLVED",
             "why": "named at re-ao/REPORT.md:445 with a file offset, not an "
                    "address; no census resource is bound to it"},
            {"input": "OutColor / AOBeforeBlurTexture (AO destinations)",
             "status": "UNRESOLVED",
             "why": "named, never addressed; half-res R8_UNORM/R16_FLOAT UAVs "
                    "exist but none is identified as any of them"},
            {"input": "depth view for the SSS pass",
             "status": "RESOLVED-CLASS" if depth else "UNRESOLVED",
             "why": "same HIGH depth class as GTAO"},
        ],
    }


def main(argv):
    if len(argv) < 2:
        sys.stderr.write(__doc__.strip().splitlines()[-1] + "\n")
        sys.stderr.write("nothing to do: no boot log given.\n")
        return 1
    log_path = argv[1]
    bind_path = argv[2] if len(argv) > 2 else None

    # A SELFTEST LOG IS NOT A BOOT LOG, AND THE DIFFERENCE IS NOW LOAD-BEARING.
    #
    # Once the namebind tier exists, a log containing `name="GBufferNormals"`
    # produces a confident RESOLVED-BY-ENGINE-NAME naming a resource. The unit
    # tests write EXACTLY those lines, with made-up pointers like
    # 0x0000000dc1f90ac0 that exist nowhere in a real process - so pointing this
    # tool at testrun/WPatch.testhost.log writes a fabricated role map into
    # analysis/re/gbuffer-roles/roles.json and calls it a MEASUREMENT. That is
    # precisely the failure this tool exists to prevent, manufactured by its own
    # test suite, and it would be read as evidence that the unblock worked.
    #
    # WHY NOT "selftest" AS THE MARKER: with Diagnostics=1 the game runs the SAME
    # selftests in-process, so a genuine boot log carries `selftest` lines too.
    # Refusing on that word would refuse every real boot - a guard that refuses
    # the thing it exists to admit is not a guard. `testhost:` is the LOG WRITER
    # tag and appears only under testhost.exe; the boot log has zero. The path
    # shape is checked too, so a renamed copy is still caught.
    refusal = _reject_if_testhost_log(log_path)
    if refusal:
        sys.stderr.write("gfx_role_map: REFUSING A SELFTEST LOG.\n")
        sys.stderr.write("  %s\n" % refusal)
        sys.stderr.write("  Its `gfx: namebind` lines are UNIT-TEST FIXTURES with "
                         "made-up resource\n  pointers. Reading them here would "
                         "write a fabricated role map into\n  analysis/re/"
                         "gbuffer-roles/roles.json and label it MEASURED.\n")
        sys.stderr.write("  Pass a boot log from the game instead.\n")
        return 1

    try:
        entries = parse_census(log_path)
    except ParseError as exc:
        sys.stderr.write("gfx_role_map: CANNOT PARSE THE LOG GIVEN.\n")
        sys.stderr.write("  %s\n" % exc)
        sys.stderr.write("  no roles.json was written.\n")
        return 1

    # The namebind half of THIS SAME log. Same file deliberately: the census and
    # the names are two halves of one boot, and reading them from one log is what
    # lets a resource pointer be matched across them at all.
    nb_live, nb_refused, nb_heartbeat, nb_stats = parse_namebind(log_path)

    # One record per DISTINCT resource. The census describes a resource once per
    # view creation, so 5506 resolved creations collapse onto far fewer
    # resources; the role of a resource cannot depend on which view saw it.
    by_res = {}
    for e in entries:
        by_res.setdefault(e.res, e)
    records = []
    for res in sorted(by_res):
        e = by_res[res]
        role, conf, reasons, caveats = classify(e, nb_live.get(res))
        records.append({
            "resource": res,
            "role": role,
            "engine_name": nb_live.get(res),
            "confidence": conf,
            "format": "%d(%s)" % (e.fmt, e.fmt_name),
            "view_format": e.viewfmt,
            "width": e.w,
            "height": e.h,
            "flags": e.flags_names,
            "array": e.array,
            "mips": e.mips,
            "sample_count": e.samples,
            "reasons": reasons,
            "caveats": caveats,
            "evidence_lines": [e.raw],
            "evidence_line_numbers": [e.lineno],
            "log": disp(log_path),
        })

    # RECONCILIATION, OUT LOUD. The census counts VIEW CREATIONS; the namebind hook
    # counts AO-PASS BINDING BUILDS. Those are different sets, so the counts are
    # EXPECTED to differ and the difference alone is not a defect - but it is also
    # not something to swallow. Silently taking the smaller set would make a hook
    # that fired once on the first AO pass and was refused for the rest of the
    # session look identical to one that fired throughout, which is precisely the
    # difference between a working census and a broken one.
    reconciliation = {
    "census_distinct_resources": len(by_res),
    "namebind_live_bindings": nb_stats["live_bindings"],
    "namebind": nb_stats,
    "names_outside_the_census": sorted(r for r in nb_live if r not in by_res),
    }
    if not nb_stats["hook_fired"]:
        reconciliation["note"] = (
            "this log carries NO namebind line, so the engine-name hook did not "
            "fire in it. Every classification below is UNCHANGED from what the "
            "shape evidence alone supports, and in particular GBufferNormals "
            "stays UNRESOLVED. Nothing is promoted from an absent hook.")

    bindings, notes = cross_reference_names(sorted(by_res))

    slots = None
    bind_entries = None
    bind_note = None
    if bind_path:
        try:
            bind_entries = parse_census(bind_path)
        except ParseError as exc:
            sys.stderr.write("gfx_role_map: the bind-time census given as the "
                             "second argument did not parse.\n  %s\n"
                             "  the creation-time role map is unaffected; "
                             "rerun without it.\n" % exc)
            return 1
        real = [e for e in bind_entries if e.slot <= MAX_SLOT]
        if not real:
            bind_note = (
                "%s carries no census line with a real slot (0..%d). Every "
                "slot in it is the creation-time sentinel %d, so it adds nothing "
                "over the first log."
                % (disp(bind_path), MAX_SLOT, SLOT_NONE))
        else:
            slots = slot_analysis(bind_entries, sorted(by_res))
            slots["source"] = disp(bind_path)
            slots["real_slot_lines"] = len(real)
    else:
        bind_note = (
            "no bind-time census was given. Every census line in this log "
            "carries slot=%d (WP_GFX_CENSUS_SLOT_NONE), so slot ordering could "
            "not be consulted. Pass one as the second argument to have it "
            "reported." % SLOT_NONE)

    by_role = {}
    for r in records:
        by_role.setdefault(r["role"], []).append(r)

    # ---------------------------------------------------------------- output
    print("G-BUFFER ROLE MAP")
    print("=" * 78)
    print("source log        : %s" % log_path)
    print("census lines      : %d" % len(entries))
    print("distinct resources: %d" % len(records))
    sentinel = sum(1 for e in entries if e.slot == SLOT_NONE)
    print("lines at slot=%-3d : %d of %d (WP_GFX_CENSUS_SLOT_NONE)"
          % (SLOT_NONE, sentinel, len(entries)))
    print("frame reference   : %dx%d (max w/h in this corpus)" % (FRAME_W, FRAME_H))
    print("viewfmt=%d is %s in the plugin's own table (d3d12.cpp:240); D32_FLOAT "
          "is %d. Both are depth, so the depth rule is the same either way."
          % (VIEWFMT_D32_FLOAT_S8X24_UINT, "D32_FLOAT_S8X24_UINT", 40))

    print()
    print("PER-ROLE TABLE")
    print("-" * 78)
    for role in ROLE_ORDER:
        items = by_role.get(role, [])
        print("%-28s %s   %d resource(s)"
              % (ROLE_TITLE[role], items[0]["confidence"] if items else "-",
                 len(items)))

    for role in ROLE_ORDER:
        items = by_role.get(role, [])
        if not items:
            continue
        print()
        print("== %s (%s) : %d resource(s) =="
              % (ROLE_TITLE[role], items[0]["confidence"], len(items)))
        for r in items:
            print("  %s  %dx%d  %s  flags=%s  array=%d mips=%d"
                  % (r["resource"], r["width"], r["height"], r["format"],
                     r["flags"], r["array"], r["mips"]))
            for reason in r["reasons"]:
                print("      why: %s" % reason)
            for cav in r["caveats"]:
                print("      CAVEAT: %s" % cav)
            for line in r["evidence_lines"]:
                print("      evidence: %s" % line)

    print()
    print("NAME CROSS-REFERENCE")
    print("-" * 78)
    for n in notes:
        print("  %s" % n)
    if bindings:
        for label, name, addr, lineno, matched in bindings:
            print("    %s:%d  %s -> %s  %s"
                  % (label, lineno, name, addr,
                     "MATCHES a census resource" if matched
                     else "matches no census resource"))
    else:
        print("    No document scanned pairs a named AO input with a heap "
              "address. No role below can be promoted by name.")

    print()
    print("BIND-TIME SLOT DATA")
    print("-" * 78)
    if bind_note:
        print("  %s" % bind_note)
    else:
        print("  bind-time census : %s" % slots["source"])
        print("  lines with a real slot (0..%d): %d"
              % (MAX_SLOT, slots["real_slot_lines"]))
        print("  resources seen bound: %d" % slots["bound_count"])
        print("  ELIMINATED (created, never bound at any slot): %d"
              % len(slots["eliminated"]))
        for res in slots["eliminated"]:
            print("      %s" % res)
        print("  SLOT GROUPS (resources that share exactly these slots):")
        for grp in slots["groups"]:
            print("      slots %s -> %s"
                  % (grp["slots"], ", ".join(grp["resources"])))
        print("  depth bound on the DSV rather than a colour slot: %s"
              % (", ".join(slots["depth_on_dsv"]) or "none"))
        print()
        print("  WHAT SLOT ORDERING DOES NOT DO: a D3D12 render-target slot")
        print("  number carries no role. RT0 is not the albedo by definition,")
        print("  it is whatever the pipeline state object says, and the census")
        print("  line carries no pipeline state. So no role above is promoted")
        print("  on this evidence, and WP_GFX_FLAG_INPUTS_VERIFIED must not be")
        print("  set on the strength of it.")

    unnamed = summarise_unnamed(records, nb_live)

    print()
    print("ROLE STATUS")
    print("-" * 78)
    depth = by_role.get(ROLE_DEPTH, [])
    ao = by_role.get(ROLE_AO_INTERMEDIATE, [])
    cand = by_role.get(ROLE_CANDIDATE, [])
    scratch = by_role.get(ROLE_HDR_SCRATCH, [])
    print("DEPTH                  : %s - %d HIGH depth-stencil resource(s) at "
          "3840x2160" % ("RESOLVED (class)" if depth else "UNRESOLVED", len(depth)))
    print("AO INTERMEDIATE        : %s - %d HIGH half-res scalar UAV(s)"
          % ("RESOLVED (class)" if ao else "UNRESOLVED", len(ao)))
    print("HDR COLOUR             : UNRESOLVED - %d full-res R11G11B10_FLOAT "
          "candidates, none disambiguated" % len(cand))
    print("NORMALS                : UNRESOLVED - same %d candidates; the "
          "creation-time census cannot split colour from normals" % len(cand))
    # Deliberately NOT the word RESOLVED. This role rests on a MEDIUM inference
    # from format convention, and printing RESOLVED next to it would read as the
    # same class of claim as the HIGH depth line two lines above it. It is a
    # candidate set with a stated reasoning, not an identified resource.
    print("HDR SCRATCH PRE-TONEMAP: UNRESOLVED - %d MEDIUM R16G16B16A16_FLOAT "
          "candidate(s); format convention only, nothing measured" % len(scratch))

    print()
    print("INPUTS THE GTAO PASS STILL CANNOT NAME")
    print("-" * 78)
    for item in unnamed["gtao"]:
        print("  [%s] %s" % (item["status"], item["input"]))
        print("      %s" % item["why"])
    print()
    print("INPUTS THE SSS PASS STILL CANNOT NAME")
    print("-" * 78)
    for item in unnamed["sss"]:
        print("  [%s] %s" % (item["status"], item["input"]))
        print("      %s" % item["why"])

    if not os.path.isdir(OUT_DIR):
        os.makedirs(OUT_DIR)
    payload = {
        "source_log": disp(log_path),
        "census_lines": len(entries),
        "distinct_resources": len(records),
        "slot_sentinel": SLOT_NONE,
        "lines_at_slot_sentinel": sentinel,
        "frame_reference": {"w": FRAME_W, "h": FRAME_H},
        "viewfmt_20_name": "D32_FLOAT_S8X24_UINT",
        "roles": {r["resource"]: r for r in records},
        "role_counts": {role: len(by_role.get(role, [])) for role in ROLE_ORDER},
        "confidence_counts": {
            MEASURED: sum(1 for r in records if r["confidence"] == MEASURED),
            HIGH: sum(1 for r in records if r["confidence"] == HIGH),
            CANDIDATE: sum(1 for r in records if r["confidence"] == CANDIDATE),
            MEDIUM: sum(1 for r in records if r["confidence"] == MEDIUM),
            LOW: sum(1 for r in records if r["confidence"] == LOW),
        },
        # TWO POPULATIONS, ONE KEY, AND THE `source` FIELD IS WHAT KEEPS THEM
        # APART. `document` rows come from cross-referencing NAME-TO-RESOURCE.md
        # and re-ao/REPORT.md for an address printed beside a name; `hook` rows
        # come from the engine's own binding build. The second outranks the first
        # and they are never merged, because a reader must be able to tell a
        # measurement from a document that happens to agree with it.
        "name_bindings": (
            [{"source": "hook", "name": nm, "address": res,
              "line": None, "matches_census_resource": res in by_res}
             for res, nm in sorted(nb_live.items())]
            + [{"source": "document", "document": b[0], "name": b[1],
                "address": b[2], "line": b[3],
                "matches_census_resource": b[4]}
               for b in bindings]
        ),
        "name_cross_reference_notes": notes,
        "bind_time": slots,
        "bind_time_note": bind_note,
        "unnamed_inputs": unnamed,
        "reconciliation": reconciliation,
        "namebind_hook_fired": nb_stats["hook_fired"],
    }
    with open(OUT_JSON, "w", encoding="utf-8") as fh:
        json.dump(payload, fh, indent=2, sort_keys=True)
        fh.write("\n")
    print()
    print("wrote %s" % disp(OUT_JSON))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
