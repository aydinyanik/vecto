"""API-023 procedural motion tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    def motion():
        return attached().document.motion

    @server.tool(annotations=read)
    def vecto_motion_catalog() -> dict:
        """Motion families (id, label, group, per-direction variant labels), directions (in, out, in_out, out_in),
        sides, procedure parameter ranges/defaults, handoff limits, the F-curve curve presets and bake limits."""
        return invoke(motion().catalog)

    @server.tool(annotations=read)
    def vecto_motion_describe(targets: list[str], prefix: str | None = None) -> dict:
        """Numeric tracks affecting the target objects with each key's arrival/departure profile (procedure or null)
        of its outgoing interval, handoff connection {left, right} and dormant flag."""
        return invoke(motion().describe, targets, prefix=prefix)

    @server.tool(annotations=edit)
    def vecto_motion_apply(keys: list[dict], procedure: dict | None, expected: dict, side: str = "selected_intervals",
                           operation_id: str | None = None) -> dict:
        """Apply a motion preset (procedure {family, direction?, departure_reach?, arrival_reach?, amount?,
        oscillations?, return_crossing?, peak_time?, tail?}; families/ranges from vecto_motion_catalog) or remove it
        (null) on keys [{track, key} or {track, frame}]. side: incoming (arrival of the interval ending at each key),
        outgoing (departure of the interval starting there), both, or selected_intervals (default)."""
        return invoke(motion().apply, keys, procedure, side=side, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_motion_set_curve_preset(keys: list[dict], expected: dict, preset: str | None = None,
                                      procedure: dict | None = None, operation_id: str | None = None) -> dict:
        """Replace whole-interval easing on the keys' following intervals with a catalog curve preset ID (e.g.
        cubic_ease_in_out, linear) or a procedure object; one undo step."""
        return invoke(motion().set_curve_preset, keys, preset if preset is not None else procedure, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_motion_edit_profiles(edits: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """One undo step over [{track, key|frame, arrival?, departure?, connection?}]: partial procedure objects patch
        the key's arrival/departure profile; connection {left?, right?} moves the protected-section handoff
        (0.05-0.95, at least 0.02 apart)."""
        return invoke(motion().edit_profiles, edits, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_motion_clear_dormant(keys: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """Clear Dormant Motion: remove profiles that final keys still store."""
        return invoke(motion().clear_dormant, keys, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_motion_offset_position_keys(keys: list[dict], x: float, y: float, expected: dict,
                                          operation_id: str | None = None) -> dict:
        """Translate transform.position.x/y keys by a world-space offset along the motion path; times stay fixed."""
        return invoke(motion().offset_position_keys, keys, x, y, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_motion_bake(keys: list[dict], expected: dict, side: str = "both", feature_aware: bool = True,
                          tolerance: float | None = None, operation_id: str | None = None) -> dict:
        """Bake the procedural intervals on side of the keys to editable keys: feature-aware adaptive keys at a
        relative tolerance (0.0001-0.05, default 0.001) or one key per frame; undo restores the procedural source."""
        return invoke(motion().bake, keys, side=side, feature_aware=feature_aware, tolerance=tolerance,
                      expected=expected, operation_id=operation_id)
