"""The ``Spline3D`` family (3D Splines, docs/features/splines-3d.md): a curve whose anchors and handles have X, Y
and Z. It reads and edits points as a Curve does (``CurvePoints``), adds local Z to the point reads, moves points
in local 3D and flattens back to a Curve."""
from ..node import Node
from .path import Anchor, Contour, CurvePoints
from .shape import Styled


def _xyz(point) -> dict:
    if isinstance(point, dict):
        return dict(point)
    x, y, z = point
    return {"x": float(x), "y": float(y), "z": float(z)}


class Anchor3D(Anchor):
    """One 3D Spline anchor: an ``Anchor`` with local Z. ``z`` is the anchor's Z, ``handle_in_z``/``handle_out_z``
    the Z of the handle ends (``None`` without a handle). Z is always in the spline's own space, also when X and Y
    were described in ``world``."""

    z = property(lambda self: self.data["z"])
    handle_in_z = property(lambda self: self.data.get("in_z"))
    handle_out_z = property(lambda self: self.data.get("out_z"))

    def _point_3d(self, key: str, z_key: str):
        point = self.data.get(key)
        return None if point is None else (point["x"], point["y"], self.data[z_key])

    @property
    def position_3d(self) -> tuple:
        """``(x, y, z)`` of the anchor: X and Y in the space it was described in, Z local."""
        return self._point_3d("position", "z")

    @property
    def handle_in_3d(self):
        """``(x, y, z)`` of the incoming handle end, or ``None`` without a handle."""
        return self._point_3d("in", "in_z")

    @property
    def handle_out_3d(self):
        """``(x, y, z)`` of the outgoing handle end, or ``None`` without a handle."""
        return self._point_3d("out", "out_z")

    def move_3d(self, position, *, component: str = "anchor"):
        """Place the anchor (or its ``in``/``out`` handle end) at local ``(x, y, z)``, as a 3D point drag."""
        return self.node.move_points_3d([(self, component, position)])


class Contour3D(Contour):
    """One contour of a 3D Spline; its ``anchors`` are ``Anchor3D``."""

    anchor_class = Anchor3D


class Spline3D(CurvePoints, Styled, Node):
    """A 3D Spline: ``contours``/``anchors`` with local Z (``Anchor3D``), the Curve's anchor edits and Points bar
    operations, point moves in local 3D and ``flatten_to_path``. It comes from ``convert_to_spline_3d`` on a Curve
    or shape that has 3D on, or is created empty (``artboard.create(vecto.Spline3D)``)."""

    family = "spline_3d"
    contour_class = Contour3D

    @property
    def points_3d(self) -> list:
        """Every anchor's local ``(x, y, z)``, contour by contour."""
        return [[anchor.position_3d for anchor in contour.anchors] for contour in self.contours]

    def move_points_3d(self, moves) -> "Spline3D":
        """One 3D point drag: ``(anchor, component, (x, y, z))`` moves in the spline's local space (component
        anchor/in/out; a handle position is its end point). Smooth and symmetric points keep their handles on one
        line; keyed channels follow the active track/Auto Key."""
        moves = [{**self._refs([anchor])[0], "component": component, "position": _xyz(position)}
                 for anchor, component, position in moves]
        self._edit_path("move_3d", self.id, moves)
        return self

    def flatten_to_path(self, *, discard_depth: bool = False):
        """Flatten to Path: this 3D Spline becomes a Curve with the same ID by dropping local Z; returns the Curve.
        Refused when points are off the plane or Z keys exist, unless ``discard_depth``."""
        return self.document.nodes(self).flatten_to_path(discard_depth=discard_depth)[0]
