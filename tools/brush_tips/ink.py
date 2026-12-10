"""Ink and pens: brush and nib tips for line art, comics and calligraphy."""

from __future__ import annotations

import math

from .paint import box_outline, dab, teardrop_outline
from .profiles import bar, lumpy_dome, solid, teardrop, wobbly_line
from .raster import SIZE, Mask, break_up, fbm
from .spec import TipSpec

CENTER = SIZE / 2


def pointed_round_brush(rng):
    mask = Mask.from_function(lambda u, v: solid(teardrop(u, v, -0.86, 0.9, 0.4)))
    # A few hairs leave the point on their own.
    for _ in range(5):
        y = CENTER + rng.uniform(-16, 16)
        start = rng.uniform(380, 430)
        points, radii = wobbly_line(rng, start, y, start + rng.uniform(40, 70), y + rng.uniform(-10, 10),
                                    rng.uniform(1.2, 2.2), wobble=0.8)
        mask.stroke(points, radii, soft=1.2)
    return mask


def split_dry_brush(rng):
    return dab(rng, box_outline(0.86, 0.72, corner=0.05), tilt=0.02, hairs=44, dryness=0.7, rag=0.34,
               base=0.72, relief=0.28, dry_from=-1.0)


def chisel_calligraphy_nib(rng):
    profile = Mask.from_function(lambda u, v: bar(u, v, 0.86, 0.09, end_power=30, side_power=12))
    ink = fbm(rng, 90, octaves=2)
    return break_up(profile, ink, amount=0.35, edge=0.4, width=0.04)


def dip_nib_point(rng):
    shape = Mask.from_function(lumpy_dome(rng, 0.62, 0.12, 0.05, squash=0.7))
    shape.apply(lambda value: min(1.0, value * 1.6))
    # Ink creeps a little way into the paper around the contact.
    bleed = shape.copy().blur(7).apply(lambda value: min(1.0, value * 1.15) * 0.5)
    return shape.lighten(bleed)


def sumi_brush_side(rng):
    # Fully loaded at the heel, breaking into flying white toward the point.
    return dab(rng, teardrop_outline(-0.84, 0.92, 0.5, peak=0.5, power=0.6), bend=0.1, hairs=56,
               dryness=0.82, rag=0.2, base=0.7, relief=0.3, dry_from=-0.7)


def technical_pen_dot(rng):
    def profile(u, v):
        # A tube tip: flat, even ink with a narrow soaked rim.
        return min(1.0, max(0.0, (0.82 - math.hypot(u, v)) / 0.05))

    return Mask.from_function(profile)


def scatter_points(rng, count, radius, spacing, falloff=2.0):
    points = []
    attempts = 0
    while len(points) < count and attempts < 20000:
        attempts += 1
        angle = rng.random() * math.tau
        distance = rng.random() ** (1.0 / falloff) * radius
        x, y = CENTER + math.cos(angle) * distance, CENTER + math.sin(angle) * distance
        if all(math.hypot(x - px, y - py) >= spacing for px, py in points):
            points.append((x, y))
    return points


def stipple_cluster(rng):
    mask = Mask()
    for x, y in scatter_points(rng, 70, 215, 34, falloff=1.4):
        mask.ellipse(x, y, rng.uniform(7, 11), rng.uniform(7, 11), angle=rng.random() * math.pi)
    return mask


def hatch_lines(mask, rng, angle, count, spacing, half_length, radius):
    cos_a, sin_a = math.cos(angle), math.sin(angle)
    for index in range(count):
        offset = (index - (count - 1) / 2) * spacing + rng.uniform(-3, 3)
        cx, cy = CENTER - sin_a * offset, CENTER + cos_a * offset
        # Lines near the edge of the patch are shorter, as in a hand-hatched tone.
        reach = half_length * (1.0 - 0.5 * (abs(offset) / (count * spacing / 2)) ** 2) + rng.uniform(-14, 14)
        points, radii = wobbly_line(rng, cx - cos_a * reach, cy - sin_a * reach,
                                    cx + cos_a * reach, cy + sin_a * reach,
                                    radius * rng.uniform(0.8, 1.2), wobble=1.2, taper=0.2)
        mask.stroke(points, radii)
    return mask


def hatching_stamp(rng):
    return hatch_lines(Mask(), rng, math.radians(-58), 11, 36, 215, 5.5)


def split_nib(rng):
    mask = Mask()
    mask.rounded_box(CENTER - 122, CENTER, 100, 24, corner=6)
    mask.rounded_box(CENTER + 122, CENTER, 100, 24, corner=6)
    return mask


def reed_pen(rng):
    profile = Mask.from_function(lambda u, v: bar(u, v, 0.62, 0.2, end_power=10, side_power=6))
    ink = fbm(rng, 36, octaves=3, gain=0.6)
    mask = break_up(profile, ink, amount=0.6, edge=0.42, width=0.04)
    # The slit cut into the reed holds the ink back along one line.
    mask.capsule(CENTER - 10, CENTER - 60, CENTER + 6, CENTER + 60, 3.5, 2.0, soft=3, mode="erase")
    return mask


def cross_hatch_stamp(rng):
    mask = hatch_lines(Mask(), rng, math.radians(-52), 9, 42, 205, 4.5)
    return hatch_lines(mask, rng, math.radians(40), 9, 42, 205, 4.5)


TIPS = [
    TipSpec("Pointed round brush", "ink", "Teardrop footprint of a loaded round brush with a few stray hairs at the point.",
            "teardrop outline plus five thin wobbly hair strokes", pointed_round_brush),
    TipSpec("Split dry brush", "ink", "Bundles of separate hairs with bare gaps, running dry in streaks.",
            "nine bundles of tapered hair strokes cut by stretched dryness noise", split_dry_brush),
    TipSpec("Chisel calligraphy nib", "ink", "Thin broad-edge nib with slightly rough ink edges. Set the angle in the brush.",
            "sharp narrow bar profile thresholded lightly against ink noise", chisel_calligraphy_nib),
    TipSpec("Dip nib point", "ink", "Oval nib contact with a faint halo where ink creeps into the paper.",
            "lumpy flat oval plus a blurred half-strength bleed", dip_nib_point),
    TipSpec("Sumi brush side", "ink", "Wide brush side, solid at the heel and breaking into white streaks toward the point.",
            "teardrop load profile thresholded against stretched streak noise", sumi_brush_side),
    TipSpec("Technical pen dot", "ink", "Flat, even round dot with a narrow soaked rim.",
            "disc with a linear 5% rim ramp; no random input", technical_pen_dot),
    TipSpec("Stipple cluster", "ink", "Group of separate pen dots, denser toward the middle.",
            "spaced random small ellipses inside a round area", stipple_cluster),
    TipSpec("Hatching stamp", "ink", "Patch of hand-drawn parallel lines with tapered ends.",
            "eleven wobbly tapered strokes at -58 degrees", hatching_stamp),
    TipSpec("Split nib", "ink", "Broad nib edge divided in two, for a double line.",
            "two rounded boxes side by side; no random input", split_nib),
    TipSpec("Reed pen", "ink", "Blunt cut reed: a short thick bar with rough edges and a starved slit.",
            "bar profile thresholded against ink noise with one erased slit", reed_pen),
    TipSpec("Cross-hatch stamp", "ink", "Two crossed sets of hand-drawn lines.",
            "two sets of nine wobbly tapered strokes at -52 and 40 degrees", cross_hatch_stamp),
]
