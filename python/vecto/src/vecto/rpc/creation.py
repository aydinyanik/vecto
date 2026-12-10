"""Live Dimensions and Selection Objects from explicit members (API-043) through the desktop's own commands: the
Dimension tool's creation, the inspector's Pick Start/End and the Object Manager's Create Selection Object.

FX layers, empty Selection Objects and the 2D Particle System are catalog kinds of ``document.create.object`` and
``document.generators.create``; Rasterize / Rasterize Copy is ``document.paint.rasterize``."""


def _endpoint(point) -> dict:
    """One locator for the native request: a ``describe`` point (its ``anchor``, else ``semantic``, else ``ordinal``),
    ``{"object", "anchor"|"semantic"|"ordinal"}`` or ``(object, ordinal)``."""
    if not isinstance(point, dict):
        object_id, ordinal = point
        return {"object": object_id, "ordinal": ordinal}
    for key in ("anchor", "semantic", "ordinal"):
        if point.get(key) is not None:
            return {"object": point.get("object"), key: point[key]}
    return dict(point)


class Dimensions:
    """Live Dimensions (Objects › Live Dimension) between attachment points of explicit objects.

    An attachment point is one of the points the Dimension tool snaps to: ``{"object", "anchor"}`` (a Curve anchor),
    ``{"object", "semantic"}`` (a parametric shape's control) or ``{"object", "ordinal"}`` (its 1-based position in
    ``describe``'s ``points``, the label's "Point N"). Each edit is one desktop command and one undo step; refusals
    change nothing. Dimension settings (``dimension.offset``, ``dimension.unit``, …) are ordinary properties
    (``properties.edit``, keyable).
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def describe(self, targets: list[str]):
        """Per target (≤ 64): its attachment ``points`` (``object``, ``anchor`` or ``semantic``, ``ordinal``, world
        ``position``; first 256, ``point_count``) and, for a Live Dimension, ``dimension`` (``start``/``end``
        attachments and labels, ``measurement`` {value, label, start, end} or the ``problem``). Side-effect free."""
        return self.connection.call("dimension_describe", {"targets": list(targets)})

    def create(self, start, end, *, offset: float | None = None, mode: str = "selection_aware",
               references: list[str] | None = None, primary: str | None = None, values: list[dict] | None = None,
               expected: dict | None = None, **options):
        """A Live Dimension from ``start`` to ``end`` (two different attachment points on one artboard), ``offset``
        from the measured line (the tool's placement click; default 32). ``mode``/``references`` are API-006's
        insertion modes (selection-aware creates normally); ``values`` are property edits in the same step."""
        params = {"start": _endpoint(start), "end": _endpoint(end), "mode": mode,
                  "references": list(references or []), "primary": primary, "expected": self._state(expected)}
        if offset is not None:
            params["offset"] = offset
        if values:
            params["values"] = list(values)
        return self.connection.mutate("dimension_create", params, **options)

    def attach(self, targets: list[str], endpoint: str, point, *, expected: dict | None = None, **options):
        """Re-attach the ``"start"`` or ``"end"`` of Live Dimensions to another attachment point (Pick Start/End);
        an unchanged endpoint commits without a step."""
        return self.connection.mutate("dimension_attach", {"targets": list(targets), "endpoint": endpoint,
                                                           "point": _endpoint(point),
                                                           "expected": self._state(expected)}, **options)


class SelectionObjects:
    """Create Selection Object from explicit members (the Object Manager command): one include rule (the member's
    hierarchy path) per member root; it creates normally, one undo step. An empty Selection Object is the catalog kind
    ``selection_object``; its ``selection.include``/``selection.exclude`` rules are ordinary properties."""

    def __init__(self, connection):
        self.connection = connection

    def create(self, members: list[str], *, primary: str | None = None, values: list[dict] | None = None,
               expected: dict | None = None, **options):
        params = {"members": list(members), "primary": primary,
                  "expected": expected if expected is not None else self.connection.call("document")["state"]}
        if values:
            params["values"] = list(values)
        return self.connection.mutate("selection_object_create", params, **options)
