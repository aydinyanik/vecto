"""Pencil strokes and brushes through the desktop's own Pencil/Brush commands (API-012)."""


class Strokes:
    """Pencil strokes and brushes through the desktop's own Pencil/Brush commands (API-012).

    ``draw`` runs the Pencil's begin/append/commit on 2-128 explicit samples
    ``{"x", "y", "pressure"?, "tilt_x"?, "tilt_y"?, "roll"?, "time"?}`` in ``world`` or ``artboard``
    space as one undo step (any failure cancels the stroke). A brush is
    ``{"preset": name, "width"?: w, "settings"?: {field: value}}`` over the built-in ``catalog``.
    ``describe`` reports pressure profiles and each Stroke entry's brush settings. Each call records at
    most one undo step; refusals change nothing.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def catalog(self):
        """Built-in brushes (``name``, ``category``, ``brush_family``, ``stroke_width``), the brush
        setting names a spec may override and the draw modes."""
        return self.connection.call("stroke_catalog")

    def describe(self, targets: list[str]):
        """Per target: ``curve``, a Curve's recorded ``pressure`` knots, and its base-appearance Stroke
        entries (``entry``, ``enabled``, ``settings``) as authored."""
        return self.connection.call("stroke_describe", {"targets": list(targets)})

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("stroke_edit", params, **options)

    def draw(self, samples: list[dict], *, mode: str = "pencil", brush: dict | None = None, space: str = "world",
             zoom: float = 1.0, smoothing: float = 50.0, close: bool = False, sculpt: dict | None = None,
             knife_width: float = 0.0, blob: dict | None = None, targets: list[str] | None = None,
             expected: dict | None = None, **options):
        """Draw one stroke. ``mode`` pencil (a new Curve; with ``brush`` a brush stroke), sculpt
        (``sculpt={"owner", "contour", "segment", "parameter"}`` continues a Curve after that split),
        knife (``knife_width``; cuts ``targets``) or blob (``blob={"size", "color": {"encoding": "srgb",
        "rgba": [...]}, "pressure", "erase", "lock_to_selection"}``; ``targets`` are its selection).
        ``zoom`` is the screen scale the fit and ``smoothing`` (0-100) work at. ``created`` lists new nodes."""
        params = {"samples": list(samples), "mode": mode, "space": space, "zoom": zoom, "smoothing": smoothing,
                  "close": close, "knife_width": knife_width}
        if brush is not None:
            params["brush"] = brush
        if sculpt is not None:
            params["sculpt"] = sculpt
        if blob is not None:
            params["blob"] = blob
        if targets is not None:
            params["targets"] = list(targets)
        return self._edit("draw", params, expected, options)

    def apply_brush(self, targets: list, brush: dict, *, keep_width: bool = False, expected: dict | None = None,
                    **options):
        """The Brushes panel's Apply on explicit targets: IDs (their topmost Stroke) or
        ``{"target", "entry"}``. Brush settings key on enabled tracks/Auto Key; colors stay."""
        params = {"targets": list(targets), "brush": brush, "keep_width": keep_width}
        return self._edit("brush", params, expected, options)

    def cleanup(self, owner: str, amount: float, *, corner_angle: float | None = None,
                anchors: list[dict] | None = None, zoom: float = 1.0, expected: dict | None = None, **options):
        """Clean Up Path (``amount`` 0-100; ``corner_angle`` 1-179 keeps corners); with ``anchors``
        (``{"contour", "anchor"}``) only runs of those anchors (Clean Up Points)."""
        params = {"owner": owner, "amount": amount, "zoom": zoom}
        if corner_angle is not None:
            params["corner_angle"] = corner_angle
        if anchors is not None:
            params["anchors"] = list(anchors)
        return self._edit("cleanup", params, expected, options)

    def recognize(self, targets: list[str], *, expected: dict | None = None, **options):
        """Recognize Shapes: matching Curves become primitives with the same IDs."""
        return self._edit("recognize", {"targets": list(targets)}, expected, options)

    def set_pressure(self, owner: str, knots: list[dict], *, expected: dict | None = None, **options):
        """Replace a Curve's pressure profile with ``{"position", "pressure", "tilt_x"?, "tilt_y"?,
        "velocity"?, "roll"?}`` knots (normalized arc length and pressure)."""
        return self._edit("pressure", {"owner": owner, "knots": list(knots)}, expected, options)
