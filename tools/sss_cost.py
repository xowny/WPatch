#!/usr/bin/env python3
"""
sss_cost.py - derive and print the SSS.fx per-pixel fetch budget.

This is the arithmetic the shader header publishes. It exists so the published
numbers cannot drift from the loop structure: every constant below is the loop
bound or tap count that appears literally in reshade/SSS.fx.

SCOPE LIMIT: these are ANALYTIC counts derived from loop bounds. They assume
zero cache reuse between taps, which is pessimistic. No GPU time has been
measured on any hardware.

Exit code 0 always; this script reports, it does not assert.
"""

import sys

# --- Loop structure constants, mirrored from reshade/SSS.fx ----------------
# Depth-availability guard: zCenter + 4 axis probes, at BUFFER_PIXEL_SIZE * 4.
GUARD_FETCHES = 5
# One back-buffer read of the centre pixel.
SCENE_FETCHES = 1
# One normalized-depth read for the far-plane fade (GTAO does the same).
FARFADE_FETCHES = 1
# Thickness search: 4 depth fetches per step (+/-X and +/-Y cross).
THICKNESS_FETCHES_PER_STEP = 4
# Blur: 3 channel radii x B taps x (1 depth read + 1 colour read).
BLUR_FETCHES_PER_TAP = 2
CHANNEL_COUNT = 3

# --- Quality presets: (name, thickness search steps, taps per channel) -----
PRESETS = [("Low", 4, 4), ("Medium", 8, 6), ("High", 12, 8)]

# --- Resolutions -----------------------------------------------------------
RESOLUTIONS = [
    ("1920x1080", 1920, 1080),
    ("2560x1440", 2560, 1440),
    ("3840x2160", 3840, 2160),
]

assert CHANNEL_COUNT == 3


def per_pixel(steps, taps):
    """Total texture fetches per shaded pixel."""
    return (
        GUARD_FETCHES
        + SCENE_FETCHES
        + FARFADE_FETCHES
        + THICKNESS_FETCHES_PER_STEP * steps
        + CHANNEL_COUNT * taps * BLUR_FETCHES_PER_TAP
    )


def main():
    print("SSS.fx fetch budget")
    print("NOTE: analytic, derived from loop bounds. No GPU time has been measured.")
    print("")

    print("Pixel counts")
    for name, w, h in RESOLUTIONS:
        print("  %-10s %5d x %5d = %12s px" % (name, w, h, format(w * h, ",")))

    assert 3840 * 2160 == 8294400
    print("")
    print("Per-pixel fetch breakdown (guard %d + scene %d + farfade %d + "
          "thickness %d*steps + blur %d*taps*%d):"
          % (GUARD_FETCHES, SCENE_FETCHES, FARFADE_FETCHES,
             THICKNESS_FETCHES_PER_STEP, CHANNEL_COUNT, BLUR_FETCHES_PER_TAP))

    budget = {}
    for name, steps, taps in PRESETS:
        thick = THICKNESS_FETCHES_PER_STEP * steps
        blur = CHANNEL_COUNT * taps * BLUR_FETCHES_PER_TAP
        total = per_pixel(steps, taps)
        budget[name] = total
        print("  %-6s steps=%2d taps=%d -> %d + %d + %d = %3d fetches/px"
              % (name, steps, taps, GUARD_FETCHES + SCENE_FETCHES + FARFADE_FETCHES,
                 thick, blur, total))
        assert total == 7 + 4 * steps + 6 * taps

    print("")
    print("Per-frame fetches")
    header = "%-10s %12s" % ("res", "pixels")
    header += "".join(" %16s" % n for n, _, _ in PRESETS)
    print(header)
    for name, w, h in RESOLUTIONS:
        p = w * h
        row = "%-10s %12s" % (name, format(p, ","))
        for preset, _, _ in PRESETS:
            row += " %16s" % format(budget[preset] * p, ",")
        print(row)

    print("")
    print("Bandwidth at 60 fps (fetches/s)")
    header = "%-10s %12s" % ("res", "pixels")
    header += "".join(" %16s" % n for n, _, _ in PRESETS)
    print(header)
    for name, w, h in RESOLUTIONS:
        p = w * h
        row = "%-10s %12s" % (name, format(p, ","))
        for preset, _, _ in PRESETS:
            row += " %14.2f G/s" % (budget[preset] * p * 60 / 1e9)
        print(row)

    return 0


if __name__ == "__main__":
    sys.exit(main())