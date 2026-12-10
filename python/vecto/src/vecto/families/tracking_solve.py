"""Motion Tracker camera solves, surface (planar) tracks, analysis masks, the known lens, scene alignment, placement
and solve repair (API-045), mixed into ``MotionTracker``."""
from ..jobs import submit
from ..node import Record, node_id


def _ids(items) -> list:
    return [item.id if isinstance(item, Record) else node_id(item) for item in items]


class SolvedCamera(Record):
    """One solved source frame: ``pts``, timeline ``frame``, ``center`` (solver world), ``rotation`` (world → camera
    quaternion w, x, y, z), reprojection ``error`` (px), ``observations``, ``coverage``."""


class Landmark(Record):
    """A track's part in the solve: ``track``, ``name``, ``state`` (``landmark``, ``direction``, ``rejected``,
    ``erratic``, ``unused``), ``position`` (solver world or unit direction), ``error``/``max_error`` (px)."""

    @property
    def tracker(self):
        return self.node


class CameraSolve(Record):
    """The accepted camera solve: ``outcome``, ``revision``, ``outdated``, solved ``lens``, ``diagnostics`` and
    ``cameras``/``landmarks`` (records, the first page of each)."""

    @property
    def cameras(self) -> list:
        return [SolvedCamera(self.node, c) for c in self.data["cameras"]]

    @property
    def landmarks(self) -> list:
        return [Landmark(self.node, l) for l in self.data["landmarks"]]


class CameraSolveMethods:
    """API-045 methods of ``MotionTracker`` (``tracking_info`` describes the solve inputs and result)."""

    @property
    def tracking_info(self) -> Record:
        """``settings``, ``dense_cloud``, ``lens``, ``masks``, ``scene``, ``surfaces``, ``solve_status``,
        ``solved_camera``, ``layer_3d``, ``solve``."""
        return Record(self, self.session.call(self._t.solve_describe, self.id))

    @property
    def solve(self):
        """The accepted ``CameraSolve`` (``None`` before Camera Track)."""
        data = self.tracking_info.solve
        return CameraSolve(self, data) if data else None

    def solve_page(self, *, cameras_from: int = 0, landmarks_from: int = 0) -> "CameraSolve | None":
        """Another page of solved cameras (≤ 240) and landmarks (≤ 512)."""
        data = self.session.call(self._t.solve_describe, self.id, cameras_from=cameras_from,
                                 landmarks_from=landmarks_from)["solve"]
        return CameraSolve(self, data) if data else None

    @property
    def solved_camera(self):
        """The Solved Camera node the solve drives (``None`` without one)."""
        camera = self.tracking_info.solved_camera
        return self.document.node(camera) if camera else None

    def camera_track(self):
        """Camera Track over the playback range (automatic features, then the solve) as a ``Job``."""
        return submit(self.session, self._t.camera, self.id, "track")

    def solve_camera(self, *, refine: bool = False):
        """Solve (or Refine from the accepted solve) the current tracks as a ``Job``."""
        return submit(self.session, self._t.camera, self.id, "refine" if refine else "solve")

    def dense_point_cloud(self):
        """Dense Point Cloud (the surfaces the solved camera saw, from a camera solve with depth in a saved
        document) as a ``Job`` whose result is the new Gaussian Splat "Point Cloud" node; ``cancel()`` keeps
        nothing. ``set_dense_cloud_settings`` sets its density and smallest viewing angle."""
        def placed(record):
            created = record.get("created")
            return self.document.node(created[0]) if created else None

        return submit(self.session, self._t.camera, self.id, "dense_cloud", adopt=placed)

    def calibrate_lens(self, clip, *, kind: str = "checkerboard", columns: int = 9, rows: int = 6,
                       spacing: float = 25, model: str = "brown-conrady-1", apply: bool = True, **locks):
        """Lens Calibration of a placed calibration ``clip`` (the target's inner ``columns`` × ``rows`` corners,
        ``spacing`` mm) as a ``Job``; with ``apply`` a calibrated lens becomes this tracker's known lens. ``locks``:
        ``principal_point``, ``k2``, ``k3``, ``tangential``."""
        return submit(self.session, self._t.calibrate, self.id, node_id(clip),
                      target={"kind": kind, "columns": columns, "rows": rows, "spacing": spacing}, model=model,
                      locks=locks or None, apply=apply)

    def set_solve_settings(self, **values):
        """``mode`` (``auto``, ``rotation_only``, ``refine``), ``features`` (50–1000), ``estimate_distortion``,
        ``auto_masks`` (``off``, ``subjects``, ``sky``, ``subjects_and_sky``: moving subjects / sky excluded from
        the tracker's analysis by the optional models)."""
        self.session.mutate(self._t.set_solve_settings, self.id, values)
        return self

    def set_dense_cloud_settings(self, **values):
        """``density`` (``low``, ``medium``, ``high``), ``min_angle`` (0.2–20 degrees) of the next Dense Point Cloud."""
        self.session.mutate(self._t.set_dense_cloud_settings, self.id, values)
        return self

    def set_lens(self, **values):
        """The known lens: ``known``, ``model``, ``focal``, ``center_x|y``, ``k1``…``p2``, ``aspect``, ``skew``;
        ``measured_width``/``measured_height`` apply a lens measured on another frame size."""
        self.session.mutate(self._t.set_lens, self.id, values)
        return self

    @property
    def surfaces(self) -> list:
        """The surface (planar) tracks."""
        return [t for t in self.tracks if t.data.get("kind") == "surface"]

    def add_surface(self, corners, *, frame: int):
        """Surface Track from four source-pixel corners (TL, TR, BR, BL) on timeline ``frame``'s source frame."""
        receipt = self.session.mutate(self._t.add_surface, self.id, corners, frame=frame)
        return self.track_point(receipt["created"][0])

    def key_surfaces(self, surfaces, corners, *, frame: int):
        """Each surface's corner quad (one per surface) becomes a key on timeline ``frame``'s source frame."""
        self.session.mutate(self._t.key_surfaces, self.id, _ids(surfaces), corners, frame=frame)
        return self

    def set_surfaces(self, surfaces, *, model: str | None = None, region=None, exclusion=None):
        """``model`` and the tracking ``region``/``exclusion`` (surface UV) of the next run."""
        self.session.mutate(self._t.set_surfaces, self.id, _ids(surfaces), model=model, region=region,
                            exclusion=exclusion)
        return self

    def surface_region_from_shape(self, surfaces, shape, *, exclusion: bool = False):
        self.session.mutate(self._t.surface_region_from_shape, self.id, _ids(surfaces), node_id(shape),
                            exclusion=exclusion)
        return self

    def pin_to_surface(self, surface, *targets, mode: str = "corner_pin") -> list:
        """``corner_pin``, ``envelope`` or ``follow``; returns the nodes the pin created (Envelopes)."""
        receipt = self.session.mutate(self._t.pin_surface, self.id, _ids([surface])[0], _ids(targets), mode=mode)
        return [self.document.node(i) for i in receipt.get("created") or ()]

    def snap_to_surface(self, *targets):
        self.session.mutate(self._t.snap_surface, self.id, _ids(targets))
        return self

    def stabilize_perspective(self, surface):
        self.session.mutate(self._t.stabilize_perspective, self.id, _ids([surface])[0])
        return self

    @property
    def masks(self) -> list:
        """Analysis masks: ``index``, ``shape`` (``None``: placeholder), ``mode``."""
        return list(self.tracking_info.masks)

    def add_masks(self, *shapes, mode: str = "exclude"):
        self.session.mutate(self._t.add_masks, self.id, _ids(shapes), mode=mode)
        return self

    def set_mask_mode(self, indices, mode: str):
        self.session.mutate(self._t.edit_masks, self.id, "mode", list(indices), mode=mode)
        return self

    def set_mask_shape(self, index: int, shape=None):
        self.session.mutate(self._t.edit_masks, self.id, "shape", [index],
                            shape=node_id(shape) if shape is not None else None)
        return self

    def move_mask(self, index: int, offset: int):
        self.session.mutate(self._t.edit_masks, self.id, "move", [index], offset=offset)
        return self

    def remove_masks(self, *indices):
        self.session.mutate(self._t.edit_masks, self.id, "remove", list(indices))
        return self

    def holdout_from_mask(self, index: int) -> list:
        """Inverted Masks of the mask's shape under the artwork pinned to this tracker's surfaces."""
        receipt = self.session.mutate(self._t.edit_masks, self.id, "holdout", [index])
        return [self.document.node(i) for i in receipt.get("created") or ()]

    def align_scene(self, action: str, *landmarks, distance: float | None = None):
        """``origin``, ``ground``, ``directions``, ``known_distance``, ``distance`` or ``reset`` on landmark tracks."""
        self.session.mutate(self._t.align_scene, self.id, action, _ids(landmarks) or None, distance=distance)
        return self

    @property
    def scene_layer(self):
        """The 3D Layer this tracker's new 3-D content goes into (``None``: the artboard's, made when needed)."""
        layer = self.tracking_info.layer_3d
        return self.document.node(layer) if layer else None

    def set_scene_layer(self, layer=None):
        """Pick the 3D Layer for the tracker's new Solved Camera, Dense Point Clouds and Cards (``None`` clears)."""
        self.session.mutate(self._t.set_scene_layer, self.id, None if layer is None else _ids([layer])[0])
        return self

    def place_in_scene(self, *targets, placement: str = "origin", landmark=None, x: float | None = None,
                       y: float | None = None) -> list:
        """Artwork as a 3-D card group in the solved scene; returns the created nodes (the placement group first)."""
        receipt = self.session.mutate(self._t.place_in_scene, self.id, _ids(targets), placement,
                                      landmark=_ids([landmark])[0] if landmark is not None else None, x=x, y=y)
        return [self.document.node(i) for i in receipt.get("created") or ()]

    def landmark(self, tracks, *targets) -> list:
        """A Landmark tag on each 3-D target placed on the tracks' solved landmarks; returns the tags."""
        receipt = self.session.mutate(self._t.bind, self.id, _ids(tracks), _ids(targets), constraint="landmark")
        created = set(receipt.get("created") or ())
        return [tag for t in targets for tag in self.document.node(node_id(t)).constraints if tag.id in created]

    def clean_up(self, **values):
        """Clean Up the solve's tracks (defaults from the solve; see ``vecto.rpc`` ``repair``)."""
        self.session.mutate(self._t.repair, self.id, "clean_up", values=values)
        return self

    def disable_observations(self, tracks, pts: int, extent: str = "observation"):
        self.session.mutate(self._t.repair, self.id, "disable_observations", _ids(tracks), pts=pts, extent=extent)
        return self

    def make_manual(self, *tracks):
        self.session.mutate(self._t.repair, self.id, "make_manual", _ids(tracks))
        return self

    def delete_automatic_tracks(self):
        self.session.mutate(self._t.repair, self.id, "delete_automatic")
        return self


__all__ = ["CameraSolve", "CameraSolveMethods", "Landmark", "SolvedCamera"]
