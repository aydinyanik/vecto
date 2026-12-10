"""API-022 Drawing Layer, cel, exposure and cel-stroke tools and API-038 Shape Tween spans, registered on the stdio server by ``register``."""

_CELS = ("new", "duplicate", "clear", "blank", "remove", "make_unique")


def register(server, attached, invoke, read, edit):
    def drawings():
        return attached().document.drawings

    @server.tool(annotations=read)
    def vecto_drawing_describe(layers: list[str], frame: int | None = None) -> dict:
        """Per Drawing Layer (1-16): drawings [{id, name, kind paint_layer|group|other, role, exposures}] (<=256),
        exposures [{start, end (half-open frames), drawing (null: blank), tween}] (<=1024), exposed (the drawing
        at frame, default the playhead), takes, active_take, session_exposure, Shape Tween spans tweens [{start, end
        (key cel B's start while live), drawing_a, drawing_b, id, live, ease_out, ease_in, step}] and inbetween {start, progress}
        (null unless frame shows a live in-between). Selection and playhead unchanged."""
        return invoke(drawings().describe, layers, frame=frame)

    @server.tool(annotations=edit)
    def vecto_drawing_create(expected: dict, mode: str = "normal", references: list[str] | None = None,
                             primary: str | None = None, operation_id: str | None = None) -> dict:
        """Create a Drawing Layer (one empty Paint Layer cel at the playhead; one undo step) with the creation
        insertion modes (normal, child, parent, sibling, selection_aware) relative to explicit references."""
        return invoke(drawings().create, mode=mode, references=references, primary=primary, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_drawing_cel(kind: str, layer: str, frame: int, expected: dict, drawing: str | None = None,
                          frames: int | None = None, operation_id: str | None = None) -> dict:
        """One cel command on a Drawing Layer at an explicit frame (the playhead for this command only; it
        returns): kind new (empty cel), duplicate, clear (empties the exposed drawing), blank, remove (the covering
        exposure; a gap remains), make_unique, expose (drawing: an existing drawing of this layer) or hold (frames
        1-10000; later exposures ripple). New cels/blanks cover the rest of the covering exposure or the session
        exposure length in a gap. created lists new drawings."""
        if kind in _CELS:
            return invoke(getattr(drawings(), "new_cel" if kind == "new" else kind), layer, frame, expected=expected,
                          operation_id=operation_id)
        if kind == "expose":
            return invoke(drawings().expose, layer, frame, drawing, expected=expected, operation_id=operation_id)
        if kind == "hold":
            return invoke(drawings().hold, layer, frame, frames, expected=expected, operation_id=operation_id)
        return {"status": "error", "error": {"code": "invalid_request", "message": "Unknown cel kind " + kind}}

    @server.tool(annotations=edit)
    def vecto_drawing_timing(kind: str, layer: str, expected: dict, start: int | None = None,
                             frame: int | None = None, frames: int | None = None, delta: int | None = None,
                             copy: bool = False, operation_id: str | None = None) -> dict:
        """Exposure timing on one Drawing Layer, one step: kind length (exposure at start lasts frames; ripples),
        move (exposure at start by delta frames, overwriting; copy reuses), merge (holds of one drawing touching at
        frame), expose_on (every exposure frames long, in order), insert_time / delete_time (frames at frame)."""
        d = drawings()
        if kind == "length":
            return invoke(d.set_length, layer, start, frames, expected=expected, operation_id=operation_id)
        if kind == "move":
            return invoke(d.move, layer, start, delta, copy=copy, expected=expected, operation_id=operation_id)
        if kind == "merge":
            return invoke(d.merge, layer, frame, expected=expected, operation_id=operation_id)
        if kind == "expose_on":
            return invoke(d.expose_on, layer, frames, expected=expected, operation_id=operation_id)
        if kind in ("insert_time", "delete_time"):
            return invoke(getattr(d, kind), layer, frame, frames, expected=expected, operation_id=operation_id)
        return {"status": "error", "error": {"code": "invalid_request", "message": "Unknown timing kind " + kind}}

    @server.tool(annotations=edit)
    def vecto_drawing_draw(layer: str, frame: int, samples: list[dict], expected: dict, kind: str = "raster",
                           brush: dict | None = None, mode: str = "paint", space: str = "world", zoom: float = 1.0,
                           smoothing: float = 50.0, close: bool = False, operation_id: str | None = None) -> dict:
        """One stroke into the drawing a Drawing Layer exposes at frame (one undo step; playhead returns), from
        2-128 samples {x, y, pressure?, tilt_x?, tilt_y?, roll?, time?}. kind raster: the vecto_paint_stroke brush
        {radius, hardness, flow, opacity, color {encoding: srgb, rgba}, preset?} and mode paint|erase on the cel's
        Paint Layer; kind vector: a Pencil Curve (brush an API-012 spec {preset, width?, settings?}, zoom,
        smoothing, close). A blank/gap gets a new cel when the session's Auto-create Cel is on."""
        return invoke(drawings().draw, layer, frame, samples, kind=kind, brush=brush, mode=mode, space=space,
                      zoom=zoom, smoothing=smoothing, close=close, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_drawing_tween(kind: str, layer: str, expected: dict, start: int | None = None,
                            starts: list[int] | None = None, ease_out: float | None = None,
                            ease_in: float | None = None, step: int | None = None,
                            source_layer: str | None = None, source_start: int = 0,
                            operation_id: str | None = None) -> dict:
        """Shape Tween span on one Drawing Layer, one undo step. Key cel A is the exposure starting at start. kind
        create (it tweens into its next cel; both hold vector artwork and show different drawings), remove, or
        settings (starts: 1-64 span starts, default [start]; ease_out at A / ease_in at B 0-1, step 1-3 frames per
        in-between; omitted settings keep each span's own). Also copy, paste, link (source_layer/source_start),
        unlink: Ease In/Out only, preserving drawings, duration and Step. Settings are never animated."""
        d = drawings()
        if kind == "copy":
            return invoke(d.copy_tween, layer, start, expected=expected, operation_id=operation_id)
        if kind in ("paste", "unlink"):
            return invoke(getattr(d, kind + "_tween"), layer, starts if starts is not None else [start], expected=expected, operation_id=operation_id)
        if kind == "link":
            return invoke(d.link_tween, layer, starts if starts is not None else [start], source_layer, source_start, expected=expected, operation_id=operation_id)
        if kind == "create":
            return invoke(d.create_tween, layer, start, expected=expected, operation_id=operation_id)
        if kind == "remove":
            return invoke(d.remove_tween, layer, start, expected=expected, operation_id=operation_id)
        if kind == "settings":
            return invoke(d.set_tween, layer, starts if starts is not None else [start], ease_out=ease_out,
                          ease_in=ease_in, step=step, expected=expected, operation_id=operation_id)
        return {"status": "error", "error": {"code": "invalid_request", "message": "Unknown tween kind " + kind}}
