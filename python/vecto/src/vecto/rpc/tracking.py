"""Motion Trackers, point tracks, tracking runs and track followers through the desktop's own tracking commands
(API-028)."""
import time

from .tracking_solve import TrackingSolve


class Tracking(TrackingSolve):
    """Motion tracking on explicit IDs (API-028).

    A Motion Tracker is a child of its video footage; its tracks are data inside it (stable IDs from ``describe``),
    positioned in source pixels. Each edit is one desktop command and one undo step (``history``); refusals change
    nothing; the caller's selection never changes except by ``create``, which selects the new tracker as the desktop
    does. ``track`` runs point tracking over an explicit frame range as a desktop job; the desktop accepts the finished
    run (or, after ``cancel`` — the desktop's Stop — the tracked prefix) as one ``Accept Point Tracking`` step.
    Explicit-frame keys on ``tracking.track.<id>.enabled`` / ``.attach.x|y`` go through ``document.timeline``.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def _edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("tracking_edit", params, **options)

    def describe(self, targets: list[str] | None = None):
        """``trackers`` (``id``, ``footage``, ``source {width, height}``, ``status``, ``tracks``: ``id``, ``name``,
        ``kind``, ``enabled``, ``locked``, ``key_smooth``, ``pattern``/``search`` half extents, ``attach``, ``seed``,
        ``keys``, ``coverage {valid, lost, first_pts, last_pts, mean_error}``) of explicit trackers or footage, else of
        every tracker (≤ 16). Side-effect free."""
        return self.connection.call("tracking_describe", {"targets": list(targets)} if targets else {})

    def samples(self, tracker: str, track: str, first: int, last: int):
        """A track's tracked source-pixel position per timeline frame ``first..last`` (≤ 240 frames); ``x``/``y`` are
        null where the footage is not shown or no valid sample exists."""
        return self.connection.call("tracking_samples", {"tracker": tracker, "track": track, "first": first,
                                                         "last": last})

    def create(self, footage: str, *, expected: dict | None = None, **options):
        """Create Motion Tracker as a child of video ``footage`` (an existing one is reported unchanged)."""
        return self._edit("create", {"footage": footage}, expected, options)

    def add_track(self, tracker: str, x: float, y: float, *, frame: int, expected: dict | None = None, **options):
        """Add Tracking Point at source pixel ``(x, y)`` on the frame the footage shows at timeline ``frame``;
        ``created[0]`` is the new track."""
        return self._edit("add_track", {"tracker": tracker, "frame": frame, "x": x, "y": y}, expected, options)

    def remove_tracks(self, tracker: str, tracks: list[str], *, expected: dict | None = None, **options):
        return self._edit("remove_tracks", {"tracker": tracker, "tracks": list(tracks)}, expected, options)

    def rename_tracks(self, tracker: str, tracks: list[str], name: str, *, expected: dict | None = None, **options):
        """One track takes ``name``; several take ``name 1..N``."""
        return self._edit("rename_tracks", {"tracker": tracker, "tracks": list(tracks), "name": name}, expected,
                          options)

    def set_tracks(self, tracker: str, tracks: list[str], values: dict, *, expected: dict | None = None, **options):
        """``enabled`` / ``locked`` (Boolean), ``key_smooth`` (0–30), ``pattern_x|y`` / ``search_x|y`` (half extents,
        source px), ``attach_x|y`` in one step. ``enabled`` and ``attach_*`` key the playhead when animated or under
        Auto Key."""
        return self._edit("track_values", {"tracker": tracker, "tracks": list(tracks), "values": dict(values)},
                          expected, options)

    def bind(self, tracker: str, tracks: list[str], targets: list[str], *, constraint: str = "track",
             expected: dict | None = None, **options):
        """A Track tag (``constraint="track"``: following the tracks, holding the current pose) or a Landmark tag
        (``"landmark"``, API-045: a 3-D owner on the tracks' solved landmarks) on each target object; ``created``
        lists the tags."""
        params = {"tracker": tracker, "tracks": list(tracks), "targets": list(targets)}
        if constraint != "track":
            params["constraint"] = constraint
        return self._edit("bind", params, expected, options)

    def create_nulls(self, tracker: str, tracks: list[str], *, expected: dict | None = None, **options):
        """Create Null: one Null per track under the tracker with a Track tag; ``created`` lists the Nulls."""
        return self._edit("create_nulls", {"tracker": tracker, "tracks": list(tracks)}, expected, options)

    def stabilize(self, tracker: str, tracks: list[str], *, expected: dict | None = None, **options):
        """Stabilize: the footage gets (or extends) a Stabilize tag following the tracks."""
        return self._edit("stabilize", {"tracker": tracker, "tracks": list(tracks)}, expected, options)

    def track(self, tracker: str, first: int, last: int, *, tracks: list[str] | None = None, wait: bool = True,
              timeout: float = 120, expected: dict | None = None, **options):
        """Track Forward (``last >= first``) or Backward from timeline frame ``first`` to ``last`` (inside the playback
        range, ≤ 3600 frames) as a job. ``tracks`` default to every unlocked track enabled at ``first``. With ``wait``
        returns the job's final receipt."""
        params = {"tracker": tracker, "first": first, "last": last, "expected": self._state(expected)}
        if tracks:
            params["tracks"] = list(tracks)
        submitted = self.connection.mutate("tracking_track", params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def status(self, job_id: str):
        return self.connection.call("job", {"job_id": job_id})

    def cancel(self, job_id: str, **options):
        """The desktop's Stop: the valid tracked prefix is kept."""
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
                raise TimeoutError(f"Tracking job {job_id} is still {result['status']}; query the same job ID")
            time.sleep(interval)
