"""Oil and acrylic: bristle brush footprints and palette knife marks.

Hairs lie along the horizontal axis, the direction the brush is dragged.
"""

from __future__ import annotations

import math

from .paint import blade_outline, box_outline, dab, ellipse_outline, filbert_outline, slanted_outline
from .profiles import bar, dome, lumpy_dome, solid, teardrop, wobbly_line
from .raster import SIZE, Mask, break_up, fbm
from .spec import TipSpec

CENTER = SIZE / 2


def filbert(rng):
    return dab(rng, filbert_outline(0.6, -0.84, 0.15, 0.86), bend=0.22, hairs=70, dryness=0.42, rag=0.22)


def round_bristle(rng):
    return dab(rng, ellipse_outline(0.8, 0.74), bend=0.3, tilt=0.1, hairs=60, dryness=0.34, rag=0.2)


def fan_brush(rng):
    mask = Mask()
    pivot_x = -130.0
    gaps = fbm(rng, 3, octaves=3, gain=0.7)
    for index in range(150):
        angle = -0.5 + 1.0 * index / 149 + rng.uniform(-0.006, 0.006)
        # Hairs bunch together, leaving gaps in the fan.
        if gaps.sample(20 + 470 * index / 149, CENTER) < 0.36 and rng.random() < 0.9:
            continue
        inner, outer = rng.uniform(330, 385), rng.uniform(450, 505)
        cos_a, sin_a = math.cos(angle), math.sin(angle)
        points, radii = wobbly_line(rng, pivot_x + cos_a * inner, CENTER + sin_a * inner,
                                    pivot_x + cos_a * outer, CENTER + sin_a * outer,
                                    rng.uniform(1.4, 3.0), wobble=0.6, taper=0.5)
        mask.stroke(points, radii, value=rng.uniform(0.7, 1.0), soft=1.3)
    return mask


def palette_knife_edge(rng):
    profile = Mask.from_function(lambda u, v: bar(u, v, 0.9, 0.05, end_power=5, side_power=2))
    paint = fbm(rng, 10, octaves=4, gain=0.65, cells_y=40)
    mask = break_up(profile, paint, amount=0.9, edge=0.42, width=0.04)
    # Paint squeezes out of the edge in small beads.
    for _ in range(16):
        x = rng.uniform(50, 462)
        mask.ellipse(x, CENTER + rng.uniform(-9, 9), rng.uniform(5, 16), rng.uniform(3, 7))
    return mask


def palette_knife_flat(rng):
    # A knife leaves broad smooth planes of paint and skips where it rides over the canvas.
    return dab(rng, blade_outline(0.92, 0.44), tilt=0.08, hairs=18, dryness=0.5, rag=0.1,
               base=0.5, relief=0.5, dry_from=-1.0)


def fine_rake(rng):
    mask = Mask()
    for index in range(26):
        y = 46 + index * 16.8 + rng.uniform(-2.5, 2.5)
        start, end = rng.uniform(90, 130), rng.uniform(380, 425)
        points, radii = wobbly_line(rng, start, y, end, y + rng.uniform(-3, 3),
                                    rng.uniform(2.2, 3.4), wobble=0.5, taper=0.4)
        mask.stroke(points, radii, value=rng.uniform(0.8, 1.0), soft=1.3)
    return mask


def angle_brush(rng):
    return dab(rng, slanted_outline(0.62, -0.84, 0.1, 0.86), bend=0.12, hairs=74, dryness=0.3, rag=0.2)


def liner(rng):
    mask = Mask.from_function(lambda u, v: solid(teardrop(u, v, -0.9, 0.92, 0.05, peak=0.7, power=0.6)))
    dryness = fbm(rng, 6, octaves=3, gain=0.6, cells_y=80)
    return mask.combine(dryness, lambda m, d: m * min(1.0, 0.55 + d))


def worn_hog_bristle(rng):
    # Few hairs left, splayed apart: most of the footprint is separate tracks.
    return dab(rng, filbert_outline(0.72, -0.82, -0.1, 0.8), bend=0.3, tilt=-0.1, hairs=30,
               dryness=0.72, rag=0.5, base=0.5, relief=0.5, dry_from=-1.0)


def stipple_brush(rng):
    mask = Mask()
    placed = []
    for _ in range(60000):
        if len(placed) >= 520:
            break
        angle, distance = rng.random() * math.tau, math.sqrt(rng.random()) * 215
        x, y = CENTER + math.cos(angle) * distance, CENTER + math.sin(angle) * distance
        radius = rng.uniform(2.6, 5.2)
        if any(math.hypot(x - px, y - py) < radius + pr + 2.0 for px, py, pr in placed):
            continue
        placed.append((x, y, radius))
        mask.disc(x, y, radius, value=rng.uniform(0.75, 1.0))
    return mask


def impasto_blob(rng):
    return dab(rng, ellipse_outline(0.84, 0.56), bend=0.25, hairs=34, dryness=0.08, rag=0.16,
               base=0.3, relief=0.8)


def scumble_patch(rng):
    profile = Mask.from_function(lumpy_dome(rng, 0.9, 0.7, 0.1, squash=0.8)).apply(lambda value: value * 0.7)
    drag = fbm(rng, 20, octaves=3, gain=0.65, cells_y=60)
    mask = break_up(profile, drag, amount=1.5, edge=0.55, width=0.05)
    return mask.apply(lambda value: value * 0.85)


def soft_synthetic_flat(rng):
    return dab(rng, box_outline(0.8, 0.5, corner=0.08), hairs=110, dryness=0.1, rag=0.08,
               base=0.68, relief=0.3, edge=0.05)


def mop_blender(rng):
    hairs = fbm(rng, 60, octaves=2, gain=0.6)
    soft = Mask.from_function(lambda u, v: dome(math.hypot(u, v) / 0.95, 1.7))
    return soft.combine(hairs, lambda p, h: p * (0.78 + 0.22 * h))


def bright(rng):
    return dab(rng, box_outline(0.6, 0.64, corner=0.03), bend=0.1, hairs=78, dryness=0.26, rag=0.16)


TIPS = [
    TipSpec("Filbert", "oil", "Flat bristle dab with an oval end: ridged paint that breaks into hair tracks at the toe.",
            "paint dab on a bent flow inside a flat outline with an elliptical toe", filbert),
    TipSpec("Round bristle", "oil", "Round bristle dab with curved paint ridges and a dry, ragged edge.",
            "paint dab on a bent flow inside an elliptical outline", round_bristle),
    TipSpec("Fan brush", "oil", "Arc of spread hairs with gaps between bunches.",
            "150 radial tapered hair strokes on an arc, thinned by gap noise", fan_brush),
    TipSpec("Palette knife edge", "oil", "Thin line of thick paint from a knife edge, with small beads squeezed out.",
            "narrow bar thresholded against stretched paint noise plus 16 small ellipses", palette_knife_edge),
    TipSpec("Palette knife flat", "oil", "Blade-shaped smear of broad paint planes with skips where the knife rode over the canvas.",
            "paint dab with 18 coarse tracks inside a blade outline, half dry", palette_knife_flat),
    TipSpec("Fine rake", "oil", "Row of 26 evenly spaced thin hairs for hair and grass.",
            "26 evenly spaced wobbly tapered strokes", fine_rake),
    TipSpec("Angle brush", "oil", "Flat bristle dab with a slanted end and ridged paint.",
            "paint dab on a bent flow inside a flat outline with a slanted toe", angle_brush),
    TipSpec("Liner", "oil", "Very long, thin pointed tip for fine lines.",
            "narrow teardrop outline shaded by stretched dryness noise", liner),
    TipSpec("Worn hog bristle", "oil", "Splayed old brush: a few separate hair tracks with wide gaps and ragged ends.",
            "paint dab with 30 hair lines, 72% dry, strongly ragged", worn_hog_bristle),
    TipSpec("Stipple brush", "oil", "Bristle ends pressed straight down as hundreds of separate small dots.",
            "about 520 non-overlapping small discs in a round area", stipple_brush),
    TipSpec("Impasto blob", "oil", "Thick oval dab of heavily ridged paint on a curved sweep.",
            "paint dab on a strongly bent flow with high relief and almost no dry tracks", impasto_blob),
    TipSpec("Scumble patch", "oil", "Thin, broken layer of dragged paint in a loose patch.",
            "weakened lumpy dome thresholded against stretched drag noise at 85% strength", scumble_patch),
    TipSpec("Soft synthetic flat", "oil", "Smooth flat footprint with soft ends and almost no hair marks.",
            "paint dab with 110 fine hair lines, low relief and a soft edge", soft_synthetic_flat),
    TipSpec("Mop blender", "oil", "Large, very soft round tip with a faint hair texture.",
            "wide soft dome modulated by fine hair noise", mop_blender),
    TipSpec("Bright", "oil", "Short, dense, square-ended bristle dab.",
            "paint dab on a slightly bent flow inside a short box outline", bright),
]
