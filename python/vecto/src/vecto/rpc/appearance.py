"""Appearance entries through the desktop's own appearance commands (API-014)."""


def _entries(entries):
    """``[{"target", "entry", "stop"?}]`` from dicts or ``(target, entry[, stop])`` tuples."""
    result = []
    for item in entries:
        if isinstance(item, dict):
            result.append(dict(item))
        else:
            ref = {"target": item[0], "entry": item[1]}
            if len(item) > 2:
                ref["stop"] = item[2]
            result.append(ref)
    return result


def color(red: float, green: float, blue: float, alpha: float = 1.0, *, encoding: str = "srgb") -> dict:
    """An explicit straight RGB colour object (``encoding`` srgb, linear-srgb, display-p3, ...)."""
    return {"type": "color", "encoding": encoding, "rgba": [red, green, blue, alpha]}


class Appearance:
    """Fills and strokes (appearance entries) through the desktop's own commands (API-014).

    Entries are addressed by ``{"target", "entry"}`` with stable entry IDs from ``describe``; index 0 is the
    bottom of the stack. ``add``/``duplicate``/``remove``/``move`` edit one object's stack; ``set``,
    ``paint``, ``material``, ``gradient`` and ``component`` edit any mix of entries. Auto Key and enabled
    tracks key at the current frame as on the desktop. Each call records at most one undo step; refusals
    change nothing; the selection never changes.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def describe(self, targets: list[str]):
        """Per target: ``entries`` (bottom to top) with ``id``, ``kind``, ``enabled``, ``color``, ``opacity``,
        ``blend_mode``, ``overprint``, ``part`` (``all`` or a generator part), Stroke values (``stroke``) or the fill material (``paint``: type,
        mapping, extend, interpolation, ramp window, ``stops``, ``noise``), ``style_tags`` and the entry
        animation ``tracks``."""
        return self.connection.call("appearance_describe", {"targets": list(targets)})

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("appearance_edit", params, **options)

    def add(self, target: str, kind: str = "fill", *, index: int | None = None, part: str | None = None,
            expected: dict | None = None, **options):
        """Add a ``fill`` or ``stroke`` entry at ``index`` (default the top); ``created`` lists its ID. ``part``
        tags it for one part of a multi-part generator (Bezier Handles: ``anchors``, ``handles``, ``lines``);
        the default ``all`` paints every part."""
        params = {"target": target, "entry_kind": kind}
        if index is not None:
            params["index"] = index
        if part is not None:
            params["part"] = part
        return self._edit("add", params, expected, options)

    def duplicate(self, target: str, entry: str, *, index: int | None = None, expected: dict | None = None, **options):
        """Duplicate an entry (default just above it); ``created`` lists the copy."""
        params = {"target": target, "entry": entry}
        if index is not None:
            params["index"] = index
        return self._edit("duplicate", params, expected, options)

    def remove(self, target: str, entry: str, *, expected: dict | None = None, **options):
        """Delete an entry."""
        return self._edit("remove", {"target": target, "entry": entry}, expected, options)

    def move(self, target: str, entry: str, index: int, *, expected: dict | None = None, **options):
        """Move an entry to ``index`` in its stack (0 is the bottom)."""
        return self._edit("move", {"target": target, "entry": entry, "index": index}, expected, options)

    def set(self, entries, *, expected: dict | None = None, operation_id: str | None = None, wait: bool = True,
            timeout: float = 35, **values):
        """Set entry values: ``enabled``, ``color`` (a colour object), ``opacity``, ``blend_mode``,
        ``overprint``; Stroke entries also ``stroke_width``, ``stroke_alignment``, ``stroke_cap``,
        ``stroke_join``, ``miter_limit``, ``stroke_fit_endpoints``, ``dash_pattern``, ``dash_offset``."""
        options = {"operation_id": operation_id, "wait": wait, "timeout": timeout}
        return self._edit("set", {"entries": _entries(entries), "values": values}, expected, options)

    def paint(self, entries, type: str, *, expected: dict | None = None, **options):
        """Switch fill entries to a material ``type``: solid, linear_gradient, radial_gradient,
        conic_gradient, diamond_gradient, sdf_gradient, noise, data_gradient (FLIP Fluid/Granular Data), pattern,
        curvature or thickness."""
        return self._edit("paint", {"entries": _entries(entries), "type": type}, expected, options)

    def source(self, entries, source: str | None, *, expected: dict | None = None, **options):
        """The Source of SDF, Pattern, Curvature or Thickness fills (entries of one type): an object ID, or ``None``
        for Self (Pattern: none, renders transparent). A Pattern fill reads a Pattern object; the others read a
        geometry-producing object (``wrong_kind`` otherwise). SDF/Curvature/Thickness sources key like the
        inspector's picker (Auto Key or an existing enabled track, Step)."""
        return self._edit("source", {"entries": _entries(entries), "source": source}, expected, options)

    def material(self, entries, fields: dict, *, expected: dict | None = None, **options):
        """Material parameters of fill entries: ``extend``, ``interpolation``, ``longest_hue_route``,
        ``ramp_offset``/``ramp_scale``/``ramp_pivot``, ``mapping_space``, ``mapping_transform`` (six numbers),
        or noise settings ``noise.<field>`` (noise fills; not mixed with the others). Data Gradient fills:
        ``data_channel`` (speed, vorticity, age, depth, foam), ``data_low``/``data_high``, or ``data_auto_range: True``
        (one entry: Min/Max from the channel's values at the playhead, as the Auto Range button)."""
        return self._edit("material", {"entries": _entries(entries), "fields": dict(fields)}, expected, options)

    def gradient(self, entries, stops: list[dict], *, expected: dict | None = None, **options):
        """Replace the ramp of gradient/noise fills with 2-256 ``{"offset", "color"}`` stops (nondecreasing
        offsets 0-1); stop IDs follow position as on the desktop."""
        return self._edit("gradient", {"entries": _entries(entries), "stops": list(stops)}, expected, options)

    def component(self, entries, component: str, value: float, *, expected: dict | None = None, **options):
        """Set the OKLCH ``lightness``/``chroma``/``hue`` or ``alpha`` of entry colours, or of gradient stop
        colours when an entry reference names a ``stop``."""
        return self._edit("component", {"entries": _entries(entries), "component": component, "value": value},
                          expected, options)
