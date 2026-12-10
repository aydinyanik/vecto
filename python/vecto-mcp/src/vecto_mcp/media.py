"""API-018/API-035 images, media, glTF scene, Gaussian Splat and Alembic tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    def media():
        return attached().document.media

    @server.tool(annotations=read)
    def vecto_recording_status() -> dict:
        """Desktop recorder state and Wayland cursor/click/shortcut capabilities; never starts capture."""
        return invoke(media().recording_status)

    @server.tool(annotations=edit)
    def vecto_recording(action: str, fps: int = 30, include_cursor: bool = False,
                        source_type: str = "window", region: dict | None = None,
                        cursor_mode: str | None = None, window_size: dict | None = None,
                        hide_title_bar: bool = False, path: str | None = None) -> dict:
        """Start/stop/save/discard a Wayland recording through the desktop controls.
        Start requires the user's portal source/permission choice. Poll vecto_recording_status.
        Save needs an absolute .vecto-take destination and imports the finalized video; discard
        deletes the unsaved take. Metadata records an editable cursor and clicks inside Vecto. Region is monitor logical
        x/y/width/height; window_size is KDE client pixel width/height. cursor_mode must agree
        with include_cursor (metadata/false, embedded/true). Window changes require a unique
        KWin application identity. The portal binds the preferred Ctrl+Shift+F12 stop shortcut."""
        return invoke(media().recording, action, fps=fps, include_cursor=include_cursor,
                      source_type=source_type, region=region, cursor_mode=cursor_mode,
                      window_size=window_size, hide_title_bar=hide_title_bar, path=path)

    @server.tool(annotations=read)
    def vecto_media_describe(targets: list[str] | None = None) -> dict:
        """Media objects (explicit targets, else the first 64): kind image|video|audio|scene|scan|alembic|splat, source
        {path, embedded, exists, layer}, authored size, decoded native pixel size, input_space, alpha, interpretation,
        status ready|pending|error, video {duration, fps, start, in, out, has_audio}, audio {pending, error},
        scene (glTF: authored scene/clip/imported_camera/trim/speed; source scenes, clips {name, start, end},
        cameras, counts, dependencies, warnings), alembic (ABC Reference: start/end seconds, camera/xform proxies),
        splat (Gaussian Splat: count, sh_degree, lobes, antialiased, robust_minimum/robust_maximum object-space
        bounds, loaded). Splat
        settings are ordinary splat.* properties (vecto_properties_*), including relighting by the Area Lights of its
        3D Layer (splat.light_response 0-100, 0 = as captured; splat.delight; splat.captured_specular; splat.normals
        0 Fast / 1 Exact, which Offset follows too; an approximation; splat.cast_shadows and splat.receive_shadows
        booleans, only while light_response > 0: self-shadowing and shadows on the layer's Shadow Catchers and models); its Fields list (targets splat.opacity,
        splat.size, splat.offset) uses the Fields tools (vecto_field_assign etc.) with the splat as owner, and an Object Emitter with
        particles3d.object_emit "splats" births one particle per splat (look_shape "splat" draws them)."""
        return invoke(media().describe, targets)

    @server.tool(annotations=read)
    def vecto_media_scan_defects(targets: list[str]) -> dict:
        """NaN Cleanup's Scan Frames: decode every not yet checked frame of each target image sequence and return
        scanned (frames decoded) and per target defects {current, frames [{frame, pixels}], unchecked, repaired}.
        vecto_media_describe reports the same defects field. Repair them with the nan_cleanup FX (vecto_effect_add,
        properties nan_cleanup.method neighbors|frames|color, nan_cleanup.color). Read-only; blocks until done."""
        return invoke(media().scan_defects, targets)

    @server.tool(annotations=edit)
    def vecto_media_place(files: list[str], expected: dict, mode: str = "normal", references: list[str] | None = None,
                          primary: str | None = None, animation: str = "preserve_current", reference: bool = False,
                          name: str | None = None, dry_run: bool = False,
                          operation_id: str | None = None) -> dict:
        """Place absolute, normalized file paths as File › Place does: 1-16 still images (.png .jpg .jpeg .exr .tga
        .dds .tif .tiff), video (.webm .mp4 .mov .mkv ...), audio (.wav .flac .ogg .opus ...) glTF scenes
        (.gltf .glb; KHR_gaussian_splatting primitives become Gaussian Splat objects under their nodes) and Gaussian Splat
        captures (.ply 3DGS layout: binary or ASCII, SH degree 0-4, spherical-beta lobes, or PlayCanvas compressed; .spz v1-4; .splat;
        joins or creates a 3D Layer) in one undo step, or exactly one .svg/.psd/.psb document (Import SVG / Place Photoshop Layers) or .abc archive
        (Import Alembic: an ABC Reference with camera proxies). mode normal (active artboard, no
        references), child, parent (wrap) or sibling with explicit references. reference=true is Place Reference.
        A multichannel .exr with light passes (AOVs) is placed as a Render Passes group whose light passes add up
        to the beauty, color filter sub-groups, the render alpha as a Premultiplied content Mask and hidden utility
        passes (not with reference=true); vecto_media_single_pass turns it back into one image.
        Only the named files are read (SVG linking other files is refused; glTF buffers/textures must lie in the
        scene's folder or below). Waits up to 120 s for the preparation
        job and returns its receipt (created, placements, history, state); otherwise poll job_id with vecto_job."""
        return invoke(media().place, files, mode=mode, references=references, primary=primary, animation=animation,
                      reference=reference, name=name, dry_run=dry_run, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_media_relink(targets: list[str], expected: dict, path: str | None = None, dry_run: bool = False,
                           operation_id: str | None = None) -> dict:
        """Relink every target image/video/audio/glTF scene/Gaussian Splat/ABC Reference to one absolute file of the
        same family (.gltf/.glb for scenes, .ply/.spz/.splat for Gaussian Splats, .abc for ABC References) and accept its content (path given), or reread each target's
        current source (Update Image / Reload, path omitted). One undo step; waits for the job."""
        if path is None:
            return invoke(media().update, targets, expected=expected, operation_id=operation_id)
        return invoke(media().relink, targets, path, dry_run=dry_run, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_media_interpret(targets: list[str], expected: dict, input_space: str | None = None,
                              alpha: str | None = None, pass_name: str | None = None,
                              sequence_rate: float | None = None, missing_frames: str | None = None,
                              operation_id: str | None = None) -> dict:
        """Set still images' Interpretation (input_space: automatic|srgb|linear_srgb), Alpha (automatic|straight|
        premultiplied|ignore; automatic follows the file, premultiplied keeps zero-alpha
        light, ignore drops alpha) and/or EXR render pass (pass_name: one of vecto_media_describe's passes).
        An image sequence takes pass_name, sequence_rate (1-240 frames per second) and missing_frames
        (hold|transparent|error). Re-decodes each accepted source; one undo step; waits for the job."""
        return invoke(media().interpret, targets, input_space=input_space, alpha=alpha, pass_name=pass_name,
                      sequence_rate=sequence_rate, missing_frames=missing_frames,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_media_single_pass(targets: list[str], expected: dict, pass_name: str | None = None,
                                operation_id: str | None = None) -> dict:
        """Beauty Pass Only: replace each Render Passes group (a placed multichannel EXR) with one image of its
        beauty pass, or pass_name (one of vecto_media_describe's passes on its images), keeping the group's place,
        transform, opacity, blend mode and visibility. One undo step; changed lists the images."""
        return invoke(media().single_pass, targets, pass_name=pass_name, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_media_single_frame(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Single Frame: each target image sequence (a numbered EXR clip), or sequence image of a target group,
        becomes a still of the frame at the playhead, keeping its pass. One undo step; waits for the job."""
        return invoke(media().single_frame, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_media_reset_size(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Reset Image to Native Size on explicit still/video targets whose decoded pixels are available."""
        return invoke(media().reset_native_size, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_splat_points_status(target: str) -> dict:
        """One Gaussian Splat's point selection and Mesh job (Point Cloud > Mesh): selected (point count), running
        (a mesh is being built or waits to be placed), message (the stage, then the result or failure) and
        fraction. Read-only."""
        return invoke(media().mesh_status, target)

    @server.tool(annotations=edit)
    def vecto_splat_points(action: str, target: str, expected: dict, points: list[int] | None = None,
                           box: dict | None = None, mode: str = "replace", all: bool = False, wait: bool = True,
                           operation_id: str | None = None) -> dict:
        """The points of one Gaussian Splat (target), e.g. a Dense Point Cloud's "Point Cloud". action select:
        exactly one of points (at most 1024 indices into the shown capture per call) or box {minimum [x, y, z],
        maximum [x, y, z]} in the object's own space, with mode replace | add | toggle; returns selected (session
        state, no undo step). action clear: ends the point selection. action delete: Delete Points, one undo step
        (refused without a selection or when every point is selected). action mesh: a surface from the selected
        points, or from all shown points when none is selected or all=true (Mesh All), written as a .glb into the saved document's Bakes
        folder and placed as the glTF reference "Mesh" in one Mesh Points step, as a desktop job whose receipt names
        the object in created (wait=false returns job_id at once: poll vecto_job; vecto_job_cancel is Stop). action
        stop: the inspector's Stop, nothing is placed."""
        if action == "select":
            return invoke(media().select_points, target, points, box, mode, expected=expected,
                          operation_id=operation_id)
        if action == "clear":
            return invoke(media().clear_point_selection, target, expected=expected, operation_id=operation_id)
        if action == "delete":
            return invoke(media().delete_points, target, expected=expected, operation_id=operation_id)
        if action == "mesh":
            return invoke(media().mesh_points, target, all=all, wait=wait, expected=expected,
                          operation_id=operation_id)
        if action == "stop":
            return invoke(media().stop_mesh, target, expected=expected, operation_id=operation_id)
        return {"status": "error", "error": {"code": "invalid_request",
                                             "message": "action is select, clear, delete, mesh or stop"}}
