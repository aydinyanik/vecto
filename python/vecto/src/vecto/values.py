"""Typed values: numbers, booleans, strings, generated enum members, ``Color``, ``Vec2`` and node references.

Values are encoded to and decoded from the native typed-value form here only; scripts never build the wrapped
``{"type": ..., "value": ...}`` dicts.
"""
from dataclasses import dataclass
import enum
import keyword
import re


def _linear_to_srgb(c: float) -> float:
    return c * 12.92 if c <= 0.0031308 else 1.055 * c ** (1 / 2.4) - 0.055


@dataclass(frozen=True)
class Color:
    """A straight-alpha color. ``Color.srgb`` and ``Color.linear`` construct sRGB-encoded values (the native write
    encoding); read values keep their native ``encoding`` (``srgb``, ``linear-srgb``, ``display-p3``, CMYK, Lab or an
    ink) with its ``components``."""

    components: tuple
    alpha: float = 1.0
    encoding: str = "srgb"

    @classmethod
    def srgb(cls, r: float, g: float, b: float, a: float = 1.0) -> "Color":
        return cls((float(r), float(g), float(b)), float(a))

    @classmethod
    def linear(cls, r: float, g: float, b: float, a: float = 1.0) -> "Color":
        """Linear-light sRGB primaries, stored with the sRGB transfer function."""
        return cls.srgb(_linear_to_srgb(r), _linear_to_srgb(g), _linear_to_srgb(b), a)

    @classmethod
    def hex(cls, text: str) -> "Color":
        digits = text.lstrip("#")
        if len(digits) not in (6, 8) or not re.fullmatch(r"[0-9a-fA-F]+", digits):
            raise ValueError("Use #rrggbb or #rrggbbaa")
        values = [int(digits[i:i + 2], 16) / 255 for i in range(0, len(digits), 2)]
        return cls.srgb(*values)

    @property
    def rgba(self) -> tuple:
        if self.encoding != "srgb" or len(self.components) != 3:
            raise ValueError(f"A {self.encoding} color has no sRGB components")
        return (*self.components, self.alpha)


class Vec2(tuple):
    """An (x, y) pair: positions, scales and origins."""

    def __new__(cls, x: float, y: float):
        return super().__new__(cls, (float(x), float(y)))

    x = property(lambda self: self[0])
    y = property(lambda self: self[1])

    def __repr__(self):
        return f"Vec2({self[0]!r}, {self[1]!r})"


class Choice(str, enum.Enum):
    """Base of the generated mode/enum classes; members compare equal to their native token."""

    def __str__(self):
        return self.value


def identifier(text: str, upper: bool = False) -> str:
    """A Python identifier for a native token (``point-cloud`` -> ``point_cloud`` / ``POINT_CLOUD``)."""
    name = re.sub(r"\W+", "_", text).strip("_") or "value"
    if name[0].isdigit():
        name = "_" + name
    name = name.upper() if upper else name.lower()
    return name + "_" if keyword.iskeyword(name) else name


def make_enum(name: str, choices: list[dict]) -> type | None:
    """One ``Choice`` subclass per mode property, members named after the native tokens."""
    members, seen = {}, set()
    for choice in choices:
        value = choice.get("value")
        if not isinstance(value, str) or not value or value in seen:
            return None
        seen.add(value)
        members[identifier(value, upper=True)] = value
    if len(members) != len(choices):
        return None
    result = Choice(name, members)
    result._indexes = {int(c["index"]): result(c["value"]) for c in choices}
    return result


def encode(value):
    """The native typed value of a Python value (``property_edit`` and key edits)."""
    from .node import Node  # noqa: PLC0415 - nodes import values
    if isinstance(value, Choice):
        return {"type": "string", "value": value.value}
    if isinstance(value, bool):
        return {"type": "boolean", "value": value}
    if isinstance(value, (int, float)):
        return {"type": "number", "value": float(value)}
    if isinstance(value, str):
        return {"type": "string", "value": value}
    if isinstance(value, Color):
        return {"type": "color", "encoding": "srgb", "rgba": [float(c) for c in value.rgba]}
    if isinstance(value, Node):
        raise TypeError("Node references are set through the node's reference properties, not property values")
    raise TypeError(f"Unsupported property value {value!r}: use a number, bool, str, enum member or Color")


def encode_plain(value):
    """A key value: plain JSON scalars, colors as their typed object (``timeline_key_edit``)."""
    encoded = encode(value)
    return encoded if encoded["type"] == "color" else encoded["value"]


def decode_plain(value, choices: type | None = None):
    """The Python value of a plain key value (``timeline_describe``)."""
    if isinstance(value, dict):
        return decode(value, choices)
    return decode({"type": "plain", "value": value}, choices)


def decode(encoded, choices: type | None = None):
    """The Python value of a native typed value; ``choices`` maps enum indexes/tokens to members."""
    if encoded is None:
        return None
    kind = encoded.get("type")
    if kind == "color":
        if "rgba" in encoded:
            r, g, b, a = encoded["rgba"]
            return Color((r, g, b), a, encoded.get("encoding", "srgb"))
        parts = encoded.get("cmyk") or encoded.get("lab") or [encoded.get("tint")]
        return Color(tuple(parts), encoded.get("alpha", 1.0), encoded.get("encoding", "unknown"))
    value = encoded.get("value")
    if choices is not None:
        if isinstance(value, str):
            try:
                return choices(value)
            except ValueError:
                return value
        if isinstance(value, (int, float)) and int(value) in choices._indexes:
            return choices._indexes[int(value)]
    if kind == "number" and encoded.get("integer"):
        return int(value)
    return value


__all__ = ["Choice", "Color", "Vec2", "decode", "decode_plain", "encode", "encode_plain", "identifier", "make_enum"]
