"""API-021 paint, fill, pixel selection, Live Fill and Mask tools and API-037 Content-Aware Fill / Rasterize Image,
registered on the stdio server by ``register``. API-043 adds Rasterize / Rasterize Copy."""


def register(server, attached, invoke, read, edit):
    def paint():
        return attached().document.paint

    def masks():
        return attached().document.masks

    @server.tool(annotations=read)
    def vecto_paint_describe(targets: list[str]) -> dict:
        """Per target: a Paint Layer {format, density, resampling, indexed, fill_reference, seamless (inside a
        Pattern), tiles, pixel_bounds, drawing {lines, areas}, pixel_selection {active, bounds}}, a Live Fill group
        {gap, expand, fills [{id, color}]} or a Mask; plus the document's saved_selections [{id, name}];
        authored state, selection unchanged."""
        return invoke(paint().describe, targets)

    @server.tool(annotations=edit)
    def vecto_paint_create(expected: dict, mode: str = "normal", references: list[str] | None = None,
                           primary: str | None = None, operation_id: str | None = None) -> dict:
        """Create an empty Paint Layer (one undo step) with the creation insertion modes (normal, child, parent,
        sibling, selection_aware) relative to explicit references; created lists it."""
        return invoke(paint().create, mode=mode, references=references, primary=primary, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_stroke(layer: str, samples: list[dict], expected: dict, color: list[float] | None = None,
                           radius: float = 8.0, hardness: float = 1.0, flow: float = 1.0, opacity: float = 1.0,
                           aliased: bool = False, pressure_size: bool = False, preset: dict | None = None,
                           mode: str = "paint", space: str = "world", clone_source: dict | None = None,
                           sample_all_layers: bool = False, liquify_tool: str | None = None,
                           liquify_reverse: bool = False, liquify_hold: int = 0,
                           heal_type: str | None = None, heal_blend: str | None = None,
                           heal_diffusion: int | None = None, heal_variation: int | None = None,
                           operation_id: str | None = None) -> dict:
        """Paint (mode paint), erase, Clone Stamp (mode clone), Liquify (mode liquify) or Spot Healing (mode heal) one raster stroke on a Paint/Drawing Layer in one undo step from 2-128
        samples {x, y, pressure?, tilt_x?, tilt_y?, roll?, time?} (space world or artboard). color sRGB [r, g, b,
        a] 0-1; radius document units (0.1-512); preset an API-012 brush spec {preset: name, width?, settings?}.
        The layer becomes selected; its pixel selection clips; Pattern layers wrap seamlessly. Mode clone needs
        clone_source {x, y}, the point the first sample copies; sample_all_layers also reads what is below.
        Mode liquify (GPU only, no preset): liquify_tool forward_warp|reconstruct|twirl|pucker|bloat|push_left,
        opacity sets how far, liquify_reverse flips Twirl/Push Left, liquify_hold 0-600 extra dabs at rest.
        reconstruct returns to the layer's liquify_snapshot (vecto_paint_layers) whatever happened since; without
        one it unwinds successive Liquify strokes until the pixels change some other way or another stroke runs.
        Mode heal (no preset) replaces the stroke with detail found around it: heal_type content_aware|proximity_match|
        create_texture, heal_blend normal|replace|multiply|screen|darken|lighten|color|luminosity, heal_diffusion 1-7
        (how far surrounding tone reaches in), heal_variation 0 for the best match or 1+ for a different result;
        sample_all_layers heals from what is visible, so it can write to an empty layer."""
        return invoke(paint().stroke, layer, samples, color=tuple(color or (0, 0, 0, 1)), radius=radius,
                      hardness=hardness, flow=flow, opacity=opacity, aliased=aliased, pressure_size=pressure_size,
                      preset=preset, mode=mode, space=space, clone_source=clone_source,
                      sample_all_layers=sample_all_layers, liquify_tool=liquify_tool, liquify_reverse=liquify_reverse,
                      liquify_hold=liquify_hold, heal_type=heal_type, heal_blend=heal_blend, heal_diffusion=heal_diffusion,
                      heal_variation=heal_variation, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_fill(layer: str, point: dict, expected: dict, color: list[float] | None = None,
                         opacity: float = 1.0, tolerance: float = 0.12, contiguous: bool = True, gap: float = 0.0,
                         expand: str = "line_center", expand_pixels: float = 2.0, target: str = "any",
                         sample: str = "current", space: str = "world", operation_id: str | None = None) -> dict:
        """The Fill tool at point {x, y}: one Fill step. gap closes line openings (layer pixels 0-256), expand
        line_center|pixels (expand_pixels 0-64), target any|unpainted|painted, sample current|all|references,
        tolerance 0-1. color sRGB [r, g, b, a]. A Fill Reference Lines layer fills its Color layer."""
        return invoke(paint().fill, layer, point, tuple(color or (0, 0, 0, 1)), opacity=opacity, tolerance=tolerance,
                      contiguous=contiguous, gap=gap, expand=expand, expand_pixels=expand_pixels, target=target,
                      sample=sample, space=space, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_select(layer: str, op: str, expected: dict, shape: str = "rectangle",
                           points: list[dict] | None = None, combine: str = "replace", antialias: bool = True,
                           source: str | None = None, invert: bool = False, exclude: list[dict] | None = None,
                           box: list[dict] | None = None, diameter: float = 32, width: float = 10,
                           sample: str = "current", tolerance: float = 0.12, falloff: float = 0.0,
                           contiguous: bool = True, range: str = "sampled", path_tolerance: float = 2.0,
                           name: str | None = None, space: str = "world", operation_id: str | None = None) -> dict:
        """Pixel selection on a Paint Layer (one step): op all|none|reselect|invert|shape|load|delete|copy|cut|paste|
        object|subject|quick|magnetic|color|field|path|save|load_saved|delete_saved. shape rectangle/ellipse by two
        corner points or polygon by 3-128, combined replace|add|subtract|intersect; load takes source (a Paint
        Layer's alpha, invert); delete removes the selected pixels. copy keeps the selected pixels (no step), cut
        copies then erases them, paste adds the copied pixels as a new Paint Layer above layer (any object) in place
        and reports it in created. object: include points, exclude points and/or a two-corner box; subject: the main
        subject; quick: Quick Select along stroke points with diameter (layer px); magnetic: 3-128 anchor points
        joined along edges within width (layer px). object/subject use the optional AI model when installed.
        color: Color Select of the colors under points within tolerance (0-1, perceptual OKLab) fading over
        falloff (0-1), contiguous, or range highlights|midtones|shadows|skin everywhere. sample current|all|
        references is what color and the smart modes read. field: source names a Field whose influence becomes
        the selection (invert). path: Make Path, the selection outline as a new path within path_tolerance
        (0.5-10 layer px). save keeps the active selection in the document under name (replacing that name);
        load_saved loads the saved selection name (or id) onto the layer (combine, invert); delete_saved removes
        it. vecto_paint_describe lists saved_selections."""
        if op == "save":
            return invoke(paint().save_selection, layer, name, expected=expected, operation_id=operation_id)
        if op == "load_saved":
            return invoke(paint().load_saved_selection, layer, name, combine=combine, invert=invert,
                          expected=expected, operation_id=operation_id)
        if op == "delete_saved":
            return invoke(paint().delete_saved_selection, layer, name, expected=expected, operation_id=operation_id)
        if op == "delete":
            return invoke(paint().delete_selected, layer, expected=expected, operation_id=operation_id)
        if op in ("copy", "cut", "paste"):
            method = {"copy": paint().copy_pixels, "cut": paint().cut_pixels, "paste": paint().paste_pixels}[op]
            return invoke(method, layer, expected=expected, operation_id=operation_id)
        if op == "color":
            return invoke(paint().select_color, layer, points, tolerance=tolerance, falloff=falloff,
                          contiguous=contiguous, range=range, sample=sample, combine=combine, antialias=antialias,
                          space=space, expected=expected, operation_id=operation_id)
        if op == "field":
            return invoke(paint().select_from_field, layer, source, combine=combine, invert=invert,
                          expected=expected, operation_id=operation_id)
        if op == "path":
            return invoke(paint().make_path, layer, path_tolerance, expected=expected, operation_id=operation_id)
        return invoke(paint().select, layer, op, shape=shape, points=points, combine=combine, antialias=antialias,
                      source=source, invert=invert, exclude=exclude, box=box, diameter=diameter, width=width,
                      sample=sample, space=space, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_modify_selection(layer: str, op: str, radius: float, expected: dict,
                                     operation_id: str | None = None) -> dict:
        """Selection > Grow, Shrink, Feather, Smooth or Border on a Paint Layer's active pixel selection (one
        step): op grow|shrink|feather|smooth|border, radius 1-500 layer pixels (Border: the band's width).
        Grow, Shrink and Border are round; Smooth rounds corners by majority."""
        return invoke(paint().modify_selection, layer, op, radius, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_refine_edge(layer: str, expected: dict, edge_radius: float = 8, smart_radius: bool = False,
                                smooth: float = 0, feather: float = 0, contrast: float = 0, shift_edge: float = 0,
                                decontaminate: float = 0, output: str = "selection", brush: list[dict] | None = None,
                                erase: list[dict] | None = None, diameter: float = 32, space: str = "world",
                                operation_id: str | None = None) -> dict:
        """Refine Edge on a Paint Layer's active pixel selection (one step, needs the desktop GPU): the band
        edge_radius layer px around the outline (textured parts only with smart_radius) plus Refine Edge brush
        stroke points (diameter layer px) is solved against the layer's colors; erase stroke points restore the
        selection. smooth/feather (layer px), contrast 0-1 and shift_edge -1..1 finish the edge. output
        selection|paint_layer (new layer, decontaminate 0-1 recolors its edges)|mask (Paint Field masking the
        layer)|paint_field; the receipt lists created objects. edge_radius 0 with output mask is Selection › Mask
        Layer: the selection unchanged as a Mask, no GPU needed."""
        return invoke(paint().refine_edge, layer, edge_radius=edge_radius, smart_radius=smart_radius, smooth=smooth,
                      feather=feather, contrast=contrast, shift_edge=shift_edge, decontaminate=decontaminate,
                      output=output, brush=brush, erase=erase, diameter=diameter, space=space, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_layers(kind: str, targets: list[str], expected: dict, value: bool = True,
                           format: str | None = None, resampling: str | None = None, density: float | None = None,
                           operation_id: str | None = None) -> dict:
        """Layer commands, one step: kind fill_reference (objects; value marks/clears Fill Reference line art),
        clear (Paint Layers), settings (Paint Layers; exactly one of format rgba8|rgba16f, resampling
        nearest|bilinear|bicubic|catmull-rom|lanczos, density 0.25-8 on empty layers), liquify_snapshot and
        liquify_snapshot_clear (Paint Layers; what Liquify's reconstruct returns to, no undo step; clearing also
        ends the Liquify session, so reconstruct has nothing left to return to)."""
        if kind == "fill_reference":
            return invoke(paint().fill_reference, targets, value, expected=expected, operation_id=operation_id)
        if kind == "clear":
            return invoke(paint().clear, targets, expected=expected, operation_id=operation_id)
        if kind == "settings":
            return invoke(paint().settings, targets, format=format, resampling=resampling, density=density,
                          expected=expected, operation_id=operation_id)
        return invoke(paint()._edit, kind, {"targets": list(targets)}, expected, {"operation_id": operation_id})

    @server.tool(annotations=edit)
    def vecto_paint_live(expected: dict, point: dict | None = None, color: list[float] | None = None,
                         group: str | None = None, gap: float = 8.0, clear: bool = False,
                         groups: list[str] | None = None, space: str = "world",
                         operation_id: str | None = None) -> dict:
        """Live Fill, one step: with groups, Expand Live Fill; else paint (or clear) the face at point {x, y}
        in color sRGB [r, g, b, a] - in group, or as the canvas's vector fill (the clicked group, or a new Live
        Paint group from the line art under the point with gap)."""
        if groups:
            return invoke(paint().expand_live_paint, groups, expected=expected, operation_id=operation_id)
        return invoke(paint().live_fill, point, tuple(color or (0, 0, 0, 1)), group=group, gap=gap, clear=clear,
                      space=space, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_fill_new_layer(point: dict, expected: dict, color: list[float] | None = None, opacity: float = 1.0,
                                   space: str = "world", operation_id: str | None = None) -> dict:
        """The Fill tool with no Paint Layer selected, one step: at point {x, y} a vector object becomes a new Paint
        Layer filling the region its own lines enclose under the point (kept below the object's lines when it has no fill), and the background a layer filling the
        artboard at the bottom of the stack. Inside a Live Fill group it fills that area. color sRGB [r, g, b, a]."""
        return invoke(paint().fill_new_layer, point, tuple(color or (0, 0, 0, 1)), opacity=opacity, space=space,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_content_fill(layer: str, expected: dict, output: str = "new_layer",
                                 sample_all_layers: bool = False, patch_size: int = 7, structure: float = 0.5,
                                 color: str = "default", rotation: str = "none", wait: bool = True,
                                 operation_id: str | None = None) -> dict:
        """Content-Aware Fill of the layer's active pixel selection (set it with vecto_paint_select) as a desktop
        job: output new_layer (a Paint Layer above holding only the fill) or current_layer (blend in place);
        sample_all_layers copies from the visible artwork; patch_size odd 5-21 px; structure 0-1; color
        none|default|high; rotation none|low|medium|high|full. Commits one undo step only if the layer pixels and
        selection are unchanged when it finishes (else fails stale_context); the selection is kept. A second fill
        refuses 'busy'. wait=false returns job_id at once: poll vecto_job, cancel with vecto_job_cancel."""
        return invoke(paint().content_fill, layer, output=output, sample_all_layers=sample_all_layers,
                      patch_size=patch_size, structure=structure, color=color, rotation=rotation, wait=wait,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_rasterize_images(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Rasterize Image, one step: each image or video (1-16) becomes a Paint Layer of its own pixels at the
        current frame under the same ID; children, Styles, transform and animation stay live. Other targets
        refuse not_applicable (refused_targets). The targets become the selection, as on the desktop."""
        return invoke(paint().rasterize_images, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_trim(expected: dict, targets: list[str] | None = None, all: bool = False, to: str = "artboard",
                         operation_id: str | None = None) -> dict:
        """Edit > Trim: clear pixels past each object's artboard or bleed edge at the current frame, in one undo step.
        Name 1-16 targets, or all=true for every image and Paint Layer. to is artboard or bleed. An image reaching past
        the edge becomes a Paint Layer under the same ID; one fully inside stays linked. Named video, image sequences
        and 3D references refuse not_applicable. The result lists trimmed IDs and skipped targets with a reason code."""
        return invoke(paint().trim, targets, all=all, to=to, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_apply_scale(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Edit › Apply Scale, one step: each image or Paint Layer (1-16) bakes its Transform scale into its pixels
        and returns to 100% under the same ID (an image becomes a Paint Layer at its own pixel density; a Paint Layer
        is resampled at its density); rotation, position and children stay in place. Video and 3D models refuse
        not_applicable. Scale keys are discarded without children and refuse with them."""
        return invoke(paint().apply_scale, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_rasterize(targets: list[str], expected: dict, keep_source: bool = False,
                              operation_id: str | None = None) -> dict:
        """Edit > Rasterize, one step: each object's branch (1-16) at the current frame, effects baked, becomes a
        new Paint Layer in its place (created); keep_source=true is Rasterize Copy (layers above the intact sources).
        The new layers become the selection. Audio clips refuse not_applicable."""
        return invoke(paint().rasterize, targets, keep_source=keep_source, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_paint_merge_layers(targets: list[str], expected: dict, operation_id: str | None = None) -> dict:
        """Convert > Merge Paint Layers, one step: 2-16 Paint Layers under the same parent, as they look at the
        current frame (opacity, blend modes, Styles, FX and children baked; hidden layers dropped), become one new
        Paint Layer in the top layer's slot and name (created), selected. Other kinds refuse not_applicable."""
        return invoke(paint().merge_layers, targets, expected=expected, operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_mask_describe(targets: list[str]) -> dict:
        """Per Mask: parent, source, component, link, follow, source_visible and settings (operation,
        interpretation, stage, invert, strength, feather), mattes, and cryptomatte (layer, objects,
        object_count) for a Cryptomatte Mask whose layer has decoded. Settings edit via properties; source via
        references."""
        return invoke(masks().describe, targets)

    @server.tool(annotations=edit)
    def vecto_mask_edit(kind: str, targets: list[str], expected: dict, component: str | None = None,
                        visible: bool = True, parent: str | None = None, index: int | None = None,
                        mode: str = "move", matte: str | None = None, point: dict | None = None,
                        pick: str = "replace", operation_id: str | None = None) -> dict:
        """Masks, one step: kind create (targets are sources: one Alpha Mask each, sources hidden), add (owners,
        optional component FX/Fill/Stroke id), source_visible (Masks, visible), place (Masks onto parent at index,
        mode move|copy|link, component), make_unique (linked Masks), pick_matte (Cryptomatte Masks: matte object
        name, or point {x, y} in canvas world units; pick replace|add|remove edits mask.mattes). created lists
        new Masks."""
        if kind == "create":
            return invoke(masks().create, targets, expected=expected, operation_id=operation_id)
        if kind == "add":
            return invoke(masks().add, targets, component=component, expected=expected, operation_id=operation_id)
        if kind == "source_visible":
            return invoke(masks().show_source, targets, visible, expected=expected, operation_id=operation_id)
        if kind == "place":
            return invoke(masks().place, targets, parent, index=index, component=component, mode=mode,
                          expected=expected, operation_id=operation_id)
        if kind == "pick_matte":
            return invoke(masks().pick_matte, targets, matte, point=point, pick=pick, expected=expected,
                          operation_id=operation_id)
        return invoke(masks()._edit, kind, {"targets": list(targets)}, expected, {"operation_id": operation_id})
