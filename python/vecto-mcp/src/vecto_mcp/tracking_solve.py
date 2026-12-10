"""API-045 camera solve, surface, mask, lens, scene and repair tools, registered by ``tracking.register``."""


def _invalid(message):
    return {"status": "error", "error": {"code": "invalid_request", "message": message}}


def register(server, attached, invoke, read, edit):
    def tracking():
        return attached().document.tracking

    @server.tool(annotations=read)
    def vecto_tracking_solve_describe(tracker: str, cameras_from: int = 0, landmarks_from: int = 0) -> dict:
        """One Motion Tracker's (or its footage's) camera solve settings, Dense Point Cloud settings (dense_cloud:
        density, min_angle, running), known lens, analysis masks, scene alignment,
        surface tracks (model, region/exclusion in surface UV), solve status, Solved Camera ID and the accepted solve:
        outcome, revision, outdated, solved lens, diagnostics (rms/median/p95 px, frames, landmarks, parallax), cameras
        (pts, timeline frame, center, rotation w,x,y,z, error; ≤ 240 from cameras_from) and landmarks (track, state,
        3-D position, error; ≤ 512 from landmarks_from)."""
        return invoke(tracking().solve_describe, tracker, cameras_from=cameras_from, landmarks_from=landmarks_from)

    @server.tool(annotations=edit)
    def vecto_tracking_camera(tracker: str, expected: dict, action: str = "track", wait: bool = True,
                              operation_id: str | None = None) -> dict:
        """action track (Camera Track over the playback range: automatic features then the solve), solve (re-solve
        the current tracks), refine (start from the accepted solve) or dense_cloud (Dense Point Cloud: the surfaces
        the solved camera saw; needs a camera solve with depth and a saved document) as a desktop job; the accepted
        result is one undo step and the first published solve creates the Solved Camera. A finished dense_cloud
        names the new Gaussian Splat "Point Cloud" in created. wait=false returns job_id at once: poll vecto_job;
        vecto_job_cancel is the desktop's Stop (nothing changes)."""
        return invoke(tracking().camera, tracker, action, wait=wait, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_tracking_calibrate(tracker: str, clip: str, expected: dict, target: dict | None = None,
                                 model: str = "brown-conrady-1", locks: dict | None = None, apply: bool = True,
                                 wait: bool = True, operation_id: str | None = None) -> dict:
        """Lens Calibration of a placed calibration clip as a desktop job: Detect Target (target {kind checkerboard |
        circle_grid | asymmetric_circle_grid, columns, rows, spacing}), automatic frame selection and Calibrate
        (model, locks {principal_point, k2, k3, tangential}); apply=true makes a calibrated lens the tracker's known
        lens in one undo step. The record's calibration has outcome, lens and rms. wait=false returns job_id."""
        return invoke(tracking().calibrate, tracker, clip, target=target, model=model, locks=locks, apply=apply,
                      wait=wait, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_tracking_settings(target: str, tracker: str, values: dict, expected: dict,
                                operation_id: str | None = None) -> dict:
        """target solve: mode (auto, rotation_only, refine), features (50-1000), estimate_distortion, auto_masks (off,
        subjects, sky, subjects_and_sky: moving subjects / sky excluded from the analysis by optional models). target lens:
        known, model (brown-conrady-1, fisheye-equidistant-1, fisheye-equisolid-1), focal, center_x|y, k1, k2, k3, p1,
        p2, aspect, skew; measured_width/measured_height apply a lens measured on that frame size. target dense_cloud:
        density (low, medium, high), min_angle (0.2-20 degrees) of the next Dense Point Cloud. target scene_layer:
        layer (a 3D Layer on the footage's artboard, or null for the artboard's own) where the tracker's new Solved
        Camera, Dense Point Clouds and Cards go. One undo step."""
        if target == "solve":
            return invoke(tracking().set_solve_settings, tracker, values, expected=expected, operation_id=operation_id)
        if target == "lens":
            return invoke(tracking().set_lens, tracker, values, expected=expected, operation_id=operation_id)
        if target == "dense_cloud":
            return invoke(tracking().set_dense_cloud_settings, tracker, values, expected=expected,
                          operation_id=operation_id)
        if target == "scene_layer":
            return invoke(tracking().set_scene_layer, tracker, values.get("layer"), expected=expected,
                          operation_id=operation_id)
        return _invalid("target is solve, lens, dense_cloud or scene_layer")

    @server.tool(annotations=edit)
    def vecto_tracking_masks(action: str, tracker: str, expected: dict, indices: list[int] | None = None,
                             shapes: list[str] | None = None, mode: str | None = None, offset: int | None = None,
                             operation_id: str | None = None) -> dict:
        """Analysis masks: action add (shapes, or none for a placeholder; mode exclude|include), mode (indices, mode),
        shape (one index takes shapes[0]; none clears it), move (one index by offset), remove (indices) or holdout
        (one index: inverted Masks under the artwork pinned to the tracker's surfaces). One undo step."""
        t = tracking()
        if action == "add":
            return invoke(t.add_masks, tracker, shapes or [], mode=mode or "exclude", expected=expected,
                          operation_id=operation_id)
        return invoke(t.edit_masks, tracker, action, indices or [], mode=mode, offset=offset,
                      shape=(shapes or [None])[0], expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_tracking_surface(action: str, tracker: str, expected: dict, frame: int | None = None,
                               corners: list | None = None, surfaces: list[str] | None = None,
                               model: str | None = None, region: list | None = None, exclusion: list | None = None,
                               shape: str | None = None, operation_id: str | None = None) -> dict:
        """Surface (planar) tracks: action add (corners = four [x, y] source px TL, TR, BR, BL on timeline frame;
        created[0] is the surface), key (surfaces with one quad each in corners on frame), settings (surfaces' model
        translation|similarity|affine|perspective, region/exclusion polygons in surface UV) or region_from_shape
        (shape outline at the playhead becomes the region, or the exclusion with exclusion=[true]). Track them with
        vecto_tracking_track. One undo step."""
        t = tracking()
        if action == "add":
            return invoke(t.add_surface, tracker, corners or [], frame=frame or 0, expected=expected,
                          operation_id=operation_id)
        if action == "key":
            return invoke(t.key_surfaces, tracker, surfaces or [], corners or [], frame=frame or 0, expected=expected,
                          operation_id=operation_id)
        if action == "settings":
            return invoke(t.set_surfaces, tracker, surfaces or [], model=model, region=region, exclusion=exclusion,
                          expected=expected, operation_id=operation_id)
        if action == "region_from_shape":
            return invoke(t.surface_region_from_shape, tracker, surfaces or [], shape or "",
                          exclusion=bool(exclusion), expected=expected, operation_id=operation_id)
        return _invalid("action is add, key, settings or region_from_shape")

    @server.tool(annotations=edit)
    def vecto_tracking_pin(action: str, tracker: str, expected: dict, surface: str | None = None,
                           targets: list[str] | None = None, operation_id: str | None = None) -> dict:
        """action corner_pin (Pin to Surface), envelope (Pin to Surface · Envelope), follow (Follow Surface: vector
        shapes), snap (Snap to Surface: pinned targets take the surface's corners) or stabilize (Perspective
        stabilization of the footage on surface). Captured at the playhead; one undo step."""
        t = tracking()
        if action in ("corner_pin", "envelope", "follow"):
            return invoke(t.pin_surface, tracker, surface or "", targets or [], mode=action, expected=expected,
                          operation_id=operation_id)
        if action == "snap":
            return invoke(t.snap_surface, tracker, targets or [], expected=expected, operation_id=operation_id)
        if action == "stabilize":
            return invoke(t.stabilize_perspective, tracker, surface or "", expected=expected,
                          operation_id=operation_id)
        return _invalid("action is corner_pin, envelope, follow, snap or stabilize")

    @server.tool(annotations=edit)
    def vecto_tracking_scene(action: str, tracker: str, expected: dict, landmarks: list[str] | None = None,
                             distance: float | None = None, targets: list[str] | None = None,
                             placement: str = "origin", x: float | None = None, y: float | None = None,
                             operation_id: str | None = None) -> dict:
        """Solved scene: action origin (one landmark track), ground (origin, X direction, ground point), directions
        (Up, Forward; rotation-only), known_distance (two landmarks, distance px), distance (its value), reset, or place
        (targets as a 3-D card group at placement origin | landmark (landmarks[0]; no targets: Add Card Here) |
        ground (plate point x, y source px)). One undo step."""
        t = tracking()
        if action == "place":
            return invoke(t.place_in_scene, tracker, targets or [], placement,
                          landmark=(landmarks or [None])[0], x=x, y=y, expected=expected, operation_id=operation_id)
        return invoke(t.align_scene, tracker, action, landmarks, distance=distance, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_tracking_repair(action: str, tracker: str, expected: dict, tracks: list[str] | None = None,
                              pts: int | None = None, extent: str | None = None, values: dict | None = None,
                              operation_id: str | None = None) -> dict:
        """Camera solve repair: action clean_up (values bad_frames/bad_frame_px, worst/worst_percent,
        short_lived/short_frames, high_error/high_error_px, delete_automatic, corrected; defaults from the solve),
        disable_observations (tracks on solved source pts, extent observation|bad_run|to_end), make_manual (tracks)
        or delete_automatic. One undo step."""
        return invoke(tracking().repair, tracker, action, tracks, pts=pts, extent=extent, values=values,
                      expected=expected, operation_id=operation_id)
