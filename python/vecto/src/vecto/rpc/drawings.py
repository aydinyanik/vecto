"""Drawing Layers, cels and exposures through the desktop's own commands (API-022)."""


class Drawings:
    """Drawing Layers: cels (drawings with stable IDs), exposures and strokes into a cel (API-022).

    Every edit names one Drawing Layer. Cel commands take an explicit ``frame``: it is the playhead for that
    command only (inside the scene range) and the caller's playhead always returns; the layer becomes the
    selection, as on the desktop. New cels, duplicates and blanks cover the rest of the covering exposure, or the
    session exposure length (``session_exposure`` in describe) in a gap. Exposures are timing structure, never
    animated. Each call records at most one undo step; refusals change nothing.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def describe(self, layers: list[str], *, frame: int | None = None):
        """Per Drawing Layer: drawings ``[{id, name, kind, role, exposures}]``, exposures ``[{start, end,
        drawing (None: blank), tween}]`` (half-open frames), ``exposed`` at ``frame`` (default the playhead),
        timing takes and ``session_exposure``. Shape Tween spans (API-038): ``tweens`` ``[{start, end, drawing_a, drawing_b, id,
        live, ease_out, ease_in, step}]`` (``end`` is key cel B's start while ``live``; a broken tween holds) and
        ``inbetween`` ``{start, progress}`` when ``frame`` shows a live in-between (else None)."""
        params = {"layers": list(layers)}
        if frame is not None:
            params["frame"] = frame
        return self.connection.call("drawing_describe", params)

    def create(self, *, mode: str = "normal", references: list[str] | None = None, primary: str | None = None,
               animation: str = "preserve_current", expected: dict | None = None, **options):
        """Create a Drawing Layer (one empty Paint Layer cel at the playhead) through the creation flow
        (API-006 insertion modes)."""
        params = {"mode": mode, "references": list(references or []), "primary": primary, "animation": animation,
                  "expected": self._state(expected)}
        return self.connection.mutate("drawing_create", params, **options)

    def _edit(self, kind, layer, params, expected, options):
        params.update(kind=kind, layer=layer, expected=self._state(expected))
        return self.connection.mutate("drawing_edit", params, **options)

    def new_cel(self, layer: str, frame: int, *, expected: dict | None = None, **options):
        """New Cel at ``frame``: an empty drawing with the template drawing's sublayers."""
        return self._edit("new", layer, {"frame": frame}, expected, options)

    def duplicate(self, layer: str, frame: int, *, expected: dict | None = None, **options):
        """Duplicate Cel: an independent copy of the drawing exposed at ``frame``, exposed from there."""
        return self._edit("duplicate", layer, {"frame": frame}, expected, options)

    def clear(self, layer: str, frame: int, *, expected: dict | None = None, **options):
        """Clear Cel: empties the drawing exposed at ``frame`` (every exposure of it changes)."""
        return self._edit("clear", layer, {"frame": frame}, expected, options)

    def blank(self, layer: str, frame: int, *, expected: dict | None = None, **options):
        """Insert Blank at ``frame``."""
        return self._edit("blank", layer, {"frame": frame}, expected, options)

    def remove(self, layer: str, frame: int, *, expected: dict | None = None, **options):
        """Remove Assignment: deletes the exposure covering ``frame`` (a gap remains; the drawing stays)."""
        return self._edit("remove", layer, {"frame": frame}, expected, options)

    def make_unique(self, layer: str, frame: int, *, expected: dict | None = None, **options):
        """Make Unique: a shared drawing exposed at ``frame`` gets an independent copy for this exposure."""
        return self._edit("make_unique", layer, {"frame": frame}, expected, options)

    def expose(self, layer: str, frame: int, drawing: str, *, expected: dict | None = None, **options):
        """Expose an existing drawing of this layer at ``frame`` (the Xsheet entry; touching holds join)."""
        return self._edit("expose", layer, {"frame": frame, "drawing": drawing}, expected, options)

    def hold(self, layer: str, frame: int, frames: int, *, expected: dict | None = None, **options):
        """The exposure covering ``frame`` lasts ``frames`` (1-10000) frames; later exposures ripple."""
        return self._edit("hold", layer, {"frame": frame, "frames": frames}, expected, options)

    def set_length(self, layer: str, start: int, frames: int, *, expected: dict | None = None, **options):
        """The exposure starting at ``start`` lasts ``frames`` (1-10000) frames; later exposures ripple."""
        return self._edit("length", layer, {"start": start, "frames": frames}, expected, options)

    def move(self, layer: str, start: int, delta: int, *, copy: bool = False, expected: dict | None = None,
             **options):
        """Move the exposure starting at ``start`` by ``delta`` frames, overwriting what it lands on
        (``copy`` keeps the original: Reuse)."""
        return self._edit("move", layer, {"start": start, "delta": delta, "copy": copy}, expected, options)

    def merge(self, layer: str, frame: int, *, expected: dict | None = None, **options):
        """Merge the hold ending at ``frame`` with the one starting there (same drawing only)."""
        return self._edit("merge", layer, {"frame": frame}, expected, options)

    def expose_on(self, layer: str, frames: int, *, expected: dict | None = None, **options):
        """Retime every exposure of the layer in order, each ``frames`` long (on ones, twos, ...)."""
        return self._edit("expose_on", layer, {"frames": frames}, expected, options)

    def insert_time(self, layer: str, frame: int, frames: int, *, expected: dict | None = None, **options):
        """Insert ``frames`` frames at ``frame`` on this layer (later exposures ripple; a covering hold grows)."""
        return self._edit("insert_time", layer, {"frame": frame, "frames": frames}, expected, options)

    def delete_time(self, layer: str, frame: int, frames: int, *, expected: dict | None = None, **options):
        """Delete ``frames`` frames at ``frame`` on this layer (later exposures pull back)."""
        return self._edit("delete_time", layer, {"frame": frame, "frames": frames}, expected, options)

    def draw(self, layer: str, frame: int, samples: list[dict], *, kind: str = "raster", brush: dict | None = None,
             mode: str = "paint", space: str = "world", zoom: float = 1.0, smoothing: float = 50.0,
             close: bool = False, expected: dict | None = None, **options):
        """One stroke into the drawing exposed at ``frame`` from 2-128 samples ``{"x", "y", "pressure"?, ...}``.

        ``kind="raster"``: API-021's raster stroke (``brush`` ``{"radius", "hardness", "flow", "opacity",
        "color": {"encoding": "srgb", "rgba": [...]}, "preset"?, ...}``, ``mode`` paint/erase) on the cel's
        Paint Layer. ``kind="vector"``: API-012's Pencil stroke (``brush`` an API-012 spec ``{"preset", ...}``,
        ``zoom``, ``smoothing``, ``close``) into the cel. On a blank or gap the session's Auto-create Cel makes a
        new cel, as on the canvas."""
        params = {"frame": frame, "stroke": kind, "samples": list(samples), "space": space}
        if kind == "raster":
            params["mode"] = mode
        else:
            params.update(zoom=zoom, smoothing=smoothing, close=close)
        if brush is not None:
            params["brush"] = brush
        return self._edit("draw", layer, params, expected, options)

    # Shape Tween spans (API-038): key cel A is the exposure starting at ``start``; the span morphs its drawing into
    # the next exposure's drawing (gaps skipped) until key cel B's start. Settings are timing structure: saved,
    # undoable and multi-editable, never animated.

    def create_tween(self, layer: str, start: int, *, expected: dict | None = None, **options):
        """Create Tween: the exposure starting at ``start`` tweens into its next cel (both cels hold vector
        artwork and show different drawings)."""
        return self._edit("tween_create", layer, {"start": start}, expected, options)

    def remove_tween(self, layer: str, start: int, *, expected: dict | None = None, **options):
        """Remove Tween from the exposure starting at ``start`` (its key cels stay)."""
        return self._edit("tween_remove", layer, {"start": start}, expected, options)

    def set_tween(self, layer: str, starts, *, ease_out: float | None = None, ease_in: float | None = None,
                  step: int | None = None, expected: dict | None = None, **options):
        """Tween settings of the spans starting at ``starts`` (one start or 1-64), one undo step: ``ease_out`` (at
        key cel A) and ``ease_in`` (at key cel B) 0-1 shape the timing curve (0 and 0: linear); ``step`` 1-3 holds
        each in-between for that many frames. Settings left ``None`` keep each span's own."""
        params = {"starts": [starts] if isinstance(starts, int) else list(starts)}
        for key, value in (("ease_out", ease_out), ("ease_in", ease_in), ("step", step)):
            if value is not None:
                params[key] = value
        return self._edit("tween_settings", layer, params, expected, options)


    def copy_tween(self, layer: str, start: int, *, expected: dict | None = None, **options):
        """Copy resolved Ease In/Out into the session tween clipboard; no document change."""
        return self._edit("tween_copy", layer, {"start": start}, expected, options)

    def paste_tween(self, layer: str, starts, *, expected: dict | None = None, **options):
        """Paste independent easing onto target tweens; keep drawings, timing and Step."""
        return self._edit("tween_paste", layer, {"starts": [starts] if isinstance(starts, int) else list(starts)}, expected, options)

    def link_tween(self, layer: str, starts, source_layer: str, source_start: int, *, expected: dict | None = None, **options):
        """Follow only the source tween's Ease In/Out; reject cycles atomically."""
        return self._edit("tween_link", layer, {"starts": [starts] if isinstance(starts, int) else list(starts),
                          "source_layer": source_layer, "source_start": source_start}, expected, options)

    def unlink_tween(self, layer: str, starts, *, expected: dict | None = None, **options):
        """Keep current resolved easing as independent local settings."""
        return self._edit("tween_unlink", layer, {"starts": [starts] if isinstance(starts, int) else list(starts)}, expected, options)
