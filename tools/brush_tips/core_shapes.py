"""Core shapes: the plain digital tips every painter starts from."""

from __future__ import annotations

import math

from .raster import SIZE, Mask
from .spec import TipSpec

CENTER = SIZE / 2


def soft_round(rng):
    def falloff(u, v):
        r = math.hypot(u, v) / 0.94
        return 0.5 * (1.0 + math.cos(math.pi * r)) if r < 1.0 else 0.0

    return Mask.from_function(falloff)


def speckled_round(rng):
    mask = Mask()
    placed = []
    attempts = 0
    while len(placed) < 1100 and attempts < 150000:
        attempts += 1
        angle = rng.random() * math.tau
        distance = math.sqrt(rng.random()) * 226
        # Dots get smaller and sparser toward the rim, like a loaded round losing contact.
        rim = distance / 226
        if rng.random() < rim ** 3 * 0.75:
            continue
        radius = (3.0 + rng.random() ** 2 * 15.0) * (1.0 - 0.45 * rim)
        x = CENTER + math.cos(angle) * distance
        y = CENTER + math.sin(angle) * distance
        if any(math.hypot(x - px, y - py) < radius + pr + 0.5 for px, py, pr in placed):
            continue
        placed.append((x, y, radius))
        mask.disc(x, y, radius, value=0.72 + rng.random() * 0.28)
    return mask


def hard_flat(rng):
    return Mask().rounded_box(CENTER, CENTER, 222, 58, corner=5)


def soft_flat(rng):
    def falloff(u, v):
        across = 1.0 - min(1.0, abs(v) / 0.25) ** 6
        along = abs(u) / 0.9
        ends = 0.5 * (1.0 + math.cos(math.pi * (along - 0.55) / 0.45)) if along > 0.55 else 1.0
        return across * ends if along < 1.0 else 0.0

    return Mask.from_function(falloff)


def square_block(rng):
    return Mask().rounded_box(CENTER, CENTER, 168, 168, corner=3)


def slanted_oval(rng):
    return Mask().ellipse(CENTER, CENTER, 222, 84, angle=math.radians(-35))


def wedge(rng):
    return Mask().polygon([(52, 96), (52, 416), (462, 256)])


def diamond(rng):
    return Mask().polygon([(CENTER, 28), (366, CENTER), (CENTER, 484), (146, CENTER)])


TIPS = [
    TipSpec("Soft round", "basic", "Round tip that fades smoothly from a full centre to nothing at the rim.",
            "raised-cosine radial falloff over 94% of the image; no random input", soft_round),
    TipSpec("Speckled round", "basic", "Round footprint made of separate dots that thin out toward the rim.",
            "non-overlapping random discs, smaller and sparser with radius", speckled_round),
    TipSpec("Hard flat", "basic", "Crisp wide rectangle with an anti-aliased edge. Turns with the stroke.",
            "rounded box 444 x 116 px, 5 px corners; no random input", hard_flat),
    TipSpec("Soft flat", "basic", "Wide flat tip with firm long sides and feathered ends.",
            "super-ellipse profile across, raised-cosine fade along; no random input", soft_flat),
    TipSpec("Square block", "basic", "Solid square with an anti-aliased edge.",
            "rounded box 336 x 336 px, 3 px corners; no random input", square_block),
    TipSpec("Slanted oval", "basic", "Hard ellipse tilted 35 degrees, for lettering and tapered lines.",
            "ellipse 444 x 168 px rotated -35 degrees; no random input", slanted_oval),
    TipSpec("Wedge", "basic", "Solid triangle, broad on the left and pointed on the right.",
            "isosceles triangle polygon; no random input", wedge),
    TipSpec("Diamond", "basic", "Tall solid rhombus nib.",
            "four-point rhombus polygon; no random input", diamond),
]
