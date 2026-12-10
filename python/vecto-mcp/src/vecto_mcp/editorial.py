"""API-024 editorial tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    def editorial():
        return attached().document.editorial

    @server.tool(annotations=read)
    def vecto_editorial_describe(artboards: list[str] | None = None) -> dict:
        """Per artboard (default: the active one): fps, playback range, imported OTIO container, markers {id, name,
        color, frame, duration}, media clips {id, kind video|audio, start, in, out, end (seconds), retime {mode,
        speed}, audio {gain, muted}, editorial, locked} and audio_output {limiter, ceiling, keyed}."""
        return invoke(editorial().describe, artboards)

    @server.tool(annotations=edit)
    def vecto_editorial_set_marker(expected: dict, frame: int | None = None, marker: str | None = None,
                                   name: str | None = None, color: str | None = None, duration: int | None = None,
                                   artboard: str | None = None, operation_id: str | None = None) -> dict:
        """Add a marker to the active artboard at an integer frame (duration in frames, 0 = bookmark; name is the
        bookmark or dialogue note), or with marker=<id> change only the given fields. One undo step."""
        return invoke(editorial().set_marker, frame, marker=marker, name=name, color=color, duration=duration,
                      artboard=artboard, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_editorial_delete_marker(marker: str, expected: dict, artboard: str | None = None,
                                      operation_id: str | None = None) -> dict:
        """Delete a marker of the active artboard; one undo step."""
        return invoke(editorial().delete_marker, marker, artboard=artboard, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_editorial_set_clip_timing(edits: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """Set video/audio clip timing as the Clips panel does, one 'Edit Clips' undo step over [{clip, start?, in?,
        out?}] in absolute seconds (start = scene time, in/out = source time; see vecto_editorial_describe). A trim
        beyond the source range is refused and nothing changes."""
        return invoke(editorial().set_clip_timing, edits, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_editorial_set_retime_mode(clips: list[str], mode: str, expected: dict,
                                        operation_id: str | None = None) -> dict:
        """Switch clips between 'speed' and 'remap' (Time Remap; adds the identity retime.source_time curve)."""
        return invoke(editorial().set_retime_mode, clips, mode, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_editorial_set_audio_output(expected: dict, limiter: bool | None = None, ceiling: float | None = None,
                                         artboard: str | None = None, frame: int | None = None,
                                         operation_id: str | None = None) -> dict:
        """Set exactly one of the artboard's audio output limiter (Boolean) or ceiling (-24..0 dB); with an enabled
        track or Auto Key it is keyed at frame (default the playhead)."""
        return invoke(editorial().set_audio_output, limiter=limiter, ceiling=ceiling, artboard=artboard, frame=frame,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_editorial_export_exposure_sheet(path: str, expected: dict, artboard: str | None = None,
                                              overwrite: bool = False, operation_id: str | None = None) -> dict:
        """Write the artboard's Drawing Layer exposure sheet to an absolute .csv or .xdts path (no overwrite unless
        overwrite=true). No document change."""
        return invoke(editorial().export_exposure_sheet, path, artboard=artboard, overwrite=overwrite,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_editorial_import_otio(path: str, expected: dict, operation_id: str | None = None) -> dict:
        """Import an absolute .otio file (at most 32 MiB) into a new artboard as File › Import OpenTimelineIO does
        (it becomes active, its first clip selected; missing media become placeholders listed in the report). Waits
        up to 120 s for the preparation job and returns its receipt; otherwise poll job_id with vecto_job."""
        return invoke(editorial().import_otio, path, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_editorial_export_otio(path: str, expected: dict, artboard: str | None = None, overwrite: bool = False,
                                    operation_id: str | None = None) -> dict:
        """Write an artboard (default: active) as editable OpenTimelineIO to an absolute .otio path, atomically (no
        overwrite unless overwrite=true). Waits for the job and returns bytes and the export report."""
        return invoke(editorial().export_otio, path, artboard=artboard, overwrite=overwrite, expected=expected,
                      operation_id=operation_id)
