"""Coverage-mask raster toolkit for the procedural brush tip generator.

Standard library only, so the generator runs on any checkout. A mask is a square
grid of coverage values in [0, 1]: 1 is full paint, 0 is no paint. Coordinates
are pixels with the origin at the top-left corner.
"""

from __future__ import annotations

import math
import struct
import zlib

SIZE = 512
# Masks are worked on at twice the output size and averaged down when saved, so
# grain and thin strokes come out smooth instead of pixelated. Every coordinate
# and radius in the API stays in output pixels.
SCALE = 2
RES = SIZE * SCALE


def clamp01(value):
    return 0.0 if value < 0.0 else 1.0 if value > 1.0 else value


def smoothstep(low, high, value):
    if high == low:
        return 1.0 if value >= high else 0.0
    t = clamp01((value - low) / (high - low))
    return t * t * (3.0 - 2.0 * t)


def edge_coverage(distance, soft):
    """Coverage for a signed distance (negative inside) with a `soft` pixel wide edge."""
    return clamp01(0.5 - distance / soft)


class Mask:
    __slots__ = ("size", "data")

    def __init__(self, fill=0.0):
        self.size = RES
        self.data = [fill] * (RES * RES)

    @staticmethod
    def from_function(function):
        """Builds a mask from function(u, v) with u and v in [-1, 1] across the image."""
        mask = Mask()
        size = RES
        scale = 2.0 / size
        coords = [(index + 0.5) * scale - 1.0 for index in range(size)]
        data = []
        for v in coords:
            data.extend(function(u, v) for u in coords)
        mask.data = data
        return mask

    def copy(self):
        clone = Mask()
        clone.data = list(self.data)
        return clone

    def apply(self, function):
        self.data = [function(value) for value in self.data]
        return self

    def combine(self, other, function):
        self.data = [function(a, b) for a, b in zip(self.data, other.data)]
        return self

    def multiply(self, other):
        return self.combine(other, lambda a, b: a * b)

    def lighten(self, other):
        return self.combine(other, max)

    def blur(self, radius):
        """Three box passes per axis, close to a Gaussian of the same radius."""
        box = max(1, int(round(radius * SCALE)))
        for _ in range(3):
            self._box_rows(box)
            self._transpose()
            self._box_rows(box)
            self._transpose()
        return self

    def _box_rows(self, box):
        size, data = self.size, self.data
        window = 2 * box + 1
        out = []
        for row_start in range(0, size * size, size):
            row = data[row_start:row_start + size]
            padded = [row[0]] * box + row + [row[-1]] * (box + 1)
            total = sum(padded[:window])
            for x in range(size):
                out.append(total / window)
                total += padded[x + window] - padded[x]
        self.data = out

    def _transpose(self):
        size, data = self.size, self.data
        self.data = [data[x * size + y] for y in range(size) for x in range(size)]

    def paint(self, x0, y0, x1, y1, function, mode="max"):
        """Evaluates function(x, y) at pixel centres inside the box and blends it in.

        Modes: "max" keeps the stronger value, "add" sums, "erase" removes coverage.
        """
        size, data = self.size, self.data
        left, right = max(0, int(math.floor(x0 * SCALE))), min(size, int(math.ceil(x1 * SCALE)) + 1)
        top, bottom = max(0, int(math.floor(y0 * SCALE))), min(size, int(math.ceil(y1 * SCALE)) + 1)
        for y in range(top, bottom):
            py = (y + 0.5) / SCALE
            row = y * size
            for x in range(left, right):
                value = function((x + 0.5) / SCALE, py)
                if value <= 0.0:
                    continue
                index = row + x
                if mode == "max":
                    if value > data[index]:
                        data[index] = value
                elif mode == "add":
                    data[index] = min(1.0, data[index] + value)
                else:
                    data[index] *= 1.0 - min(1.0, value)
        return self

    def disc(self, cx, cy, radius, value=1.0, soft=1.5, mode="max"):
        reach = radius + soft

        def coverage(x, y):
            return value * edge_coverage(math.hypot(x - cx, y - cy) - radius, soft)

        return self.paint(cx - reach, cy - reach, cx + reach, cy + reach, coverage, mode)

    def soft_disc(self, cx, cy, radius, value=1.0, power=1.0, mode="max"):
        """Disc that fades smoothly from the centre to nothing at the radius."""

        def coverage(x, y):
            r = math.hypot(x - cx, y - cy) / radius
            return value * (1.0 - r * r) ** power if r < 1.0 else 0.0

        return self.paint(cx - radius, cy - radius, cx + radius, cy + radius, coverage, mode)

    def ellipse(self, cx, cy, rx, ry, angle=0.0, value=1.0, soft=1.5, mode="max"):
        cos_a, sin_a = math.cos(angle), math.sin(angle)
        reach = max(rx, ry) + soft
        small = min(rx, ry)

        def coverage(x, y):
            dx, dy = x - cx, y - cy
            ex = (dx * cos_a + dy * sin_a) / rx
            ey = (-dx * sin_a + dy * cos_a) / ry
            return value * edge_coverage((math.hypot(ex, ey) - 1.0) * small, soft)

        return self.paint(cx - reach, cy - reach, cx + reach, cy + reach, coverage, mode)

    def capsule(self, ax, ay, bx, by, ra, rb=None, value=1.0, soft=1.5, mode="max"):
        """Segment from a to b whose radius runs from ra to rb."""
        rb = ra if rb is None else rb
        dx, dy = bx - ax, by - ay
        length_sq = dx * dx + dy * dy or 1e-9
        reach = max(ra, rb) + soft

        def coverage(x, y):
            t = clamp01(((x - ax) * dx + (y - ay) * dy) / length_sq)
            distance = math.hypot(x - ax - dx * t, y - ay - dy * t)
            return value * edge_coverage(distance - (ra + (rb - ra) * t), soft)

        return self.paint(min(ax, bx) - reach, min(ay, by) - reach,
                          max(ax, bx) + reach, max(ay, by) + reach, coverage, mode)

    def stroke(self, points, radii, value=1.0, soft=1.5, mode="max"):
        """Polyline of capsules; radii has one entry per point."""
        for index in range(len(points) - 1):
            (ax, ay), (bx, by) = points[index], points[index + 1]
            self.capsule(ax, ay, bx, by, radii[index], radii[index + 1], value, soft, mode)
        return self

    def polygon(self, points, value=1.0, soft=1.5, mode="max", grow=0.0):
        """Filled polygon; `grow` rounds and enlarges the outline by that many pixels."""
        edges = list(zip(points, points[1:] + points[:1]))
        reach = grow + soft
        xs = [point[0] for point in points]
        ys = [point[1] for point in points]

        def coverage(x, y):
            nearest = 1e18
            inside = False
            for (ax, ay), (bx, by) in edges:
                ex, ey = bx - ax, by - ay
                wx, wy = x - ax, y - ay
                t = clamp01((wx * ex + wy * ey) / (ex * ex + ey * ey or 1e-9))
                nearest = min(nearest, (wx - ex * t) ** 2 + (wy - ey * t) ** 2)
                if (ay > y) != (by > y) and x < ax + ex * (y - ay) / ey:
                    inside = not inside
            distance = math.sqrt(nearest)
            return value * edge_coverage((-distance if inside else distance) - grow, soft)

        return self.paint(min(xs) - reach, min(ys) - reach, max(xs) + reach, max(ys) + reach, coverage, mode)

    def rounded_box(self, cx, cy, half_w, half_h, corner=0.0, angle=0.0, value=1.0, soft=1.5, mode="max"):
        cos_a, sin_a = math.cos(angle), math.sin(angle)
        reach = math.hypot(half_w, half_h) + soft

        def coverage(x, y):
            dx, dy = x - cx, y - cy
            qx = abs(dx * cos_a + dy * sin_a) - half_w + corner
            qy = abs(-dx * sin_a + dy * cos_a) - half_h + corner
            outside = math.hypot(max(qx, 0.0), max(qy, 0.0))
            return value * edge_coverage(outside + min(max(qx, qy), 0.0) - corner, soft)

        return self.paint(cx - reach, cy - reach, cx + reach, cy + reach, coverage, mode)

    def sample(self, x, y):
        """Value at a point given in output pixels."""
        column = min(RES - 1, max(0, int(x * SCALE)))
        row = min(RES - 1, max(0, int(y * SCALE)))
        return self.data[row * RES + column]

    def at(self, u, v):
        """Value at a point given as u and v in [-1, 1]; points outside read the nearest edge."""
        column = min(RES - 1, max(0, int((u + 1.0) * 0.5 * RES)))
        row = min(RES - 1, max(0, int((v + 1.0) * 0.5 * RES)))
        return self.data[row * RES + column]

    def warp(self, shift_x, shift_y, strength):
        """Pushes the image around by two noise masks, up to `strength` output pixels.

        Turns a geometric outline into an organic one without losing its tones.
        """
        size, data = self.size, self.data
        reach = strength * SCALE * 2.0
        limit = size - 1
        out = []
        for y in range(size):
            row = y * size
            for x in range(size):
                index = row + x
                sx = x + (shift_x.data[index] - 0.5) * reach
                sy = y + (shift_y.data[index] - 0.5) * reach
                sx = 0.0 if sx < 0.0 else limit if sx > limit else sx
                sy = 0.0 if sy < 0.0 else limit if sy > limit else sy
                x0, y0 = int(sx), int(sy)
                x1, y1 = min(limit, x0 + 1), min(limit, y0 + 1)
                tx, ty = sx - x0, sy - y0
                top = data[y0 * size + x0] * (1.0 - tx) + data[y0 * size + x1] * tx
                bottom = data[y1 * size + x0] * (1.0 - tx) + data[y1 * size + x1] * tx
                out.append(top * (1.0 - ty) + bottom * ty)
        self.data = out
        return self

    def fade_border(self, margin=10):
        """Forces a pure black frame so a stamp never shows the image's square edge."""
        size, data = self.size, self.data
        margin *= SCALE
        ramp = [smoothstep(SCALE, margin, min(index, size - 1 - index)) for index in range(size)]
        self.data = [data[y * size + x] * ramp[x] * ramp[y] for y in range(size) for x in range(size)]
        return self

    def mean(self):
        return sum(self.data) / len(self.data)

    def to_bytes(self):
        """Averages each SCALE x SCALE block down to one 8-bit output pixel."""
        data = self.data
        out = bytearray()
        for y in range(0, RES, SCALE):
            upper, lower = y * RES, (y + 1) * RES
            for x in range(0, RES, SCALE):
                total = data[upper + x] + data[upper + x + 1] + data[lower + x] + data[lower + x + 1]
                out.append(int(clamp01(total / 4.0) * 255.0 + 0.5))
        return bytes(out)


def value_noise(rng, cells, cells_y=None):
    """Smooth random field in [0, 1] with `cells` lattice cells across the image.

    A different `cells_y` stretches the field into streaks along one axis.
    """
    size = RES
    rows = cells if cells_y is None else cells_y
    lattice = [[rng.random() for _ in range(cells + 2)] for _ in range(rows + 2)]
    columns = []
    for x in range(size):
        position = (x + 0.5) * cells / size
        cell = int(position)
        t = position - cell
        columns.append((cell, t * t * (3.0 - 2.0 * t)))
    mask = Mask()
    data = []
    for y in range(size):
        position = (y + 0.5) * rows / size
        cell = int(position)
        t = position - cell
        t = t * t * (3.0 - 2.0 * t)
        blended = [a + (b - a) * t for a, b in zip(lattice[cell], lattice[cell + 1])]
        data.extend(blended[c] + (blended[c + 1] - blended[c]) * tx for c, tx in columns)
    mask.data = data
    # Interpolating a square lattice leaves square-ish blobs. A blur of about a
    # third of a cell rounds them off; stretched noise keeps its straight streaks.
    cell_pixels = size / cells
    if cells_y is None and cell_pixels >= 3.0:
        mask.blur(cell_pixels * 0.3 / SCALE)
    return mask


def fbm(rng, cells, octaves=4, gain=0.5, cells_y=None):
    """Layered value noise, stretched to span exactly [0, 1]."""
    total = Mask()
    amplitude = 1.0
    for octave in range(octaves):
        layer_y = None if cells_y is None else cells_y * (2 ** octave)
        layer = value_noise(rng, cells * (2 ** octave), layer_y)
        total.combine(layer, lambda a, b, weight=amplitude: a + b * weight)
        amplitude *= gain
    low, high = min(total.data), max(total.data)
    span = (high - low) or 1.0
    return total.apply(lambda value: (value - low) / span)


def break_up(profile, noise, amount, edge=0.5, width=0.08, gate=0.06, body=0.5, floor=0.4):
    """Dry-media breakup: noise eats into the profile where it is weak.

    A profile near 1 stays solid, a profile near the `edge` value turns into
    separate grains, and anything well below it disappears. Nothing survives
    where the profile is below `gate`, so no stray grains land far from the tip.

    The result is not a black-and-white mask: a grain that only just made it
    over the threshold is a thin deposit (`floor`), and it takes `body` more
    pressure to reach full strength. Thin and heavy pigment sit side by side.
    """
    low, high = edge - width, edge + width

    def grain(p, n):
        level = p + (n - 0.5) * amount
        deposit = floor + (1.0 - floor) * smoothstep(edge, edge + body, level)
        return smoothstep(low, high, level) * deposit * smoothstep(0.0, gate, p)

    return profile.copy().combine(noise, grain)


def encode_png(pixels, size):
    """8-bit grayscale PNG; picks the smaller of the unfiltered and Up-filtered streams."""
    rows = [pixels[start:start + size] for start in range(0, size * size, size)]
    plain = b"".join(b"\x00" + row for row in rows)
    previous = bytes(size)
    filtered = bytearray()
    for row in rows:
        filtered.append(2)
        filtered.extend((value - above) & 255 for value, above in zip(row, previous))
        previous = row
    stream = min(zlib.compress(plain, 9), zlib.compress(bytes(filtered), 9), key=len)

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    header = struct.pack(">IIBBBBB", size, size, 8, 0, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", stream) + chunk(b"IEND", b"")
