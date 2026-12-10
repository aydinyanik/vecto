"""API-017 output settings and delivery tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    def document():
        return attached().document

    @server.tool(annotations=read)
    def vecto_print_describe() -> dict:
        """Read printer capabilities, media with physical margins, captured job findings and status."""
        return invoke(document().printing.describe)

    @server.tool(annotations=read)
    def vecto_print_refresh() -> dict:
        """Refresh configured CUPS printers asynchronously; poll vecto_print_describe until not busy."""
        return invoke(document().printing.refresh)

    @server.tool(annotations=read)
    def vecto_print_prepare_preset(preset: str, artboards: list[str], overrides: dict | None = None) -> dict:
        """Prepare explicit artboards from a named portable print layout. Presets default to PDF,
        keep physical paper dimensions and exclude device/document identities. Optional overrides
        use ordinary prepare settings; a printer override needs explicit printer and media IDs.
        Does not submit. Poll describe, inspect findings, then explicitly submit."""
        return invoke(document().printing.prepare_preset, preset, artboards, **(overrides or {}))

    @server.tool(annotations=edit)
    def vecto_print_preset(operation: str, name: str | None = None, job: str | None = None,
                           new_name: str | None = None, path: str | None = None) -> dict:
        """Manage portable print layouts: save requires ready/successful job and name; rename or
        duplicate require name/new_name; delete requires a user preset name; export requires name
        and a new absolute .json path; import requires an absolute .json path, optionally a new name.
        Built-ins cannot be renamed/deleted. Imports validate settings and refuse duplicate names.
        Device identities, trays, document IDs and output paths are excluded. Does not print."""
        printing = document().printing
        if operation == "save":
            return invoke(printing.save_preset, job, name)
        if operation == "rename":
            return invoke(printing.rename_preset, name, new_name)
        if operation == "duplicate":
            return invoke(printing.duplicate_preset, name, new_name)
        if operation == "delete":
            return invoke(printing.delete_preset, name)
        if operation == "export":
            return invoke(printing.export_preset, name, path)
        if operation == "import":
            return invoke(printing.import_preset, path, name=name)
        raise ValueError("Unknown print preset operation")

    @server.tool(annotations=read)
    def vecto_print_prepare(artboards: list[str], destination: str = "pdf", media: str = "A4",
                            printer: str | None = None, media_source: str = "auto", media_type: str = "auto",
                            scaling: str = "shrink", percent: float = 100,
                            landscape: bool = False, paper_width_mm: float = 210, paper_height_mm: float = 297,
                            sides: str = "one-sided", copies: int = 1, collate: bool = True, reverse_order: bool = False,
                            auto_rotate: bool = True, grayscale: bool = False,
                            frame: int | None = None, quantities: dict[str, int] | None = None,
                            rows: int = 1, columns: int = 1, gap_x_mm: float = 0, gap_y_mm: float = 0,
                            layout: str = "grid", binding: str = "left", signature_pages: int = 16, creep_mm: float = 0,
                            poster_overlap_mm: float = 5, poster_tiles: list[int] | None = None,
                            margin_mm: float = 0, offset_x_mm: float = 0, offset_y_mm: float = 0,
                            bleed_mm: float = 0, trim_marks: bool = False, mark_offset_mm: float = 2,
                            mark_length_mm: float = 3, mark_width_pt: float = .25) -> dict:
        """Capture and preflight ordered artboards without saving or physical printing. Poll describe for
        ready and inspect findings. Quantities repeat each selected artboard into a rows-by-columns grid.
        Gaps, margins, offsets and bleed are millimetres; mark line weight is points. Mark gap is outside
        scaled bleed. Collate repeats complete sets; false repeats each sheet. Reverse order reverses
        whole sheets before copying, preserving front/back pairs.
        Sides: one-sided|two-sided-long-edge|two-sided-short-edge; odd sets add a blank back.
        PDF media="custom" uses paper_width_mm/paper_height_mm (10–5000 mm each);
        landscape chooses the long edge horizontally, portrait vertically.
        PDF encodes copies; CUPS owns printer duplication.
        layout=booklet uses equal-size pages, two upright slots, left|right binding,
        signatures of 4–64 pages in multiples of four and blank padding. creep_mm
        sets innermost inward compensation. Landscape requires short-edge duplex;
        portrait requires long-edge duplex. Each signature is folded independently.
        layout=paired_cards requires two equal-size artboards, front then back, equal
        quantities and duplex. Back slots reflect the physical flip axis, not artwork.
        layout="poster" tiles at actual/custom scale with physical overlap and assembly labels.
        One-sided output and zero offsets are required. poster_tiles selects one-based resolved
        tiles in assembly order; empty selects all. It does not select source artboards.
        Limits: 2000 items, 32 unique sources, 10000 PDF pages. Scaling: shrink|actual|fit|custom.
        Printer media IDs come from discovery. PDF is RGB; this does not certify production PDF/X."""
        return invoke(document().printing.prepare, artboards, destination=destination, media=media,
                      printer=printer, scaling=scaling, percent=percent, copies=copies,
                      collate=collate, reverse_order=reverse_order, sides=sides,
                      landscape=landscape, paper_width_mm=paper_width_mm, paper_height_mm=paper_height_mm,
                      media_source=media_source, media_type=media_type,
                      auto_rotate=auto_rotate, grayscale=grayscale, frame=frame, quantities=quantities,
                      rows=rows, columns=columns, gap_x_mm=gap_x_mm, gap_y_mm=gap_y_mm,
                      layout=layout, binding=binding, signature_pages=signature_pages, creep_mm=creep_mm,
                      poster_overlap_mm=poster_overlap_mm, poster_tiles=list(poster_tiles or []),
                      margin_mm=margin_mm, offset_x_mm=offset_x_mm, offset_y_mm=offset_y_mm,
                      bleed_mm=bleed_mm, trim_marks=trim_marks, mark_offset_mm=mark_offset_mm,
                      mark_length_mm=mark_length_mm, mark_width_pt=mark_width_pt)

    @server.tool(annotations=edit)
    def vecto_print_submit(job: str, accept_warnings: bool, path: str | None = None) -> dict:
        """Explicitly submit one reviewed, ready capture to its printer or save its PDF to a new absolute
        path. Requires acceptance of that job's findings. Never retry an uncertain submission; inspect
        the CUPS queue. Submitted does not mean physically printed. Artwork remains unchanged."""
        return invoke(document().printing.submit, job, accept_warnings=accept_warnings, path=path)

    @server.tool(annotations=read)
    def vecto_print_prepare_test(job: str, page: int = 0) -> dict:
        """Prepare one copy of the selected captured physical sheet, including its paired
        duplex back. page is a zero-based resolved preview side. Placement, booklet signature
        positions and creep are unchanged. Does not submit; poll, review, then explicitly submit."""
        return invoke(document().printing.prepare_test, job, page)

    @server.tool(annotations=read)
    def vecto_print_status(job: str) -> dict:
        """Refresh device-reported queue status; poll describe for the asynchronous result."""
        return invoke(document().printing.status, job)

    @server.tool(annotations=edit)
    def vecto_print_report(job: str, path: str) -> dict:
        """Export the current job report to a new absolute .json path, including settings,
        resolved sheets, findings, submission state and the exact PDF's SHA-256."""
        return invoke(document().printing.report, job, path)

    @server.tool(annotations=edit)
    def vecto_print_reprint(job: str, accept_warnings: bool, path: str | None = None) -> dict:
        """Explicitly repeat the identical successful retained job, including copies. Retention
        expires ten minutes after capture. Artwork changes do not affect this artifact. Printer
        capabilities and PDF integrity are rechecked. PDF requires a new absolute filename.
        Uncertain submissions cannot be repeated; inspect the physical queue instead."""
        return invoke(document().printing.reprint, job, accept_warnings=accept_warnings, path=path)

    @server.tool(annotations=edit)
    def vecto_print_cancel(job: str) -> dict:
        """Cancel print preparation or request CUPS cancellation. Already printed sheets cannot be recalled."""
        return invoke(document().printing.cancel, job)

    @server.tool(annotations=read)
    def vecto_print_preview(page: int = 0) -> dict:
        """Render a zero-based captured sheet preview; does not save or print."""
        return invoke(document().printing.preview, page)

    @server.tool(annotations=read)
    def vecto_output_describe(artboards: list[str] | None = None) -> dict:
        """Render settings per artboard (settings with values, preset {format, scale, sizing, exact_pixels,
        jpeg_quality, ...}, request {frames, start, end, step, filename, collision, channels}, resolved pixel size),
        each artboard's Material channels (name, interpretation; empty without a Material), the render-settings
        history depth, the desktop's named presets, the output formats and overwrite_sequences_without_asking
        (the project's "Don't ask again" answer to the image-sequence overwrite confirmation)."""
        return invoke(document().output.describe, artboards)

    @server.tool(annotations=read)
    def vecto_output_separations(artboard: str, scale: float | None = None, point: list[float] | None = None,
                                 directory: str | None = None, overwrite: bool = False) -> dict:
        """The Separation panel's plates of an artboard: its PDF page compiled with the active render setting's PDF options
        (an RGB setting previews as CMYK) and separated into plates: Cyan, Magenta, Yellow, Black and each spot
        ink, honoring overprint, knockout and transparency. Returns color, output_condition, width/height,
        plates (name, process, appearance_cmyk, mean_ink and max_ink 0-1), preflight findings and approximations.
        scale is plate pixels per artboard unit (0.05-8, default 1); point [x, y] in board space adds
        ink_at_point per plate and total_ink; directory (an existing absolute folder) writes one grayscale PNG
        per plate (full ink black), refusing existing files unless overwrite. No document change."""
        if point is not None and len(point) != 2:
            raise ValueError("point is [x, y]")
        return invoke(document().output.separations, artboard, scale=scale,
                      point=None if point is None else (point[0], point[1]), directory=directory,
                      overwrite=overwrite)

    @server.tool(annotations=edit)
    def vecto_output_set(artboards: list[str], expected: dict, fields: dict | None = None, setting: str | None = None,
                         preset: str | None = None, operation_id: str | None = None) -> dict:
        """Patch output fields (format png|jpeg|exr|svg|av1|tiff|ffmpeg|pdf, scale, sizing scale|exact_width|
        exact_height, exact_pixels, jpeg_quality, png_compression_level, bit_depth, exr_full_float,
        exr_compression, svg_raster_scale, container webm|mp4, and for raster formats pixel_snap off|groups|objects,
        antialiasing, upscale 1-16, and for PNG sprite_sheet, sprite_columns 0-1024 (0 auto), sprite_padding 0-64)
        and request fields (frames current|timeline|custom,
        start, end, step, collision overwrite|stop|rename|skip (overwrite replaces existing files),
        filename with {artboard} {setting} {channel}, channels "all"
        or a list of Material channel names) onto each artboard's render setting (setting ID,
        else the active one); preset names a desktop named preset applied first. One render-settings history
        entry (vecto_output_history undoes it), not a document undo step."""
        return invoke(document().output.set, artboards, setting=setting, preset=preset, expected=expected,
                      operation_id=operation_id, **(fields or {}))

    @server.tool(annotations=edit)
    def vecto_output_history(direction: str, expected: dict, operation_id: str | None = None) -> dict:
        """Undo or redo ("undo"|"redo") in the Output window's render-settings history."""
        if direction not in ("undo", "redo"):
            raise ValueError("direction must be undo or redo")
        method = document().output.redo if direction == "redo" else document().output.undo
        return invoke(method, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_output_overwrite_without_asking(value: bool, expected: dict, operation_id: str | None = None) -> dict:
        """Set the project's "Don't ask again" answer to the image-sequence overwrite confirmation: true lets
        collision="overwrite" renders replace existing frame files without asking. Saved in the document; one
        document undo step (not render-settings history)."""
        return invoke(document().output.set_overwrite_without_asking, value, expected=expected,
                      operation_id=operation_id)

    def submit(kind, artboard, path, expected, dry_run, overwrite, frame, start, end, step, setting, fields,
               operation_id):
        result = start_export(kind, artboard, path, expected, dry_run, overwrite, frame, start, end, step, setting,
                              fields, operation_id)
        # The native status reports the submission. A client that reads only this must not take it for the export.
        if isinstance(result, dict) and result.get("job_id") and result.get("status") == "completed":
            return {**result, "status": "submitted"}
        return result

    def start_export(kind, artboard, path, expected, dry_run, overwrite, frame, start, end, step, setting, fields,
                     operation_id):
        if kind not in ("still", "sequence", "video", "lottie"):
            raise ValueError("kind must be still, sequence, video or lottie")
        export = document().export
        fields = dict(fields or {})
        if kind == "still":
            return invoke(export.still, artboard, path, frame=frame, setting=setting, overwrite=overwrite,
                          dry_run=dry_run, expected=expected, operation_id=operation_id, **fields)
        if kind == "sequence":
            return invoke(export.sequence, artboard, path, start, end, step=step or 1, setting=setting,
                          overwrite=overwrite, dry_run=dry_run, expected=expected, operation_id=operation_id, **fields)
        if kind == "video":
            return invoke(export.video, artboard, path, start, end, setting=setting, overwrite=overwrite,
                          dry_run=dry_run, expected=expected, operation_id=operation_id, **fields)
        return invoke(export.lottie, artboard, path, overwrite=overwrite, dry_run=dry_run, expected=expected,
                      operation_id=operation_id, **fields)

    @server.tool(annotations=edit)
    def vecto_export(kind: str, artboard: str, path: str, expected: dict, overwrite: bool = False,
                     frame: int | None = None, start: int | None = None, end: int | None = None,
                     step: int | None = None, setting: str | None = None, fields: dict | None = None,
                     operation_id: str | None = None) -> dict:
        """Export one artboard to an absolute path as a background job: kind still (png/jpg/tif/exr/svg/pdf by
        extension or fields.format, at frame or the playhead), sequence (path is a prefix: <prefix>_0001.<ext>, or <prefix>.png plus <prefix>.json frame data with
        fields.sprite_sheet),
        video (AV1 .webm/.mp4) or lottie (.json). fields override output values for this capture only;
        fields.channels ("all" or names, default the render setting's) writes one file per Material channel, named by
        {channel} in path or, for several, an appended _<channel>; Data channels hold their numbers with no color
        transform. Existing
        files are refused unless overwrite. A sequence job renders at most 10000 frames; a video has no such limit.
        Returns status "submitted" and job_id, not a finished export: poll vecto_job until its status is completed,
        failed or cancelled (its progress counts frames for video and files otherwise). Stop with vecto_job_cancel."""
        return submit(kind, artboard, path, expected, False, overwrite, frame, start, end, step, setting, fields,
                      operation_id)

    @server.tool(annotations=read)
    def vecto_export_preflight(kind: str, artboard: str, path: str, expected: dict, overwrite: bool = False,
                               frame: int | None = None, start: int | None = None, end: int | None = None,
                               step: int | None = None, setting: str | None = None, fields: dict | None = None,
                               operation_id: str | None = None) -> dict:
        """The plan of vecto_export (format, pixel size, frames, destinations, replaced files) or its refusal,
        without capturing or writing anything."""
        return submit(kind, artboard, path, expected, True, overwrite, frame, start, end, step, setting, fields,
                      operation_id)

    # GAME-004, GAME-045: a defined character's Game Export settings, preflight and export.
    @server.tool(annotations=edit)
    def vecto_game_character_set(root: str, expected: dict, settings: dict,
                                 operation_id: str | None = None) -> dict:
        """Edit the Game Export settings of a defined character (a Group or Bone with a Character Definition; a
        defined character is the Game Character): settings {output_name (file name stem; empty uses the root's
        name), atlas_scale (0.1-8 atlas pixels per unit), padding (0-64 pixels), deformation (how the game deforms
        Mesh-bound parts: live_mesh, corrections or both), tolerance (0.01-10 px, document pixels: the largest drift a
        Corrections fit aims for; it also sets the Live Mesh render-mesh detail, smaller is denser), sizes (atlas
        sizes written, a list of 0.5, 1 and 2, each a multiple of atlas_scale), page_size (largest atlas page:
        1024, 2048, 4096 or 8192 pixels; more pages when the pictures do not fit), alpha (premultiplied or
        straight; straight adds edge bleed), shared_atlas (characters naming the same shared atlas pack into one
        page set; "" for none)}; missing fields keep their values. An object without a Character Definition is
        refused (invalid_target): define it first with vecto_character_edit action define. Export settings are never
        keyed. One undo step."""
        return invoke(document().characters.game_character, root, settings, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_game_skin(root: str, expected: dict, action: str, skin: str | None = None, name: str | None = None,
                        operation_id: str | None = None) -> dict:
        """Skins of a defined character (GAME-032; a Slot is a Drawing Layer inside the character, its Show drawing
        is its current state): action new (New Skin from Current: records the drawing each Drawing Layer's Show
        drawing picks at the current frame as a Skin named "Skin"; returns its id as skin), rename (skin id, name)
        or delete (skin id; Active Skin keys that chose it then show None). Returns skins ({id, name, entries:
        [{layer, drawing}], summary}) and active_skin. Active Skin is the keyable root property game.active_skin
        (a Skin id, "" for None; Step keys): set or key it with the property and key tools. An object without a
        Character Definition is refused (invalid_target). One undo step."""
        return invoke(document().characters.game_skin, root, action, skin, name, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_game_character_preflight(character: str, expected: dict, exclude: list[str] | None = None,
                                       check: bool = False) -> dict:
        """The Export Game Character report of a defined character (its root's id) without writing anything: report.rows (id, object,
        name, feature, status live/converted/baked/refused/not_in_output, reason, excluded, drift: a row's measured
        largest drift once the export measured it, else null; drift_action and drift_frame: where it is largest, an
        Action name and Action frame, null Action and frame 0 for the rest pose, both null for a test pose of the
        corrections fit), counts, exportable and settings. An excluded row keeps its own status and reason. Refused
        rows block the export unless their id is in exclude. check=true also runs the export without writing files, as a background
        job (job_id; poll vecto_job, whose phase is "fitting" while corrections are fitted; vecto_job_cancel stops
        it): its result's conformance holds the runtime's pose against Vecto at every Action frame (passed, line,
        largest and allowed in px, action, frame, element, quantity, failures, first_failure, error), and its
        corrections (with Deformation corrections or both) the fit: line and per binding drift_max, drift_p95,
        tolerance, reached, problem, part, action, frame, drivers, samples, bytes, seconds, rest_order (a keyed In
        Front leaves corrections in their rest triangle order); conformance is null while
        Refused rows block."""
        return invoke(document().export.game_character, character, None, dry_run=True, exclude=exclude, check=check,
                      expected=expected)

    @server.tool(annotations=read)
    def vecto_game_character_preview(character: str, expected: dict, exclude: list[str] | None = None,
                                     fit: bool = False, action: str | None = None, blend_to: str | None = None,
                                     mix: float = 0.2, frame: int | None = None, skin: str | None = None) -> dict:
        """The drift the Export Game Character window's Game Preview shows (GAME-041) for a defined character (its
        root's id), without writing anything: a background job (job_id; poll vecto_job, vecto_job_cancel stops it)
        whose result's preview holds tolerance (px) and modes: per data set (mode live_mesh or corrections) its
        actions with name, frames, frame_rate, loop, largest (the worst point over the Action) and frame_drift (per
        frame), each point {drift, frame, part, point} or null when nothing is compared. fit=false (default) skips
        the corrections fit as the preview does; fit=true fits them first (seconds to minutes). preview is null
        while Refused rows block. GAME-042 Blend To: action and blend_to (two Action names) add preview.blend:
        action plays one cycle, then the runtime's mixer starts blend_to as a queued Action crossfading over mix
        seconds (0 to 2): frames, frame_rate, switch_frame, crossfade_end, loop, crossfade {compared, failure} and
        per data set mode its frames [{frame, share of blend_to, crossfade, drift}]; frame keeps only that frame.
        skin (a Skin name, "" for None) measures the preview with that Skin as Active Skin, as the preview's Skin
        list does; the document's Active Skin is unchanged."""
        blend = None
        if blend_to is not None:
            blend = {"from": action, "to": blend_to, "mix": mix}
            if frame is not None:
                blend["frame"] = frame
        return invoke(document().export.game_character, character, None, dry_run=True, exclude=exclude, check=True,
                      preview=True, fit=fit, preview_blend=blend, preview_skin=skin, expected=expected)

    @server.tool(annotations=edit)
    def vecto_game_character_export(character: str, folder: str, expected: dict, overwrite: bool = False,
                                    exclude: list[str] | None = None, json: bool = True, binary: bool = True,
                                    operation_id: str | None = None) -> dict:
        """Export Game Character: <name>.vchar.json, the binary <name>.vchar and the atlas pages <name>@<scale>x_<n>.png
        (one set per Size, more pages when the pictures exceed the Page Size) of the defined character into an
        existing absolute folder, as a background job; json or binary false leaves that file out. Returns status
        "submitted" and job_id: poll vecto_job until completed (files lists every written file,
        conformance the runtime check), failed (its report says which rows refused) or cancelled."""
        result = invoke(document().export.game_character, character, folder, overwrite=overwrite, exclude=exclude,
                        json=json, binary=binary, expected=expected, operation_id=operation_id)
        if isinstance(result, dict) and result.get("job_id") and result.get("status") == "completed":
            return {**result, "status": "submitted"}
        return result

