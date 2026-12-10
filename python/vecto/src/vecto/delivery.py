"""Artboard delivery and editorial (API-017, API-024): render settings, exports as ``Job``s, markers, clips, audio
output, exposure sheets and OpenTimelineIO."""
import os

from .jobs import Job, submit
from .records import Record


class Marker(Record):
    """A marker of an artboard: ``id``, ``name``, ``color``, ``frame``, ``duration`` (0 = bookmark), seconds."""

    def __init__(self, artboard, data: dict):
        super().__init__(artboard, data)

    @property
    def _e(self):
        return self.node.session.rpc.document.editorial

    def set(self, *, frame: int | None = None, name: str | None = None, color: str | None = None,
            duration: int | None = None) -> "Marker":
        """Edit Marker: patch the named fields."""
        self.node.session.mutate(self._e.set_marker, frame, marker=self.data["id"], name=name, color=color,
                                 duration=duration, artboard=self.node.id)
        return self.node.marker(self.data["id"])

    def delete(self):
        self.node.session.mutate(self._e.delete_marker, self.data["id"], artboard=self.node.id)


class ArtboardDelivery:
    """Output settings, exports, markers, clips and editorial exchange of one ``Artboard``."""

    # Render settings (the Output window; its own render-settings history, not a document undo step).
    @property
    def output(self) -> Record:
        """``settings`` (id, name, active, values, preset, request, resolved size), ``active_setting`` and
        ``channels``: the Material channels a render writes (``name``, ``interpretation``), empty without one."""
        described = self.session.call(self.session.rpc.document.output.describe, [self.id])["artboards"]
        return Record(self, next(a for a in described if a["id"] == self.id))

    def set_output(self, *, setting: str | None = None, preset: str | None = None, **fields):
        """Patch output fields (``format``, ``scale``, ``sizing``, …) and request fields (``frames``, ``start``,
        ``end``, ``step``, ``filename``, ``channels``, …) of the active render setting (or ``setting``); ``preset``
        first. ``channels`` (``"all"`` or a list of names) chooses the Material channels written, one file each;
        the ``{channel}`` filename token names them (several without it append ``_{channel}``)."""
        self.session.mutate(self.session.rpc.document.output.set, [self.id], setting=setting, preset=preset,
                            **fields)
        return self

    def separations(self, *, scale: float | None = None, point: tuple[float, float] | None = None,
                    directory=None, overwrite: bool = False) -> dict:
        """The printing plates of this artboard's PDF page, as the Separation panel shows them: ``plates``
        (``name``, ``process``, ``appearance_cmyk``, ``mean_ink``, ``max_ink``), ``color``, ``output_condition``,
        preflight ``findings`` and ``approximations``. ``point`` (board space) adds ``ink_at_point`` per plate and
        ``total_ink``; ``directory`` writes one grayscale PNG per plate. No document change."""
        return self.session.call(self.session.rpc.document.output.separations, self.id, scale=scale, point=point,
                                 directory=directory, overwrite=overwrite)

    # Artboard Settings › Output (the delivery colour profile; a document undo step).
    @property
    def output_profile(self) -> Record:
        """``output_profile`` (a built-in profile token, or ``None``) and ``output_icc`` (a custom ICC resource
        ``{sha256, description, resolved, bytes}`` or ``None``); both ``None`` means Same as document."""
        described = self.session.call(self.session.rpc.document.color.describe)["artboards"]
        return Record(self, next(a for a in described if a["id"] == self.id))

    def set_output_profile(self, profile: str | None = None, *, path=None):
        """Artboard Settings › Output: a built-in ``profile`` token, a custom ICC file at an absolute ``path``, or
        neither (Same as document). One ``Artboard Settings`` undo step."""
        self.session.mutate(self.session.rpc.document.color.set_artboard_output, self.id, profile=profile,
                            path=None if path is None else os.fspath(path))
        return self

    # Exports (background jobs; existing files refuse unless ``overwrite``).
    def _export(self, operation, *args, **kwargs):
        return submit(self.session, operation, self.id, *args, waits=False, **kwargs)

    def export_still(self, path, *, frame: int | None = None, **options):
        """One PNG/JPEG/TIFF/EXR/SVG/PDF at ``path`` (default frame: the playhead) as a ``Job``; ``dry_run=True``
        returns a finished job holding the preflight. On a Material artboard ``channels`` (``"all"`` or names;
        default the render setting's) writes one file per channel: ``{channel}`` in ``path`` names it, else
        several channels append ``_<channel>``. Data channels hold their numbers with no color transform."""
        return self._export(self.session.rpc.document.export.still, os.fspath(path), frame=frame, **options)

    def export_sequence(self, prefix, start: int | None = None, end: int | None = None, **options):
        """Numbered files ``<prefix>_0001.<ext>`` over ``start..end`` (default the scene range) by ``step``;
        ``channels`` as for ``export_still``."""
        return self._export(self.session.rpc.document.export.sequence, os.fspath(prefix), start, end, **options)

    def export_video(self, path, start: int | None = None, end: int | None = None, **options):
        return self._export(self.session.rpc.document.export.video, os.fspath(path), start, end, **options)

    def export_lottie(self, path, *, overwrite: bool = False, dry_run: bool = False):
        return self._export(self.session.rpc.document.export.lottie, os.fspath(path), overwrite=overwrite,
                            dry_run=dry_run)

    def preflight(self, kind: str, path, **params) -> dict:
        """Resolved format, size, frames, destinations and refusals of an export ``kind`` without writing."""
        return self.session.call(self.session.rpc.document.export.preflight, kind, self.id, os.fspath(path), **params)

    # Editorial (API-024).
    @property
    def editorial(self) -> Record:
        """``fps``, ``playback``, imported ``editorial`` container, ``markers``, ``clips`` and ``audio_output``."""
        described = self.session.call(self.session.rpc.document.editorial.describe, [self.id])["artboards"]
        return Record(self, next(a for a in described if a["id"] == self.id))

    @property
    def markers(self) -> list:
        return [Marker(self, m) for m in self.editorial.markers]

    def marker(self, id: str) -> Marker:
        return next(m for m in self.markers if m.id == id)

    def add_marker(self, frame: int, *, name: str | None = None, color: str | None = None,
                   duration: int | None = None) -> Marker:
        """Add Marker at ``frame`` (``color`` an OTIO colour token; ``duration`` 0 is a bookmark)."""
        receipt = self.session.mutate(self.session.rpc.document.editorial.set_marker, frame, name=name, color=color,
                                      duration=duration, artboard=self.id)
        return self.marker(receipt["marker"])

    @property
    def clips(self) -> list:
        """Video and audio clips (their ``clip_info``, ``set_timing``, Audio FX)."""
        return [self.document.node(c["id"]) for c in self.editorial.clips]

    def set_audio_output(self, *, limiter: bool | None = None, ceiling: float | None = None,
                         frame: int | None = None):
        """Exactly one of the audio ``limiter`` or ``ceiling`` (-24…0 dB); keys follow the inspector's rule."""
        self.session.mutate(self.session.rpc.document.editorial.set_audio_output, limiter=limiter, ceiling=ceiling,
                            artboard=self.id, frame=frame)
        return self

    def export_exposure_sheet(self, path, *, overwrite: bool = False) -> dict:
        """The Drawing Layer exposure sheet as ``.csv`` or ``.xdts``; returns the receipt."""
        return self.session.mutate(self.session.rpc.document.editorial.export_exposure_sheet, os.fspath(path),
                                   artboard=self.id, overwrite=overwrite)

    def save_storyboard_pdf(self, path, *, page: str = "a4", orientation: str = "portrait", per_row: int = 3,
                            timing: bool = True, camera: bool = True, notes: bool = True,
                            overwrite: bool = False) -> dict:
        """This board's shot cards as a PDF at ``path`` (Print Storyboard › Save PDF): ``page`` a4/a3/letter/
        tabloid, ``orientation`` portrait/landscape, ``per_row`` 1-6, and whether cards show ``timing``, the
        ``camera`` line and Action/Dialogue (``notes``). Returns ``pages``, ``shots`` and ``bytes``."""
        return self.session.call(self.session.rpc.document.artboards.storyboard_pdf, self.id, os.fspath(path),
                                 page=page, orientation=orientation, per_row=per_row, timing=timing,
                                 camera=camera, notes=notes, overwrite=overwrite)

    def export_storyboard_html(self, folder, *, shots: str = "videos", size: str = "1280", sound: bool = True,
                               open: bool = False) -> Job:
        """This board as an interactive web page in ``folder`` (Print Storyboard › Export HTML): ``shots`` videos or
        stills, ``size`` full/half/1280, ``sound`` and ``open`` (the system browser) as a ``Job`` whose result lists
        the written ``files`` and the ``index`` page."""
        receipt = self.session.call(self.session.rpc.document.artboards.storyboard_html, self.id, os.fspath(folder),
                                    shots=shots, size=size, sound=sound, open=open)
        return Job(self.session, receipt["job_id"], receipt=receipt)

    def generate_storyboard_voices(self, shots=None) -> Job:
        """Voice-over for this board's shots (Storyboard › Generate Voice): each shot's dialogue spoken by its voice
        and fitted to its length, as a ``Job``; ``shots`` limits it to those shots (``Shot`` or IDs). Needs the
        Kokoro voice model from the AI model manager. The result's ``notes`` name lines that did not fit."""
        ids = None if shots is None else [shot.data["id"] if hasattr(shot, "data") else str(shot) for shot in shots]
        receipt = self.session.call(self.session.rpc.document.artboards.storyboard_voice, self.id, ids)
        return Job(self.session, receipt["job_id"], receipt=receipt)

    def export_otio(self, path, *, overwrite: bool = False):
        """Editable OpenTimelineIO at ``path`` as a ``Job``."""
        return submit(self.session, self.session.rpc.document.editorial.export_otio, os.fspath(path),
                      artboard=self.id, overwrite=overwrite)


def export_game_character(session, character: str, folder=None, *, overwrite: bool = False, dry_run: bool = False,
                          exclude: list[str] | None = None, json: bool = True, binary: bool = True,
                          check: bool = False, preview: bool = False, fit: bool = True,
                          preview_blend: dict | None = None, preview_skin: str | None = None) -> Job:
    """Game Character export (GAME-004) of the defined character ``character`` (its root's id) into the existing ``folder``:
    ``<name>.vchar.json``, the binary ``<name>.vchar`` (GAME-007) and its atlas PNG, as a ``Job``; ``json`` or
    ``binary`` False leaves that file out. ``dry_run`` returns a finished job holding the preflight (the report rows)
    and needs no folder; with ``check`` it is a job that writes nothing and returns the ``conformance`` numbers
    (GAME-041: ``preview`` adds the Game Preview drift, ``fit`` False skips the corrections fit; GAME-042:
    ``preview_blend`` adds the preview's blend of two Actions; ``preview_skin`` shows a Skin by name, ``""`` for
    None). Shared by ``CharacterRoot.export_game_character``."""
    return submit(session, session.rpc.document.export.game_character, character,
                  None if folder is None else os.fspath(folder), overwrite=overwrite, dry_run=dry_run,
                  exclude=exclude, json=json, binary=binary, check=check, preview=preview, fit=fit,
                  preview_blend=preview_blend, preview_skin=preview_skin, waits=False)


__all__ = ["ArtboardDelivery", "Marker", "export_game_character"]
