"""Markers, clip timing, audio output, exposure sheets and OpenTimelineIO through the desktop's own editorial
commands (API-024)."""
import os
import time


class Editorial:
    """Editorial edits on explicit IDs and explicit absolute file paths (API-024).

    Markers live on the active artboard (frames at its fps; ``duration`` 0 is a bookmark). Clip times are seconds:
    ``start`` (scene time), ``in``/``out`` (source time), as ``describe`` and ``media.describe`` report them. Each
    edit records one undo step (``history``); refusals change nothing; the selection never changes except by
    ``import_otio``, which activates the new artboard and selects its first clip as File › Import OpenTimelineIO does.
    OTIO import/export run as desktop jobs; by default the call waits and raises ``VectoError`` when the job fails.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def _edit(self, kind, params, expected, options):
        params = {key: value for key, value in params.items() if value is not None}
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("editorial_edit", params, **options)

    def describe(self, artboards: list[str] | None = None):
        """Per artboard (default: the active one): ``fps``, ``playback``, imported ``editorial`` container, ``markers``
        ``{id, name, color, frame, duration, start_seconds, duration_seconds}``, ``clips`` (video/audio items with
        ``start``, ``in``, ``out``, ``end``, ``source_duration``, ``retime {mode, speed}``, ``audio {gain, muted}``,
        OTIO ``editorial`` data, ``locked``) and ``audio_output {limiter, ceiling, keyed}``. Side-effect free."""
        return self.connection.call("editorial_describe", {"artboards": list(artboards)} if artboards else {})

    def set_marker(self, frame: int | None = None, *, marker: str | None = None, name: str | None = None,
                   color: str | None = None, duration: int | None = None, artboard: str | None = None,
                   expected: dict | None = None, **options):
        """Add a marker at ``frame`` (``Add Marker``), or with ``marker`` patch the named fields of an existing one
        (``Edit Marker``). ``color`` is an OTIO colour token (free text, ≤ 128 bytes)."""
        return self._edit("marker_set", {"frame": frame, "marker": marker, "name": name, "color": color,
                                         "duration": duration, "artboard": artboard}, expected, options)

    def delete_marker(self, marker: str, *, artboard: str | None = None, expected: dict | None = None, **options):
        """Delete a marker of the active artboard (``Delete Marker``)."""
        return self._edit("marker_delete", {"marker": marker, "artboard": artboard}, expected, options)

    def set_clip_timing(self, edits: list[dict], *, expected: dict | None = None, **options):
        """One ``Edit Clips`` step over ``[{"clip", "start"?, "in"?, "out"?}]`` (absolute seconds, 1–64 clips), as
        the Clips panel and the trim handles edit them. A trim beyond the source range refuses."""
        return self._edit("clip_timing", {"edits": [dict(edit) for edit in edits]}, expected, options)

    def set_retime_mode(self, clips: list[str], mode: str, *, expected: dict | None = None, **options):
        """``"speed"`` or ``"remap"`` (Time Remap adds the identity ``retime.source_time`` curve). No step when
        every clip already has the mode."""
        return self._edit("retime_mode", {"clips": list(clips), "mode": mode}, expected, options)

    def set_audio_output(self, *, limiter: bool | None = None, ceiling: float | None = None,
                         artboard: str | None = None, frame: int | None = None, expected: dict | None = None,
                         **options):
        """Exactly one of the artboard's audio ``limiter`` (Boolean) or ``ceiling`` (-24…0 dB). An enabled track or
        Auto Key keys it at ``frame`` (default the playhead), else the base value changes."""
        return self._edit("audio_output", {"limiter": limiter, "ceiling": ceiling, "artboard": artboard,
                                           "frame": frame}, expected, options)

    def export_exposure_sheet(self, path, *, artboard: str | None = None, overwrite: bool = False,
                              expected: dict | None = None, **options):
        """Write the artboard's Drawing Layer exposure sheet to an absolute ``.csv`` or ``.xdts`` path."""
        return self._edit("exposure_sheet", {"path": os.fspath(path), "artboard": artboard, "overwrite": overwrite},
                          expected, options)

    def _job(self, method, params, wait, timeout, expected, options):
        params["expected"] = self._state(expected)
        submitted = self.connection.mutate(method, params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def import_otio(self, path, *, wait: bool = True, timeout: float = 120, expected: dict | None = None, **options):
        """Import an absolute ``.otio`` file into a new artboard (``Import OpenTimelineIO``). The receipt has the new
        ``artboard``, ``first_clip``, ``selection`` and the preparation ``report``."""
        return self._job("editorial_import", {"path": os.fspath(path)}, wait, timeout, expected, options)

    def export_otio(self, path, *, artboard: str | None = None, overwrite: bool = False, wait: bool = True,
                    timeout: float = 120, expected: dict | None = None, **options):
        """Write the artboard (default: active) as editable OpenTimelineIO to an absolute ``.otio`` path, atomically;
        an existing file is replaced only with ``overwrite=True``."""
        params = {"path": os.fspath(path), "overwrite": overwrite}
        if artboard is not None:
            params["artboard"] = artboard
        return self._job("editorial_export", params, wait, timeout, expected, options)

    def status(self, job_id: str):
        return self.connection.call("job", {"job_id": job_id})

    def cancel(self, job_id: str, **options):
        return self.connection.mutate("job_cancel", {"job_id": job_id}, **options)

    def wait(self, job_id: str, *, timeout: float = 120, interval: float = 0.05, raise_on_failure: bool = False):
        """Poll until the job is completed, failed or cancelled; raises ``TimeoutError`` otherwise."""
        deadline = time.monotonic() + timeout
        while True:
            result = self.status(job_id)
            if result["status"] in ("completed", "failed", "cancelled"):
                if raise_on_failure and result["status"] == "failed":
                    from .client import VectoError  # client imports this module first
                    raise VectoError(result.get("code", "operation_failed"), result.get("message", ""), result)
                return result
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Editorial job {job_id} is still {result['status']}; query the same job ID")
            time.sleep(interval)
