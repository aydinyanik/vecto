"""Charcoal, chalk and pastel: dry stick media with a broken, powdery mark."""

from __future__ import annotations

from .profiles import bar, dome, dust, lumpy_dome
from .raster import Mask, break_up, fbm
from .spec import TipSpec


def mixed(coarse, fine, coarse_weight):
    return coarse.combine(fine, lambda a, b: coarse_weight * a + (1.0 - coarse_weight) * b)


def vine_charcoal(rng):
    profile = Mask.from_function(lumpy_dome(rng, 0.6, 0.9, 0.12, squash=0.82))
    powder = mixed(fbm(rng, 30, octaves=2), fbm(rng, 120, octaves=1), 0.4)
    mask = break_up(profile, powder, amount=1.2, edge=0.5, width=0.09)
    return dust(mask, rng, 260, 120, 235, squash=0.82)


def charcoal_side(rng):
    profile = Mask.from_function(lambda u, v: bar(u, v, 0.92, 0.33, end_power=6, side_power=3))
    # Long skips where the stick rides over the paper, plus the paper's own tooth.
    skips = fbm(rng, 5, octaves=3, gain=0.6, cells_y=30)
    tooth = fbm(rng, 100, octaves=2, gain=0.7)
    return break_up(profile, mixed(skips, tooth, 0.45), amount=1.5, edge=0.52, width=0.06)


def round_chalk_end(rng):
    profile = Mask.from_function(lumpy_dome(rng, 0.74, 0.3, 0.05)).apply(lambda value: value * 0.88)
    crumbs = mixed(fbm(rng, 22, octaves=3, gain=0.6), fbm(rng, 110, octaves=1), 0.6)
    mask = break_up(profile, crumbs, amount=1.05, edge=0.5, width=0.05)
    return dust(mask, rng, 140, 170, 240, max_radius=3.0)


def soft_pastel_end(rng):
    def profile(u, v):
        # A worn pastel end is a rounded square, not a circle.
        return 0.86 * dome((abs(u / 0.72) ** 3.2 + abs(v / 0.66) ** 3.2) ** (1 / 3.2), 0.28)

    powder = mixed(fbm(rng, 40, octaves=2), fbm(rng, 140, octaves=1), 0.35)
    mask = break_up(Mask.from_function(profile), powder, amount=1.0, edge=0.42, width=0.07)
    return dust(mask, rng, 420, 150, 245, max_radius=1.8)


def compressed_charcoal_end(rng):
    def profile(u, v):
        return dome((abs(u / 0.6) ** 7 + abs(v / 0.6) ** 7) ** (1 / 7), 0.2)

    tooth = mixed(fbm(rng, 26, octaves=2), fbm(rng, 130, octaves=1), 0.3)
    mask = break_up(Mask.from_function(profile), tooth, amount=0.6, edge=0.38, width=0.05)
    # A chipped corner, as on any stick that has been used.
    mask.polygon([(352, 80), (440, 80), (440, 176), (398, 150), (384, 118)], soft=3, mode="erase")
    return mask


def charcoal_pencil_point(rng):
    profile = Mask.from_function(lumpy_dome(rng, 0.52, 0.5, 0.06, squash=0.8))
    powder = fbm(rng, 110, octaves=2, gain=0.6)
    mask = break_up(profile, powder, amount=0.95, edge=0.46, width=0.07)
    return dust(mask, rng, 160, 105, 200, max_radius=1.6, squash=0.8)


def chalk_side(rng):
    profile = Mask.from_function(lambda u, v: bar(u, v, 0.9, 0.2, end_power=7, side_power=4))
    pits = mixed(fbm(rng, 16, octaves=3, gain=0.65), fbm(rng, 90, octaves=1), 0.6)
    return break_up(profile, pits, amount=1.15, edge=0.5, width=0.05)


def soft_pastel_side(rng):
    def profile(u, v):
        # A light drag: only the high points of the paper pick up pigment.
        return bar(u, v, 0.92, 0.38, end_power=5, side_power=3) * 0.78

    tooth = mixed(fbm(rng, 48, octaves=2, gain=0.6), fbm(rng, 120, octaves=1), 0.55)
    return break_up(Mask.from_function(profile), tooth, amount=1.35, edge=0.56, width=0.05)


def oil_pastel_dab(rng):
    profile = Mask.from_function(lumpy_dome(rng, 0.7, 0.45, 0.14, lobes=6, squash=0.78))
    # Greasy pigment piles up in clumps and leaves a few sharp bare flecks.
    clumps = mixed(fbm(rng, 14, octaves=3, gain=0.55), fbm(rng, 70, octaves=1), 0.75)
    mask = break_up(profile, clumps, amount=0.9, edge=0.44, width=0.035)
    ridges = fbm(rng, 9, octaves=3, gain=0.6)
    return mask.combine(ridges, lambda m, r: m * (0.8 + 0.2 * r))


def conte_stick(rng):
    profile = Mask.from_function(lambda u, v: bar(u, v, 0.7, 0.3, end_power=16, side_power=16))
    tooth = fbm(rng, 120, octaves=2, gain=0.6)
    return break_up(profile, tooth, amount=0.62, edge=0.4, width=0.05)


def pastel_pencil_point(rng):
    profile = Mask.from_function(lumpy_dome(rng, 0.56, 0.75, 0.05))
    powder = mixed(fbm(rng, 44, octaves=2), fbm(rng, 130, octaves=1), 0.4)
    mask = break_up(profile, powder, amount=1.1, edge=0.5, width=0.08)
    return dust(mask, rng, 200, 110, 215, max_radius=1.5)


TIPS = [
    TipSpec("Vine charcoal", "charcoal-pastel", "Soft uneven stick end with a powdery body and loose dust around it.",
            "lumpy dome thresholded against powder noise, plus scattered dust specks", vine_charcoal),
    TipSpec("Charcoal side", "charcoal-pastel", "Long broad side of a charcoal stick with skips along its length.",
            "bar profile thresholded against stretched skip noise mixed with tooth noise", charcoal_side),
    TipSpec("Round chalk end", "charcoal-pastel", "Blunt round chalk end, solid in the middle with a crumbly rim.",
            "flat-topped dome thresholded against crumb noise, plus dust specks", round_chalk_end),
    TipSpec("Soft pastel end", "charcoal-pastel", "Dense rounded-square pastel end in a cloud of fine powder.",
            "super-ellipse profile thresholded against powder noise, plus fine dust", soft_pastel_end),
    TipSpec("Compressed charcoal end", "charcoal-pastel", "Dark square stick end with a chipped corner.",
            "square super-ellipse profile with fine tooth and one erased corner", compressed_charcoal_end),
    TipSpec("Charcoal pencil point", "charcoal-pastel", "Small dense oval point with a dusty rim.",
            "small lumpy dome thresholded against fine powder noise, plus dust", charcoal_pencil_point),
    TipSpec("Chalk side", "charcoal-pastel", "Long side of a chalk stick, pitted where the chalk crumbles.",
            "bar profile thresholded against coarse pit noise", chalk_side),
    TipSpec("Soft pastel side", "charcoal-pastel", "Broad side of a pastel dragged lightly, catching only the paper's high points.",
            "weakened bar profile thresholded against tooth noise", soft_pastel_side),
    TipSpec("Oil pastel dab", "charcoal-pastel", "Greasy uneven dab built from clumps, with a few sharp bare flecks.",
            "lumpy dome thresholded against coarse clump noise, shaded by ridge noise", oil_pastel_dab),
    TipSpec("Conte stick", "charcoal-pastel", "Hard square stick laid flat: a crisp rectangle of even, fine-grained tone.",
            "sharp bar profile thresholded against fine tooth noise", conte_stick),
    TipSpec("Pastel pencil point", "charcoal-pastel", "Small round powdery point, softer than charcoal pencil.",
            "small dome thresholded against powder noise, plus fine dust", pastel_pencil_point),
]
