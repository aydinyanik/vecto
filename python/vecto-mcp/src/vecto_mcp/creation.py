"""API-043 Live Dimension and Selection Object tools, registered on the stdio server by ``register``. FX layers, empty
Selection Objects and the 2D Particle System are catalog kinds of ``vecto_create_object`` / ``vecto_generator_create``;
Rasterize / Rasterize Copy is ``vecto_paint_rasterize``."""


def register(server, attached, invoke, read, edit):
    def dimensions():
        return attached().document.dimensions

    @server.tool(annotations=read)
    def vecto_dimension_describe(targets: list[str]) -> dict:
        """Per object (<= 64): the attachment points the Dimension tool snaps to (points: object, anchor or semantic,
        1-based ordinal, world position; first 256) and, for a Live Dimension, dimension {start, end, start_label,
        end_label, measurement {value, label, start, end} or problem}. Side-effect free."""
        return invoke(dimensions().describe, targets)

    @server.tool(annotations=edit)
    def vecto_dimension_create(start: dict, end: dict, expected: dict, offset: float | None = None,
                               mode: str = "selection_aware", references: list[str] | None = None,
                               primary: str | None = None, values: list[dict] | None = None,
                               operation_id: str | None = None) -> dict:
        """Create a Live Dimension (one undo step) measuring from start to end: each {object, anchor|semantic|ordinal}
        as vecto_dimension_describe lists it, two different points on one artboard. offset is the distance of the
        dimension line from the measured points (default 32). mode/references are the creation insertion modes
        (selection_aware creates normally). values are vecto_property_edit edits (dimension.unit, dimension.text_size,
        ...) in the same step. Refusals (refused_targets start/end: not_found, not_applicable) change nothing."""
        return invoke(dimensions().create, start, end, offset=offset, mode=mode, references=references,
                      primary=primary, values=values, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_dimension_attach(targets: list[str], endpoint: str, point: dict, expected: dict,
                               operation_id: str | None = None) -> dict:
        """Re-attach the start or end (endpoint) of Live Dimensions (targets) to another attachment point
        {object, anchor|semantic|ordinal}, as the inspector's Pick Start/End. One undo step; unchanged commits
        without a step; non-Dimensions refuse not_applicable."""
        return invoke(dimensions().attach, targets, endpoint, point, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_selection_object_create(members: list[str], expected: dict, primary: str | None = None,
                                      values: list[dict] | None = None, operation_id: str | None = None) -> dict:
        """Create Selection Object from members (the Object Manager command): a non-rendering Selection Object with
        one include rule (the hierarchy path) per member root, created normally as one undo step. Names with path
        separators or wildcards refuse operation_failed with the desktop's message."""
        return invoke(attached().document.selection_objects.create, members, primary=primary, values=values,
                      expected=expected, operation_id=operation_id)
