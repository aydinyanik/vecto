"""API-012 stroke and brush tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    @server.tool(annotations=read)
    def vecto_stroke_catalog() -> dict:
        """Built-in brushes (name, category, brush_family, stroke_width), the brush setting names a brush
        spec may override and the draw modes (pencil, sculpt, knife, blob)."""
        return invoke(attached().document.strokes.catalog)

    @server.tool(annotations=read)
    def vecto_stroke_describe(targets: list[str]) -> dict:
        """Per target: curve, a Curve's recorded pressure knots (position, pressure, tilt, velocity, roll)
        and its Stroke entries (entry, enabled, settings: stroke_width, stroke_pressure_influence and
        every brush_* field) as authored."""
        return invoke(attached().document.strokes.describe, targets)

    @server.tool(annotations=edit)
    def vecto_stroke_draw(samples: list[dict], expected: dict, mode: str = "pencil", brush: dict | None = None,
                          space: str = "world", zoom: float = 1.0, smoothing: float = 50.0, close: bool = False,
                          sculpt: dict | None = None, knife_width: float = 0.0, blob: dict | None = None,
                          targets: list[str] | None = None, operation_id: str | None = None) -> dict:
        """Draw one stroke in one undo step from 2-128 samples {x, y, pressure?, tilt_x?, tilt_y?, roll?,
        time?} in space world or artboard. mode pencil makes a new Curve (brush {preset, width?,
        settings?} makes a brush stroke; close closes it); sculpt continues sculpt {owner, contour,
        segment, parameter}; knife cuts targets (knife_width); blob paints blob {size, color {encoding:
        srgb, rgba}, pressure, erase, lock_to_selection} with targets as its selection. zoom is the
        screen scale the fit and smoothing (0-100) work at. created lists new nodes."""
        return invoke(attached().document.strokes.draw, samples, mode=mode, brush=brush, space=space, zoom=zoom,
                      smoothing=smoothing, close=close, sculpt=sculpt, knife_width=knife_width, blob=blob,
                      targets=targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_stroke_apply_brush(targets: list, brush: dict, expected: dict, keep_width: bool = False,
                                 operation_id: str | None = None) -> dict:
        """Apply a brush {preset (vecto_stroke_catalog name), width?, settings?} to targets: ids (their
        topmost Stroke, added when missing) or {target, entry}. keep_width keeps each width. Brush
        settings key on enabled tracks/Auto Key; colors stay."""
        return invoke(attached().document.strokes.apply_brush, targets, brush, keep_width=keep_width,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_stroke_cleanup(owner: str, amount: float, expected: dict, corner_angle: float | None = None,
                             anchors: list[dict] | None = None, zoom: float = 1.0,
                             operation_id: str | None = None) -> dict:
        """Clean Up Path: refit a Curve with fewer anchors (amount 0-100; corner_angle 1-179 keeps
        corners); with {contour, anchor} anchors only runs of those anchors."""
        return invoke(attached().document.strokes.cleanup, owner, amount, corner_angle=corner_angle,
                      anchors=anchors, zoom=zoom, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_stroke_recognize(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Recognize Shapes: matching Curves become primitives (rectangle, ellipse, ...) with the same ids."""
        return invoke(attached().document.strokes.recognize, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_stroke_pressure(owner: str, knots: list[dict], expected: dict,
                              operation_id: str | None = None) -> dict:
        """Replace a Curve's pressure profile with up to 128 knots {position, pressure, tilt_x?, tilt_y?,
        velocity?, roll?} (normalized arc length and pressure)."""
        return invoke(attached().document.strokes.set_pressure, owner, knots, expected=expected,
                      operation_id=operation_id)
