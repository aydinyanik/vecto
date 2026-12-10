"""Markers: felt tips that soak the paper evenly and feather slightly at the edge."""

from __future__ import annotations

from .paint import box_outline, dab
from .profiles import solid, teardrop
from .raster import SIZE, Mask, fbm
from .spec import TipSpec

CENTER = SIZE / 2


def soaked(mask, rng, feather=4, felt=0.1):
    """Feathers a hard felt shape and adds the faint unevenness of soaked fibres."""
    mask.blur(feather)
    fibres = fbm(rng, 40, octaves=3, gain=0.6)
    return mask.combine(fibres, lambda m, f: m * (1.0 - felt + felt * f))


def bullet_marker(rng):
    return soaked(Mask().disc(CENTER, CENTER, 182), rng)


def chisel_marker(rng):
    slant = [(96, 330), (150, 182), (416, 182), (362, 330)]
    return soaked(Mask().polygon(slant, grow=6), rng)


def brush_marker(rng):
    shape = Mask.from_function(lambda u, v: solid(teardrop(u, v, -0.8, 0.86, 0.46, peak=0.62, power=0.7)))
    return soaked(shape, rng, feather=3)


def drying_marker(rng):
    # Ink reaches the paper only along some fibres; the streaks run with the stroke.
    return dab(rng, box_outline(0.84, 0.3, corner=0.04), hairs=70, dryness=0.62, rag=0.1,
               base=0.78, relief=0.2, dry_from=-1.0, edge=0.03)


def highlighter(rng):
    def profile(u, v):
        inside = min(0.9 - abs(u), 0.27 - abs(v))
        if inside <= 0.0:
            return 0.0
        # Ink pools along the rim of the wide tip, so the edge is a little denser.
        rim = 1.0 - min(1.0, inside / 0.07)
        return min(1.0, inside / 0.02) * (0.78 + 0.22 * rim * rim)

    return soaked(Mask.from_function(profile), rng, feather=2, felt=0.06)


TIPS = [
    TipSpec("Bullet marker", "markers", "Round felt tip with an even body and a slightly feathered, soaked edge.",
            "blurred disc modulated by faint felt noise", bullet_marker),
    TipSpec("Chisel marker", "markers", "Slanted felt edge: a soft-cornered parallelogram with a soaked rim.",
            "blurred rounded parallelogram modulated by faint felt noise", chisel_marker),
    TipSpec("Brush marker", "markers", "Flexible felt brush tip: a plump teardrop with a clean edge.",
            "blurred teardrop outline modulated by faint felt noise", brush_marker),
    TipSpec("Drying marker", "markers", "Wide felt tip running out of ink, broken into streaks along the stroke.",
            "bar profile thresholded against stretched streak noise", drying_marker),
    TipSpec("Highlighter", "markers", "Wide see-through chisel, slightly denser along its rim.",
            "box profile with a rim boost, lightly blurred, with faint felt noise", highlighter),
]
