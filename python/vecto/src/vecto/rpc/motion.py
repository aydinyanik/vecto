"""Procedural motion through the desktop's own motion commands (API-023)."""

from .timeline import _keys


class Motion:
    """Motion presets, curve presets, profiles and handoffs, dormant motion, position keys and bakes (API-023).

    Keys are API-016 references ``{"track", "key"}`` / ``{"track", "frame"}`` or ``(track, key_or_frame)`` tuples.
    A procedure is ``{"family", "direction", "departure_reach", "arrival_reach", "amount", "oscillations",
    "return_crossing", "peak_time", "tail"}`` (see ``catalog()``; omitted fields take the defaults). Each edit records
    one undo step; refusals change nothing; the object and key selection never change.
    """

    def __init__(self, connection):
        self.connection = connection

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=expected if expected is not None else self.connection.call("document")["state"])
        return self.connection.mutate("motion_edit", params, **options)

    def catalog(self):
        """Motion families (id, label, group, per-direction variant labels), directions, sides, parameter ranges,
        the F-curve curve presets and the bake tolerance range/budgets."""
        return self.connection.call("motion_catalog")

    def describe(self, targets: list[str], *, prefix: str | None = None):
        """Numeric tracks affecting the targets with each key's ``arrival``/``departure`` profile of its outgoing
        interval, handoff ``connection {left, right}`` and ``dormant`` flag (a final key that still stores a profile)."""
        params = {"targets": list(targets)}
        if prefix:
            params["prefix"] = prefix
        return self.connection.call("motion_describe", params)

    def apply(self, keys, procedure: dict | None, *, side: str = "selected_intervals", expected: dict | None = None,
              **options):
        """Apply (or with ``None`` remove) a motion preset. ``side``: ``incoming`` (arrival profile of the interval
        ending at each key), ``outgoing`` (departure profile of the interval starting there), ``both`` or
        ``selected_intervals`` (a lone key's following interval, else the intervals between the named keys)."""
        return self._edit("apply", {"keys": _keys(keys), "procedure": procedure, "side": side}, expected, options)

    def set_curve_preset(self, keys, preset: str | dict | None, *, expected: dict | None = None, **options):
        """Replace whole-interval easing: a catalog curve preset ID (``"cubic_ease_in"`` …), a procedure, or ``None``
        (Linear)."""
        params = {"keys": _keys(keys)}
        if isinstance(preset, str):
            params["preset"] = preset
        else:
            params["procedure"] = preset
        return self._edit("curve_preset", params, expected, options)

    def edit_profiles(self, edits: list[dict], *, expected: dict | None = None, **options):
        """One key-transaction step over ``[{"track", "key"|"frame", "arrival"?, "departure"?, "connection"?}]``:
        partial procedures patch the key's current profiles; ``connection {left?, right?}`` moves the protected-section
        handoff (0.05–0.95, at least 0.02 apart)."""
        return self._edit("profiles", {"edits": [dict(edit) for edit in edits]}, expected, options)

    def clear_dormant(self, keys, *, expected: dict | None = None, **options):
        """Remove the profiles a final key still stores (Clear Dormant Motion)."""
        return self._edit("clear_dormant", {"keys": _keys(keys)}, expected, options)

    def offset_position_keys(self, keys, x: float, y: float, *, expected: dict | None = None, **options):
        """Translate position keys by a world-space offset along the motion path (times stay fixed)."""
        return self._edit("position_offset", {"keys": _keys(keys), "offset": {"x": x, "y": y}}, expected, options)

    def bake(self, keys, *, side: str = "both", feature_aware: bool = True, tolerance: float | None = None,
             expected: dict | None = None, **options):
        """Bake the procedural intervals on ``side`` of the keys to editable keys (feature-aware adaptive keys at a
        relative ``tolerance``, or one key per frame). The receipt's ``bake`` reports key/sample counts per track."""
        params = {"keys": _keys(keys), "side": side, "feature_aware": feature_aware}
        if tolerance is not None:
            params["tolerance"] = tolerance
        return self._edit("bake", params, expected, options)
