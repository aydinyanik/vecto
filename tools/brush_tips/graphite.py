"""Pencil and graphite: drawing tips for sketching and shading.

Dry graphite thins by density, not by opacity: a light touch leaves fewer dark
grains instead of a grey film. Every tip here starts from a pressure profile and
lets paper-tooth noise decide which grains survive.
"""

from __future__ import annotations

import math

from .profiles import bar, dome
from .raster import Mask, break_up, fbm, smoothstep
from .spec import TipSpec


def pencil_side(rng):
    def profile(u, v):
        # The lead's cone lies on the paper: narrow at the point, wider toward the wood.
        t = (u + 0.9) / 1.8
        if not 0.0 < t < 1.0:
            return 0.0
        half_width = 0.08 + 0.3 * t ** 0.65
        ends = smoothstep(0.0, 0.05, t) * smoothstep(1.0, 0.86, t)
        return dome(abs(v) / half_width, 0.8) * ends * (1.0 - 0.3 * t)

    tooth = fbm(rng, 110, octaves=2, gain=0.7)
    return break_up(Mask.from_function(profile), tooth, amount=1.1, edge=0.5, width=0.07)


def colored_pencil_point(rng):
    profile = Mask.from_function(lambda u, v: dome(math.hypot(u, v) / 0.62, 0.55))
    # Wax clumps: coarse blobs carry the pigment, fine tooth leaves pinholes of paper.
    clumps = fbm(rng, 34, octaves=2, gain=0.5)
    tooth = fbm(rng, 120, octaves=1)
    mixed = clumps.combine(tooth, lambda a, b: 0.55 * a + 0.45 * b)
    return break_up(profile, mixed, amount=1.25, edge=0.52, width=0.05)


def mechanical_pencil_point(rng):
    profile = Mask.from_function(lambda u, v: dome(math.hypot(u, v) / 0.58, 0.35))
    tooth = fbm(rng, 150, octaves=1)
    return break_up(profile, tooth, amount=0.7, edge=0.42, width=0.06)


def graphite_stick_edge(rng):
    def profile(u, v):
        # The leading long edge bites harder than the trailing one.
        lean = 1.0 - 0.35 * (v + 0.17) / 0.34
        return bar(u, v, 0.9, 0.17) * lean

    tooth = fbm(rng, 96, octaves=2, gain=0.65)
    return break_up(Mask.from_function(profile), tooth, amount=1.0, edge=0.48, width=0.06)


def ballpoint(rng):
    def profile(u, v):
        r = math.hypot(u, v) / 0.6
        if r >= 1.0:
            return 0.0
        # The ball rolls ink out to its sides, so the middle of the track is paler.
        rim = smoothstep(1.0, 0.9, r)
        return rim * (0.72 + 0.28 * smoothstep(0.2, 0.85, r))

    mask = Mask.from_function(profile)
    # One starved patch where the ball skipped.
    mask.ellipse(256 + 52, 256 - 40, 46, 15, angle=math.radians(-30), value=0.55, soft=10, mode="erase")
    return mask


def blending_stump(rng):
    def profile(u, v):
        return dome(math.hypot(u / 0.9, v / 0.6), 1.4)

    # Rolled paper fibres run along the stump; they only modulate the smudge.
    fibres = fbm(rng, 6, octaves=4, gain=0.6, cells_y=48)
    mask = Mask.from_function(profile)
    return mask.combine(fibres, lambda p, f: p * (0.55 + 0.45 * f))


def carpenter_lead(rng):
    profile = Mask.from_function(lambda u, v: bar(u, v, 0.8, 0.15, end_power=14, side_power=10))
    tooth = fbm(rng, 130, octaves=1)
    return break_up(profile, tooth, amount=0.55, edge=0.36, width=0.06)


def woodless_graphite_side(rng):
    def profile(u, v):
        return dome(math.hypot(u / 0.93, v / 0.46), 0.9) * 0.82

    tooth = fbm(rng, 88, octaves=2, gain=0.7)
    return break_up(Mask.from_function(profile), tooth, amount=1.15, edge=0.5, width=0.06)


TIPS = [
    TipSpec("Pencil side", "graphite", "Long flank of a tilted lead: narrow at the point, wider toward the wood, broken by paper tooth.",
            "tapered cone-contact profile thresholded against 2-octave tooth noise", pencil_side),
    TipSpec("Colored pencil point", "graphite", "Waxy round point whose clumps leave pinholes of bare paper.",
            "dome profile thresholded against mixed clump and tooth noise", colored_pencil_point),
    TipSpec("Mechanical pencil point", "graphite", "Small hard point, almost solid, with a finely grained rim.",
            "small dome profile thresholded against fine tooth noise", mechanical_pencil_point),
    TipSpec("Graphite stick edge", "graphite", "Wide flat edge of a graphite stick, heavier on its leading side.",
            "bar profile with a pressure lean thresholded against tooth noise", graphite_stick_edge),
    TipSpec("Ballpoint", "graphite", "Small round ball contact with a paler middle and one starved patch.",
            "radial profile with a rim boost and one erased ellipse; no random input", ballpoint),
    TipSpec("Blending stump", "graphite", "Soft oval smudging tip with faint paper fibres along its length.",
            "soft elliptical dome modulated by stretched fibre noise", blending_stump),
    TipSpec("Carpenter lead", "graphite", "Flat chisel lead: a dense narrow bar with a finely grained edge.",
            "narrow bar profile thresholded against fine tooth noise", carpenter_lead),
    TipSpec("Woodless graphite side", "graphite", "Very broad soft side of a woodless pencil, laid down as loose grain.",
            "wide elliptical dome thresholded against 2-octave tooth noise", woodless_graphite_side),
]
