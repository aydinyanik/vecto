"""Style tags and FX stacks through the desktop's own Style and FX commands (API-015), FX Baker bakes (API-036)."""
import time


def _refs(effects):
    """``[{"style", "effect"}]`` from dicts or ``(style, effect)`` tuples."""
    return [dict(item) if isinstance(item, dict) else {"style": item[0], "effect": item[1]} for item in effects]


class _Commands:
    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def _edit(self, method, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate(method, params, **options)


class Styles(_Commands):
    """Style tags: shareable appearance processors holding fills, strokes and ordered FX (API-015).

    Tags are addressed by stable IDs from ``describe``; index 0 is the leftmost tag (processed first). A
    linked tag shares its definition with other owners, so FX edits reach every owner. Each call records at
    most one undo step; refusals change nothing; the selection never changes.
    """

    def describe(self, targets: list[str]):
        """Per target: ``style_tags`` left to right with ``id``, ``definition``, ``name``, ``enabled``,
        ``owners``/``shared``, ``entry_count`` and ``effect_count``."""
        return self.connection.call("style_describe", {"targets": list(targets)})

    def _place(self, kind, params, index, expected, options):
        if index is not None:
            params["index"] = index
        return self._edit("style_edit", kind, params, expected, options)

    def add(self, target: str, *, index: int | None = None, expected: dict | None = None, **options):
        """Add an empty Style tag to an object (default rightmost); ``created`` lists the tag."""
        return self._place("add", {"target": target}, index, expected, options)

    def link(self, tag: str, target: str, *, index: int | None = None, expected: dict | None = None, **options):
        """Give ``target`` a new tag sharing ``tag``'s definition; ``created`` lists the new tag."""
        return self._place("link", {"tag": tag, "target": target}, index, expected, options)

    def copy(self, tag: str, target: str, *, index: int | None = None, expected: dict | None = None, **options):
        """Give ``target`` an independent copy of ``tag``'s Style; ``created`` lists the new tag."""
        return self._place("copy", {"tag": tag, "target": target}, index, expected, options)

    def move(self, tag: str, target: str, index: int, *, expected: dict | None = None, **options):
        """Reorder a tag on its owner, or move it to another object, at slot ``index``."""
        return self._place("move", {"tag": tag, "target": target}, index, expected, options)

    def make_unique(self, tag: str, *, expected: dict | None = None, **options):
        """Give a linked tag its own copy of the definition; ``created`` lists the new definition."""
        return self._edit("style_edit", "unique", {"tag": tag}, expected, options)

    def remove(self, tag: str, *, expected: dict | None = None, **options):
        """Delete a Style tag."""
        return self._edit("style_edit", "remove", {"tag": tag}, expected, options)

    def set_enabled(self, tag: str, enabled: bool, *, expected: dict | None = None, **options):
        """Enable or disable a Style tag."""
        return self._edit("style_edit", "enable", {"tag": tag, "enabled": enabled}, expected, options)


class Effects(_Commands):
    """FX stacks and FX parameters through the desktop's own FX commands (API-015).

    Source parameters (catalog type ``reference``: ``st_map.source_object``, ``light_wrap.source_object``,
    ``light_wrap.point_object``, ``tone.matte_source``, ``mask.source`` …) accept a UUID, None, or
    ``{"owner": uuid, "definition": uuid, "group": uuid}`` for a live FX branch; targets the inspector's picker
    cannot read refuse ``wrong_kind``, unknown IDs ``not_found`` and dependency cycles ``cycle``.
    None uses the incoming image after preceding effects as the UV pass.
    ST Map Field layers use the existing fields methods with the effect ID as owner.

    An FX is addressed by ``{"style", "effect"}``: a Style tag (or definition) ID and the stable FX ID from
    ``describe``; index 0 is the top of the stack (runs first). Parameter values are authored intent units
    (opacity 0-1). Auto Key and enabled tracks key at the current frame as on the desktop. Each call records at
    most one undo step; refusals change nothing; the object selection never changes.
    """

    def catalog(self, kinds: list[str] | None = None):
        """Every FX kind (``kind``, ``name``, ``category``, ``container``, ``addable``, ``parameter_count``);
        naming up to 16 ``kinds`` adds their ``parameters`` (field, type, range, mode ``choices``)."""
        return self.connection.call("effect_catalog", {} if kinds is None else {"kinds": list(kinds)})

    def describe(self, targets: list[str]):
        """Per target: ``style_tags`` with their ``effects`` top to bottom: ``id``, ``index``, ``kind``,
        ``enabled``, ``group``, ``parameters`` {field: base value} and ``animated`` fields."""
        return self.connection.call("effect_describe", {"targets": list(targets)})

    def add(self, target: str, kind: str, *, index: int | None = None, expected: dict | None = None, **options):
        """Add an FX of ``kind`` to a Style tag/definition (at ``index``, default the end), or to an object,
        which gets a new Style tag holding it (``created_styles``); ``created`` lists the FX."""
        params = {"target": target, "effect_kind": kind}
        if index is not None:
            params["index"] = index
        return self._edit("effect_edit", "add", params, expected, options)

    def duplicate(self, style: str, effect: str, *, index: int | None = None, expected: dict | None = None, **options):
        """Duplicate an FX (default just below it); ``created`` lists the copy."""
        params = {"effect": {"style": style, "effect": effect}}
        if index is not None:
            params["index"] = index
        return self._edit("effect_edit", "duplicate", params, expected, options)

    def remove(self, style: str, effect: str, *, expected: dict | None = None, **options):
        """Delete an FX (a Style left without fills, strokes and FX loses its tags, as on the desktop)."""
        return self._edit("effect_edit", "remove", {"effect": {"style": style, "effect": effect}}, expected, options)

    def move(self, style: str, effect: str, index: int, *, expected: dict | None = None, **options):
        """Move an FX to ``index`` in its stack (0 is the top)."""
        return self._edit("effect_edit", "move", {"effect": {"style": style, "effect": effect}, "index": index},
                          expected, options)

    def remove_many(self, effects: list[dict], *, expected: dict | None = None, **options):
        """Delete up to 32 FX ``{style, effect}`` in one undo step; a group's children go with it."""
        return self._edit("effect_edit", "remove_many", {"effects": _refs(effects)}, expected, options)

    def move_to(self, effects: list[dict], target: str, *, anchor: str | None = None, position: str = "after",
                expected: dict | None = None, **options):
        """Move up to 32 FX ``{style, effect}`` to a Style tag/definition or object (its last Style, or a new
        FX-only one), keeping IDs, animation and bound masks, in one undo step. ``anchor`` names an FX of a Style
        target and ``position`` is ``before``, ``after`` or ``inside`` (its FX Group); without an anchor the FX go
        to the end of the stack, outside groups, which also moves them out of a group in their own Style."""
        params = {"effects": _refs(effects), "target": target}
        if anchor is not None:
            params["anchor"] = anchor
            params["position"] = position
        return self._edit("effect_edit", "move_to", params, expected, options)

    def set_enabled(self, style: str, effect: str, enabled: bool, *, expected: dict | None = None, **options):
        """Enable or bypass an FX."""
        return self._edit("effect_edit", "enable", {"effect": {"style": style, "effect": effect}, "enabled": enabled},
                          expected, options)

    def set_ramp(self, effects, stops: list[dict], *, expected: dict | None = None, **options):
        """Replace the color ramp of Gradient Map, Noise, Light Rays and other ramp FX with 2-256
        ``{"offset", "color"}`` stops in one undo step."""
        return self._edit("effect_edit", "set", {"effects": _refs(effects), "parameters": {}, "ramp": list(stops)},
                          expected, options)

    def set(self, effects, parameters: dict, *, expected: dict | None = None, **options):
        """Set FX parameters ``{field: value}`` (catalog fields: numbers, Booleans, mode tokens, colour objects,
        text, object IDs; ``reference_list`` fields such as ``halftone.shapes`` take a list of object IDs)
        on every FX in ``effects``; each FX must carry every field."""
        return self._edit("effect_edit", "set", {"effects": _refs(effects), "parameters": dict(parameters)},
                          expected, options)

    # FX curves: every falloff, remap, response or profile curve and Curves / HSV Curves channel the
    # inspector edits in a curve editor (catalog ``profiles`` per kind), through the editor's own edit.
    def profiles(self, style: str, effect: str, curve: str | None = None):
        """An FX's curves: ``curve``, ``label``, value ``minimum``/``maximum``, ``replace_values`` support,
        authored ``points`` (``id``, ``position``, ``value``, ``in_handle``/``out_handle`` {x, y}, ``linked``,
        ``animated`` fields), the current frame's ``displayed_points`` and ``animated``; ``curve`` names one."""
        params = {"effect": {"style": style, "effect": effect}}
        if curve is not None:
            params["curve"] = curve
        return self.connection.call("effect_profiles", params)

    def set_profile(self, style: str, effect: str, curve: str, points: list[dict], *, replace_values: bool = False,
                    expected: dict | None = None, **options):
        """Set one FX curve to 2-64 points ``{"id"?, "position"?, "value"?, "in_handle"?, "out_handle"?,
        "linked"?}`` sorted from position 0 to 1, values within the curve's range. An ``id`` is a current point
        (omitted fields keep its current-frame values); a point without one is new and needs position and value,
        except that the first and last keep the endpoints' IDs. ``replace_values`` is the curve editor's
        whole-profile apply (presets, reset). Keyed like the curve editor: Auto Key and enabled point tracks key
        at the current frame; animated points cannot be removed."""
        params = {"effect": {"style": style, "effect": effect}, "curve": curve, "points": [dict(p) for p in points]}
        if replace_values:
            params["replace_values"] = True
        return self._edit("effect_edit", "set_profile", params, expected, options)

    # Depth of Field (kind ``focus_blur``): the focus pipette through the inspector's native command; every
    # other setting is a catalog parameter of ``set`` (``focus_blur.*``, the depth Image ``focus_blur.depth_source``,
    # the aperture artwork ``focus_blur.aperture_source``: any object, or None for the iris).
    def focus_blur_focus_at(self, style: str, effect: str, point, *, expected: dict | None = None, **options):
        """The focus pipette: read the depth under ``point`` ``(x, y)`` (document coordinates) from the FX's depth
        Image and set Focus Distance in one undo step (keyed when Auto Key or an enabled track applies). Refuses off
        the depth Image, on pixels without depth and while the Image is not decoded."""
        x, y = point
        params = {"effect": {"style": style, "effect": effect}, "point": [float(x), float(y)]}
        return self._edit("effect_edit", "focus_blur_focus_at", params, expected, options)

    def focus_blur_aperture_preset(self, style: str, effect: str, preset: str, *, expected: dict | None = None, **options):
        """Create editable, hidden aperture artwork from a preset and use it as the FX's ``focus_blur.aperture_source``,
        in one undo step (keyed when Auto Key or an enabled track applies). ``preset``: Circle, Triangle, Square,
        Pentagon, Hexagon, Octagon, Donut, Star 3, Star 4, Star 5, Heart or Cross."""
        params = {"effect": {"style": style, "effect": effect}, "preset": preset}
        return self._edit("effect_edit", "focus_blur_aperture_preset", params, expected, options)

    def reaction_diffusion_freeze(self, style: str, effect: str, *, expected: dict | None = None, **options):
        """Store the running Live Reaction Diffusion pattern in the document as it is now, in one undo step.
        Renders and exports then show this capture. Needs the FX running on the canvas; refuses with
        ``not_running`` otherwise and ``not_applicable`` for Timeline mode or before anything has grown."""
        params = {"effect": {"style": style, "effect": effect}}
        return self._edit("effect_edit", "reaction_diffusion_freeze", params, expected, options)

    def reaction_diffusion_unfreeze(self, style: str, effect: str, *, expected: dict | None = None, **options):
        """Remove the frozen Live Reaction Diffusion capture, in one undo step."""
        params = {"effect": {"style": style, "effect": effect}}
        return self._edit("effect_edit", "reaction_diffusion_unfreeze", params, expected, options)

    def lenia_freeze(self, style: str, effect: str, *, expected: dict | None = None, **options):
        """Store the running Live Lenia creatures in the document as they are now, in one undo step. Renders and
        exports then show this capture. Needs the FX running on the canvas; refuses with ``not_running`` otherwise
        and ``not_applicable`` for Timeline mode or before anything has grown."""
        params = {"effect": {"style": style, "effect": effect}}
        return self._edit("effect_edit", "lenia_freeze", params, expected, options)

    def lenia_unfreeze(self, style: str, effect: str, *, expected: dict | None = None, **options):
        """Remove the frozen Live Lenia capture, in one undo step."""
        params = {"effect": {"style": style, "effect": effect}}
        return self._edit("effect_edit", "lenia_unfreeze", params, expected, options)

    # FX Graph (FXG-1, docs/features/fx-graph.md): an FX item whose filters are nodes of an image graph. Add one
    # with ``edit(kind="add", type="fx_graph")``; its Input, Composition, Blend mode and Opacity are the ordinary
    # parameters ``group_input``, ``group_composition``, ``blend_mode`` and ``group_opacity``. Each filter node is an
    # ordinary FX whose ID is the node's ID, so its parameters use ``set`` and the other FX methods. Merge nodes
    # (``merge``) draw Front over Back with their ``blend_mode`` and ``opacity``.
    def fx_graph_describe(self, style: str, effect: str):
        """The FX Graph's ``nodes``: ``id``, ``kind`` (fx_input|fx_output|fx_stage|fx_merge or a value node type),
        ``effect`` (the member FX kind), ``position`` [x, y], ``inputs`` [{port, name, source, output}] (``output``
        names the Input node's ``input``, ``original`` or control output) and, on filters and Merge, the driven
        ``parameters`` [{field, source, output}]; ``input_node`` and the ``controls`` [{id, name, type, value,
        minimum, maximum, property}]."""
        return self.connection.call("fx_graph_describe", {"graph": {"style": style, "effect": effect}})

    def _fx_graph(self, kind, style, effect, params, expected, options):
        params["graph"] = {"style": style, "effect": effect}
        return self._edit("fx_graph_edit", kind, params, expected, options)

    def fx_graph_add_node(self, style: str, effect: str, kind: str, *, position: tuple[float, float] = (0.0, 0.0),
                          expected: dict | None = None, **options):
        """Add a node holding a new FX of ``kind`` (any single-input FX kind, frame-history FX such as Echo
        included, ``fx_baker``, ``merge``, ``fx_switch``, or ``fx_repeat`` for a Repeat zone) at ``position`` in
        editor units; ``created`` lists its ID, which is also the new FX's ID (a Repeat zone: Repeat End, then its
        Repeat Begin node)."""
        params = {"effect_kind": kind, "position": [float(position[0]), float(position[1])]}
        return self._fx_graph("add_node", style, effect, params, expected, options)

    def fx_graph_connect(self, style: str, effect: str, source: str, node: str, *, port: int = 0,
                         output: str | None = None, expected: dict | None = None, **options):
        """Wire ``source``'s image into ``node``'s image input ``port`` (Merge: 0 Back, 1 Front; Switch: 0-3). From
        the Input node, ``output`` is ``input`` (default) or ``original``; from a Repeat Begin, ``image`` (default) or
        ``previous``. Loops, non-image wiring and wires leaving a Repeat zone except through its End are refused.
        Into a value node, ``port`` is its value input and ``source`` a value output: a value node's (``output``
        names it when the node has several), a control (``source`` = the Input node, ``output`` = the control ID)
        or a Repeat Begin's ``iteration``."""
        params = {"node": node, "port": port, "source": source}
        if output is not None:
            params["output"] = output
        return self._fx_graph("connect", style, effect, params, expected, options)

    def fx_graph_disconnect(self, style: str, effect: str, node: str, *, port: int = 0,
                            expected: dict | None = None, **options):
        """Leave ``node``'s image input ``port`` unconnected (it then reads a transparent image)."""
        return self._fx_graph("disconnect", style, effect, {"node": node, "port": port}, expected, options)

    def fx_graph_remove_node(self, style: str, effect: str, node: str, *, expected: dict | None = None, **options):
        """Delete a filter or Merge node and its FX; Input and Output always stay."""
        return self._fx_graph("remove_node", style, effect, {"node": node}, expected, options)

    def fx_graph_move_node(self, style: str, effect: str, node: str, position: tuple[float, float], *,
                           expected: dict | None = None, **options):
        """Move a node in the editor (layout only)."""
        params = {"node": node, "position": [float(position[0]), float(position[1])]}
        return self._fx_graph("move_node", style, effect, params, expected, options)

    def fx_graph_duplicate_node(self, style: str, effect: str, node: str, position: tuple[float, float], *,
                                expected: dict | None = None, **options):
        """Copy a filter or Merge node and its FX (new IDs, same settings and animation) to ``position``; the copy
        keeps the original's image inputs. ``created`` lists the copy's ID, which is also its FX's ID."""
        params = {"node": node, "position": [float(position[0]), float(position[1])]}
        return self._fx_graph("duplicate_node", style, effect, params, expected, options)

    # FXG-3: value nodes, driven parameters and controls (docs/features/fx-graph.md, section 15).
    def fx_graph_add_value_node(self, style: str, effect: str, value_kind: str, *,
                                position: tuple[float, float] = (0.0, 0.0), expected: dict | None = None, **options):
        """Add a value node of ``value_kind`` (a node type id such as ``number``, ``add``, ``curve_map``, ``noise``,
        ``time_seconds`` or ``sample_field``; geometry, list, particle and write nodes are refused). ``created`` lists
        its ID."""
        params = {"value_kind": value_kind, "position": [float(position[0]), float(position[1])]}
        return self._fx_graph("add_value_node", style, effect, params, expected, options)

    def fx_graph_drive(self, style: str, effect: str, node: str, field: str, source: str, *,
                       output: str | None = None, expected: dict | None = None, **options):
        """Drive FX parameter ``field`` (as ``set`` names it, e.g. ``blur_radius``) of filter or Merge ``node`` with
        ``source``'s value output (a value node; a control: the Input node with ``output`` = the control ID; or a
        Repeat Begin with ``output`` = ``iteration``, for a node inside its zone, one value per pass). The
        node gains a socket for it. Each object carrying the Style evaluates the value for itself; the parameter's
        own value and keys return when it is undriven."""
        params = {"node": node, "field": field, "source": source}
        if output is not None:
            params["output"] = output
        return self._fx_graph("drive", style, effect, params, expected, options)

    def fx_graph_undrive(self, style: str, effect: str, node: str, field: str, *, expected: dict | None = None,
                         **options):
        """Disconnect parameter ``field`` of ``node`` and remove its socket."""
        return self._fx_graph("undrive", style, effect, {"node": node, "field": field}, expected, options)

    def fx_graph_expose(self, style: str, effect: str, node: str, field: str | None = None, *,
                        port: int | None = None, name: str | None = None, expected: dict | None = None, **options):
        """Expose parameter ``field`` of ``node`` as a new control of the FX Graph (shown with its settings in the
        inspector), with the parameter's type, range and current value, and drive the parameter with it; a Mode
        parameter's control lists its modes (``choices``). On a value node, name its input by ``port`` instead of
        ``field``. ``created`` lists the control ID."""
        if (field is None) == (port is None):
            raise ValueError("name an FX parameter field, or a value node input port")
        params = {"node": node, "field": field} if port is None else {"node": node, "port": port}
        if name is not None:
            params["name"] = name
        return self._fx_graph("expose", style, effect, params, expected, options)

    def fx_graph_set_value(self, style: str, effect: str, node: str, field: str, value, *,
                           expected: dict | None = None, **options):
        """Set a value node setting (``value`` of Number, ``input.0`` …) or, on the Input node, a control
        (``socket.<control ID>``). With Auto Key on, or on a keyed setting, it sets a key at the current frame."""
        params = {"node": node, "field": field, "value": value}
        return self._fx_graph("set_value", style, effect, params, expected, options)

    # Node groups (docs/features/fx-graph.md, section 18): the graph stays flat; groups organize it.
    def fx_graph_group(self, style: str, effect: str, nodes: list[str], *, name: str | None = None,
                       expected: dict | None = None, **options):
        """Group ``nodes`` (node or group IDs of one level; not Input or Output) into a node group, which the
        editor shows as one card with a socket per wire crossing its boundary. A Repeat zone is grouped whole.
        ``created`` lists the group's ID; ``fx_graph_describe`` lists ``groups``."""
        params = {"nodes": list(nodes)}
        if name is not None:
            params["name"] = name
        return self._fx_graph("group", style, effect, params, expected, options)

    def fx_graph_ungroup(self, style: str, effect: str, groups: list[str], *, expected: dict | None = None,
                         **options):
        """Dissolve node ``groups`` (group IDs); what they held returns to the enclosing level."""
        return self._fx_graph("ungroup", style, effect, {"nodes": list(groups)}, expected, options)

    def fx_graph_set_settings_on_card(self, style: str, effect: str, node: str, on_card: bool, *,
                                      expected: dict | None = None, **options):
        """The node card's "Show Settings on Card" (MAT-010c): its setting rows show on the card while the Node
        settings preference is In Attributes. Display state saved with the node; not animated; one undo step.
        ``fx_graph_describe`` lists ``settings_on_card`` per node."""
        params = {"node": node, "value": bool(on_card)}
        return self._fx_graph("set_settings_on_card", style, effect, params, expected, options)

    # Lens Flare (LF-1): Light and Look values (``lens_flare.strength``, ``lens_flare.position_x``,
    # ``lens_flare.source_mode``, ``lens_flare.light_color``, ``lens_flare.light_object``, the lens-surface mask
    # ``lens_flare.dirt_*`` and ``lens_flare.dirt_image``, the Bright Spots ``lens_flare.spot_*`` …) are ordinary parameters
    # of ``set``; the ordered element list, starter looks and Mask-object occluders use the methods below (each
    # one undo step). No Lens Flare parameter is a Field target: the FX's Field layers (target
    # ``lens_flare.occlusion``) are its Field occluders.
    def lens_flare_describe(self, effects):
        """Per Lens Flare FX ``{style, effect}``: ``look`` (the starter look it still matches, or None),
        ``element_count`` and ``elements`` back to front: ``id``, ``index``, ``kind``
        (glow|streak|ghost_chain|lens_dirt), ``name``, ``enabled``, ``amount``, ``parameters`` (the family's fields), ``color``, ``ramp`` [{id, offset,
        color}] and ``animated`` fields (``occlusion_response``: brightness × visibility^response), ``occluders``
        [{id, object, animated}] (Mask-object slots), ``field_occluders`` (its Field layer count),
        ``occlusion_target``, ``lights`` (lights drawn in the published frame) and ``source_kind`` (point|object|
        cloner|particles|generator|group, LF-4a, or bright_spots, LF-4b). Bright Spots adds ``spot_candidates``
        (analysis cells), ``detected_lights`` (found in the last rendered frame; None until the asynchronous report
        arrives), ``spots`` ([x, y] per light), ``spots_current`` and ``spots_spaced``/``spots_over_max`` (spots that give no light). The reply also lists ``looks``, ``element_kinds`` and ``element_parameters``
        (field, type, range, the kinds each acts on)."""
        return self.connection.call("lens_flare_describe", {"effects": _refs(effects)})

    def _lens_flare(self, kind, style, effect, params, expected, options):
        params["effect"] = {"style": style, "effect": effect}
        return self._edit("lens_flare_edit", kind, params, expected, options)

    def lens_flare_add_element(self, style: str, effect: str, kind: str, *, index: int | None = None,
                               expected: dict | None = None, **options):
        """Add an element of any kind (``glow``, ``streak``, ``ghost_chain``, ``lens_dirt``, ``ring``, ``hoop``,
        ``multi_streak``, ``iris``, ``starburst``, ``glint``, ``sparkle``, ``shimmer``, ``caustic``, ``image_ghost``) at ``index``
        (default the end; at most 32); ``created`` lists its stable ID."""
        params = {"element_kind": kind}
        if index is not None:
            params["index"] = index
        return self._lens_flare("add", style, effect, params, expected, options)

    def lens_flare_remove_element(self, style: str, effect: str, element: str, *, expected: dict | None = None,
                                  **options):
        """Remove an element (its tracks stay dormant and return with undo)."""
        return self._lens_flare("remove", style, effect, {"element": element}, expected, options)

    def lens_flare_duplicate_element(self, style: str, effect: str, element: str, *, index: int | None = None,
                                     expected: dict | None = None, **options):
        """Duplicate an element (default just after it) with a fresh ID; ``created`` lists the copy."""
        params = {"element": element}
        if index is not None:
            params["index"] = index
        return self._lens_flare("duplicate", style, effect, params, expected, options)

    def lens_flare_move_element(self, style: str, effect: str, element: str, index: int, *,
                                expected: dict | None = None, **options):
        """Move an element to ``index`` (0 is drawn first); its ID and tracks follow it."""
        return self._lens_flare("move", style, effect, {"element": element, "index": index}, expected, options)

    def lens_flare_rename_element(self, style: str, effect: str, element: str, name: str, *,
                                  expected: dict | None = None, **options):
        """Rename an element (1 to 64 bytes)."""
        return self._lens_flare("rename", style, effect, {"element": element, "name": name}, expected, options)

    def lens_flare_set_element(self, style: str, effect: str, element: str, parameters: dict | None = None, *,
                               ramp=None, curves: dict | None = None, expected: dict | None = None, **options):
        """Set element fields ``{field: value}`` (``amount``, the family's attributes such as ``core_radius``,
        ``length``, ``count``, ``rays`` or ``axis``, ``shimmer``/``shimmer_speed``, the light-motion behaviours
        ``chromatic_growth``, ``length_growth``, ``ring_side_falloff``, ``motion_twinkle`` and ``ray_motion``,
        ``use_aperture``, ``face_light`` (Hoop, Textured, the ray kinds and Chroma Fan), ``enabled``, ``color``; the LF-7
        values (``inner_radius``, ``inner_softness``, ``rainbow``, ``cone_direction``/``cone_spread``/``cone_softness``/``cone_focus``,
        ``ray_softness``, ``thickness_jitter``, ``complexity``, ``evolution``, a streak's ``offset``, ``asymmetry``,
        ``chromatic_split``, ``glow_width``, ``break_up``, ``break_size``, ``break_spread``, ``break_growth`` and
        ``break_slide``, ``break_edge``, ``follow``, a Chroma Fan's ``fog``, ``fog_scale`` and ``fog_drift``, a Ring's or Hoop's ``streaks``, ``streak_count``, ``streak_length``, ``streak_thickness``, ``streak_rainbow`` and ``streak_motion``, a Moon's ``moon_phase``, an Image Ghost's ``ghost_threshold``, ``ghost_knee``, ``highlight_recovery``, ``source_color``, ``ghost_blur``, ``curvature``, ``bounces``, ``bounce_scale``, ``bounce_energy`` and ``flare_lights``, a Hoop's ``arc_softness``, a ghost's ``fill_gradient`` and ``lens_sweep``, Lens Orbs' ``drift``); a Textured
        element's or a ghost's (Ghost Chain, Iris, Lens Orbs) ``texture`` (a library name or index, see
        ``lens_flare_textures``, ``"none"`` on ghosts), ``aspect`` and ``image`` (a document image ID, ``""`` for the
        texture)), a ``ramp`` of ``{offset, color}`` stops (along a Ghost Chain, across Lens Orbs, along each ray, over
        a Glow or a Chroma Fan) and/or response ``curves``
        ``{"center_response"|"edge_response"|"angle_response": [[position, value], ...]}`` (positions 0 to 1, values
        0 to 1, ``[]`` flat); keyed like the inspector (Auto Key, enabled tracks). Another family's field refuses
        ``not_applicable``."""
        params = {"element": element}
        if parameters:
            params["parameters"] = dict(parameters)
        if ramp is not None:
            params["ramp"] = [dict(stop) if isinstance(stop, dict) else {"offset": stop[0], "color": stop[1]}
                              for stop in ramp]
        if curves is not None:
            params["curves"] = {name: [list(point) for point in points] for name, points in dict(curves).items()}
        return self._lens_flare("set", style, effect, params, expected, options)

    def lens_flare_vary(self, style: str, effect: str, seed: int = 1, *, expected: dict | None = None, **options):
        """Variations (LF-2a): replace the look's macros and element values with a seeded take of the same look in
        one undo step (the same seed gives the same take). Takes vary from the reference look's own values (the look
        whose element kinds and names the FX still follows), so repeated calls never drift; the Light Source, Lens
        Center, Aperture, occluders and animation stay."""
        return self._lens_flare("vary", style, effect, {"seed": seed}, expected, options)

    def lens_flare_apply_look(self, style: str, effect: str, look: str, *, expected: dict | None = None, **options):
        """Apply a starter look (``clean_spherical``, ``anamorphic_night``, ``desert_sun``, ``hyperdrive``,
        ``subtle_glint``, ``star_burst``, ``crystal_sparkle``, ``vintage_prime``): replaces the elements and Look macros, keeps the Light Source and Lens Center."""
        return self._lens_flare("apply_look", style, effect, {"look": look}, expected, options)

    def lens_flare_apply_preset(self, style: str, effect: str, preset: str, *, keep: bool = True,
                                expected: dict | None = None, **options):
        """Apply a preset from the preset gallery (LF-3; a built-in ID such as ``desert_sun`` or ``high_noon``, or a
        user preset ID from ``lens_flare_presets``) in one undo step: its look, Flicker, Aperture, Lens Surface,
        elements and groups replace the FX's with fresh IDs. ``keep`` (default) keeps the Light Source, Lens Center,
        their animation and the occluders; ``keep=False`` resets them to a new FX's and removes the FX's Lens Flare
        tracks and occluders. ``created`` lists the new element IDs."""
        return self._lens_flare("apply_preset", style, effect, {"preset": preset, "keep": keep}, expected, options)

    def lens_flare_merge_preset(self, style: str, effect: str, preset: str, *, expected: dict | None = None,
                                **options):
        """Add Its Elements: append a preset's elements and groups with fresh IDs (at most 32 elements and 16
        groups; a larger result refuses ``limit_exceeded``); ``created`` lists the appended element IDs."""
        return self._lens_flare("merge_preset", style, effect, {"preset": preset}, expected, options)

    def lens_flare_presets(self, category: str | None = None):
        """The Lens Flare preset library: built-in presets (read-only) then the user's ("My Presets"), each
        {id, name, category, tags, builtin, favorite, elements (kinds), groups}; ``category`` filters by a category,
        ``"Favorites"`` or ``"My Presets"``. The reply also lists ``categories``."""
        return self.connection.call("lens_flare_presets", {} if category is None else {"category": category})

    def lens_flare_textures(self):
        """The built-in Lens Flare texture libraries (LF-5), original and procedural: ``optical`` (what a Textured
        element draws; its ``texture`` field takes the name or index) and ``surface`` (the Lens Surface's Library
        textures for ``lens_flare.dirt_surface`` with ``lens_flare.dirt_source`` = ``"library"``), each
        {index, name, label}."""
        return self.connection.call("lens_flare_textures", {})

    def _preset_edit(self, kind, params, expected, options):
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("lens_flare_preset_edit", params, **options)

    def lens_flare_save_preset(self, style: str, effect: str, name: str, *, category: str = "Cinematic",
                               tags: list | None = None, favorite: bool = False, expected: dict | None = None,
                               **options):
        """Save as Preset…: the FX's look, elements and groups (never its light or occluders) join My Presets
        with a name, category (one of ``categories``), up to 8 tags and a favourite flag; ``preset`` is the new
        entry."""
        return self._preset_edit("save", {"effect": {"style": style, "effect": effect}, "name": name,
                                          "category": category, "tags": list(tags or []), "favorite": favorite},
                                 expected, options)

    def lens_flare_rename_preset(self, preset: str, name: str, *, expected: dict | None = None, **options):
        """Rename a user preset (built-in presets are read-only: duplicate one to edit it)."""
        return self._preset_edit("rename", {"preset": preset, "name": name}, expected, options)

    def lens_flare_delete_preset(self, preset: str, *, expected: dict | None = None, **options):
        """Delete a user preset; FX already using its look keep it."""
        return self._preset_edit("delete", {"preset": preset}, expected, options)

    def lens_flare_duplicate_preset(self, preset: str, *, expected: dict | None = None, **options):
        """Copy any preset (built-in or user) into My Presets as "<name> Copy"; ``preset`` is the copy."""
        return self._preset_edit("duplicate", {"preset": preset}, expected, options)

    def lens_flare_favorite_preset(self, preset: str, favorite: bool = True, *, expected: dict | None = None,
                                   **options):
        """Mark or unmark a preset as a favourite (per user; shown under Favorites in the gallery)."""
        return self._preset_edit("favorite", {"preset": preset, "favorite": favorite}, expected, options)

    def lens_flare_import_presets(self, path: str, *, expected: dict | None = None, **options):
        """Add every preset of a ``.vflare`` preset file to My Presets; ``presets`` lists them."""
        return self._preset_edit("import", {"path": path}, expected, options)

    def lens_flare_export_presets(self, presets: list, path: str, *, expected: dict | None = None, **options):
        """Write presets (built-in or user IDs) to one portable ``.vflare`` preset file (versioned JSON)."""
        return self._preset_edit("export", {"presets": list(presets), "path": path}, expected, options)

    def lens_flare_add_occluder(self, style: str, effect: str, object: str, *, expected: dict | None = None,
                                **options):
        """Add a Mask-object occluder (a drawn object between the light and the camera; at most 16). Visibility
        over the light's disc fades each element by its Occlusion Response; ``created`` lists the new slot ID.
        Fields occlude as the FX's Field layers (``fields`` methods, target ``lens_flare.occlusion``)."""
        return self._lens_flare("add_occluder", style, effect, {"object": object}, expected, options)

    def lens_flare_remove_occluder(self, style: str, effect: str, occluder: str, *, expected: dict | None = None,
                                   **options):
        """Remove an occluder slot (its tracks stay dormant and return with undo)."""
        return self._lens_flare("remove_occluder", style, effect, {"occluder": occluder}, expected, options)

    def lens_flare_set_occluder(self, style: str, effect: str, occluder: str, object: str | None = None, *,
                                expected: dict | None = None, **options):
        """Point an occluder slot at another object (None empties it); keyed with Step keys like the inspector's
        picker (Auto Key, enabled tracks) at ``lens_flare.occluder.<slot>``."""
        params = {"occluder": occluder}
        if object is not None:
            params["object"] = object
        return self._lens_flare("set_occluder", style, effect, params, expected, options)

    def lens_flare_group_elements(self, style: str, effect: str, elements, *, name: str | None = None,
                                  expected: dict | None = None, **options):
        """Group Selected (LF-2b): the elements join a new neutral group (Strength 100 %, no Offset, Stretch
        100 %, white Tint) and move together to the first one's place; ``created`` lists the group ID. At most 16
        groups; an element of another group moves to the new one."""
        params = {"elements": list(elements)}
        if name is not None:
            params["name"] = name
        return self._lens_flare("group", style, effect, params, expected, options)

    def lens_flare_ungroup(self, style: str, effect: str, group: str, *, expected: dict | None = None, **options):
        """Ungroup: the members stay where they are, ungrouped; the group goes (its tracks stay dormant and
        return with undo)."""
        return self._lens_flare("ungroup", style, effect, {"group": group}, expected, options)

    def lens_flare_set_group(self, style: str, effect: str, group: str, parameters: dict | None = None, *,
                             name: str | None = None, expected: dict | None = None, **options):
        """Set group fields ``{field: value}`` (``strength``, ``offset_x``, ``offset_y``, ``stretch``, ``enabled``,
        ``tint``) and/or rename the group; keyed like the inspector (Auto Key, enabled tracks) at
        ``lens_flare.group.<id>.<field>``."""
        params = {"group": group}
        if parameters:
            params["parameters"] = dict(parameters)
        if name is not None:
            params["name"] = name
        return self._lens_flare("set_group", style, effect, params, expected, options)

    def lens_flare_move_to_group(self, style: str, effect: str, element: str, group: str | None = None, *,
                                 expected: dict | None = None, **options):
        """Move an element into a group (after its last member), or out of its group with ``group=None`` (it
        stays in place): the element list's drag in and out."""
        params = {"element": element}
        if group is not None:
            params["group"] = group
        return self._lens_flare("join_group", style, effect, params, expected, options)

    # FX Baker (API-036): add with ``add(target, "fx_baker")``; Format / Range / Auto Re-bake are the parameters
    # ``fx_baker.format`` (lossless|compact), ``fx_baker.range`` (playback_range|whole_timeline|current_frame) and
    # ``fx_baker.auto_rebake`` through ``set``; bypass with ``set_enabled``.
    def bake_describe(self, bakers):
        """Per FX Baker ``{style, effect}``: ``format``, ``range``, ``auto_rebake``, ``enabled``, ``owners``,
        ``status`` (not_baked|baking|baked|stale|partially_stale|partially_baked), ``frames`` {first, last, count,
        baked, stale, missing}, frame-state ``runs`` of the first owner, ``disk_bytes``, ``folder``, ``progress`` and
        the last stop ``message``."""
        return self.connection.call("fx_bake_describe", {"bakers": _refs(bakers)})

    def bake(self, bakers, *, mode: str = "bake", wait: bool = True, timeout: float = 600,
             expected: dict | None = None, **options):
        """The inspector's Bake (``mode="bake"``: the range's missing and stale frames) or Re-bake Stale
        (``"rebake_stale"``) as a job; bakes write cache files only (no undo step). With ``wait`` returns the job's
        final record (``status`` completed|failed|cancelled, ``frames``, ``bakers`` described)."""
        params = {"bakers": _refs(bakers), "mode": mode, "expected": self._state(expected)}
        submitted = self.connection.mutate("fx_bake", params, **options)
        if not wait or "job_id" not in submitted:
            return submitted
        return self.wait(submitted["job_id"], timeout=timeout, raise_on_failure=True)

    def clear_bake(self, bakers, *, expected: dict | None = None, **options):
        """Clear Bake: delete the Bakers' stored frames (cancelling their bakes). Not undoable; the document is
        unchanged."""
        return self.connection.mutate("fx_bake_clear", {"bakers": _refs(bakers), "expected": self._state(expected)},
                                      **options)

    def bake_status(self, job_id: str):
        return self.connection.call("job", {"job_id": job_id})

    def cancel_bake(self, job_id: str, **options):
        return self.connection.mutate("job_cancel", {"job_id": job_id}, **options)

    def wait(self, job_id: str, *, timeout: float = 600, interval: float = 0.05, raise_on_failure: bool = False):
        """Poll an FX bake job until it is completed, failed or cancelled; raises ``TimeoutError`` otherwise."""
        deadline = time.monotonic() + timeout
        while True:
            result = self.bake_status(job_id)
            if result["status"] in ("completed", "failed", "cancelled"):
                if raise_on_failure and result["status"] == "failed":
                    from .client import VectoError  # client imports this module first
                    raise VectoError(result.get("code", "operation_failed"), result.get("message", ""), result)
                return result
            if time.monotonic() >= deadline:
                raise TimeoutError(f"FX bake job {job_id} is still {result['status']}; query the same job ID")
            time.sleep(interval)
