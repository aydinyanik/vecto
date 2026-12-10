"""Images, media, glTF scenes and Alembic references through the desktop's own Place, Import Alembic, Relink and
Reset commands (API-018, API-035)."""
import os
import time


class Media:
    """Place, import, relink and describe media from explicit absolute file paths (API-018).

    ``place`` accepts still images (``.png .jpg .jpeg .exr .tga .dds .tif .tiff``), video (``.webm .mp4 .mov ...``), audio
    (``.wav .flac .ogg .opus ...``) and glTF scenes (``.gltf .glb``, API-035) in one ``Place`` undo step, or exactly
    one ``.svg`` / ``.psd`` / ``.psb`` document as ``Import SVG`` / ``Place Photoshop Layers``, or one ``.abc``
    archive as ``Import Alembic`` (an ABC Reference with its camera/transform proxies). Insertion follows the
    creation modes (``"normal"`` on the active artboard, ``"child"``, ``"parent"``, ``"sibling"`` with explicit
    ``references``).
    Preparation runs on the desktop's worker as a job; by default the call waits and returns the commit receipt
    (``created``, ``placements``, ``history``, ``state``) and raises ``VectoError`` when the job fails. Only the
    named files are read: SVG that links other files is refused; a glTF scene may read buffers and textures only in
    its own folder or below it. Refusals change nothing.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def describe(self, targets: list[str] | None = None):
        """Per media object: ``kind`` (image|video|audio|scene|scan|alembic), ``source`` (path, embedded, exists,
        layer), ``pass`` and, for a multichannel EXR, ``passes`` (``name``, ``channels``, ``kind``
        beauty|light|color_filter|utility), authored ``size``, decoded ``native`` pixel size, ``input_space``, ``alpha``, ``interpretation``, ``status``
        (ready|pending|error), ``video`` (duration, fps, start, in, out, has_audio), ``audio``, ``scene`` (glTF:
        authored scene/clip/camera/trim/speed and the loaded source's scenes, clips with their time range, cameras,
        counts, dependencies, warnings) and ``alembic`` (ABC References: fingerprint, start/end seconds, camera and
        transform proxies). Without targets, the first 64 media objects. Side-effect free."""
        return self.connection.call("media_describe", {"targets": list(targets)} if targets else {})

    def scan_defects(self, targets: list[str]):
        """NaN Cleanup's Scan Frames: decode every frame of each target image sequence not checked yet and return
        ``scanned`` (frames decoded) and per target ``defects``: ``current`` (NaN/Inf pixels of the frame shown now),
        ``frames`` (``frame`` file number and ``pixels``), ``unchecked`` and ``repaired`` (an enabled NaN Cleanup is
        on it). Read-only; blocks until the scan ends."""
        return self.connection.call("media_scan_defects", {"targets": list(targets)})

    def _job(self, method, params, wait, timeout, options):
        submitted = self.connection.mutate(method, params, **options)
        if not wait or params.get("dry_run") or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def place(self, files, *, mode: str = "normal", references: list[str] | None = None, primary: str | None = None,
              animation: str = "preserve_current", reference: bool = False, name: str | None = None,
              dry_run: bool = False, wait: bool = True, timeout: float = 120,
              expected: dict | None = None, **options):
        """Place absolute ``files`` (a path or a list). ``reference=True`` is Place Reference; ``name`` names
        the placed media. A multichannel ``.exr`` with light passes is placed as a Render Passes group whose
        light passes add up to the beauty, with color filter sub-groups, the render's alpha as a Premultiplied
        content Mask and hidden utility passes (not with ``reference``). A ``.exr`` among numbered frames places
        the whole sequence as one clip at the document's frame rate, one view per pass on its shared frames
        (not with ``reference``). ``dry_run=True`` validates and returns the plan without a job."""
        files = [files] if isinstance(files, (str, os.PathLike)) else list(files)
        params = {"files": [os.fspath(f) for f in files], "mode": mode, "references": list(references or []),
                  "primary": primary, "animation": animation, "reference": reference, "expected": self._state(expected)}
        if name is not None:
            params["name"] = name
        if dry_run:
            params["dry_run"] = True
        return self._job("media_place", params, wait, timeout, options)

    def relink(self, targets: list[str], path, *, dry_run: bool = False, wait: bool = True, timeout: float = 120,
               expected: dict | None = None, **options):
        """Point every target's source at ``path`` and accept its content (the inspector's Relink). glTF scenes take
        a ``.gltf``/``.glb``; ABC References take an ``.abc`` (Relink Alembic)."""
        params = {"kind": "relink", "targets": list(targets), "path": os.fspath(path), "expected": self._state(expected)}
        if dry_run:
            params["dry_run"] = True
        return self._job("media_relink", params, wait, timeout, options)

    def update(self, targets: list[str], *, wait: bool = True, timeout: float = 120, expected: dict | None = None,
               **options):
        """Reread each target's current source file (Update Image; Reload for ABC References)."""
        params = {"kind": "update", "targets": list(targets), "expected": self._state(expected)}
        return self._job("media_relink", params, wait, timeout, options)

    def single_frame(self, targets: list[str], *, wait: bool = True, timeout: float = 120,
                     expected: dict | None = None, **options):
        """Single Frame: each target image sequence, or sequence image of a target group, becomes a still of
        the frame at the playhead, keeping its pass. One undo step."""
        params = {"targets": list(targets), "expected": self._state(expected)}
        return self._job("media_single_frame", params, wait, timeout, options)

    def interpret(self, targets: list[str], *, input_space: str | None = None, alpha: str | None = None,
                  pass_name: str | None = None, sequence_rate: float | None = None,
                  missing_frames: str | None = None, wait: bool = True, timeout: float = 120,
                  expected: dict | None = None, **options):
        """The inspector's Interpretation section on still images: ``input_space`` (automatic|srgb|linear_srgb),
        ``alpha`` (automatic|straight|premultiplied|ignore) and/or ``pass_name``, a render pass (AOV) stored in
        each target's multichannel EXR (``describe()``'s ``passes``). Automatic alpha follows the file
        (PNG/PSD straight, EXR premultiplied); premultiplied keeps zero-alpha light; ignore drops alpha and keeps all
        stored color. On an image sequence: ``pass_name``, ``sequence_rate`` (1-240 frames per second) and
        ``missing_frames`` (hold|transparent|error). Re-decodes the accepted source; one undo step."""
        params = {"targets": list(targets), "expected": self._state(expected)}
        if sequence_rate is not None:
            params["sequence_rate"] = sequence_rate
        if missing_frames is not None:
            params["missing_frames"] = missing_frames
        if input_space is not None:
            params["input_space"] = input_space
        if alpha is not None:
            params["alpha"] = alpha
        if pass_name is not None:
            params["pass_name"] = pass_name
        return self._job("media_interpret", params, wait, timeout, options)

    def single_pass(self, targets: list[str], *, pass_name: str | None = None, expected: dict | None = None,
                    **options):
        """Beauty Pass Only on Render Passes groups: each becomes one image of its EXR's beauty pass (or
        ``pass_name``) at the group's place, transform, opacity, blend mode and visibility; one undo step.
        ``changed`` lists the images."""
        params = {"targets": list(targets), "expected": self._state(expected)}
        if pass_name is not None:
            params["pass_name"] = pass_name
        return self.connection.mutate("media_single_pass", params, **options)

    def reset_native_size(self, targets: list[str], *, expected: dict | None = None, **options):
        """Reset Image to Native Size: the decoded pixel size, one undo step."""
        return self.connection.mutate("media_reset_size", {"targets": list(targets), "expected": self._state(expected)},
                                      **options)

    # Point Cloud > Mesh: the points of one Gaussian Splat (``target``), through the canvas marquee's selection,
    # the Delete key's Delete Points and the inspector's Mesh / Stop button.
    def _splat_points(self, action, target, expected, options, **params):
        params = {key: value for key, value in params.items() if value is not None}
        params.update(target=target, action=action, expected=self._state(expected))
        return self.connection.mutate("splat_points", params, **options)

    def mesh_status(self, target: str):
        """A Gaussian Splat's ``selected`` point count and its Mesh job: ``running`` (built, or written and waiting
        to be placed), ``message`` (the stage, then the result or failure) and ``fraction``. Side-effect free."""
        return self.connection.call("splat_points", {"target": target, "action": "status"})

    def select_points(self, target: str, points=None, box=None, mode: str = "replace", *,
                      expected: dict | None = None, **options):
        """Select points of a Gaussian Splat: exactly one of ``points`` (at most 1024 indices into the capture it
        shows per call) or ``box`` (``{"minimum": [x, y, z], "maximum": [x, y, z]}`` or a ``(minimum, maximum)`` pair,
        in the object's own space like its crop box). ``mode`` ``replace``, ``add`` or ``toggle`` (adds the points,
        or removes them when every one is already selected). The selection is session state: no undo step. Returns
        the ``selected`` count."""
        if box is not None and not isinstance(box, dict):
            minimum, maximum = box
            box = {"minimum": list(minimum), "maximum": list(maximum)}
        if points is not None:
            points = [int(point) for point in points]
        return self._splat_points("select", target, expected, options, mode=mode, points=points, box=box)

    def clear_point_selection(self, target: str, *, expected: dict | None = None, **options):
        """End a Gaussian Splat's point selection (no undo step)."""
        return self._splat_points("clear", target, expected, options)

    def delete_points(self, target: str, *, expected: dict | None = None, **options):
        """Delete Points: the selected points of a Gaussian Splat join its deleted set in one undo step (the linked
        file is not changed). Refused without a selection or when every point is selected."""
        return self._splat_points("delete", target, expected, options)

    def mesh_points(self, target: str, *, all: bool = False, wait: bool = True, timeout: float = 600,
                    expected: dict | None = None, **options):
        """Mesh as a job: a surface reconstructed from the selected points of a Gaussian Splat, or from all the
        points it shows when none is selected or ``all`` is set (the bar's Mesh All), written as a ``.glb`` into the saved document's Bakes folder and
        placed as the glTF reference "Mesh" on the splat's points (one ``Mesh Points`` step; its receipt names the
        object in ``created``). Needs a saved document; one Mesh job at a time. With ``wait`` returns the job's
        final receipt; ``cancel`` or ``stop_mesh`` is the inspector's Stop (nothing is placed)."""
        submitted = self._splat_points("mesh", target, expected, options, all=all or None)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def stop_mesh(self, target: str, *, expected: dict | None = None, **options):
        """The inspector's Stop for a Gaussian Splat's Mesh job: nothing is placed. Does nothing when no mesh of
        the target is being built."""
        return self._splat_points("stop", target, expected, options)

    def recording_status(self):
        """State/capabilities of the desktop recorder; no capture is started."""
        return self.connection.call("recording_status")

    def recording(self, action: str, *, fps: int = 30, include_cursor: bool = False,
                  source_type: str = "window", region: dict | None = None,
                  cursor_mode: str | None = None, window_size: dict | None = None,
                  hide_title_bar: bool = False, path: str | None = None, **options):
        """Wayland recorder: start opens the desktop permission chooser; stop finalizes for review;
        save publishes to an absolute .vecto-take path and imports through the desktop; discard
        removes the unsaved take. Poll recording_status for completion. Region is a monitor rectangle in compositor logical x/y/width/height. Cursor mode is
        metadata (include_cursor=False) or embedded (True). Clicks are inside Vecto only.
        window_size is KDE client pixel width/height; hide_title_bar requires KWin and a
        uniquely identified shared application window. No unattended consent."""
        params = {"action": action}
        if action == "start":
            params.update(fps=fps, include_cursor=include_cursor, source_type=source_type,
                          cursor_mode=cursor_mode or ("embedded" if include_cursor else "metadata"),
                          hide_title_bar=hide_title_bar)
            if region is not None:
                params["region"] = dict(region)
            if window_size is not None:
                params["window_size"] = dict(window_size)
        if path is not None:
            params["path"] = os.fspath(path)
        return self.connection.mutate("recording_control", params, **options)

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
                raise TimeoutError(f"Media job {job_id} is still {result['status']}; query the same job ID")
            time.sleep(interval)
