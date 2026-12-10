"""Wet paint dabs: a brush footprint drawn as hairs dragging paint along a flow line.

The flow runs along the horizontal axis and can bend into an arc. Two stretched
noise fields ride on it: fine hair lines and broader bundles. Together they
decide where the paint ridges up, where it thins and where the hairs run dry,
so a dab carries a full range of tones instead of a flat silhouette.
"""

from __future__ import annotations

import math

from .raster import Mask, fbm, smoothstep


def dab(rng, outline, bend=0.0, tilt=0.0, hairs=64, dryness=0.25, rag=0.18,
        base=0.4, relief=0.6, dry_from=-0.4, edge=0.015):
    """Renders a paint dab.

    outline(u, w) returns how far inside the footprint a point is (positive
    inside, in u/v units), in flow coordinates: u along the stroke, w across it.
    `bend` and `tilt` curve and slant the flow. `hairs` is the number of hair
    lines across the image. `dryness` (0..1) is how much of the dab breaks into
    separate hair tracks; it grows from `dry_from` toward the right end. `rag`
    is how far single hairs run past or stop short of the outline. `base` is the
    tone of thin paint and `relief` the extra tone on ridges.
    """
    fine = fbm(rng, 2, octaves=3, gain=0.6, cells_y=hairs)
    broad = fbm(rng, 2, octaves=3, gain=0.55, cells_y=max(4, hairs // 6))

    def paint(u, v):
        w = v - bend * u * u - tilt * u
        hair = fine.at(u, w)
        bundle = broad.at(u, w)
        inside = outline(u + rag * (hair - 0.5) + 0.5 * rag * (bundle - 0.5), w)
        if inside <= 0.0:
            return 0.0
        dry = dryness * (0.35 + 0.65 * smoothstep(dry_from, 0.9, u))
        keep = smoothstep(dry - 0.1, dry + 0.1, 0.55 * hair + 0.45 * bundle)
        # Paint piles up between hairs: the ridge is brightest midway through a hair line.
        ridge = 1.0 - abs(2.0 * hair - 1.0)
        tone = base + relief * (0.5 * bundle + 0.5 * ridge)
        return min(1.0, inside / edge) * keep * min(1.0, tone)

    return Mask.from_function(paint)


def box_outline(half_length, half_width, corner=0.0):
    def outline(u, w):
        qx, qy = abs(u) - half_length + corner, abs(w) - half_width + corner
        outside = math.hypot(max(qx, 0.0), max(qy, 0.0))
        return corner - outside - min(max(qx, qy), 0.0)

    return outline


def filbert_outline(half_width, heel, shoulder, toe):
    """Flat brush with an oval end on the right."""

    def outline(u, w):
        side = half_width - abs(w)
        if side <= 0.0 or u <= heel:
            return -1.0
        if u > shoulder:
            reach = (toe - shoulder) * math.sqrt(max(0.0, 1.0 - (w / half_width) ** 2))
            return min(side, shoulder + reach - u)
        return min(side, u - heel)

    return outline


def slanted_outline(half_width, heel, toe_low, toe_high):
    """Flat brush whose right end is cut at a slant."""

    def outline(u, w):
        side = half_width - abs(w)
        toe = toe_low + (toe_high - toe_low) * (w + half_width) / (2.0 * half_width)
        return min(side, u - heel, (toe - u) * 0.8)

    return outline


def ellipse_outline(radius_u, radius_w):
    def outline(u, w):
        return (1.0 - math.hypot(u / radius_u, w / radius_w)) * min(radius_u, radius_w)

    return outline


def blade_outline(half_length, half_width, power=2.4):
    """Palette knife blade: long, widest in the middle, pointed at both ends."""

    def outline(u, w):
        if abs(u) >= half_length:
            return -1.0
        return half_width * (1.0 - (abs(u) / half_length) ** power) - abs(w)

    return outline


def teardrop_outline(start, end, width, peak=0.55, power=0.8):
    def outline(u, w):
        t = (u - start) / (end - start)
        if not 0.0 < t < 1.0:
            return -1.0
        return width * math.sin(math.pi * t ** peak) ** power - abs(w)

    return outline
