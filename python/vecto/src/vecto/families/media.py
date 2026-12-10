"""The ``Media`` family (API-018/021/022/024/028/030/035): placed images, video, audio, glTF scenes, Alembic
references and scans, Paint Layers, Drawing Layers and Masks. Placing and creating them are ``Artboard`` methods
(``MediaCreation``); clip timing, Audio FX chains and Curve Probes live on the clip (``Media``)."""
import os

from ..errors import Refused
from ..jobs import submit
from ..node import Node, Record, node_id
from ..tags import AudioEffect, AudioFX, AudioProbe
from .field import FieldOwner


def _rgba(color) -> tuple:
    return tuple(color.rgba) if hasattr(color, "rgba") else tuple(color)


def _point(point) -> dict:
    return point if isinstance(point, dict) else {"x": point[0], "y": point[1]}


def _samples(samples) -> list:
    return [s if isinstance(s, dict) else dict(zip(("x", "y", "pressure"), s)) for s in samples]


class Media(Node):
    """A placed media object. ``media_info``: ``kind`` (image, video, audio, scene, scan, alembic), ``source``,
    ``size``, decoded ``native`` size, ``input_space``, ``alpha``, ``status``, ``video``/``audio`` timing,
    ``scene``/``alembic``."""

    family = "media"

    @property
    def _media(self):
        return self.session.rpc.document.media

    @property
    def media_info(self) -> Record:
        return Record(self, self.session.call(self._media.describe, [self.id])["media"][0])

    @property
    def kind(self) -> str:
        return self.media_info.kind

    def relink(self, path, *, wait: bool = True):
        """Point the source at ``path`` and accept its content (the inspector's Relink); ``wait=False`` returns
        the ``Job``."""
        return self.document.nodes(self).relink(path, wait=wait)

    def update(self, *, wait: bool = True):
        """Reread the current source file (Update Image)."""
        return self.document.nodes(self).update_media(wait=wait)

    def interpret(self, *, input_space: str | None = None, alpha: str | None = None, pass_name: str | None = None,
                  sequence_rate: float | None = None, missing_frames: str | None = None, wait: bool = True):
        """The inspector's Interpretation, Alpha and Pass for a still image: ``input_space``
        automatic|srgb|linear_srgb, ``alpha`` automatic|straight|premultiplied|ignore, ``pass_name`` one of
        ``render_passes``. An image sequence takes ``pass_name``, ``sequence_rate`` (1-240 frames per second) and
        ``missing_frames`` (hold|transparent|error)."""
        return self.document.nodes(self).interpret_media(input_space=input_space, alpha=alpha, pass_name=pass_name,
                                                         sequence_rate=sequence_rate, missing_frames=missing_frames,
                                                         wait=wait)

    @property
    def sequence(self) -> dict | None:
        """The image sequence behind this clip: ``folder``, ``first_frame``, ``frame_step``, ``rate``,
        ``missing_frames``, ``frames``, ``missing`` (file numbers) and ``newer_on_disk``; ``None`` for other media."""
        return self.media_info.data.get("sequence")

    def use_single_frame(self, *, wait: bool = True):
        """Single Frame: this image sequence becomes a still of the frame at the playhead, keeping its pass."""
        return self.document.nodes(self).use_single_frame(wait=wait)

    @property
    def defects(self) -> dict | None:
        """NaN/Inf pixels a render engine left in this image (repaired by the ``nan_cleanup`` FX): ``current``
        (pixels of the frame shown now), ``frames`` (``frame`` file number and ``pixels``), ``unchecked``
        sequence frames and ``repaired``; ``None`` while none are known."""
        return self.media_info.data.get("defects")

    def scan_defects(self) -> dict | None:
        """Scan Frames: decode every frame of this image sequence not checked yet; returns the updated ``defects``."""
        result = self.session.call(self._media.scan_defects, [self.id])
        media = result.get("media") or [{}]
        return media[0].get("defects")

    @property
    def render_passes(self) -> list:
        """The render passes (AOVs) of this image's multichannel EXR: ``name``, ``channels`` and ``kind``
        (beauty|light|color_filter|utility); empty for other sources."""
        return list(self.media_info.data.get("passes") or [])

    def reset_native_size(self):
        self.document.nodes(self).reset_native_size()
        return self

    # Clips (editorial timing, API-024).
    @property
    def clip_info(self) -> Record:
        """The clip's editorial entry: ``start``, ``in``, ``out``, ``end``, ``source_duration``, ``retime``,
        ``audio`` and OTIO ``editorial`` data (seconds)."""
        described = self.session.call(self.session.rpc.document.editorial.describe, [self.record["artboard"]])
        for artboard in described["artboards"]:
            for clip in artboard["clips"]:
                if clip["id"] == self.id:
                    return Record(self, clip)
        raise Refused("not_a_clip", f"{self!r} is not a video/audio clip")

    def set_timing(self, *, start: float | None = None, in_: float | None = None, out: float | None = None):
        """One ``Edit Clips`` step: scene ``start``, source ``in_``/``out`` (absolute seconds)."""
        edit = {"clip": self.id}
        for key, value in (("start", start), ("in", in_), ("out", out)):
            if value is not None:
                edit[key] = value
        self.session.mutate(self.session.rpc.document.editorial.set_clip_timing, [edit])
        return self

    def set_retime_mode(self, mode: str):
        """``speed`` or ``remap`` (Time Remap)."""
        self.document.nodes(self).set_retime_mode(mode)
        return self

    # Audio FX (API-030).
    def _audio_clip(self) -> dict | None:
        described = self._read_or_empty(self.session.rpc.document.audio.describe, [self.id])
        return next((c for c in (described or {}).get("clips", ()) if c["id"] == self.id), None)

    @property
    def audio_fx(self) -> list:
        """FX Chains in signal order (``AudioFX`` tags; empty for a clip without sound)."""
        clip = self._audio_clip()
        return [AudioFX(self, chain["id"], chain) for chain in (clip or {}).get("chains", ())]

    @property
    def probes(self) -> list:
        clip = self._audio_clip()
        return [AudioProbe(self, probe) for probe in (clip or {}).get("probes", ())]

    def add_audio_fx(self) -> AudioFX:
        """Add FX Chain; returns it."""
        return self.document.nodes(self).add_audio_fx()[0]

    def add_audio_effect(self, kind: str) -> AudioEffect:
        """Append an effect to the first chain (a clip without one gets a new chain)."""
        receipt = self.session.mutate(self.session.rpc.document.audio.add_effect, [self.id], kind)
        created = set(receipt.get("created") or ())
        effects = [e for chain in self.audio_fx for e in chain.effects]
        return next((e for e in effects if e.id in created), effects[-1])

    def add_probe(self) -> AudioProbe:
        receipt = self.session.mutate(self.session.rpc.document.audio.add_probe, [self.id])
        created = set(receipt.get("created") or ())
        probes = self.probes
        return next((p for p in probes if p.id in created), probes[-1])


class Image(Media):
    type_token = "image"

    def rasterize(self) -> "PaintLayer":
        """Rasterize Image (API-037): replace the image with a Paint Layer of its pixels at the current frame under
        the same ID (one undo step); children, Styles, transform and animation stay live. Returns the layer."""
        return self.document.nodes(self).rasterize_images()[0]

    def trim(self, to: str = "artboard") -> dict:
        """Edit › Trim: clear the pixels past its artboard or bleed edge (``to``) at the current frame, in one undo
        step. If it reaches past the edge it becomes a Paint Layer under the same ID; inside, it stays linked.
        Returns the receipt with ``trimmed`` and ``skipped``."""
        return self.document.nodes(self).trim(to)

    def apply_scale(self) -> "PaintLayer":
        """Edit › Apply Scale: bake the image's Transform scale into a Paint Layer of its pixels at its own density
        under the same ID and reset Scale to 100% (one undo step); children stay in place. Returns the layer."""
        return self.document.nodes(self).apply_scale()[0]


class Video(Media):
    type_token = "video"

    def rasterize(self) -> "PaintLayer":
        """Rasterize Image on footage: a Paint Layer of the current frame under the same ID (one undo step)."""
        return self.document.nodes(self).rasterize_images()[0]

    @property
    def tracker(self):
        """Its Motion Tracker (``None`` without one)."""
        try:
            trackers = self.session.call(self.session.rpc.document.tracking.describe, [self.id])["trackers"]
        except Refused as error:
            refused = error.refused_targets
            if (error.code == "refused_targets" and len(refused) == 1
                    and refused[0].get("target") == self.id and refused[0].get("code") == "not_tracker"):
                return None
            raise
        found = next((t["id"] for t in trackers if t["footage"] == self.id), None)
        return None if found is None else self.document.node(found)

    def create_tracker(self):
        """Create Motion Tracker as a child of this footage (an existing one is returned unchanged)."""
        receipt = self.session.mutate(self.session.rpc.document.tracking.create, self.id)
        return self.document.node(receipt["created"][0])


class Audio(Media):
    type_token = "audio"


class GltfScene(Media):
    """A placed 3D scene (glTF, API-035). Its settings — ``gltf.scene``, ``gltf.clip``, ``gltf.imported_camera``,
    trim, speed, display, lights — are ordinary properties (``props``, ``set``, keys); ``relink`` takes another
    ``.gltf``/``.glb``."""
    type_token = "scene"

    @property
    def scene_info(self) -> Record:
        """The describe's ``scene``: authored ``scene``/``clip``/``imported_camera``/``trim_start``/``trim_end``/
        ``speed``/``loop`` and ``source`` (``scenes``, ``clips``, ``cameras``, counts, ``dependencies``,
        ``warnings``; ``None`` until the source is loaded)."""
        return Record(self, self.media_info.scene)

    def _source_items(self, key: str) -> list:
        source = self.scene_info.source
        return [Record(self, item) for item in (source or {}).get(key, {}).get("items", ())]

    @property
    def clips(self) -> list:
        """The source's animations: ``index``, ``name``, ``start``, ``end`` (seconds)."""
        return self._source_items("clips")

    @property
    def cameras(self) -> list:
        """The source's camera nodes: ``imported_camera`` (the ``gltf.imported_camera`` value that looks through it),
        ``name``, ``camera``, ``orthographic``."""
        return self._source_items("cameras")

    @property
    def animation_range(self) -> tuple | None:
        """The played source range in seconds: the selected clip's range within the authored trim (``None`` for
        the base pose or before the source is loaded)."""
        info = self.scene_info
        clips = (info.source or {}).get("clips", {}).get("items", [])
        clip = next((c for c in clips if c["index"] == info.clip), None)
        if clip is None:
            return None
        return max(clip["start"], info.trim_start), min(clip["end"], info.trim_end)


class GaussianSplat(Media, FieldOwner):
    """A placed 3D Gaussian Splatting capture (``.ply`` 3DGS or compressed, ``.spz`` v1-4, ``.splat``; GS-001/002)
    or a ``KHR_gaussian_splatting`` primitive of a placed glTF scene, created under its node. Its settings — ``splat.opacity``,
    ``splat.size``, ``splat.offset`` (metres along each splat's normal), ``splat.view_dependence``,
    ``splat.input_space``, ``splat.blend_space``, relighting (GS-004, an approximation lit by the Area Lights of
    its 3D Layer) ``splat.light_response`` (0-100 %, 0 draws the capture as filmed), ``splat.delight``,
    ``splat.captured_specular`` and ``splat.normals`` (0 Fast, 1 Exact; also moves Offset), shadows (GS-005, only
    while Light Response > 0) ``splat.cast_shadows`` (blocks the Area Lights: self-shadowing and darker Shadow
    Catchers/models) and ``splat.receive_shadows`` (bool, both keyable with Step),
    ``splat.min_opacity``, ``splat.max_size``, ``splat.crop``,
    ``splat.invert_crop``, ``splat.crop_center.x``/``y``/``z`` and ``splat.crop_size.x``/``y``/``z`` — are ordinary
    properties (``props``, ``set``, keys); ``relink`` takes another capture file (a glTF scene's splat follows its scene).
    Its Fields list (GS-003) takes the targets ``splat.opacity``, ``splat.size`` and ``splat.offset``, read per splat
    centre in layer space, through ``FieldOwner`` (``splat.add_field(field, attributes=["splat.offset"])``, ``fields``).
    ``splat_info`` adds ``gltf`` {``mesh``, ``primitive``} and the file's ``color_space``."""
    type_token = "splat"

    @property
    def splat_info(self) -> Record:
        """The describe's ``splat``: ``count``, ``sh_degree``, ``lobes`` (spherical-beta colour lobes),
        ``antialiased``, the robust bounds ``robust_minimum`` and ``robust_maximum`` (object space, the last
        decoded revision) and ``loaded``."""
        return Record(self, self.media_info.splat)

    # Point Cloud > Mesh: the canvas marquee's point selection, Delete Points and the inspector's Mesh button.
    _POINTS_PER_CALL = 1024  # the native limit of one select (the limits' ``splat_point_indices``)

    def select_points(self, points=None, box=None, mode: str = "replace") -> int:
        """Select points: exactly one of ``points`` (indices into the capture the object shows) or ``box``
        (``{"minimum": [x, y, z], "maximum": [x, y, z]}`` or a ``(minimum, maximum)`` pair in the object's own
        space, like its crop box). ``mode`` ``replace``, ``add`` or ``toggle`` (adds the points, or removes them
        when every one is already selected; at most 1024 indices). The selection is session state, not an undo
        step. Returns the number of selected points."""
        select = self._media.select_points
        if points is None or mode == "toggle":
            return self.session.mutate(select, self.id, points=points, box=box, mode=mode)["selected"]
        # Long index lists go in several calls: the first one in ``mode``, the rest added to it.
        points = list(points)
        chunks = [points[i:i + self._POINTS_PER_CALL] for i in range(0, len(points), self._POINTS_PER_CALL)] or [[]]
        for index, chunk in enumerate(chunks):
            receipt = self.session.mutate(select, self.id, points=chunk, box=box, mode=mode if index == 0 else "add")
        return receipt["selected"]

    def clear_point_selection(self):
        """End the point selection."""
        self.session.mutate(self._media.clear_point_selection, self.id)
        return self

    def delete_points(self) -> str:
        """Delete Points: the selected points join the object's deleted set in one undo step (the linked file is
        not changed). Returns the native message ("Deleted 12 points")."""
        return self.session.mutate(self._media.delete_points, self.id)["message"]

    def mesh_points(self, all: bool = False):
        """Mesh (a surface from the selected points, or from all shown points when none is selected or ``all`` is
        set, in a saved
        document) as a ``Job`` whose result is the new glTF reference "Mesh" node, lying on the points;
        ``cancel()`` or ``stop_mesh()`` keeps nothing."""
        def placed(record):
            created = record.get("created")
            return self.document.node(created[0]) if created else None

        return submit(self.session, self._media.mesh_points, self.id, all=all, adopt=placed)

    def mesh_status(self) -> Record:
        """``selected`` (point count) and the Mesh job's ``running``, ``message`` and ``fraction``."""
        return Record(self, self.session.call(self._media.mesh_status, self.id))

    def stop_mesh(self):
        """The inspector's Stop: the running Mesh job of this object ends and nothing is placed."""
        self.session.mutate(self._media.stop_mesh, self.id)
        return self


class AlembicReference(Media):
    """An ABC Reference (Import Alembic, API-035): a linked Alembic archive whose cameras and transforms are locked
    proxy children. ``relink`` takes another ``.abc``; ``update`` reloads it."""
    type_token = "alembic"

    @property
    def alembic_info(self) -> Record:
        """The describe's ``alembic``: ``fingerprint``, ``loaded``, ``start``/``end`` (seconds) and ``nodes``."""
        return Record(self, self.media_info.alembic)

    @property
    def animation_range(self) -> tuple | None:
        """The archive's sampled range in seconds (``None`` before it is loaded)."""
        info = self.alembic_info
        return None if info.start is None else (info.start, info.end)

    @property
    def cameras(self) -> list:
        """The camera proxies as nodes (make one the output camera with ``Artboard.set_output_camera``)."""
        return [self.document.node(n["id"]) for n in self.alembic_info.nodes if n["schema"] == "camera"]

    @property
    def proxies(self) -> list:
        """Every camera and transform proxy as a node, in source order."""
        return [self.document.node(n["id"]) for n in self.alembic_info.nodes]


class Scan(Media):
    type_token = "scan"


class PaintLayer(Media):
    """A Paint Layer: raster strokes, the Fill tool and pixel selections (API-021). Colours are ``Color`` or sRGB
    ``(r, g, b, a)``; samples ``(x, y[, pressure])`` or sample dicts."""

    type_token = "paint_layer"

    def trim(self, to: str = "artboard") -> dict:
        """Edit › Trim: clear the pixels past its artboard or bleed edge (``to``) at the current frame, in one undo
        step. Returns the receipt with ``trimmed`` and ``skipped``."""
        return self.document.nodes(self).trim(to)

    def apply_scale(self) -> "PaintLayer":
        """Edit › Apply Scale: resample the pixels at the layer's density to its Transform scale and reset Scale to
        100% (one undo step); children stay in place."""
        self.document.nodes(self).apply_scale()
        return self

    @property
    def _paint(self):
        return self.session.rpc.document.paint

    @property
    def paint_info(self) -> Record:
        """``format``, ``density``, ``resampling``, ``fill_reference``, ``tiles``, ``pixel_bounds``, drawing
        sublayers and the ``pixel_selection``."""
        return Record(self, self.session.call(self._paint.describe, [self.id])["targets"][0])

    def _layer_edit(self, operation, *args, **kwargs):
        self.session.mutate(operation, self.id, *args, **kwargs)
        return self

    def stroke(self, samples: list, *, color=(0, 0, 0, 1), radius: float = 8.0, mode: str = "paint", **brush):
        """One raster stroke (``mode="erase"`` erases, ``mode="clone"`` copies from ``clone_source``, ``mode="liquify"``
        warps with ``liquify_tool``, ``liquify_reverse`` and ``liquify_hold``, ``mode="heal"`` replaces the
        stroke with detail found around it, with ``heal_type``, ``heal_blend``, ``heal_diffusion`` and
        ``heal_variation``); ``brush``:
        hardness, flow, opacity, aliased, pressure_size, pressure_strength, ``preset`` (an API-012 brush spec),
        ``space``, ``clone_source`` and ``sample_all_layers``."""
        return self._layer_edit(self._paint.stroke, _samples(samples), color=_rgba(color), radius=radius, mode=mode,
                                **brush)

    def liquify_snapshot(self):
        """Keep this layer as it is now, for ``mode="liquify"``'s ``reconstruct`` to return to."""
        self.session.mutate(self._paint.liquify_snapshot, [self.id])
        return self

    def clear_liquify_snapshot(self):
        """Forget this layer's Liquify snapshot and end its Liquify session; the pixels do not change."""
        self.session.mutate(self._paint.clear_liquify_snapshot, [self.id])
        return self

    def fill(self, point, color=(0, 0, 0, 1), **options):
        """The Fill tool at ``point``: ``gap``, ``expand``, ``target``, ``sample``, ``tolerance``, ``contiguous``."""
        return self._layer_edit(self._paint.fill, _point(point), _rgba(color), **options)

    def select(self, op: str = "all", *, points=None, source=None, exclude=None, box=None, **options):
        """Pixel selection: ``all``, ``none``, ``reselect``, ``invert``, ``shape`` (``shape``, ``points``,
        ``combine``), ``load`` (``source`` Paint Layer), or the smart modes ``object`` (include ``points``,
        ``exclude`` points, ``box`` of two corners), ``subject``, ``quick`` (stroke ``points``, ``diameter``)
        and ``magnetic`` (anchor ``points``, ``width``)."""
        return self._layer_edit(self._paint.select, op, points=[_point(p) for p in points or ()],
                          source=None if source is None else node_id(source),
                          exclude=[_point(p) for p in exclude or ()],
                          box=None if box is None else [_point(p) for p in box], **options)

    def select_object(self, points=None, *, exclude=None, box=None, **options):
        """Object Select: the object at the include ``points`` (and/or inside a two-corner ``box``), without the
        parts at ``exclude`` points. Uses the optional AI model when installed, otherwise segments by color."""
        return self.select("object", points=points, exclude=exclude, box=box, **options)

    def select_subject(self, **options):
        """Select Subject: the layer's main subject, replacing the selection unless ``combine`` says otherwise."""
        return self.select("subject", **options)

    def select_color(self, points=None, **options):
        """Color Select: pixels near the colors under ``points`` (``tolerance``, ``falloff`` 0-1, perceptual),
        ``contiguous``, or a ``range`` (``highlights``, ``midtones``, ``shadows``, ``skin``) everywhere;
        ``sample`` ``current``/``all``/``references``; ``combine``."""
        return self._layer_edit(self._paint.select_color, [_point(p) for p in points or ()], **options)

    def select_from_field(self, field, **options):
        """Selection from Field: ``field``'s influence becomes the selection (``combine``, ``invert``)."""
        return self._layer_edit(self._paint.select_from_field, node_id(field), **options)

    def make_path(self, tolerance: float = 2.0):
        """Selection › Make Path: the active selection's outline as a new path above this layer, fitted within
        ``tolerance`` layer pixels (0.5-10)."""
        return self._layer_edit(self._paint.make_path, tolerance)

    def save_selection(self, name: str):
        """Selection › Save Selection: keep the active selection in the document under ``name`` (replacing a
        saved selection of that name). It loads onto any Paint Layer later."""
        return self._layer_edit(self._paint.save_selection, name)

    def load_saved_selection(self, name: str, **options):
        """Selection › Load Selection: the saved selection ``name`` (or id) onto this layer (``combine``,
        ``invert``)."""
        return self._layer_edit(self._paint.load_saved_selection, name, **options)

    def delete_saved_selection(self, name: str):
        """Deletes the saved selection ``name`` (or id) from the document."""
        return self._layer_edit(self._paint.delete_saved_selection, name)

    def modify_selection(self, op: str, radius: float):
        """Selection > ``grow``, ``shrink``, ``feather``, ``smooth`` or ``border`` by ``radius`` layer pixels
        (Border: the band's width), round."""
        return self._layer_edit(self._paint.modify_selection, op, radius)

    def refine_edge(self, *, brush=None, erase=None, **options):
        """Refine Edge on the active selection: ``edge_radius``, ``smart_radius``, Refine Edge ``brush`` and
        ``erase`` stroke points (``diameter``), ``smooth``, ``feather``, ``contrast``, ``shift_edge`` and
        ``output`` (``selection``, ``paint_layer`` with ``decontaminate``, ``mask`` or ``paint_field``)."""
        return self._layer_edit(self._paint.refine_edge, brush=[_point(p) for p in brush or ()],
                                erase=[_point(p) for p in erase or ()], **options)

    def mask_from_selection(self):
        """Selection › Mask Layer: the active selection becomes a Paint Field masking this layer through a new
        Mask (one step); the selection stays."""
        return self._layer_edit(self._paint.refine_edge, edge_radius=0, output="mask")

    def delete_selected(self):
        return self._layer_edit(self._paint.delete_selected)

    def copy_pixels(self):
        """Edit › Copy of the selected pixels (``select`` first), for ``paste_pixels``; no undo step."""
        return self._layer_edit(self._paint.copy_pixels)

    def cut_pixels(self):
        """Edit › Cut: copies the selected pixels, then erases them from this layer (one step)."""
        return self._layer_edit(self._paint.cut_pixels)

    def paste_pixels(self):
        """Edit › Paste of copied pixels as a new Paint Layer directly above this layer, in place; returns it."""
        record = self.session.mutate(self._paint.paste_pixels, self.id)
        created = record.get("created") or ()
        return self.document.node(created[0]) if created else self

    def content_aware_fill(self, *, output: str = "new_layer", sample_all_layers: bool = False, patch_size: int = 7,
                           structure: float = 0.5, color: str = "default", rotation: str = "none",
                           wait: bool = True):
        """Content-Aware Fill (API-037) of the active pixel selection (``select`` first) as a job. ``output``
        ``new_layer`` returns the new ``PaintLayer`` above; ``current_layer`` blends in place and returns this
        layer; ``wait=False`` returns the ``Job``. Options: ``sample_all_layers``, ``patch_size`` (odd 5-21),
        ``structure`` (0-1), ``color`` (none, default, high), ``rotation`` (none, low, medium, high, full)."""
        def adopt(record):
            created = record.get("created") or ()
            return self.document.node(created[0]) if created else self
        job = submit(self.session, self._paint.content_fill, self.id, output=output,
                     sample_all_layers=sample_all_layers, patch_size=patch_size, structure=structure, color=color,
                     rotation=rotation, adopt=adopt)
        return job.wait(timeout=600) if wait else job

    def clear(self):
        self.document.nodes(self).clear_paint()
        return self

    def settings(self, *, format: str | None = None, resampling: str | None = None, density: float | None = None):
        """Exactly one of ``format`` (rgba8, rgba16f), ``resampling`` or ``density`` (empty layers only)."""
        self.document.nodes(self).paint_settings(format=format, resampling=resampling, density=density)
        return self

    def protect_alpha(self, enabled: bool = True) -> "PaintLayer":
        """Protect Alpha (the ``alpha`` lock scope): painting and fills change only the color of pixels that already
        show; erasing, deleting, cutting, clearing and moving pixels are refused. One undo step."""
        return self.lock(alpha=enabled)


class DrawingLayer(Media):
    """A Drawing Layer (API-022): cels (``drawings`` with stable IDs) and their exposures. Every cel command takes
    an explicit ``frame`` (the playhead for that command only)."""

    type_token = "drawing_layer"

    def protect_alpha(self, enabled: bool = True) -> "DrawingLayer":
        """Protect Alpha for every cel (the ``alpha`` lock scope): painting and fills change only the color of
        pixels that already show. Turning it off on a cel also clears it here. One undo step."""
        return self.lock(alpha=enabled)

    @property
    def _drawings(self):
        return self.session.rpc.document.drawings

    def drawing_info(self, frame: int | None = None) -> Record:
        """``drawings``, ``exposures``, ``exposed`` at ``frame`` (default the playhead), takes."""
        return Record(self, self.session.call(self._drawings.describe, [self.id], frame=frame)["layers"][0])

    @property
    def cels(self) -> list:
        """The layer's drawings as ``Record``s (``id``, ``name``, ``kind``, ``role``, ``exposures``)."""
        return [Record(self, d) for d in self.drawing_info().drawings]

    @property
    def exposures(self) -> list:
        return [Record(self, e) for e in self.drawing_info().exposures]

    def _layer_edit(self, operation, *args, **kwargs):
        self.session.mutate(operation, self.id, *args, **kwargs)
        return self

    def new_cel(self, frame: int):
        return self._layer_edit(self._drawings.new_cel, frame)

    def duplicate_cel(self, frame: int):
        return self._layer_edit(self._drawings.duplicate, frame)

    def clear_cel(self, frame: int):
        return self._layer_edit(self._drawings.clear, frame)

    def insert_blank(self, frame: int):
        return self._layer_edit(self._drawings.blank, frame)

    def remove_exposure(self, frame: int):
        """Remove Assignment: the exposure covering ``frame`` (the drawing stays)."""
        return self._layer_edit(self._drawings.remove, frame)

    def make_cel_unique(self, frame: int):
        return self._layer_edit(self._drawings.make_unique, frame)

    def expose(self, frame: int, drawing):
        """Expose an existing drawing (ID or cel ``Record``) at ``frame``."""
        return self._layer_edit(self._drawings.expose, frame, drawing.id if isinstance(drawing, Record) else drawing)

    def key_show_drawing(self, frame: int, drawing=None, *, layer: str | None = None):
        """Key Show drawing at ``frame`` (Step): one of this layer's drawings (Node, cel ``Record`` or ID), or
        ``None`` for Follow Timing. Refused for a drawing that is not this layer's. One undo step; the playhead
        does not move. ``layer`` records the key on that animation layer."""
        value = "" if drawing is None else drawing.id if isinstance(drawing, (Node, Record)) else str(drawing)
        key = {"owner": self.id, "property": "drawing.show", "frame": frame, "value": value}
        if layer is not None:
            key["layer"] = layer
        self.session.mutate(self.session.rpc.document.timeline.set_keys, [key])
        return self

    def hold(self, frame: int, frames: int):
        return self._layer_edit(self._drawings.hold, frame, frames)

    def set_length(self, start: int, frames: int):
        return self._layer_edit(self._drawings.set_length, start, frames)

    def move_exposure(self, start: int, delta: int, *, copy: bool = False):
        return self._layer_edit(self._drawings.move, start, delta, copy=copy)

    def merge(self, frame: int):
        return self._layer_edit(self._drawings.merge, frame)

    def expose_on(self, frames: int):
        """Retime every exposure in order, each ``frames`` long (on ones, twos, …)."""
        return self._layer_edit(self._drawings.expose_on, frames)

    def insert_time(self, frame: int, frames: int):
        return self._layer_edit(self._drawings.insert_time, frame, frames)

    def delete_time(self, frame: int, frames: int):
        return self._layer_edit(self._drawings.delete_time, frame, frames)

    def draw(self, frame: int, samples: list, *, kind: str = "raster", brush: dict | None = None, **options):
        """One stroke into the cel exposed at ``frame``: ``raster`` (``brush`` radius/hardness/flow/opacity/color)
        or ``vector`` (a Pencil stroke; ``brush`` an API-012 spec, ``smoothing``, ``zoom``, ``close``)."""
        return self._layer_edit(self._drawings.draw, frame, _samples(samples), kind=kind, brush=brush, **options)

    @property
    def tweens(self) -> list:
        """Shape Tween spans (API-038) as ``Record``s: ``start``/``end`` (key cel A's start, key cel B's start while
        ``live``), ``drawing_a``/``drawing_b`` (the key cels' drawings), ``id``, ``ease_out``, ``ease_in``, ``step``."""
        return [Record(self, t) for t in self.drawing_info().tweens]

    def create_tween(self, start: int):
        """Create Tween: the exposure starting at ``start`` morphs into its next cel (both hold vector artwork)."""
        return self._layer_edit(self._drawings.create_tween, start)

    def remove_tween(self, start: int):
        return self._layer_edit(self._drawings.remove_tween, start)

    def copy_tween(self, start: int):
        """Copy this span's easing into the session clipboard."""
        return self._layer_edit(self._drawings.copy_tween, start)

    def paste_tween(self, starts):
        return self._layer_edit(self._drawings.paste_tween, starts)

    def link_tween(self, starts, source_layer, source_start: int):
        """Link easing only to a source DrawingLayer or layer ID."""
        return self._layer_edit(self._drawings.link_tween, starts, getattr(source_layer, "id", source_layer), source_start)

    def unlink_tween(self, starts):
        return self._layer_edit(self._drawings.unlink_tween, starts)

    def set_tween(self, starts, *, ease_out: float | None = None, ease_in: float | None = None,
                  step: int | None = None):
        """Tween settings of one span start or a list of them, one undo step: ``ease_out``/``ease_in`` 0-1,
        ``step`` 1-3; ``None`` keeps each span's own. Never animated."""
        return self._layer_edit(self._drawings.set_tween, starts, ease_out=ease_out, ease_in=ease_in, step=step)


class Mask(Node):
    """A Mask object (API-021). Settings (``mask.invert``, …) are properties; ``mask.source`` is a reference."""

    family = "mask"
    type_token = "mask"

    @property
    def _masks(self):
        return self.session.rpc.document.masks

    @property
    def mask_info(self) -> Record:
        """``parent``, ``source``, ``component``, ``link``, ``follow``, ``source_visible`` and settings."""
        return Record(self, self.session.call(self._masks.describe, [self.id])["targets"][0])

    def show_source(self, visible: bool = True):
        self.session.mutate(self._masks.show_source, [self.id], visible)
        return self

    def place(self, parent, *, index: int | None = None, component: str | None = None, mode: str = "move"):
        """Move, ``copy`` or ``link`` onto ``parent`` at ``index``; returns the placed Mask."""
        receipt = self.session.mutate(self._masks.place, [self.id], node_id(parent), index=index,
                                      component=component, mode=mode)
        return self.document.node((receipt.get("created") or [self.id])[0])

    def make_unique(self):
        self.session.mutate(self._masks.make_unique, [self.id])
        return self

    def pick_matte(self, matte: str | None = None, *, point=None, pick: str = "replace"):
        """Cryptomatte: matte the object ``matte`` (a layer object name), or the one under ``point``
        ((x, y) or {x, y} in canvas world units); ``pick`` replace|add|remove."""
        if point is not None and not isinstance(point, dict):
            point = {"x": float(point[0]), "y": float(point[1])}
        self.session.mutate(self._masks.pick_matte, [self.id], matte, point=point, pick=pick)
        return self

    @property
    def cryptomatte_objects(self) -> list:
        """The object names of the Cryptomatte layer this Mask reads (empty until it has decoded)."""
        info = self.session.call(self._masks.describe, [self.id])["targets"][0].get("cryptomatte")
        return list(info["objects"]) if info else []


class MediaCreation:
    """``Artboard`` creation of media, Paint Layers and Drawing Layers (the artboard must be active)."""

    def _creation(self, operation, *args, mode: str = "normal", references=(), **kwargs) -> list:
        self._require_active()
        receipt = self.session.mutate(operation, *args, mode=mode, references=[node_id(r) for r in references],
                                      **kwargs)
        return [self.document.node(id) for id in receipt.get("created") or ()]

    def place(self, files, *, reference: bool = False, name: str | None = None, mode: str = "normal",
              references=(), wait: bool = True):
        """Place absolute ``files`` (one path or a list: images, video, audio, glTF scenes and Gaussian Splat
        ``.ply``/``.spz``/``.splat`` captures, or one ``.svg``/``.psd``, or one ``.abc`` as Import Alembic) in one step; returns the
        placed nodes (``GltfScene``, ``GaussianSplat``,
        ``AlembicReference``, ``Image`` …; ``wait=False``: the ``Job``). A multichannel ``.exr`` with light passes
        becomes a Render Passes ``Group`` (``Group.use_single_pass`` returns it to one image)."""
        self._require_active()
        files = [files] if isinstance(files, (str, os.PathLike)) else list(files)
        job = submit(self.session, self.session.rpc.document.media.place, files, mode=mode,
                     references=[node_id(r) for r in references], reference=reference, name=name,
                     adopt=lambda record: [self.document.node(id) for id in record.get("created") or ()])
        return job.wait() if wait else job

    def recording_status(self) -> dict:
        """State of the desktop screen recorder (including asynchronous permission/review)."""
        return self.session.call(self.session.rpc.document.media.recording_status)

    def recording(self, action: str, *, fps: int = 30, include_cursor: bool = False,
                  source_type: str = "window", region: dict | None = None,
                  cursor_mode: str | None = None, window_size: dict | None = None,
                  hide_title_bar: bool = False, path: str | None = None) -> dict:
        """Start/stop/save/discard the Wayland recorder on the active artboard. Start requires
        choosing a source in the desktop portal. Save imports via the desktop's undoable command."""
        self._require_active()
        return self.session.call(self.session.rpc.document.media.recording, action,
                                 fps=fps, include_cursor=include_cursor, source_type=source_type,
                                 region=region, cursor_mode=cursor_mode, window_size=window_size,
                                 hide_title_bar=hide_title_bar, path=path)

    def create_paint_layer(self, *, mode: str = "normal", references=()) -> PaintLayer:
        return self._creation(self.session.rpc.document.paint.create, mode=mode, references=references)[0]

    def create_drawing_layer(self, *, mode: str = "normal", references=()) -> DrawingLayer:
        """A Drawing Layer with one empty cel at the playhead."""
        return self._creation(self.session.rpc.document.drawings.create, mode=mode, references=references)[0]


__all__ = ["AlembicReference", "Audio", "DrawingLayer", "GaussianSplat", "GltfScene", "Image", "Media", "MediaCreation", "Mask",
           "PaintLayer", "Scan", "Video"]
