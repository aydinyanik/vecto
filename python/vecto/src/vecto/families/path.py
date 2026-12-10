"""The ``Path`` family (Curves): contours and anchors as small objects, the Node/Pen tool's anchor commands, the
Points bar operations, pressure profiles and Curve-level commands (API-011/012)."""
from ..node import Record
from ..values import Vec2
from .shape import Shape


def _vec(point):
    return None if point is None else Vec2(point["x"], point["y"])


def _xy(point) -> dict:
    return dict(point) if isinstance(point, dict) else {"x": float(point[0]), "y": float(point[1])}


class Anchor(Record):
    """One anchor (``id``, ``contour``, ``position``, handle endpoints ``in``/``out``, ``type``,
    ``corner_radius``, ``keyed``) in the space it was described in."""

    def __init__(self, node, data: dict, contour: str, space: str):
        super().__init__(node, data)
        self.contour, self.space = contour, space

    position = property(lambda self: _vec(self.data["position"]))
    handle_in = property(lambda self: _vec(self.data.get("in")))
    handle_out = property(lambda self: _vec(self.data.get("out")))

    @property
    def ref(self) -> dict:
        return {"contour": self.contour, "anchor": self.data["id"]}

    def move(self, position, *, component: str = "anchor", break_handles: bool = False):
        """Move the anchor (or its ``in``/``out`` handle endpoint) to ``position`` in this anchor's space, as a Node
        tool drag (keyed channels follow the active track/Auto Key)."""
        self.node.move_anchors([(self, component, position)], space=self.space, break_handles=break_handles)
        return self.node

    def apply(self, action: str):
        """A Points bar operation on this anchor (sharp, smooth, delete, …; see ``Path.node_op``)."""
        return self.node.node_op(action, [self])

    def select(self):
        return self.node.select_anchors([self])

    def key(self, *, command: str = "set", channels: str = "point"):
        return self.node.key_anchors([self], command=command, channels=channels)


class Contour(Record):
    """One contour: ``id``, ``closed``, ordered ``segments`` (IDs) and ``anchors``."""

    anchor_class = Anchor

    def __init__(self, node, data: dict, space: str):
        super().__init__(node, data)
        self.space = space

    @property
    def anchors(self) -> list:
        return [self.anchor_class(self.node, anchor, self.data["id"], self.space) for anchor in self.data["anchors"]]

    def close(self):
        self.node._edit_path("set_closed", self.node.id, self.id, True)
        return self.node

    def open(self):
        self.node._edit_path("set_closed", self.node.id, self.id, False)
        return self.node

    def insert(self, segment, parameter: float = 0.5) -> Anchor:
        """Insert an anchor on ``segment`` (an ID or index) at ``parameter`` (0 < t < 1)."""
        segment = self.data["segments"][segment] if isinstance(segment, int) else segment
        receipt = self.node._edit_path("insert", self.node.id, self.id, segment, parameter)
        created = receipt["created"][0]
        return next(a for c in self.node.contours for a in c.anchors if a.id == created)


class CurvePoints:
    """The contours and anchors of a node and the point commands a Curve (``Path``) and a 3D Spline (``Spline3D``)
    share: anchor moves, Points bar operations, anchor selection and Set Key on Point."""

    contour_class = Contour

    def _edit_path(self, name: str, *args, **kwargs) -> dict:
        return self.session.mutate(getattr(self.session.rpc.document.paths, name), *args, **kwargs)

    def describe_path(self, space: str = "local") -> dict:
        return self.session.call(self.session.rpc.document.paths.describe, [self.id], space=space)["targets"][0]

    def geometry(self, space: str = "local") -> list:
        """Contours in ``local`` (the node's own) or ``world`` space."""
        return [self.contour_class(self, contour, space) for contour in self.describe_path(space)["contours"]]

    @property
    def contours(self) -> list:
        return self.geometry("local")

    @property
    def anchors(self) -> list:
        return [anchor for contour in self.contours for anchor in contour.anchors]

    @property
    def selected_anchors(self) -> list:
        selected = {(item["contour"], item["anchor"]) for item in self.describe_path()["selected"]}
        return [a for a in self.anchors if (a.contour, a.id) in selected]

    @staticmethod
    def _refs(anchors) -> list:
        return [a.ref if isinstance(a, Anchor) else dict(a) for a in anchors]

    def move_anchors(self, moves, *, space: str = "local", break_handles: bool = False):
        """One Node tool drag: ``(anchor, component, (x, y))`` moves (component anchor/in/out)."""
        moves = [{**self._refs([anchor])[0], "component": component, "position": _xy(position)}
                 for anchor, component, position in moves]
        self._edit_path("move", self.id, moves, space=space, break_handles=break_handles)
        return self

    def node_op(self, action: str, anchors):
        """A Points bar operation: sharp, smooth, break_handles, link_handles, equal_handles, open_at,
        reverse_subpath, add_after, delete, straighten_following_segment, unround_corner, restore_live_corner."""
        self._edit_path("node", self.id, self._refs(anchors), action)
        return self

    def select_anchors(self, anchors):
        """Replace the anchor selection (empty clears it); records no undo step."""
        self._edit_path("select", self.id, self._refs(anchors))
        return self

    def key_anchors(self, anchors, *, command: str = "set", channels: str = "point"):
        """Set Key on Point at the current frame (``command`` set/clear_key/clear_track; ``channels`` point/corner).
        A 3D Spline's ``point`` channels include local Z."""
        self._edit_path("key", self.id, self._refs(anchors), command=command, channels=channels)
        return self


class Path(CurvePoints, Shape):
    """A Curve: ``contours``/``anchors`` (local; ``geometry("world")`` in document space), anchor edits, Points bar
    operations, pressure and Curve commands. Curves come from ``convert_to_path`` or ``Artboard.draw``."""

    family = "path"

    def restore(self) -> "Path":
        """Restore Shape: reset anchors to the authored shape at the current frame."""
        self._edit_path("restore", self.id)
        return self

    def split(self) -> list:
        return self.document.nodes(self).split()

    def merge(self, *others) -> "Path":
        """Merge ``others`` into this Curve (they are converted and joined into it)."""
        return self.document.nodes(*others, self).merge()

    # Pencil/brush strokes (API-012).
    def clean_up(self, amount: float, *, corner_angle: float | None = None, anchors=None,
                 zoom: float = 1.0) -> "Path":
        """Clean Up Path (``amount`` 0-100); with ``anchors`` only their runs (Clean Up Points)."""
        self.session.mutate(self.session.rpc.document.strokes.cleanup, self.id, amount, corner_angle=corner_angle,
                            anchors=None if anchors is None else self._refs(anchors), zoom=zoom)
        return self

    def recognize(self):
        """Recognize Shapes: a matching Curve becomes a primitive with the same ID (returned)."""
        return self.document.nodes(self).recognize_shapes()[0]

    @property
    def pressure(self) -> list:
        """The recorded pressure profile knots (``position``, ``pressure``, tilt, velocity, roll)."""
        target = self.session.call(self.session.rpc.document.strokes.describe, [self.id])["targets"][0]
        return [Record(self, knot) for knot in target.get("pressure") or ()]

    def set_pressure(self, knots) -> "Path":
        """Replace the pressure profile: ``(position, pressure)`` pairs or knot dicts."""
        knots = [k if isinstance(k, dict) else {"position": k[0], "pressure": k[1]} for k in knots]
        self.session.mutate(self.session.rpc.document.strokes.set_pressure, self.id, knots)
        return self

    # Point Selection tags (API-026).
    @property
    def point_tags(self) -> list:
        """Point Selection tags (``PointTag``: ``id``, ``name``, ``members`` anchor IDs)."""
        curves = self.session.call(self.session.rpc.document.point_tags.describe, [self.id])["curves"]
        return [PointTag(self, tag) for curve in curves if curve["curve"] == self.id for tag in curve["tags"]]

    def create_point_tag(self, anchors, name: str = "Point Selection") -> "PointTag":
        """A Point Selection tag over ``anchors`` (``Anchor``s or IDs); returns it."""
        receipt = self.session.mutate(self.session.rpc.document.point_tags.create, self.id, _anchor_ids(anchors),
                                      name=name)
        created, tags = (receipt.get("created") or [None])[0], self.point_tags
        return next((t for t in tags if t.id == created), tags[-1])


def _anchor_ids(anchors) -> list:
    return [a.id if isinstance(a, Record) else a for a in anchors]


class PointTag(Record):
    """A Point Selection tag of a Curve: ``id``, ``name``, ``members``."""

    @property
    def _p(self):
        return self.node.session.rpc.document.point_tags

    def _fresh(self):
        return next((t for t in self.node.point_tags if t.id == self.data["id"]), self)

    def rename(self, name: str) -> "PointTag":
        self.node.session.mutate(self._p.rename, self.node.id, self.data["id"], name)
        return self._fresh()

    def delete(self):
        self.node.session.mutate(self._p.delete, self.node.id, self.data["id"])

    def edit_members(self, action: str, anchors=()) -> "PointTag":
        """``replace``, ``add``, ``subtract``, ``toggle``, ``clear`` or ``invert``."""
        self.node.session.mutate(self._p.edit_members, self.node.id, self.data["id"], action, _anchor_ids(anchors))
        return self._fresh()


__all__ = ["Anchor", "Contour", "Path", "PointTag"]
