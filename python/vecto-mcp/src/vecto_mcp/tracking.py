"""API-028 motion tracking tools, registered on the stdio server by ``register`` (with API-045's solve tools)."""
from . import tracking_solve


def register(server, attached, invoke, read, edit):
    def tracking():
        return attached().document.tracking

    @server.tool(annotations=read)
    def vecto_tracking_describe(targets: list[str] | None = None) -> dict:
        """Motion Trackers of explicit tracker or footage IDs (else every tracker, ≤ 16): footage, source size, status
        and tracks (id, name, kind, enabled, locked, key_smooth, pattern/search half extents, attach, seed, keys,
        coverage). Authored base values; positions in source pixels."""
        return invoke(tracking().describe, targets)

    @server.tool(annotations=read)
    def vecto_tracking_samples(tracker: str, track: str, first: int, last: int) -> dict:
        """A track's tracked source-pixel position per timeline frame first..last (≤ 240 frames); x/y null where
        nothing valid is tracked or the footage is not shown."""
        return invoke(tracking().samples, tracker, track, first, last)

    @server.tool(annotations=edit)
    def vecto_tracking_create(footage: str, expected: dict, operation_id: str | None = None) -> dict:
        """Create Motion Tracker as a child of explicit video footage. One undo step; selects the new tracker."""
        return invoke(tracking().create, footage, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_tracking_add_track(tracker: str, x: float, y: float, frame: int, expected: dict,
                                 operation_id: str | None = None) -> dict:
        """Add a point track at source pixel (x, y) on the frame the footage shows at timeline frame. One undo step;
        created[0] is the new track ID."""
        return invoke(tracking().add_track, tracker, x, y, frame=frame, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_tracking_tracks(action: str, tracker: str, tracks: list[str], expected: dict, name: str | None = None,
                              operation_id: str | None = None) -> dict:
        """action remove (delete the tracks and their results) or rename (one track takes name, several name 1..N).
        One undo step."""
        if action == "remove":
            return invoke(tracking().remove_tracks, tracker, tracks, expected=expected, operation_id=operation_id)
        if action == "rename":
            return invoke(tracking().rename_tracks, tracker, tracks, name or "", expected=expected,
                          operation_id=operation_id)
        return {"status": "error", "error": {"code": "invalid_request", "message": "action is remove or rename"}}

    @server.tool(annotations=edit)
    def vecto_tracking_set_tracks(tracker: str, tracks: list[str], values: dict, expected: dict,
                                  operation_id: str | None = None) -> dict:
        """Track settings in one step: enabled, locked (Boolean), key_smooth (0-30), pattern_x|y, search_x|y (half
        extents, source px), attach_x|y. enabled and attach_* key the playhead when animated or under Auto Key."""
        return invoke(tracking().set_tracks, tracker, tracks, values, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_tracking_bind(action: str, tracker: str, tracks: list[str], expected: dict,
                            targets: list[str] | None = None, operation_id: str | None = None) -> dict:
        """action track (a Track tag on each target object following the tracks, holding its current pose), landmark
        (a Landmark tag placing each 3-D target on the tracks' solved landmarks), nulls (Create Null per track) or
        stabilize (a Stabilize tag on the footage). One undo step."""
        if action in ("track", "landmark"):
            return invoke(tracking().bind, tracker, tracks, targets or [], constraint=action, expected=expected,
                          operation_id=operation_id)
        if action == "nulls":
            return invoke(tracking().create_nulls, tracker, tracks, expected=expected, operation_id=operation_id)
        if action == "stabilize":
            return invoke(tracking().stabilize, tracker, tracks, expected=expected, operation_id=operation_id)
        return {"status": "error", "error": {"code": "invalid_request",
                                              "message": "action is track, landmark, nulls or stabilize"}}

    @server.tool(annotations=edit)
    def vecto_tracking_track(tracker: str, first: int, last: int, expected: dict, tracks: list[str] | None = None,
                             wait: bool = True, operation_id: str | None = None) -> dict:
        """Point-track forward (last >= first) or backward from timeline frame first to last (inside the playback
        range, ≤ 3600 frames) as a desktop job; the finished run is one undo step. wait=false returns job_id at once:
        poll vecto_job; vecto_job_cancel stops it and keeps the tracked prefix."""
        return invoke(tracking().track, tracker, first, last, tracks=tracks, wait=wait, expected=expected,
                      operation_id=operation_id)

    tracking_solve.register(server, attached, invoke, read, edit)
