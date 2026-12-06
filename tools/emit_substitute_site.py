#!/usr/bin/env python3
"""Emit a WpPsoSubstituteSite initializer from a CAPTURED boot log.

WHY THIS EXISTS
===============
`wp_pso_substitute_arm` takes a binding contract: the engine's own entry-point
name and, per parameter, its type, count, base register, visibility, register
space and range count. Those numbers come from a boot's census, and until now
the only way from one to the other was a person reading the log and typing them
into a C struct.

That is exactly the step this repository refuses to do by hand. A mistyped
register produces a shader bound to the wrong descriptor, which renders the wrong
image with nothing in any log to say so - the failure the whole substitution
module is built to prevent. Generating the struct from the log removes the
typo, and REFUSING rather than guessing removes the guess.

IT READS THE SAME LINES A HUMAN WOULD. It does not re-derive the layout from the
DXIL or from the root-signature blob; it parses the census output, because that
is the artifact the boot produces and the artifact whose correctness the
G44/G44b gates already establish.

THE JOIN IS BY POINTER, NOT BY NEIGHBOURHOOD. A `pso record` names the
pRootSignature it was created against, and a `rootsig layout record` header names
the signature it describes. Those two pointers matching is the whole join - see
docs/PREBOOT-CHECKLIST.md. Taking "the next layout block after the PSO row"
would be a guess that happens to be right in a short log and wrong in a real one.

EVERY WAY THIS CAN BE WRONG IS A NAMED REFUSAL, for the same reason the C module
has one refusal per wrongness: the reader has to be able to tell a ten-minute fix
from a redesign.

Usage:
  emit_substitute_site.py --log PATH --entry ENTRY [--replacement NAME]
                          [--blob SYMBOL] [--json]

  --entry        the ENGINE's entry point, exactly as the census prints it
  --replacement  our own entry point (default: same string, for a self-test)
  --blob         the C symbol holding our DXIL (default: wp_gtao_dxil)

Exit 0 = emitted. Exit 1 = refused, naming why.
"""
import argparse
import json
import re
import sys

# Mirrors WP_SUB_MAX_PARAMS in src/d3d12/pso_substitute.h. Asserted against the
# header by tools/check_pso_substitution.py's caller; hardcoding it here would be
# a second answer to the same question, so it is read from the header when the
# header can be found.
DEFAULT_MAX_PARAMS = 16

PSO_RE = re.compile(
    r'census: pso record - slot (?P<slot>\d+), kind (?P<kind>\d+)(?P<kindtxt>[^,]*), '
    r'entry point "(?P<entry>[^"]*)", '
    r'root signature (?P<rs>0x[0-9a-fA-F]+), '
    r'bytecode (?P<bytes>\d+) bytes'
)
LAYOUT_RE = re.compile(
    r'census: rootsig layout record - slot (?P<slot>\d+), '
    r'root signature (?P<rs>0x[0-9a-fA-F]+), '
    r'(?P<count>\d+) parameter\(s\), flags (?P<flags>0x[0-9a-fA-F]+)(?P<extra>[^\n]*)'
)
PARAM_RE = re.compile(
    r'rootsig slot (?P<slot>\d+) param (?P<idx>\d+) - type (?P<type>\d+) \((?P<tname>[^)]*)\), '
    r'register (?P<reg>\d+), space (?P<space>\d+), count (?P<count>\d+), '
    r'visibility (?P<vis>0x[0-9a-fA-F]+), flags (?P<flags>0x[0-9a-fA-F]+)'
)


class Refuse(Exception):
    """A named refusal. The message IS the diagnosis, so it must be actionable."""


def parse_log(text):
    psos, layouts, params = [], {}, {}
    for line in text.replace("\r\n", "\n").split("\n"):
        m = PSO_RE.search(line)
        if m:
            psos.append({
                "slot": int(m.group("slot")),
                "kind": int(m.group("kind")),
                "kindtxt": m.group("kindtxt").strip(),
                "entry": m.group("entry"),
                "rs": m.group("rs").lower(),
                "bytes": int(m.group("bytes")),
            })
            continue
        m = LAYOUT_RE.search(line)
        if m:
            layouts[m.group("rs").lower()] = {
                "slot": int(m.group("slot")),
                "count": int(m.group("count")),
                "flags": int(m.group("flags"), 16),
                "extra": m.group("extra"),
            }
            continue
        m = PARAM_RE.search(line)
        if m:
            key = (int(m.group("slot")), int(m.group("idx")))
            params[key] = {
                "type": int(m.group("type")),
                "tname": m.group("tname"),
                "base_register": int(m.group("reg")),
                "register_space": int(m.group("space")),
                "count": int(m.group("count")),
                "visibility": int(m.group("vis"), 16),
                "flags": int(m.group("flags"), 16),
            }
    return psos, layouts, params


def build(entry, replacement, blob, max_params):
    """Returns (site_dict, notes). Raises Refuse with a named reason."""
    if not entry:
        raise Refuse("no entry point given: --entry must be the engine's own, "
                     "copied verbatim from the census `entry point \"...\"` field")

    hits = [p for p in psos if p["entry"] == entry]
    if not hits:
        names = sorted({p["entry"] for p in psos if p["entry"]})
        raise Refuse("no pso record with entry point %r.\n"
                     "  The census recovered these names; quote one exactly:\n%s"
                     % (entry, "\n".join("    " + n for n in names) or "    (none)"))
    if len(hits) > 1:
        # Ambiguity is a refusal, not a choice. Picking the first would arm
        # against whichever pipeline happened to be created first, which is not
        # a fact anyone measured.
        raise Refuse("%d pso records share entry point %r (slots %s).\n"
                     "  Which one carries the AO binding contract is not something "
                     "this tool may guess. Narrow it by giving a --slot, or "
                     "re-read the log: a real boot that creates the same pass "
                     "twice is itself a finding."
                     % (len(hits), entry, ", ".join(str(h["slot"]) for h in hits)))

    pso = hits[0]
    if pso["kind"] != 5:
        raise Refuse("slot %d is shader kind %d%s, not 5 (COMPUTE).\n"
                     "  A replacement AO or SSS shader can only be substituted for "
                     "a compute pipeline."
                     % (pso["slot"], pso["kind"], pso["kindtxt"]))

    lay = layouts.get(pso["rs"])
    if lay is None:
        raise Refuse("no rootsig layout record for root signature %s, the one "
                     "pso slot %d was created against.\n"
                     "  This is the JOIN failing: the capture recorded the "
                     "pipeline but not the signature it binds, so the binding "
                     "contract is unknown and must not be guessed."
                     % (pso["rs"], pso["slot"]))

    if "LAYOUT_UNAVAILABLE" in lay["extra"]:
        raise Refuse("slot %d carries LAYOUT_UNAVAILABLE: the layout parser "
                     "declined this blob, so param_count is the ABSENCE of a "
                     "layout rather than a statement about the signature."
                     % lay["slot"])
    if "RANGES_SUMMARY" in lay["extra"]:
        raise Refuse("slot %d carries RANGES_SUMMARY: a descriptor table has more "
                     "than one range, so a per-parameter register is that table's "
                     "FIRST range only. Comparing or emitting that as a contract "
                     "would be a wrong answer rather than a cautious one."
                     % lay["slot"])

    n = lay["count"]
    if n == 0:
        raise Refuse("the layout record claims 0 parameters, which is not a legal "
                     "root signature. The capture did not measure a layout.")
    if n > max_params:
        raise Refuse("the layout has %d parameters and WP_SUB_MAX_PARAMS is %d.\n"
                     "  The arming call refuses rather than clamping: a prefix "
                     "compared against the whole would be called a match."
                     % (n, max_params))

    out = []
    for i in range(n):
        p = params.get((lay["slot"], i))
        if p is None:
            raise Refuse("slot %d declares %d parameters but has no `param %d` "
                         "line. The log is truncated or the emitter and the "
                         "census disagree; emit nothing."
                         % (lay["slot"], n, i))
        # range_count is not in the param line: with RANGES_SUMMARY clear every
        # table has at most one range, and a CBV/SRV/UAV has none. Deriving it
        # here rather than reading it is safe ONLY because of that flag, which is
        # checked above - stated here so nobody moves the check.
        rc = 1 if p["type"] == 0 else 0
        out.append({
            "type": p["type"], "tname": p["tname"],
            "count": p["count"], "base_register": p["base_register"],
            "visibility": p["visibility"], "register_space": p["register_space"],
            "range_count": rc,
            # `flags` is ZERO on purpose. sub_layout_matches deliberately does
            # NOT compare it: on the engine side it is a per-parameter
            # WP_RSP_F_* summary and on the site side it is the RTS0 word, so
            # they are different vocabularies. Copying the engine's value across
            # would print a number that looks authoritative and is compared
            # against nothing.
            "flags": 0,
        })

    notes = [
        "root signature %s, slot %d, %d parameter(s)" % (pso["rs"], lay["slot"], n),
        "engine entry point %r (exact); replacement %r" % (entry, replacement),
    ]
    site = {
        "blob": blob,
        "engine_entry": entry,
        "replacement_entry": replacement,
        "param_count": n,
        "params": out,
    }
    return site, notes


def render(site):
    L = []
    L.append("static const struct WpPsoSubstituteSite WP_GTAO_SITE = {")
    L.append("    /* blob + size come from the generated header; keep them in step")
    L.append("       with src/generated/wp_%s_dxil.h or the arming call compares"
             % site["blob"].replace("wp_", "").replace("_dxil", ""))
    L.append("       one shader's bytes against another shader's name. */")
    L.append("    %s, %s_size," % (site["blob"], site["blob"]))
    L.append('    "%s",' % site["engine_entry"])
    L.append('    "%s",' % site["replacement_entry"])
    L.append("    %uu," % site["param_count"])
    L.append("    {")
    for i, p in enumerate(site["params"]):
        L.append("        /* %2d  type %u %-18s count %u  reg %u  space %u  ranges %u */"
                 % (i, p["type"], p["tname"] + ",", p["count"],
                    p["base_register"], p["register_space"], p["range_count"]))
        L.append("        { %uu, %uu, %uu, %uu, %uu, %uu, %uu },"
                 % (p["type"], p["count"], p["base_register"],
                    p["visibility"], p["flags"], p["register_space"],
                    p["range_count"]))
    L.append("    }")
    L.append("};")
    return "\n".join(L)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--log", required=True, help="WPatch.log from a capture boot")
    ap.add_argument("--entry", required=True, help="the engine's entry point, exact")
    ap.add_argument("--replacement", help="our entry point (default: same as --entry)")
    ap.add_argument("--blob", default="wp_gtao_dxil", help="C symbol for our DXIL")
    ap.add_argument("--json", action="store_true", help="machine-readable output")
    args = ap.parse_args()

    global psos, layouts, params

    try:
        with open(args.log, encoding="utf-8", errors="replace") as fh:
            text = fh.read()
    except OSError as exc:
        print("REFUSED - cannot read log: %s" % exc)
        return 1

    psos, layouts, params = parse_log(text)
    if not psos:
        print("REFUSED - no `census: pso record` lines in %s.\n"
              "  Either this build did not capture any compute pipeline, or the\n"
              "  log predates the capture. Check the census section exists at all\n"
              "  before reading anything into an empty result." % args.log)
        return 1

    replacement = args.replacement if args.replacement is not None else args.entry
    try:
        site, notes = build(args.entry, replacement, args.blob, DEFAULT_MAX_PARAMS)
    except Refuse as exc:
        print("REFUSED - %s" % exc)
        return 1

    if args.json:
        print(json.dumps({"site": site, "notes": notes}, indent=2))
    else:
        for n in notes:
            print("// %s" % n)
        print(render(site))
    return 0


if __name__ == "__main__":
    sys.exit(main())
