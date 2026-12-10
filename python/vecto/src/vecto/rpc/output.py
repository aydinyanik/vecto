"""Output settings and delivery through the desktop's own output pipeline (API-017)."""
import os
import time

_PRESET_FIELDS = ("format", "scale", "sizing", "exact_pixels", "jpeg_quality", "png_compression_level", "bit_depth",
                  "exr_full_float", "exr_compression", "svg_raster_scale", "container", "pixel_snap", "antialiasing",
                  "upscale", "sprite_sheet", "sprite_columns", "sprite_padding")
_REQUEST_FIELDS = ("frames", "start", "end", "step", "collision", "filename", "channels")
_EXPORT_FIELDS = ("format", "scale", "sizing", "exact_pixels", "jpeg_quality", "png_compression_level", "bit_depth",
                  "container", "pixel_snap", "antialiasing",
                  "upscale", "sprite_sheet", "sprite_columns", "sprite_padding", "channels")


def _fields(allowed, values):
    unknown = set(values) - set(allowed)
    if unknown:
        raise TypeError(f"Unknown output fields: {', '.join(sorted(unknown))}")
    return {name: value for name, value in values.items() if value is not None}


class Output:
    """Render settings of artboards, as the Output window edits them (API-017).

    Edits record one entry in the Output window's **render-settings history** (``undo``/``redo`` here), not a
    document undo step. Refusals change nothing.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def describe(self, artboards: list[str] | None = None):
        """Per artboard: ``settings`` (id, name, active, values, ``preset``, ``request``, resolved ``size``),
        ``active_setting``, the Material ``channels`` a render writes (name, interpretation); plus the render-settings ``history`` depth, the desktop's named ``presets`` and
        ``formats``. Side-effect free."""
        return self.connection.call("output_describe", {"artboards": list(artboards)} if artboards else {})

    def set(self, artboards: list[str], *, setting: str | None = None, preset: str | None = None,
            expected: dict | None = None, **fields):
        """Patch output fields (``format``, ``scale``, ``sizing``, ``exact_pixels``, ``jpeg_quality``,
        ``png_compression_level``, ``bit_depth``, ``exr_full_float``, ``exr_compression``, ``svg_raster_scale``,
        ``container``, raster-only ``pixel_snap`` off|groups|objects, ``antialiasing`` and ``upscale`` 1-16, PNG-only
        ``sprite_sheet``, ``sprite_columns`` 0-1024 (0 auto) and ``sprite_padding`` 0-64) and
        request fields (``frames``, ``start``, ``end``, ``step``, ``collision``, ``filename`` with ``{artboard}``,
        ``{setting}`` and ``{channel}``, ``channels`` ``"all"`` or a list of Material channel names)
        onto each artboard's render setting (``setting`` ID, else the active one). ``preset`` names a desktop
        named preset applied first. Operation options (``operation_id``, ``wait``, ``timeout``) pass through."""
        options = {name: fields.pop(name) for name in ("operation_id", "wait", "timeout") if name in fields}
        params = {"kind": "set", "artboards": list(artboards), "expected": self._state(expected)}
        params.update(_fields(_PRESET_FIELDS + _REQUEST_FIELDS, fields))
        if setting is not None:
            params["setting"] = setting
        if preset is not None:
            params["preset"] = preset
        return self.connection.mutate("output_edit", params, **options)

    def undo(self, *, expected: dict | None = None, **options):
        """Step back in the render-settings history (the Output window's own Undo)."""
        return self.connection.mutate("output_edit", {"kind": "undo", "expected": self._state(expected)}, **options)

    def redo(self, *, expected: dict | None = None, **options):
        return self.connection.mutate("output_edit", {"kind": "redo", "expected": self._state(expected)}, **options)

    def separations(self, artboard: str, *, scale: float | None = None, point: tuple[float, float] | None = None,
                    directory=None, overwrite: bool = False):
        """The artboard's printing plates as the Separation panel computes them (pdf-export.md section 5):
        its PDF page compiled with the active render setting's PDF options (an RGB setting previews as CMYK),
        separated per colorant. Returns ``color``, ``output_condition``, ``width``/``height``, ``plates`` (``name``,
        ``process``, ``appearance_cmyk``, ``mean_ink``/``max_ink`` 0-1), preflight ``findings`` and
        ``approximations``. ``scale`` is plate pixels per artboard unit (0.05-8, default 1). ``point`` (board
        space) adds each plate's ``ink_at_point`` and ``total_ink``. ``directory`` (an existing absolute folder)
        writes one grayscale PNG per plate, full ink black; existing files refuse unless ``overwrite``.
        No document change."""
        params = {"artboard": artboard}
        if scale is not None:
            params["scale"] = float(scale)
        if point is not None:
            params["point"] = {"x": float(point[0]), "y": float(point[1])}
        if directory is not None:
            params["directory"] = os.fspath(directory)
        if overwrite:
            params["overwrite"] = True
        return self.connection.call("output_separations", params)

    def set_overwrite_without_asking(self, value: bool, *, expected: dict | None = None, **options):
        """The project's "Don't ask again" answer to the image-sequence overwrite confirmation: True lets
        ``collision="overwrite"`` renders replace existing frame files without asking. Saved in the document;
        one document undo step. ``describe`` reports it as ``overwrite_sequences_without_asking``."""
        params = {"kind": "overwrite_confirmation", "value": bool(value), "expected": self._state(expected)}
        return self.connection.mutate("output_edit", params, **options)


class Export:
    """Delivery of explicit artboards to explicit absolute paths as background jobs (API-017).

    The capture is taken at submit; rendering and publication run on the desktop's output thread. Existing
    files are refused unless ``overwrite=True``. ``wait(job_id)`` polls ``connection.jobs``; ``cancel`` stops it.
    """

    def __init__(self, connection):
        self.connection = connection

    def _submit(self, kind, artboard, path, params, overwrite, dry_run, setting, expected, fields):
        options = {name: fields.pop(name) for name in ("operation_id", "wait", "timeout") if name in fields}
        params.update(kind=kind, artboard=artboard, path=os.fspath(path), overwrite=overwrite,
                      expected=expected if expected is not None else self.connection.call("document")["state"])
        params.update(_fields(_EXPORT_FIELDS, fields))
        if setting is not None:
            params["setting"] = setting
        if dry_run:
            params["dry_run"] = True
        return self.connection.mutate("export", {k: v for k, v in params.items() if v is not None}, **options)

    def still(self, artboard: str, path, *, frame: int | None = None, setting: str | None = None,
              overwrite: bool = False, dry_run: bool = False, expected: dict | None = None, **fields):
        """One PNG/JPEG/TIFF/EXR/SVG/PDF file at ``path`` (format from ``format=`` or the extension) at
        ``frame`` (default: the playhead). Returns ``job_id`` (or the preflight with ``dry_run=True``). On a Material
        artboard ``channels`` (``"all"`` or names; default the render setting's) writes one file per channel, named
        by ``{channel}`` in ``path`` or, for several, an appended ``_<channel>``."""
        return self._submit("still", artboard, path, {"frame": frame}, overwrite, dry_run, setting, expected, fields)

    def sequence(self, artboard: str, prefix, start: int | None = None, end: int | None = None, *, step: int = 1,
                 setting: str | None = None, overwrite: bool = False, dry_run: bool = False,
                 expected: dict | None = None, **fields):
        """Numbered files ``<prefix>_0001.<ext>`` for ``start..end`` by ``step`` (default: the scene range)."""
        return self._submit("sequence", artboard, prefix, {"start": start, "end": end, "step": step}, overwrite,
                            dry_run, setting, expected, fields)

    def video(self, artboard: str, path, start: int | None = None, end: int | None = None, *,
              setting: str | None = None, overwrite: bool = False, dry_run: bool = False,
              expected: dict | None = None, **fields):
        """One AV1 ``.webm``/``.mp4`` file for ``start..end`` (default: the scene range)."""
        return self._submit("video", artboard, path, {"start": start, "end": end}, overwrite, dry_run, setting,
                            expected, fields)

    def lottie(self, artboard: str, path, *, overwrite: bool = False, dry_run: bool = False,
               expected: dict | None = None, **options):
        """Lottie ``.json`` with embedded image assets over the artboard's scene range."""
        return self._submit("lottie", artboard, path, {}, overwrite, dry_run, None, expected, options)

    def game_character(self, character: str, folder=None, *, overwrite: bool = False, dry_run: bool = False,
                       exclude: list[str] | None = None, json: bool = True, binary: bool = True,
                       check: bool = False, preview: bool = False, fit: bool = True,
                       preview_blend: dict | None = None, preview_skin: str | None = None,
                       expected: dict | None = None, **options):
        """Game Character export (GAME-004): ``<name>.vchar.json``, the binary ``<name>.vchar`` (GAME-007) and the
        atlas pages ``<name>@<scale>x_<n>.png`` (GAME-044: one set per Size, more pages past the Page Size, named
        after the Shared Atlas when set, whose partners' files are written too) of the defined character
        ``character`` (its root's id) in the existing ``folder``; the job's ``files`` lists every file; ``json`` or
        ``binary`` False leaves that file out. The receipt's ``report`` holds the rows (``id``, ``object``,
        ``name``, ``feature``, ``status`` live/converted/baked/refused/not_in_output, ``reason``, ``excluded``);
        Refused rows block unless their ids are in ``exclude``. ``dry_run`` (the preflight) needs no folder; with
        ``check`` it runs the export as a job that writes nothing, whose result holds ``conformance`` (the
        runtime's pose against Vecto at every Action frame). A finished export's result also holds it. GAME-041:
        with ``check``, ``preview`` adds ``preview`` to the result: the drift the Game Preview shows (``tolerance``
        and per data set ``mode`` its ``actions``: ``name``, ``frames``, ``frame_rate``, ``loop``, ``largest`` and
        per frame ``frame_drift``, each ``{drift, frame, part, point}`` or None); ``fit`` False skips the
        corrections fit, as the Game Preview's own export does. GAME-042: with ``preview``, ``preview_blend``
        ``{"from": name, "to": name, "mix": seconds (0 to 2, default 0.2), "frame": n (optional)}`` adds
        ``preview["blend"]``: the Game Preview's blend posed by the runtime's mixer (``to`` queued after one cycle
        of ``from``) with ``frames``, ``frame_rate``, ``switch_frame``, ``crossfade_end``, ``loop``, ``crossfade``
        (``compared``, ``failure``) and per data set ``mode`` its ``frames``: ``frame``, ``share`` (of ``to``),
        ``crossfade`` and ``drift`` (``{drift, frame, part, point}`` or None; Vecto's own crossfade inside it).
        PREVIEW-POLISH: with ``preview``, ``preview_skin`` (a Skin name, ``""`` for None) measures the preview
        with that Skin as Active Skin, as the Game Preview's Skin does; the document is unchanged."""
        params = {"kind": "game_character", "character": character, "overwrite": overwrite, "json": json,
                  "binary": binary,
                  "expected": expected if expected is not None else self.connection.call("document")["state"]}
        if folder is not None:
            params["path"] = os.fspath(folder)
        if exclude:
            params["exclude"] = list(exclude)
        if dry_run:
            params["dry_run"] = True
            if check:
                params["check"] = True
                if preview:
                    params["preview"] = True
                    if preview_blend is not None:  # GAME-042
                        params["preview_blend"] = dict(preview_blend)
                    if preview_skin is not None:  # PREVIEW-POLISH
                        params["preview_skin"] = str(preview_skin)
                if not fit:
                    params["fit"] = False
        return self.connection.mutate("export", params, **options)

    def preflight(self, kind: str, artboard: str, path, **params):
        """Resolved format, size, frames and destinations, and refusals, without capturing or writing."""
        method = {"still": self.still, "sequence": self.sequence, "video": self.video, "lottie": self.lottie}[kind]
        return method(artboard, path, dry_run=True, **params)

    def status(self, job_id: str):
        return self.connection.call("job", {"job_id": job_id})

    def cancel(self, job_id: str, **options):
        return self.connection.mutate("job_cancel", {"job_id": job_id}, **options)

    def wait(self, job_id: str, *, timeout: float = 120, interval: float = 0.1):
        """Poll until the job is completed, failed or cancelled; raises ``TimeoutError`` otherwise."""
        deadline = time.monotonic() + timeout
        while True:
            result = self.status(job_id)
            if result["status"] in ("completed", "failed", "cancelled"):
                return result
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Export {job_id} is still {result['status']}; query the same job ID")
            time.sleep(interval)
