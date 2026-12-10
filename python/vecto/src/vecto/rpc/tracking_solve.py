"""Camera solves, surface (planar) tracks and their pins, analysis masks, the known lens, scene alignment, placement
and solve repair through the desktop's own tracking commands (API-045); mixed into ``document.tracking``."""


class TrackingSolve:
    """API-045 methods of ``document.tracking`` (see ``Tracking`` for the shared contract: explicit IDs, one desktop
    command and undo step per edit, refusals change nothing, the caller's selection is kept).

    ``camera`` runs Camera Track (detect and track automatic features, then solve over the playback range), Solve or
    Refine as a desktop job; the desktop accepts the result as one ``Camera Track`` / ``Solve Camera`` /
    ``Refine Camera`` step (the first published solve also creates the Solved Camera). Surface tracks are tracked by
    ``track`` (API-028) like point tracks."""

    def _solve_edit(self, kind, tracker, expected, options, **params):
        params = {key: value for key, value in params.items() if value is not None}
        params["tracker"] = tracker
        return self._edit(kind, params, expected, options)

    def solve_describe(self, tracker: str, *, cameras_from: int = 0, landmarks_from: int = 0):
        """A tracker's (or its footage's) ``settings`` (``mode``, ``features``, ``estimate_distortion``, ``auto_masks``,
        ``auto_masks_unavailable``: why Auto Masks cannot run here, null once its models are installed),
        ``dense_cloud`` (``density``, ``min_angle``, ``running``), known ``lens``, analysis ``masks``, ``scene`` alignment, ``surfaces`` (model, region/exclusion in surface UV),
        ``solve_status``, ``solved_camera``, ``layer_3d`` (the picked 3D Layer, null: the artboard's) and the accepted ``solve`` (null before one): ``outcome``, ``revision``,
        ``outdated``, solved ``lens``, ``diagnostics`` (rms/median/p95 px, frames, landmarks, parallax …),
        ``cameras`` (``pts``, timeline ``frame``, ``center``, ``rotation`` w,x,y,z, ``error``; ≤ 240 from
        ``cameras_from``) and ``landmarks`` (``track``, ``state``, ``position``, ``error``; ≤ 512 from
        ``landmarks_from``). Side-effect free."""
        return self.connection.call("tracking_solve", {"tracker": tracker, "cameras_from": cameras_from,
                                                       "landmarks_from": landmarks_from})

    def camera(self, tracker: str, action: str = "track", *, wait: bool = True, timeout: float = 600,
               expected: dict | None = None, **options):
        """``action`` ``track`` (Camera Track over the playback range: automatic features, then the solve),
        ``solve`` (re-solve the current tracks), ``refine`` (start from the accepted solve) or ``dense_cloud``
        (Dense Point Cloud: measure the surfaces the solved camera saw; needs a camera solve with depth and a saved
        document) as a job. With ``wait`` returns the job's final receipt; ``cancel`` is the desktop's Stop (nothing
        changes). A finished ``dense_cloud`` is one ``Dense Point Cloud`` step whose receipt names the new Gaussian
        Splat "Point Cloud" in ``created``."""
        params = {"tracker": tracker, "action": action, "expected": self._state(expected)}
        submitted = self.connection.mutate("tracking_camera", params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def calibrate(self, tracker: str, clip: str, *, target: dict | None = None, model: str = "brown-conrady-1",
                  locks: dict | None = None, apply: bool = True, wait: bool = True, timeout: float = 600,
                  expected: dict | None = None, **options):
        """Lens Calibration as a job: Detect Target on every sampled frame of ``clip`` (a video in the document
        showing the calibration target; ``target`` ``{kind: checkerboard|circle_grid|asymmetric_circle_grid,
        columns, rows, spacing}``), the automatic frame selection and Calibrate (``model``; ``locks``
        ``{principal_point, k2, k3, tangential}``). The final record's ``calibration`` has the outcome, lens and
        RMS; with ``apply`` a calibrated lens becomes the tracker's known lens (one ``Apply Lens Calibration``
        step, scaled to the footage). ``cancel`` is the dialog's Stop: nothing is applied."""
        params = {"tracker": tracker, "clip": clip, "model": model, "apply": apply, "expected": self._state(expected)}
        if target:
            params["target"] = dict(target)
        if locks:
            params["locks"] = dict(locks)
        submitted = self.connection.mutate("tracking_calibrate", params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def set_solve_settings(self, tracker: str, values: dict, *, expected: dict | None = None, **options):
        """``mode`` (``auto``, ``rotation_only``, ``refine``), ``features`` (50–1000 per frame),
        ``estimate_distortion`` (Boolean): job settings of the next Camera Track / Solve; ``auto_masks`` (``off``,
        ``subjects``, ``sky``, ``subjects_and_sky``): moving subjects and/or the sky excluded from every analysis of
        the tracker (the optional models must be installed for a run). One step."""
        return self._solve_edit("solve_settings", tracker, expected, options, values=dict(values))

    def set_dense_cloud_settings(self, tracker: str, values: dict, *, expected: dict | None = None, **options):
        """``density`` (``low``, ``medium``, ``high``) and ``min_angle`` (0.2–20 degrees): job settings of the next
        Dense Point Cloud, one step. A cloud that was already built does not change."""
        return self._solve_edit("dense_cloud_settings", tracker, expected, options, values=dict(values))

    def set_lens(self, tracker: str, values: dict, *, expected: dict | None = None, **options):
        """The known lens (Tracker tab › Lens): ``known`` (default on), ``model`` (``brown-conrady-1``,
        ``fisheye-equidistant-1``, ``fisheye-equisolid-1``), ``focal`` (source px), ``center_x|y``, ``k1``, ``k2``,
        ``k3``, ``p1``, ``p2``, ``aspect``, ``skew``. With ``measured_width``/``measured_height`` the values describe a
        lens measured on that frame (a calibration or preset), scaled to the footage (another aspect refuses)."""
        return self._solve_edit("lens", tracker, expected, options, values=dict(values))

    def add_masks(self, tracker: str, shapes: list[str] | None = None, *, mode: str = "exclude",
                  expected: dict | None = None, **options):
        """Analysis masks: one entry per shape (or group of shapes; none: an empty placeholder), ``mode``
        ``exclude`` or ``include``."""
        return self._solve_edit("add_masks", tracker, expected, options, targets=list(shapes or []),
                                values={"mode": mode})

    def edit_masks(self, tracker: str, action: str, indices: list[int], *, mode: str | None = None,
                   shape: str | None = None, offset: int | None = None, expected: dict | None = None, **options):
        """``action`` ``mode`` (``mode`` for the masks), ``shape`` (one mask takes ``shape``; ``None`` clears it),
        ``move`` (one mask by ``offset``), ``remove`` or ``holdout`` (one mask: an inverted Mask of its shape under
        every artwork pinned to this tracker's surfaces; ``created`` lists the Masks)."""
        kinds = {"mode": "mask_mode", "shape": "set_mask_shape", "move": "move_mask", "remove": "remove_masks",
                 "holdout": "holdout"}
        values = {"mode": mode} if action == "mode" else {"offset": offset} if action == "move" else None
        targets = ([shape] if shape else []) if action == "shape" else None
        return self._solve_edit(kinds.get(action, action), tracker, expected, options, indices=list(indices),
                                values=values, targets=targets)

    def add_surface(self, tracker: str, corners: list, *, frame: int, expected: dict | None = None, **options):
        """Surface Track: a planar track from four source-pixel corners ``[[x, y] × 4]`` (top-left, top-right,
        bottom-right, bottom-left) on the footage frame shown at timeline ``frame``; ``created[0]`` is the surface."""
        return self._solve_edit("add_surface", tracker, expected, options, frame=frame,
                                corners=[[list(c) for c in corners]])

    def key_surfaces(self, tracker: str, surfaces: list[str], corners: list, *, frame: int,
                     expected: dict | None = None, **options):
        """Surface keys: each surface's four corners (one quad per surface) on timeline ``frame``'s source frame."""
        return self._solve_edit("key_surfaces", tracker, expected, options, frame=frame, tracks=list(surfaces),
                                corners=[[list(c) for c in quad] for quad in corners])

    def set_surfaces(self, tracker: str, surfaces: list[str], *, model: str | None = None, region: list | None = None,
                     exclusion: list | None = None, expected: dict | None = None, **options):
        """Surface job settings: ``model`` (``translation``, ``similarity``, ``affine``, ``perspective``), tracking
        ``region`` and ``exclusion`` polygons in surface UV (the corner quad is the unit square; ``[]`` clears the
        exclusion)."""
        return self._solve_edit("surface_settings", tracker, expected, options, tracks=list(surfaces),
                                values={"model": model} if model else None,
                                region=None if region is None else [list(p) for p in region],
                                exclusion=None if exclusion is None else [list(p) for p in exclusion])

    def surface_region_from_shape(self, tracker: str, surfaces: list[str], shape: str, *, exclusion: bool = False,
                                  expected: dict | None = None, **options):
        """Reference Shape: the surfaces' region (or exclusion) becomes ``shape``'s outline at the playhead."""
        return self._solve_edit("surface_region", tracker, expected, options, tracks=list(surfaces), targets=[shape],
                                values={"exclusion": exclusion})

    def pin_surface(self, tracker: str, surface: str, targets: list[str], *, mode: str = "corner_pin",
                    expected: dict | None = None, **options):
        """``mode`` ``corner_pin`` (Pin to Surface: the artwork's Corner Pin follows the surface), ``envelope``
        (Pin to Surface · Envelope) or ``follow`` (Follow Surface: vector shapes in a Perspective Envelope); captured
        at the playhead so nothing moves now."""
        return self._solve_edit("pin_surface", tracker, expected, options, tracks=[surface], targets=list(targets),
                                values={"mode": mode})

    def snap_surface(self, tracker: str, targets: list[str], *, expected: dict | None = None, **options):
        """Snap to Surface: pinned artwork takes its surface's own corners."""
        return self._solve_edit("snap_surface", tracker, expected, options, targets=list(targets))

    def stabilize_perspective(self, tracker: str, surface: str, *, expected: dict | None = None, **options):
        """Perspective stabilization: the footage gets a Corner Pin holding ``surface`` still."""
        return self._solve_edit("stabilize_perspective", tracker, expected, options, tracks=[surface])

    def align_scene(self, tracker: str, action: str, landmarks: list[str] | None = None, *,
                    distance: float | None = None, expected: dict | None = None, **options):
        """Scene alignment on the solve's landmarks (track IDs): ``origin`` (one), ``ground`` (origin, X direction,
        ground point), ``directions`` (Up, Forward; rotation-only solves), ``known_distance`` (two and
        ``distance`` px), ``distance`` (the known distance's value) or ``reset``."""
        kinds = {"origin": "scene_origin", "ground": "scene_ground", "directions": "scene_directions",
                 "known_distance": "known_distance", "distance": "scene_distance", "reset": "reset_scene"}
        return self._solve_edit(kinds.get(action, action), tracker, expected, options,
                                tracks=list(landmarks) if landmarks else None,
                                values={"distance": distance} if distance is not None else None)

    def set_scene_layer(self, tracker: str, layer: str | None = None, *, expected: dict | None = None, **options):
        """The 3D Layer the tracker's new 3-D content goes into (the Solved Camera, Dense Point Clouds, new Cards): a
        3D Layer on the footage's artboard, or ``None`` for the artboard's own (made when it has none). One step;
        existing content stays where it is."""
        return self._solve_edit("scene_layer", tracker, expected, options, targets=[layer] if layer else [])

    def place_in_scene(self, tracker: str, targets: list[str], placement: str = "origin", *,
                       landmark: str | None = None, x: float | None = None, y: float | None = None,
                       expected: dict | None = None, **options):
        """Place artwork as a 3-D card group in the solved scene: ``origin``, ``landmark`` (a Landmark tag keeps it
        there; no targets: Add Card Here) or ``ground`` at plate point ``x``, ``y`` (source px)."""
        return self._solve_edit("place_in_scene", tracker, expected, options, targets=list(targets),
                                tracks=[landmark] if landmark else None, x=x, y=y, values={"placement": placement})

    def repair(self, tracker: str, action: str, tracks: list[str] | None = None, *, pts: int | None = None,
               extent: str | None = None, values: dict | None = None, expected: dict | None = None, **options):
        """Solve repair: ``clean_up`` (``values``: ``bad_frames``/``bad_frame_px``, ``worst``/``worst_percent``,
        ``short_lived``/``short_frames``, ``high_error``/``high_error_px``, ``delete_automatic``, ``corrected``;
        defaults from the solve), ``disable_observations`` (tracks' observations on solved source ``pts``,
        ``extent`` ``observation``/``bad_run``/``to_end``), ``make_manual`` (tracks) or ``delete_automatic``."""
        data = dict(values or {})
        if action == "disable_observations":
            data.update({"pts": pts, "extent": extent or "observation"})
        return self._solve_edit(action, tracker, expected, options, tracks=list(tracks) if tracks else None,
                                values=data or None)
