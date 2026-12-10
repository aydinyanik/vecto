"""API-015 Style tag and FX tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    @server.tool(annotations=read)
    def vecto_effect_catalog(kinds: list[str] | None = None) -> dict:
        """Every FX kind {kind, name, category, container, addable, parameter_count}; naming up to 16 kinds
        (e.g. ["gaussian_blur", "drop_shadow"]) adds their parameters {field, type number|integer|boolean|token|
        color|reference|text|reference_list, minimum, maximum, choices}. Values are authored intent units (opacity 0-1)."""
        return invoke(attached().document.effects.catalog, kinds)

    @server.tool(annotations=read)
    def vecto_style_describe(targets: list[str]) -> dict:
        """Per target object: Style tags left to right {id, definition, name, enabled, owners, shared,
        entry_count, effect_count}."""
        return invoke(attached().document.styles.describe, targets)

    @server.tool(annotations=read)
    def vecto_effect_describe(targets: list[str]) -> dict:
        """Per target object: Style tags with their FX top to bottom {id, index, kind, name, enabled, group,
        parameters {field: base value}, animated [field]}."""
        return invoke(attached().document.effects.describe, targets)

    @server.tool(annotations=edit)
    def vecto_style_add(target: str, expected: dict, index: int | None = None, operation_id: str | None = None) -> dict:
        """Add an empty Style tag to an object at slot index (0 leftmost; default rightmost); created lists it."""
        return invoke(attached().document.styles.add, target, index=index, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_style_link(tag: str, target: str, expected: dict, index: int | None = None,
                         operation_id: str | None = None) -> dict:
        """Give target a new Style tag sharing tag's definition (FX edits then reach both); created lists it."""
        return invoke(attached().document.styles.link, tag, target, index=index, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_style_copy(tag: str, target: str, expected: dict, index: int | None = None,
                         operation_id: str | None = None) -> dict:
        """Give target an independent copy of a Style tag; created lists the new tag."""
        return invoke(attached().document.styles.copy, tag, target, index=index, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_style_move(tag: str, target: str, index: int, expected: dict, operation_id: str | None = None) -> dict:
        """Reorder a Style tag on its owner, or move it to another object, at slot index."""
        return invoke(attached().document.styles.move, tag, target, index, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_style_make_unique(tag: str, expected: dict, operation_id: str | None = None) -> dict:
        """Give a linked Style tag its own copy of the definition; created lists the new definition."""
        return invoke(attached().document.styles.make_unique, tag, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_style_remove(tag: str, expected: dict, operation_id: str | None = None) -> dict:
        """Delete a Style tag (undoable)."""
        return invoke(attached().document.styles.remove, tag, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_style_enable(tag: str, enabled: bool, expected: dict, operation_id: str | None = None) -> dict:
        """Enable or disable a Style tag."""
        return invoke(attached().document.styles.set_enabled, tag, enabled, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_effect_add(target: str, kind: str, expected: dict, index: int | None = None,
                         operation_id: str | None = None) -> dict:
        """Add an FX of a catalog kind to a Style tag (at index, default the end), or to an object, which gets
        a new Style tag holding it (listed in created_styles); created lists the FX."""
        return invoke(attached().document.effects.add, target, kind, index=index, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_effect_duplicate(style: str, effect: str, expected: dict, index: int | None = None,
                               operation_id: str | None = None) -> dict:
        """Duplicate an FX {style tag, effect id}; created lists the copy."""
        return invoke(attached().document.effects.duplicate, style, effect, index=index, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_effect_remove(style: str, effect: str, expected: dict, operation_id: str | None = None) -> dict:
        """Delete an FX (undoable)."""
        return invoke(attached().document.effects.remove, style, effect, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_effect_move(style: str, effect: str, index: int, expected: dict, operation_id: str | None = None) -> dict:
        """Move an FX to index in its stack (0 is the top, processed first)."""
        return invoke(attached().document.effects.move, style, effect, index, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_effect_remove_many(effects: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """Delete up to 32 FX ({style, effect}) in one undo step; a group's children go with it."""
        return invoke(attached().document.effects.remove_many, effects, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_effect_move_to(effects: list[dict], target: str, expected: dict, anchor: str | None = None,
                             position: str = "after", operation_id: str | None = None) -> dict:
        """Move up to 32 FX ({style, effect}) to a Style tag/definition or object (its last Style, or a new
        FX-only one), keeping IDs, animation and bound masks. anchor names an FX of a Style target and position is
        before, after or inside (its FX Group); without one they go to the end of the stack, outside groups, which
        also moves them out of a group in their own Style."""
        return invoke(attached().document.effects.move_to, effects, target, anchor=anchor, position=position,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_effect_enable(style: str, effect: str, enabled: bool, expected: dict,
                            operation_id: str | None = None) -> dict:
        """Enable or bypass an FX."""
        return invoke(attached().document.effects.set_enabled, style, effect, enabled, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_effect_set_ramp(effects: list[dict], stops: list[dict], expected: dict,
                              operation_id: str | None = None) -> dict:
        """Replace the color ramp of Gradient Map, Noise, Light Rays and other ramp FX with 2-256 stops
        [{offset, color, interpolation?, midpoint?}] in one undo step. Each stop may add interpolation (linear|smooth|ease_in|ease_out|sharp, how the ramp arrives at it from the previous stop; sharp holds the previous color up to it, a hard edge at the stop) and midpoint 0.05-0.95 (where that section is centered). A transparent first stop with Gradient
        Map Source Position and a Growth Field on gradient_map.position makes a color reveal."""
        return invoke(attached().document.effects.set_ramp, effects, stops, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_effect_set(effects: list[dict], parameters: dict, expected: dict, operation_id: str | None = None) -> dict:
        """Set FX parameters {field: value} (catalog fields such as blur_radius, opacity 0-1, blend_mode token,
        shadow_color {type: color, encoding, rgba}) on FX [{style, effect}] in one undo step; every FX must
        carry every field. Auto Key and enabled tracks key at the current frame. Source fields (catalog type reference: st_map.source_object,
        light_wrap.source_object/point_object, tone.matte_source, mask.source...) accept a UUID, null, or {owner,
        definition, group} for a live FX branch; refuses not_found, wrong_kind, cycle. Text fields (halftone.characters,
        halftone.font_family) take strings; reference_list fields (halftone.shapes) take an array of up to 64 object
        UUIDs, [] clearing it.
        Assign Fields to any FX parameter with the existing Field tools using the FX id as owner."""
        return invoke(attached().document.effects.set, effects, parameters, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_effect_profiles(style: str, effect: str, curve: str | None = None) -> dict:
        """An FX's curves (the kind's catalog profiles: Distance/Light Wrap falloff, Erode/Dilate profile, Swirl,
        Auto Gain, Contour and Organic Flow remaps, Surface Map response, Bevel inner/outer/gloss, Echo
        opacity/hue/scale, HSV Curves and Curves channels): {curve, label, minimum, maximum, replace_values,
        uses_default, points [{id, position, value, in_handle {x,y}, out_handle {x,y}, linked, animated [field]}],
        displayed_points (current frame), animated}; curve names one."""
        return invoke(attached().document.effects.profiles, style, effect, curve)

    @server.tool(annotations=edit)
    def vecto_effect_set_profile(style: str, effect: str, curve: str, points: list[dict], expected: dict,
                                 replace_values: bool = False, operation_id: str | None = None) -> dict:
        """Set one FX curve to 2-64 points [{id?, position?, value?, in_handle? {x,y}, out_handle? {x,y}, linked?}]
        from position 0 to 1 (strictly increasing), values within the curve's minimum/maximum, in one undo step.
        An id is a current point (omitted fields keep its current-frame values); a point without one is new and
        needs position and value; the first and last keep the endpoints' IDs. replace_values = the curve editor's
        whole-profile apply (not for Curves). Keyed like the inspector's curve editor: Auto Key and enabled point
        tracks key at the current frame; animated points cannot be removed. Refuses unknown_curve,
        unknown_point, out_of_range."""
        return invoke(attached().document.effects.set_profile, style, effect, curve, points,
                      replace_values=replace_values, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_focus_blur_focus_at(style: str, effect: str, x: float, y: float, expected: dict,
                                  operation_id: str | None = None) -> dict:
        """Depth of Field focus pipette: reads the depth under document point (x, y) from the FX's depth
        Image and sets Focus Distance in one undo step (keyed under Auto Key or an enabled track). Refuses off the
        depth Image, on pixels without depth and while it is not decoded. Other settings are focus_blur.*
        parameters of vecto_effect_set (focus_blur.depth_source: an Image id or null for Auto;
        focus_blur.aperture_source: aperture artwork, any object id or null for the iris)."""
        return invoke(attached().document.effects.focus_blur_focus_at, style, effect, (x, y),
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_focus_blur_aperture_preset(style: str, effect: str, preset: str, expected: dict,
                                         operation_id: str | None = None) -> dict:
        """Depth of Field aperture preset: creates editable, hidden artwork from a named shape (Circle, Triangle,
        Square, Pentagon, Hexagon, Octagon, Donut, Star 3, Star 4, Star 5, Heart, Cross) and assigns it as
        focus_blur.aperture_source in one undo step (keyed under Auto Key or an enabled track)."""
        return invoke(attached().document.effects.focus_blur_aperture_preset, style, effect, preset,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_reaction_diffusion_freeze(style: str, effect: str, expected: dict,
                                        operation_id: str | None = None) -> dict:
        """Live Reaction Diffusion: store the pattern running on the canvas in the document as it is now, in one
        undo step; renders and exports then show this capture. reaction_diffusion.frozen_playback (still or resume)
        chooses whether the canvas keeps it still or keeps growing. Refuses not_running when the FX is not drawing
        on the canvas. Other settings are reaction_diffusion.* parameters of vecto_effect_set."""
        return invoke(attached().document.effects.reaction_diffusion_freeze, style, effect,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_reaction_diffusion_unfreeze(style: str, effect: str, expected: dict,
                                          operation_id: str | None = None) -> dict:
        """Live Reaction Diffusion: remove the frozen capture in one undo step."""
        return invoke(attached().document.effects.reaction_diffusion_unfreeze, style, effect,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lenia_freeze(style: str, effect: str, expected: dict,
                           operation_id: str | None = None) -> dict:
        """Live Lenia: store the creatures running on the canvas in the document as they are now, in one undo
        step; renders and exports then show this capture. lenia.frozen_playback (still or resume) chooses whether
        the canvas keeps them still or keeps growing. Refuses not_running when the FX is not drawing on the canvas."""
        return invoke(attached().document.effects.lenia_freeze, style, effect,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lenia_unfreeze(style: str, effect: str, expected: dict,
                             operation_id: str | None = None) -> dict:
        """Live Lenia: remove the frozen capture in one undo step."""
        return invoke(attached().document.effects.lenia_unfreeze, style, effect,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_fx_graph_describe(style: str, effect: str) -> dict:
        """An FX Graph (add one with vecto_effect_add kind "fx_graph"): its nodes {id, kind fx_input|fx_output|
        fx_stage|fx_merge, effect (the member FX kind), position [x, y], inputs [{port, name, source, output, overrides,
        mask}]}. A filter's port 0 is its image; later ports are side inputs (for example Texture Blend Source, ST Map UV
        Source) whose wired image replaces the picker property named by overrides. The last input of filters, Merge and
        Output (mask: true) is the Mask input: it limits where the node applies, with the node's mask.* parameters
        (mask.interpretation, mask.placement, mask.operation, mask.strength, mask.feather, mask.invert; the FX Graph's own
        for Output). A filter node's id is its FX's id: edit its parameters with vecto_effect_set. The graph's Input,
        Composition, Blend mode and Opacity are the FX parameters group_input, group_composition, blend_mode and
        group_opacity. Merge nodes merge Front (port 1) into Back (port 0) by blend_mode (Apply Mode), opacity (Blend),
        merge.operation (over|in|held_out|atop|xor|under|mask|stencil, Normal only), merge.subtractive_additive,
        merge.alpha_gain, merge.burn_in, merge.gain and merge.red/green/blue/alpha; transform.* moves Front.
        Value nodes (kind = their type id, e.g. number, noise, curve_map) feed filters' and Merge's driven parameters
        [{field, source, output}]; input_node and controls [{id, name, type, value, minimum, maximum, property}] are
        the FX Graph's exposed controls, which the Input node outputs by id. groups [{id, name, parent, position,
        nodes}] are node groups: they organize the editor only, the graph evaluates the same."""
        return invoke(attached().document.effects.fx_graph_describe, style, effect)

    @server.tool(annotations=edit)
    def vecto_fx_graph_edit(style: str, effect: str, kind: str, expected: dict, effect_kind: str | None = None,
                            node: str | None = None, source: str | None = None, port: int = 0,
                            output: str | None = None, position: list[float] | None = None,
                            value_kind: str | None = None, field: str | None = None, name: str | None = None,
                            value: float | bool | str | dict | None = None, nodes: list[str] | None = None,
                            operation_id: str | None = None) -> dict:
        """One FX Graph edit, one undo step. kind add_node (effect_kind: a single-input FX kind, frame-history FX
        such as echo included, fx_baker, merge, fx_switch (image inputs 0-3 chosen by switch_index), or fx_repeat
        for a Repeat zone: created lists Repeat End then Repeat Begin; End's repeat.iterations/output/draw_order/
        include_source settings; created lists the node/FX id), connect (source's image into node's image input port, side inputs included; from
        the Input node, output is input or original; from a Repeat Begin, image (the zone's input every pass) or
        previous (the previous pass's result); loops, non-image wiring and wires leaving a zone except through its
        End are refused; into a value node, port is its value input and source a value output: a value node's
        output, input_node with output = a control id, or a Repeat Begin's iteration), disconnect (node, port),
        remove_node (node and its FX, or a value node; Input and Output stay), move_node (node, position) or
        duplicate_node (a copy of node and its FX with settings and animation at position, same image inputs; created
        lists the copy's id). Value wiring (FXG-3): add_value_node (value_kind: number, add, curve_map, noise,
        time_seconds, sample_field …; created lists it), drive (field: an FX parameter of filter/Merge node, as
        vecto_effect_set names it, driven by source's value output, or by a control: source = input_node, output =
        control id, or by a Repeat Begin's iteration (output = iteration) for a node inside its zone, one value per
        pass; each object carrying the Style gets its own value), undrive (node, field), expose (node, field,
        optional name: a new control shown with the FX Graph's inspector settings, a list of modes for a Mode
        parameter; on a value node, field is omitted and port names its input; created lists its id) and
        set_value (node, field, value: a value node setting such as value (Number) or input.0, or on input_node a control's
        socket.<id>; keys at the current frame with Auto Key or when keyed). Node groups (section 18): group (nodes:
        node or group ids of one level, not Input/Output, a Repeat zone whole; optional name; created lists the group
        id; vecto_fx_graph_describe lists groups) and ungroup (nodes: group ids). set_settings_on_card (node, value
        true/false): the card's "Show Settings on Card", its rows on the card while Node settings is In Attributes
        (display state, not animated; describe lists settings_on_card)."""
        effects = attached().document.effects
        where = (position[0], position[1]) if position else (0.0, 0.0)
        if kind == "add_node":
            return invoke(effects.fx_graph_add_node, style, effect, effect_kind, position=where,
                          expected=expected, operation_id=operation_id)
        if kind == "connect":
            return invoke(effects.fx_graph_connect, style, effect, source, node, port=port, output=output,
                          expected=expected, operation_id=operation_id)
        if kind == "disconnect":
            return invoke(effects.fx_graph_disconnect, style, effect, node, port=port,
                          expected=expected, operation_id=operation_id)
        if kind == "remove_node":
            return invoke(effects.fx_graph_remove_node, style, effect, node,
                          expected=expected, operation_id=operation_id)
        if kind == "move_node":
            return invoke(effects.fx_graph_move_node, style, effect, node, where,
                          expected=expected, operation_id=operation_id)
        if kind == "duplicate_node":
            return invoke(effects.fx_graph_duplicate_node, style, effect, node, where,
                          expected=expected, operation_id=operation_id)
        if kind == "add_value_node":
            return invoke(effects.fx_graph_add_value_node, style, effect, value_kind, position=where,
                          expected=expected, operation_id=operation_id)
        if kind == "drive":
            return invoke(effects.fx_graph_drive, style, effect, node, field, source, output=output,
                          expected=expected, operation_id=operation_id)
        if kind == "undrive":
            return invoke(effects.fx_graph_undrive, style, effect, node, field,
                          expected=expected, operation_id=operation_id)
        if kind == "expose":
            if field is None:
                return invoke(effects.fx_graph_expose, style, effect, node, port=port, name=name,
                              expected=expected, operation_id=operation_id)
            return invoke(effects.fx_graph_expose, style, effect, node, field, name=name,
                          expected=expected, operation_id=operation_id)
        if kind == "set_value":
            return invoke(effects.fx_graph_set_value, style, effect, node, field, value,
                          expected=expected, operation_id=operation_id)
        if kind == "group":
            return invoke(effects.fx_graph_group, style, effect, nodes or [], name=name,
                          expected=expected, operation_id=operation_id)
        if kind == "ungroup":
            return invoke(effects.fx_graph_ungroup, style, effect, nodes or [],
                          expected=expected, operation_id=operation_id)
        if kind == "set_settings_on_card":
            return invoke(effects.fx_graph_set_settings_on_card, style, effect, node, value is not False,
                          expected=expected, operation_id=operation_id)
        raise ValueError("kind is add_node, connect, disconnect, remove_node, move_node, duplicate_node, "
                         "add_value_node, drive, undrive, expose, set_value, group, ungroup or set_settings_on_card")

    @server.tool(annotations=read)
    def vecto_lens_flare_describe(effects: list[dict]) -> dict:
        """Lens Flare FX [{style, effect}] (add one with vecto_effect_add kind "lens_flare"): look (the starter look it
        still matches or null), elements back to front {id, index, kind glow|streak|ghost_chain|lens_dirt|ring|hoop|
        multi_streak|iris|starburst|glint|sparkle|shimmer|caustic|textured|lens_orbs|chroma_fan|moon|image_ghost, name, enabled, amount, parameters {field: value}
        incl. occlusion_response (brightness x visibility^response, 0 ignores occluders), shimmer/shimmer_speed,
        the light-motion behaviours chromatic_growth, length_growth, ring_side_falloff, motion_twinkle and
        ray_motion (0 = none), use_aperture and face_light (hoop, textured, ray kinds, chroma_fan), the LF-7 values
        (inner_radius, rainbow, cone_*, ray_softness, thickness_jitter, complexity, evolution, offset, asymmetry,
        chromatic_split, glow_width, break_up, break_size, break_spread, break_growth, break_slide, break_edge, follow, fog, fog_scale, fog_drift, streaks,
        streak_count, streak_length, streak_thickness, streak_rainbow, streak_motion, arc_softness, fill_gradient, lens_sweep, drift), a textured element's or a ghost's texture,
        texture_name ("none" on ghosts without one), aspect and image (document image ID or null), color, ramp [{id, offset, color}], curves {center_response|edge_response|angle_response:
        [[position, value]]}, group (its group ID or null), animated}, groups [{id, index, name, enabled, parameters
        {strength, offset_x, offset_y, stretch}, tint, members, animated}], occluders [{id (slot), object, animated}],
        field_occluders (Field layer
        count), occlusion_target, lights (lights drawn in the published frame) and source_kind (point|object|cloner|
        particles|generator|group|bright_spots: a Light Object that is a Cloner, particle emitter, generator or Group gives
        one light per member, LF-4a; bright_spots finds the lights in the layer's own image on the GPU, LF-4b), the
        Bright Spots report spot_candidates (analysis cells), detected_lights (lights found in the last rendered frame,
        null until a render reports it asynchronously), spots ([x, y] of each light), spots_current (the report is
        of the published frame) and spots_spaced/spots_over_max (spots past Min Spacing or Max Lights), plus looks, element_kinds, response_curves, element_parameters {field, type,
        minimum, maximum, kinds} and group_parameters. Flicker (lens_flare.flicker/flicker_speed/flicker_seed/flicker_style: smooth, twitchy or pulse) and the
        shared Aperture (lens_flare.aperture_blades/aperture_roundness/aperture_rotation), the population lights
        (lens_flare.use_member_color/use_member_opacity/use_member_size, normalize, max_lights, center_falloff,
        vary_intensity/vary_rotation/vary_spacing, variation_seed), the Bright Spots detection
        (lens_flare.source_mode=bright_spots with spot_threshold, spot_spacing, spot_size_by_area, spot_stability,
        spot_color_from_image, spot_intensity_from_brightness) and lens_flare.quality (exact|fast) are effect
        parameters. Light/Look values (lens_flare.strength,
        lens_flare.position_x, lens_flare.source_mode, lens_flare.light_color, lens_flare.light_object, the lens-surface
        mask lens_flare.dirt_source (generated|image|library)/dirt_surface (vecto_lens_flare_textures)/surface_seed/surface_scale (Library only, never keyed)/dirt_dust/
        dirt_density/dirt_seed..., lens_flare.dirt_image: an image, video, live object or FX output read every frame...) are
        vecto_effect_describe / vecto_effect_set parameters. No Lens Flare parameter is a Field target: Fields
        assigned to the FX (the Field tools with the FX id as owner) are occluders over the light's disc."""
        return invoke(attached().document.effects.lens_flare_describe, effects)

    @server.tool(annotations=edit)
    def vecto_lens_flare_add_element(style: str, effect: str, kind: str, expected: dict, index: int | None = None,
                                     operation_id: str | None = None) -> dict:
        """Add a glow|streak|ghost_chain|lens_dirt|ring|hoop|multi_streak|iris|starburst|glint|sparkle|shimmer|caustic
        element to a Lens Flare (at index, default the end; at most 32);
        created lists its stable element ID."""
        return invoke(attached().document.effects.lens_flare_add_element, style, effect, kind, index=index,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_remove_element(style: str, effect: str, element: str, expected: dict,
                                        operation_id: str | None = None) -> dict:
        """Remove a Lens Flare element (undoable; its tracks return with undo)."""
        return invoke(attached().document.effects.lens_flare_remove_element, style, effect, element, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_duplicate_element(style: str, effect: str, element: str, expected: dict,
                                           index: int | None = None, operation_id: str | None = None) -> dict:
        """Duplicate a Lens Flare element (default just after it) with a fresh ID; created lists the copy."""
        return invoke(attached().document.effects.lens_flare_duplicate_element, style, effect, element, index=index,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_move_element(style: str, effect: str, element: str, index: int, expected: dict,
                                      operation_id: str | None = None) -> dict:
        """Move a Lens Flare element to index (0 is drawn first); its ID and tracks follow it."""
        return invoke(attached().document.effects.lens_flare_move_element, style, effect, element, index,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_rename_element(style: str, effect: str, element: str, name: str, expected: dict,
                                        operation_id: str | None = None) -> dict:
        """Rename a Lens Flare element (1 to 64 bytes)."""
        return invoke(attached().document.effects.lens_flare_rename_element, style, effect, element, name,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_set_element(style: str, effect: str, element: str, expected: dict,
                                     parameters: dict | None = None, ramp: list[dict] | None = None,
                                     curves: dict | None = None, operation_id: str | None = None) -> dict:
        """Set Lens Flare element fields {field: value} in one undo step: amount, the family's attributes from
        element_parameters (e.g. core_radius, length, count, blades, rays, axis), shimmer, chromatic_growth,
        length_growth, ring_side_falloff, motion_twinkle, ray_motion, use_aperture, face_light (hoop, textured, ray
        kinds, chroma_fan), the LF-7 values (inner_radius, inner_softness, rainbow -1..1, cone_direction, cone_spread,
        cone_softness, cone_focus, ray_softness, thickness_jitter, complexity, evolution, offset, asymmetry, chromatic_split,
        glow_width, break_up, break_size, break_spread, break_growth, break_slide, break_edge, follow, fog, fog_scale, fog_drift, streaks, streak_count, streak_length, streak_thickness,
        streak_rainbow, arc_softness, fill_gradient, lens_sweep, drift), enabled, color {type: color, encoding, rgba}, a textured element's or a
        ghost's (ghost_chain, iris, lens_orbs) texture (library name or index from vecto_lens_flare_textures, "none" on
        ghosts), aspect and image (document image ID, "" for the texture); a ramp [{offset 0-1, color, interpolation?,
        midpoint?}] (2-16 stops, []
        uses color; along a ghost chain, across lens orbs, along rays, over a glow or chroma fan);
        and/or response curves {center_response|edge_response|angle_response: [[position 0-1, value 0-1], ...]}
        ([] flat). Keyed like the inspector (Auto Key, enabled tracks). Another family's field refuses
        not_applicable; unknown fields unknown_property."""
        return invoke(attached().document.effects.lens_flare_set_element, style, effect, element, parameters,
                      ramp=ramp, curves=curves, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_vary(style: str, effect: str, expected: dict, seed: int = 1,
                              operation_id: str | None = None) -> dict:
        """Variations: replace the Lens Flare look's macros and element values with a seeded take of the same look
        in one undo step (same seed, same take). Takes vary from the reference look's own values (the look whose
        element kinds and names the FX still follows), so repeated calls never drift; Size/Intensity stay within
        +-8 %. Keeps the Light Source, Lens Center, Aperture, occluders and animation."""
        return invoke(attached().document.effects.lens_flare_vary, style, effect, seed, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_apply_look(style: str, effect: str, look: str, expected: dict,
                                    operation_id: str | None = None) -> dict:
        """Apply a starter look (clean_spherical, anamorphic_night, desert_sun, hyperdrive, subtle_glint, star_burst,
        crystal_sparkle, vintage_prime): replaces
        the elements and Look macros, keeps the Light Source and Lens Center; refuses unknown_look."""
        return invoke(attached().document.effects.lens_flare_apply_look, style, effect, look, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_lens_flare_textures() -> dict:
        """The built-in Lens Flare texture libraries (LF-5, original and procedural): optical textures a Textured
        element draws (set its texture field by name or index with vecto_lens_flare_set_element; its image field
        takes a document image ID instead, "" for none) and lens-surface textures for lens_flare.dirt_surface
        (with lens_flare.dirt_source "library"), each {index, name, label}."""
        return invoke(attached().document.effects.lens_flare_textures)

    @server.tool(annotations=read)
    def vecto_lens_flare_presets(category: str | None = None) -> dict:
        """The Lens Flare preset library (LF-3): built-in presets (read-only; the eight starter looks keep their look
        IDs) then the user's My Presets, each {id, name, category, tags, builtin, favorite, elements (kinds),
        groups}; category filters by a category, "Favorites" or "My Presets". Also lists categories."""
        return invoke(attached().document.effects.lens_flare_presets, category)

    @server.tool(annotations=edit)
    def vecto_lens_flare_apply_preset(style: str, effect: str, preset: str, expected: dict, keep: bool = True,
                                      operation_id: str | None = None) -> dict:
        """Apply a gallery preset by ID in one undo step: its look, Flicker, Aperture, Lens Surface, elements and
        groups replace the FX's (fresh IDs). keep=true keeps the Light Source, Lens Center, their animation and the
        occluders; keep=false resets them and removes the FX's Lens Flare tracks and occluders. Refuses not_found."""
        return invoke(attached().document.effects.lens_flare_apply_preset, style, effect, preset, keep=keep,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_merge_preset(style: str, effect: str, preset: str, expected: dict,
                                      operation_id: str | None = None) -> dict:
        """Add Its Elements: append a preset's elements and groups with fresh IDs (created lists them); refuses
        limit_exceeded beyond 32 elements or 16 groups."""
        return invoke(attached().document.effects.lens_flare_merge_preset, style, effect, preset, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_save_preset(style: str, effect: str, name: str, expected: dict, category: str = "Cinematic",
                                     tags: list[str] | None = None, favorite: bool = False,
                                     operation_id: str | None = None) -> dict:
        """Save as Preset: the FX's look, elements and groups (never its light or occluders) join My Presets with a
        name, a category from vecto_lens_flare_presets' categories, up to 8 tags and a favourite flag."""
        return invoke(attached().document.effects.lens_flare_save_preset, style, effect, name, category=category,
                      tags=tags, favorite=favorite, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_edit_preset(action: str, expected: dict, preset: str | None = None, name: str | None = None,
                                     favorite: bool = True, path: str | None = None,
                                     presets: list[str] | None = None, operation_id: str | None = None) -> dict:
        """Edit the preset library: action rename (preset, name; user presets only), delete (preset; user only),
        duplicate (preset; any preset into My Presets), favorite (preset, favorite), import (path of a .vflare
        file) or export (presets IDs, path)."""
        fx = attached().document.effects
        calls = {
            "rename": lambda: fx.lens_flare_rename_preset(preset, name, expected=expected, operation_id=operation_id),
            "delete": lambda: fx.lens_flare_delete_preset(preset, expected=expected, operation_id=operation_id),
            "duplicate": lambda: fx.lens_flare_duplicate_preset(preset, expected=expected, operation_id=operation_id),
            "favorite": lambda: fx.lens_flare_favorite_preset(preset, favorite, expected=expected,
                                                              operation_id=operation_id),
            "import": lambda: fx.lens_flare_import_presets(path, expected=expected, operation_id=operation_id),
            "export": lambda: fx.lens_flare_export_presets(presets or [], path, expected=expected,
                                                           operation_id=operation_id),
        }
        if action not in calls:
            raise ValueError("action is rename, delete, duplicate, favorite, import or export")
        return invoke(calls[action])

    @server.tool(annotations=edit)
    def vecto_lens_flare_add_occluder(style: str, effect: str, object: str, expected: dict,
                                      operation_id: str | None = None) -> dict:
        """Add a Mask-object occluder (a drawn object between the light and the camera; at most 16) to a Lens Flare:
        the light's visibility over its disc fades each element by its occlusion_response (ghosts and dirt fast,
        glows gently and towards the visible side). created lists the slot ID; refuses invalid_reference (Fields
        occlude as the FX's Field layers instead)."""
        return invoke(attached().document.effects.lens_flare_add_occluder, style, effect, object, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_remove_occluder(style: str, effect: str, occluder: str, expected: dict,
                                         operation_id: str | None = None) -> dict:
        """Remove a Lens Flare occluder slot (undoable; its tracks return with undo); refuses unknown_occluder."""
        return invoke(attached().document.effects.lens_flare_remove_occluder, style, effect, occluder,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_set_occluder(style: str, effect: str, occluder: str, expected: dict,
                                      object: str | None = None, operation_id: str | None = None) -> dict:
        """Point a Lens Flare occluder slot at another drawn object (omit object to empty it); keyed with Step keys
        like the inspector's picker (Auto Key, enabled tracks at lens_flare.occluder.<slot>)."""
        return invoke(attached().document.effects.lens_flare_set_occluder, style, effect, occluder, object,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_group_elements(style: str, effect: str, elements: list[str], expected: dict,
                                        name: str | None = None, operation_id: str | None = None) -> dict:
        """Group Selected (LF-2b): Lens Flare elements join a new neutral group (Strength 100 %, no Offset,
        Stretch 100 %, white Tint) and move to the first one's place; created lists the group ID (at most 16)."""
        return invoke(attached().document.effects.lens_flare_group_elements, style, effect, elements, name=name,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_ungroup(style: str, effect: str, group: str, expected: dict,
                                 operation_id: str | None = None) -> dict:
        """Ungroup a Lens Flare group: its members stay in place, ungrouped (undoable); refuses unknown_group."""
        return invoke(attached().document.effects.lens_flare_ungroup, style, effect, group, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_set_group(style: str, effect: str, group: str, expected: dict,
                                   parameters: dict | None = None, name: str | None = None,
                                   operation_id: str | None = None) -> dict:
        """Set Lens Flare group fields {field: value} (strength, offset_x, offset_y, stretch, enabled, tint colour)
        and/or rename it; keyed like the inspector (Auto Key, enabled tracks at lens_flare.group.<id>.<field>).
        describe lists groups with members and group_parameters with ranges."""
        return invoke(attached().document.effects.lens_flare_set_group, style, effect, group, parameters, name=name,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_lens_flare_move_to_group(style: str, effect: str, element: str, expected: dict,
                                       group: str | None = None, operation_id: str | None = None) -> dict:
        """Move a Lens Flare element into a group (after its last member) or, omitting group, out of its group."""
        return invoke(attached().document.effects.lens_flare_move_to_group, style, effect, element, group,
                      expected=expected, operation_id=operation_id)

    @server.tool(annotations=read)
    def vecto_fx_bake_describe(bakers: list[dict]) -> dict:
        """FX Bakers [{style, effect}] (add one with vecto_effect_add kind "fx_baker"; Format/Range/Auto Re-bake are
        the parameters fx_baker.format, fx_baker.range, fx_baker.auto_rebake of vecto_effect_set): settings, owners,
        status not_baked|baking|baked|stale|partially_stale|partially_baked, frames {first, last, count, baked,
        stale, missing}, frame-state runs, disk_bytes, folder, progress and the last stop message."""
        return invoke(attached().document.effects.bake_describe, bakers)

    @server.tool(annotations=edit)
    def vecto_fx_bake(bakers: list[dict], expected: dict, mode: str = "bake", wait: bool = True,
                      operation_id: str | None = None) -> dict:
        """The inspector's Bake (mode "bake": missing and stale frames of each Baker's range) or Re-bake Stale
        ("rebake_stale") as a desktop job; bakes write cache files only (no undo step, the document is unchanged).
        A Baker already baking refuses 'busy'. wait=false returns job_id at once: poll vecto_job, cancel with
        vecto_job_cancel."""
        return invoke(attached().document.effects.bake, bakers, mode=mode, wait=wait, expected=expected,
                      operation_id=operation_id)

    @server.tool(annotations=edit.model_copy(update={"destructive_hint": True}))  # deletes files, no undo
    def vecto_fx_bake_clear(bakers: list[dict], expected: dict, operation_id: str | None = None) -> dict:
        """Clear Bake: delete the FX Bakers' stored frames (cancelling running bakes). Not undoable; the document
        is unchanged."""
        return invoke(attached().document.effects.clear_bake, bakers, expected=expected, operation_id=operation_id)
