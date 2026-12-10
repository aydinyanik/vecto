"""API-014 appearance entry tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    @server.tool(annotations=read)
    def vecto_appearance_describe(targets: list[str]) -> dict:
        """Per target: fills and strokes bottom to top {id, index, kind, enabled, color, opacity, blend_mode,
        overprint, part}, Stroke values (width, alignment, cap, join, miter_limit, dash_pattern, ...) or the fill
        material (type, mapping, extend, interpolation, ramp window, stops {id, offset, color, interpolation,
        midpoint}, noise),
        style_tags and the entry animation tracks. Colors are {type: color, encoding, rgba|lab|cmyk}.
        A target "<object id>:<Rasterize node id>" names a Rasterize node's own fills and strokes (also for
        add/duplicate/remove/move/set/paint/material/source edits); its description carries ``node``."""
        return invoke(attached().document.appearance.describe, targets)

    @server.tool(annotations=edit)
    def vecto_appearance_add(target: str, expected: dict, kind: str = "fill", index: int | None = None,
                             part: str | None = None, operation_id: str | None = None) -> dict:
        """Add a fill or stroke entry to an object's stack at index (0 is the bottom; default the top) in one
        undo step; created lists the new entry id. part ("anchors", "handles" or "lines") limits the entry to
        that part of a Bezier Handles generator; the default "all" paints every part."""
        return invoke(attached().document.appearance.add, target, kind, index=index, part=part, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_appearance_duplicate(target: str, entry: str, expected: dict, index: int | None = None,
                                   operation_id: str | None = None) -> dict:
        """Duplicate an appearance entry (default just above it); created lists the copy."""
        return invoke(attached().document.appearance.duplicate, target, entry, index=index, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_appearance_remove(target: str, entry: str, expected: dict, operation_id: str | None = None) -> dict:
        """Delete an appearance entry (undoable)."""
        return invoke(attached().document.appearance.remove, target, entry, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_appearance_move(target: str, entry: str, index: int, expected: dict,
                              operation_id: str | None = None) -> dict:
        """Move an appearance entry to index in its object's stack (0 is the bottom)."""
        return invoke(attached().document.appearance.move, target, entry, index, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_appearance_set(entries: list[dict], values: dict, expected: dict, operation_id: str | None = None) -> dict:
        """Set values of entries [{target, entry}] (fills and strokes mixed): enabled, color {type: color,
        encoding srgb|linear-srgb|display-p3|..., rgba}, opacity 0-1, blend_mode, overprint; strokes also
        stroke_width, stroke_alignment inside|center|outside, stroke_cap butt|round|square, stroke_join
        miter|round|bevel, miter_limit, stroke_fit_endpoints, dash_pattern [lengths], dash_offset. Auto Key and
        enabled tracks key at the current frame."""
        return invoke(attached().document.appearance.set, entries, expected=expected, operation_id=operation_id,
                      **values)

    @server.tool(annotations=edit)
    def vecto_appearance_paint(entries: list[dict], type: str, expected: dict, operation_id: str | None = None) -> dict:
        """Switch fill entries [{target, entry}] to a material type: solid, linear_gradient, radial_gradient,
        conic_gradient, diamond_gradient, sdf_gradient, noise, data_gradient (FLIP Fluid/Granular Data), pattern,
        curvature or thickness (default stops/mapping as on the desktop)."""
        return invoke(attached().document.appearance.paint, entries, type, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_appearance_source(entries: list[dict], source: str | None, expected: dict,
                                operation_id: str | None = None) -> dict:
        """The Source picker of SDF / Pattern / Curvature / Thickness fills [{target, entry}] (one type per call),
        one undo step: an object ID, or null for Self (Pattern: none). Pattern fills read a Pattern object, the
        others a geometry-producing object; refuses not_found, wrong_kind, not_applicable (other fill types)."""
        return invoke(attached().document.appearance.source, entries, source, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_appearance_material(entries: list[dict], fields: dict, expected: dict,
                                  operation_id: str | None = None) -> dict:
        """Material parameters of fill entries: extend pad|repeat|reflect, interpolation, longest_hue_route,
        ramp_offset, ramp_scale, ramp_pivot, mapping_space object_bounds|world, mapping_transform [a,b,c,d,tx,ty],
        or (noise fills, in their own call) noise.<field> such as noise.family, noise.frequency, noise.octaves. Data
        Gradient fills: data_channel speed|vorticity|age|depth|foam, data_low, data_high, or data_auto_range true (one
        entry: Min/Max from the channel's values at the playhead)."""
        return invoke(attached().document.appearance.material, entries, fields, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_appearance_gradient(entries: list[dict], stops: list[dict], expected: dict,
                                  operation_id: str | None = None) -> dict:
        """Replace the ramp of gradient/noise fill entries with 2-256 stops [{offset 0-1 nondecreasing, color,
        interpolation?, midpoint?}]. Each stop may add interpolation (linear|smooth|ease_in|ease_out|sharp, how the ramp arrives at it from the previous stop; sharp holds the previous color up to it, a hard edge at the stop) and midpoint 0.05-0.95 (where that section is centered)."""
        return invoke(attached().document.appearance.gradient, entries, stops, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_appearance_component(entries: list[dict], component: str, value: float, expected: dict,
                                   operation_id: str | None = None) -> dict:
        """Set one OKLCH component (lightness, chroma, hue in degrees) or alpha of entry colors, or of gradient
        stop colors when an entry reference names a stop id: [{target, entry, stop?}]."""
        return invoke(attached().document.appearance.component, entries, component, value, expected=expected,
                      operation_id=operation_id)
