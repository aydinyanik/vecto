"""Watercolor and gouache: brush footprints that code can draw; washes and blooms are image-generated."""

from __future__ import annotations

import math

from .paint import box_outline, dab
from .profiles import wobbly_line
from .raster import SIZE, Mask
from .spec import TipSpec

CENTER = SIZE / 2


def gouache_flat_dab(rng):
    return dab(rng, box_outline(0.78, 0.44, corner=0.05), bend=0.08, hairs=90, dryness=0.2, rag=0.12,
               base=0.66, relief=0.34)


def hake(rng):
    return dab(rng, box_outline(0.94, 0.2, corner=0.04), hairs=120, dryness=0.22, rag=0.06,
               base=0.5, relief=0.4, dry_from=-1.0, edge=0.06)


def splayed_dry_round(rng):
    mask = Mask()
    # The hairs stay together at the ferrule and fan apart toward their ends.
    for _ in range(84):
        angle = rng.gauss(0.0, 0.3)
        length = rng.uniform(210, 380) * (1.0 - 0.35 * abs(angle))
        start_x, start_y = rng.uniform(40, 96), CENTER + rng.gauss(0.0, 24)
        points, radii = wobbly_line(rng, start_x, start_y, start_x + math.cos(angle) * length,
                                    start_y + math.sin(angle) * length, rng.uniform(1.8, 4.4),
                                    wobble=1.0, taper=0.6)
        radii[0] = radii[len(radii) // 2]
        mask.stroke(points, radii, value=rng.uniform(0.7, 1.0), soft=1.3)
    return mask


def gouache_dry_streak(rng):
    return dab(rng, box_outline(0.92, 0.3, corner=0.03), tilt=0.03, hairs=64, dryness=0.78, rag=0.3,
               base=0.6, relief=0.4, dry_from=-0.9)


TIPS = [
    TipSpec("Gouache flat dab", "acrylic-gouache", "Opaque flat dab with a clean edge, thinning where the brush lifts off.",
            "sharp bar profile with a lift-off ramp thresholded against drag noise", gouache_flat_dab),
    TipSpec("Hake", "watercolor", "Very wide, thin, soft flat with fine hair streaks.",
            "wide soft bar profile modulated by stretched hair noise", hake),
    TipSpec("Splayed dry round", "watercolor", "Round brush fanned out dry: separate hairs spreading from the ferrule.",
            "84 tapered hair strokes fanned from a narrow heel", splayed_dry_round),
    TipSpec("Gouache dry streak", "acrylic-gouache", "Opaque paint dragged until it runs dry, solid on the left and streaked on the right.",
            "bar profile with a falling load thresholded against stretched drag noise", gouache_dry_streak),
]
