"""Printmaking and hand marks: marks made with tools other than brushes."""

from __future__ import annotations

import math

from .profiles import bar, lumpy_dome, solid
from .raster import SIZE, Mask, break_up, fbm, smoothstep
from .spec import TipSpec

CENTER = SIZE / 2


def linocut_gouge(rng):
    def sliver(u, v):
        t = (u + 0.9) / 1.8
        if not 0.0 < t < 1.0:
            return -1.0
        # A gouge enters shallow, digs to full width, then lifts out to a point.
        return 0.2 * math.sin(math.pi * t ** 0.75) ** 1.3 - abs(v)

    mask = Mask.from_function(lambda u, v: solid(sliver(u, v), soft=1.5))
    # The lino tears slightly along the cut.
    for _ in range(9):
        x = rng.uniform(110, 400)
        t = (x / CENTER - 1.0 + 0.9) / 1.8
        half_width = 0.2 * math.sin(math.pi * t ** 0.75) ** 1.3 * CENTER
        side = rng.choice((-1, 1))
        mask.ellipse(x, CENTER + side * half_width, rng.uniform(5, 13), rng.uniform(3, 6), soft=2, mode="erase")
    return mask


def sea_sponge(rng):
    body = lumpy_dome(rng, 0.84, 0.25, 0.1, lobes=7)
    mask = Mask.from_function(lambda u, v: min(1.0, body(u, v) * 2.2))
    # A natural sponge prints as a net of walls around many small open pores.
    for _ in range(1500):
        angle, distance = rng.random() * math.tau, math.sqrt(rng.random()) * 240
        mask.disc(CENTER + math.cos(angle) * distance, CENTER + math.sin(angle) * distance,
                  1.5 + rng.random() ** 2.4 * 13.0, soft=1.5, mode="erase")
    return mask


def kneaded_eraser_dab(rng):
    body = Mask.from_function(lumpy_dome(rng, 0.74, 0.55, 0.2, lobes=5, squash=0.8))
    folds = fbm(rng, 6, octaves=3, gain=0.55)
    return body.combine(folds, lambda p, f: min(1.0, p * 1.7) * (0.72 + 0.28 * f))


def roller_patch(rng):
    def profile(u, v):
        # Roller chatter: faint bands across the direction of travel.
        chatter = 0.06 * math.sin(u * 34.0)
        return bar(u, v, 0.92, 0.5, end_power=5, side_power=24) * (0.74 + chatter)

    pickup = fbm(rng, 46, octaves=2, gain=0.7)
    patches = fbm(rng, 5, octaves=3)
    noise = pickup.combine(patches, lambda a, b: 0.6 * a + 0.4 * b)
    return break_up(Mask.from_function(profile), noise, amount=1.2, edge=0.5, width=0.04)


def litho_crayon(rng):
    profile = Mask.from_function(lumpy_dome(rng, 0.78, 0.6, 0.06, squash=0.7))
    # The stone's grain breaks the greasy mark into rounded pebbles.
    pebbles = fbm(rng, 52, octaves=1)
    return break_up(profile, pebbles, amount=1.7, edge=0.5, width=0.035)


def worn_stamp_block(rng):
    def profile(u, v):
        inside = 0.72 - max(abs(u), abs(v))
        if inside <= 0.0:
            return 0.0
        # Ink squeezes to the edge of the block and the middle prints thinner.
        return 0.62 + 0.38 * (1.0 - smoothstep(0.0, 0.1, inside))

    wear = fbm(rng, 9, octaves=4, gain=0.62)
    mask = break_up(Mask.from_function(profile), wear, amount=0.95, edge=0.42, width=0.03, gate=0.01)
    for corner_x, corner_y in ((-1, -1), (1, 1), (1, -1)):
        mask.ellipse(CENTER + corner_x * 184, CENTER + corner_y * 184, rng.uniform(14, 34), rng.uniform(10, 22),
                     angle=rng.random() * math.pi, soft=2, mode="erase")
    return mask


TIPS = [
    TipSpec("Linocut gouge", "printmaking", "Carved sliver that widens and comes to a point, with small tears along its edge.",
            "double-pointed sliver outline with nine small erased ellipses on the edge", linocut_gouge),
    TipSpec("Sea sponge", "printmaking", "Fine natural sponge print: thin walls around many small open pores.",
            "lumpy disc with 1500 erased random discs", sea_sponge),
    TipSpec("Kneaded eraser dab", "printmaking", "Lumpy soft-edged shape with gentle folds, for lifting tone.",
            "strongly lumpy dome modulated by low-frequency fold noise", kneaded_eraser_dab),
    TipSpec("Roller patch", "printmaking", "Wide brayer print with uneven ink pickup and faint chatter bands.",
            "bar profile with sine chatter thresholded against pickup noise", roller_patch),
    TipSpec("Litho crayon", "printmaking", "Greasy oval mark broken into rounded pebbles by the stone's grain.",
            "lumpy dome thresholded against single-octave pebble noise", litho_crayon),
    TipSpec("Worn stamp block", "printmaking", "Square block that prints heavier at its edge, with worn patches and chipped corners.",
            "square profile with an edge boost thresholded against wear noise, three erased corners", worn_stamp_block),
]
