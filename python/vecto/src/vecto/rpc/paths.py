"""Curves over explicit owner-qualified IDs through the desktop's own path commands (API-011)."""


class Paths:
    """Curves over explicit owner-qualified IDs through the desktop's own path commands (API-011).

    ``describe`` reports a Curve's contours (``id``, ``closed``, ordered ``segments``) and anchors
    (``id``, ``position``, handle endpoints ``in``/``out``, ``type``, ``corner_radius``, ``keyed``…) in
    ``local`` (the Curve's own) or ``world`` space. Anchors are addressed as ``{"contour", "anchor"}``
    of one ``owner``. Edits run the Node/Pen tool's commands (move, Points bar operations, insert,
    open/close, anchor selection, Set Key on Point), Convert/Merge/Split Curves, Restore Shape and the
    Shape Builder. Each call records at most one undo step; refusals change nothing. Curves are made
    by converting an API-006 shape (``convert``); creating one from explicit contours is not exposed.

    A 3D Spline (docs/features/splines-3d.md) is described and point-edited as a Curve is: ``describe``
    reports ``spline_3d`` true and each anchor's local ``z``, ``in_z`` and ``out_z`` (always in the
    spline's own space). ``to_spline_3d`` and ``flatten`` convert in place, keeping the ID, and
    ``move_3d`` places points in local 3D.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def describe(self, targets: list[str], *, space: str = "local"):
        return self.connection.call("path_describe", {"targets": list(targets), "space": space})

    def regions(self, sources: list[str]):
        """The Shape Builder plan of 1-8 sources: ``revision``, ``primary``, ``sources`` and
        ``regions`` (``key`` and world ``bounds``)."""
        return self.connection.call("path_regions", {"sources": list(sources)})

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("path_edit", params, **options)

    def move(self, owner: str, moves: list[dict], *, space: str = "local", break_handles: bool = False,
             expected: dict | None = None, **options):
        """Move anchors or handle endpoints of one Curve (the Node tool drag): moves are
        ``{"contour", "anchor", "component": "anchor"|"in"|"out", "position": {"x", "y"}}``. Linked
        handles mirror unless ``break_handles``; keyed channels follow the active track/Auto Key."""
        params = {"owner": owner, "moves": list(moves), "space": space, "break_handles": break_handles}
        return self._edit("move", params, expected, options)

    def node(self, owner: str, anchors: list[dict], action: str, *, expected: dict | None = None, **options):
        """A Points bar operation on anchors of one Curve: sharp, smooth, break_handles, link_handles,
        equal_handles, open_at, reverse_subpath, add_after, delete, straighten_following_segment,
        unround_corner, restore_live_corner."""
        return self._edit("node", {"owner": owner, "anchors": list(anchors), "action": action}, expected, options)

    def insert(self, owner: str, contour: str, segment: str, parameter: float = 0.5, *,
               expected: dict | None = None, **options):
        """Insert an anchor on a segment at ``parameter`` (0 < t < 1); ``created`` holds its ID."""
        params = {"owner": owner, "contour": contour, "segment": segment, "parameter": parameter}
        return self._edit("insert", params, expected, options)

    def set_closed(self, owner: str, contour: str, closed: bool, *, expected: dict | None = None, **options):
        """Close (Close Path) or open (Open Path) a contour."""
        return self._edit("contour", {"owner": owner, "contour": contour, "closed": closed}, expected, options)

    def select(self, owner: str, anchors: list[dict], *, expected: dict | None = None, **options):
        """Replace the anchor selection with anchors of one Curve (empty clears it); the Curve becomes
        the selected object. No undo step."""
        return self._edit("select", {"owner": owner, "anchors": list(anchors)}, expected, options)

    def key(self, owner: str, anchors: list[dict], *, command: str = "set", channels: str = "point",
            expected: dict | None = None, **options):
        """Set Key on Point at the current frame (``command`` set/clear_key/clear_track) for the
        anchors' ``point`` channels (position and handles) or ``corner`` (Live Corner radius)."""
        params = {"owner": owner, "anchors": list(anchors), "command": command, "channels": channels}
        return self._edit("key", params, expected, options)

    def convert(self, targets: list[str], *, glyphs: bool = False, expected: dict | None = None, **options):
        """Convert to Curves (primitives keep their IDs; Text collapses), or one Curve per glyph."""
        return self._edit("convert", {"targets": list(targets), "glyphs": glyphs}, expected, options)

    def to_spline_3d(self, targets: list[str], *, expected: dict | None = None, **options):
        """Convert to 3D Spline: every target Curve or plain shape that has 3D on (itself or through a
        parent) becomes a 3D Spline in place with the same ID, transform and point animation, every
        point at local Z = 0. Plain shapes become Curves first; other targets are left as they are."""
        return self._edit("to_spline_3d", {"targets": list(targets)}, expected, options)

    def flatten(self, targets: list[str], *, discard_depth: bool = False, expected: dict | None = None,
                **options):
        """Flatten to Path: every target 3D Spline becomes a Curve in place by dropping local Z. A
        spline with points off its plane or Z keys is refused unless ``discard_depth``."""
        params = {"targets": list(targets), "discard_depth": discard_depth}
        return self._edit("flatten", params, expected, options)

    def move_3d(self, owner: str, moves: list[dict], *, expected: dict | None = None, **options):
        """Place points or handle ends of one 3D Spline in its local 3D space (the 3D point drag):
        moves are ``{"contour", "anchor", "component": "anchor"|"in"|"out", "position": {"x", "y", "z"}}``.
        Smooth and symmetric points keep their handles on one line; keyed channels follow the active
        track/Auto Key."""
        return self._edit("move_3d", {"owner": owner, "moves": list(moves)}, expected, options)

    def merge(self, targets: list[str], *, expected: dict | None = None, **options):
        """Merge Curves: converts the others and joins every curve into the last target."""
        return self._edit("merge", {"targets": list(targets)}, expected, options)

    def split(self, targets: list[str], *, expected: dict | None = None, **options):
        """Split Curves into one Curve per connected island; ``created`` lists the new Curves."""
        return self._edit("split", {"targets": list(targets)}, expected, options)

    def restore(self, target: str, *, expected: dict | None = None, **options):
        """Restore Shape: reset one Curve's anchors to its authored shape at the current frame."""
        return self._edit("restore", {"target": target}, expected, options)

    def shape_builder(self, sources: list[str], mode: str = "create", *, regions: list[int] | None = None,
                      revision: str | None = None, points: list[dict] | None = None,
                      expected: dict | None = None, **options):
        """Commit the Shape Builder (``create``/``intersect``/``erase``) on region ``keys`` from
        ``regions()`` (with its ``revision``) and/or world ``points`` inside regions."""
        params = {"sources": list(sources), "mode": mode, "regions": list(regions or []),
                  "points": list(points or [])}
        if revision is not None:
            params["revision"] = revision
        return self._edit("shape_builder", params, expected, options)
