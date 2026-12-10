"""Pressure profiles and small effects shared by the tip families.

A profile is a function of u and v in [-1, 1] that returns how hard the tool
presses at that point: 1 in full contact, 0 where it does not touch.
"""

from __future__ import annotations

import math

from .raster import SIZE


def dome(r, power=1.0):
    """Round contact: full in the middle, zero at r = 1. A low power gives a flat top."""
    return (1.0 - r * r) ** power if r < 1.0 else 0.0


def bar(u, v, half_length, half_width, end_power=8, side_power=4):
    """Flat edge contact: full along the middle, falling off toward the rim."""
    along = min(1.0, abs(u) / half_length)
    across = min(1.0, abs(v) / half_width)
    return (1.0 - along ** end_power) * (1.0 - across ** side_power)


def lumpy(rng, strength, lobes=5):
    """Returns scale(angle): an uneven outline factor around 1 for hand-worn tools."""
    waves = [(rng.random() * math.tau, rng.uniform(0.4, 1.0)) for _ in range(lobes)]
    total = sum(weight for _, weight in waves)

    def scale(angle):
        wobble = sum(weight * math.sin((index + 2) * angle + phase)
                     for index, (phase, weight) in enumerate(waves))
        return 1.0 + strength * wobble / total

    return scale


def lumpy_dome(rng, radius, power, strength, lobes=5, squash=1.0):
    """Round contact with an uneven outline; `squash` below 1 flattens it vertically."""
    outline = lumpy(rng, strength, lobes)

    def profile(u, v):
        v = v / squash
        return dome(math.hypot(u, v) / (radius * outline(math.atan2(v, u))), power)

    return profile


def dust(mask, rng, count, inner, outer, max_radius=2.2, value=0.9, squash=1.0):
    """Loose specks around a tip, thinning out between the inner and outer radius (pixels)."""
    center = SIZE / 2
    for _ in range(count):
        angle = rng.random() * math.tau
        distance = inner + (outer - inner) * rng.random() ** 2.2
        radius = 0.6 + rng.random() ** 2 * max_radius
        mask.disc(center + math.cos(angle) * distance, center + math.sin(angle) * distance * squash,
                  radius, value=value * (0.5 + 0.5 * rng.random()), soft=1.2)
    return mask


def teardrop(u, v, start, end, width, peak=0.55, power=0.8):
    """Signed inside-distance (in u/v units) of a brush footprint that swells then comes to a point.

    The belly sits near the `start` end and the point at `end`. Positive is inside.
    """
    t = (u - start) / (end - start)
    if not 0.0 < t < 1.0:
        return -1.0
    return width * math.sin(math.pi * t ** peak) ** power - abs(v)


def solid(inside, soft=2.0):
    """Coverage for a signed inside-distance in u/v units, with a `soft` pixel edge."""
    return min(1.0, max(0.0, 0.5 + inside * (SIZE / 2) / soft))


def wobbly_line(rng, ax, ay, bx, by, radius, wobble=1.5, taper=0.35, step=10.0):
    """Points and radii of a hand-drawn line from a to b with tapered ends."""
    length = math.hypot(bx - ax, by - ay)
    count = max(2, int(length / step))
    nx, ny = (ay - by) / length, (bx - ax) / length
    points, radii = [], []
    drift = 0.0
    for index in range(count + 1):
        t = index / count
        drift = 0.7 * drift + rng.uniform(-wobble, wobble)
        points.append((ax + (bx - ax) * t + nx * drift, ay + (by - ay) * t + ny * drift))
        end = min(t, 1.0 - t) / taper
        radii.append(radius * (0.25 + 0.75 * min(1.0, end) ** 0.6))
    return points, radii
