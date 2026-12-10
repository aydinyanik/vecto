"""API-020 node graph tools, registered on the stdio server by ``register``."""


def register(server, attached, invoke, read, edit):
    def graphs():
        return attached().document.graphs

    @server.tool(annotations=read)
    def vecto_graph_catalog(kinds: list[str] | None = None) -> dict:
        """Creatable graph node kinds {kind, type (primitive/modifier/field subtype), label, family, category,
        inputs, output}; kinds named in `kinds` (<= 32) also list ports with types and native parameters. Also the
        Node FX presets {id, category, name}."""
        return invoke(graphs().catalog, kinds)

    @server.tool(annotations=read)
    def vecto_graph_describe(targets: list[str] | None = None, refs: list[dict] | None = None) -> dict:
        """Graph tags of objects (`targets`) or explicit refs (`refs`: [{owner, graph, path?}], path enters group
        nodes): nodes {id, kind, type, name, inputs [{port, type, property, source {node, socket}}], outputs
        [{socket, type}], parameters [{target, property, field, type, value, animated}]}, interface sockets, link,
        diagnostics. Parameter `property` addresses feed vecto_graph_set and timeline keys."""
        return invoke(graphs().describe, targets, refs)

    @server.tool(annotations=edit)
    def vecto_graph_edit(kind: str, expected: dict, targets: list[str] | None = None, graph: dict | None = None,
                         addresses: list[dict] | None = None, preset: str | None = None,
                         component_only: bool = False, index: int | None = None, destination: str | None = None,
                         copy: bool = False, operation_id: str | None = None) -> dict:
        """Graph tags, one undo step: kind add (targets: objects get the default Vector2 -> Write Position graph and
        become selected), apply_preset (addresses [{target, property}] Number/Vec2D, preset id), remove (graph),
        move (graph, index), transfer (graph, destination, copy), instance (graph, destination), make_unique (graph).
        Returns created graph IDs."""
        g, o = graphs(), {"expected": expected, "operation_id": operation_id}
        actions = {
            "add": lambda: g.add(targets or [], **o),
            "apply_preset": lambda: g.apply_preset(addresses or [], preset, component_only=component_only, **o),
            "remove": lambda: g.remove(graph, **o), "move": lambda: g.move(graph, index, **o),
            "transfer": lambda: g.transfer(graph, destination, copy=copy, **o),
            "instance": lambda: g.instance(graph, destination, **o), "make_unique": lambda: g.make_unique(graph, **o)}
        if kind not in actions:
            raise ValueError(f"kind is one of {', '.join(actions)}")
        return invoke(actions[kind])

    @server.tool(annotations=edit)
    def vecto_graph_node(kind: str, graph: dict, expected: dict, nodes: list[str] | None = None,
                         node_kind: str | None = None, type: str | None = None, name: str | None = None,
                         position: dict | None = None, instance: bool = False, definition: str | None = None,
                         port: int | None = None, socket: str = "", interpretation: str | None = None,
                         main: bool | None = None, on_card: bool = True, precision: int | None = None,
                         normal: str | None = None, index: int | None = None, attribute: str | None = None,
                         object: str | None = None, relative_path: str | None = None,
                         texture_kind: str | None = None, target: str | None = None, channel: str | None = None,
                         texture: int | None = None, path: str | None = None, storage: str = "linked",
                         operation_id: str | None = None) -> dict:
        """Nodes of one graph {owner, graph, path?}, one undo step: kind add (node_kind from vecto_graph_catalog,
        type for subtypes, position {x, y}, name), rename (nodes [id], name), delete (nodes), duplicate (nodes,
        position = offset, instance), make_unique (nodes), arrange (two or more nodes, or none for every
        node: Auto Arrange by data flow, positions only), group (nodes, name), ungroup (group nodes), add_group
        (definition, position), expose_input (nodes [id], port), expose_output (nodes [id], socket). Returns
        created node IDs. node_kind set_appearance (type set_appearance; wire geometry into port 0 and its output on
        to Combine Geometry or the Geometry Output) draws that geometry with its own fills and strokes in place of
        the object's (vecto_appearance targets "<object>:<node>"; parameters set_appearance.set_fill|set_stroke
        keep a half of the incoming look when false; port 1 Selection takes a Boolean sampled per curve, so only
        the curves that give true take the look and a partly selected shape is split in two; ports 2-5 Fill Color,
        Fill Opacity 0-1, Stroke Color, Stroke Width take a value or one sampled per curve and replace that value
        of the node's first fill or stroke, unwired they keep the authored value). An Object Properties read node's
        Boolean parameter source_look (on by default) draws geometry read through its Geometry socket with the
        source object's own fills and strokes instead of this object's. set_appearance and fx_rasterize (type rasterize or
        rasterize_attribute) can be added inside a node group (ref with path): their fills then belong to the
        group, shared by every placement, as targets "<object>:<placement>/<node>"; a Rasterize node's image
        leaves the group through an Image output socket (expose_output). Image nodes of an object's graph: node_kind fx_rasterize (type rasterize; wire geometry
        into port 0; its fills are vecto_appearance targets "<object>:<node>"; type rasterize_attribute fills each
        curve with its named attribute, set with image_source attribute), fx_stage type object_image
        (parameters effect.<node>.object_image.source|stage|channel), fx_stage type combine_channels (Red, Green,
        Blue, Alpha image inputs on ports 0-3, packed into one Color image; parameters
        effect.<node>.combine_channels.red_source|green_source|blue_source|alpha_source = red|green|blue|alpha|
        luminance), fx_stage/fx_merge per FX kind, fx_output
        (a named Image Output; several per graph, names unique, the first is Main). image_output (nodes [id],
        interpretation color|data, main true, precision 16|8 for a Data output's one-channel storage, normal
        opengl|directx for a Material's Normal channel) sets an Image Output's structure; material_channel (name,
        interpretation) adds a channel to a Material's graph: a constant of its geometry into a new Image Output
        (Emissive: Color black, Opacity: Data 1, other names Data 0.5); move_output (nodes [id], index) moves an
        Image Output to that place among the outputs (a Material's channel order); image_source (nodes [id],
        interpretation color|data, attribute) sets a Rasterize or Object Image node's Interpretation (Data: the
        value you see, 50 % grey = 0.5) and a Rasterize Attribute node's attribute name; read_output (nodes [id], name)
        makes an Object Image read the lower graph's output of that name ("" reads its Source). settings_on_card
        (nodes, on_card true/false) sets the cards' "Show Settings on Card": their setting rows show on the card
        while Node settings is In Attributes (display state, not animated; describe lists settings_on_card).
        reference (nodes, object | relative_path) sets the object the nodes read, for kinds the catalog lists with
        reference true (property Read/Write, Raycast, Sample Field and other query nodes, object-reading
        modifiers): object is an object ID and makes the reference absolute (omit both to clear it);
        relative_path is relative to the graph's object: Owner, Owner/Parent, Owner/Child("Name"), steps chained.
        texture_source (nodes [id], texture_kind image|imported|artboard|group|material_channel|none, target,
        channel, texture) sets what a Material graph's Image Texture (image; imported: texture number `texture`
        embedded in the glTF reference `target`) or Canvas Texture (artboard, group, material_channel with a 2D
        Material object's channel name) reads; a group takes its current bounds. Describe lists texture_source
        {kind, target, channel?, texture?, bounds?}; refuses invalid_source (missing, wrong kind, cycle). With
        texture_kind image, path (a PNG or JPEG file, storage linked|embedded) replaces target: the file becomes a
        hidden document Image, no layer is placed; describe adds its file path. An Image Texture whose file name
        ends in a number (wood_0012.png) plays its numbered neighbors as an animation through its parameters
        shader.timing frame|time|range, shader.range_start, range_end, loops, frame_start, frame_end, frame_rate,
        start_offset (whole numbers, keyable). calculate_frames (nodes) sets frame_start/frame_end to the first and
        last file numbers in the folder; reload_texture (nodes) reads the image file from disk again.
        Describe lists each such node's reference {mode, object, relative_path, resolved}. Refuses not_found,
        not_applicable (no object reference, a track node, Sample Field given a non-Field) and cycle."""
        g, o, n = graphs(), {"expected": expected, "operation_id": operation_id}, nodes or []
        actions = {
            "add": lambda: g.add_node(graph, node_kind, type=type, position=position, name=name, **o),
            "rename": lambda: g.rename_node(graph, n[0], name or "", **o),
            "delete": lambda: g.delete_nodes(graph, n, **o),
            "duplicate": lambda: g.duplicate_nodes(graph, n, offset=position, instance=instance, **o),
            "make_unique": lambda: g.make_nodes_unique(graph, n, **o),
            "arrange": lambda: g.arrange_nodes(graph, n, **o),
            "group": lambda: g.group(graph, n, name=name, **o),
            "ungroup": lambda: g.ungroup(graph, n, **o),
            "add_group": lambda: g.add_group(graph, definition, position=position, **o),
            "expose_input": lambda: g.expose_input(graph, n[0], port, **o),
            "expose_output": lambda: g.expose_output(graph, n[0], socket, **o),
            "image_output": lambda: g.set_image_output(graph, n[0], interpretation=interpretation, main=main,
                                                       precision=precision, normal=normal, **o),
            "material_channel": lambda: g.add_material_channel(graph, name or "Channel",
                                                               interpretation=interpretation, **o),
            "move_output": lambda: g.move_image_output(graph, n[0], index, **o),
            "image_source": lambda: g.set_image_source(graph, n[0], interpretation, attribute=attribute, **o),
            "read_output": lambda: g.set_graph_output(graph, n[0], name or "", **o),
            "reference": lambda: g.set_reference(graph, n, object=object, relative_path=relative_path, **o),
            "settings_on_card": lambda: g.set_settings_on_card(graph, n, on_card, **o),
            "texture_source": lambda: g.set_texture_source(graph, n[0], texture_kind or "", target=target,
                                                           channel=channel, texture=texture, path=path,
                                                           storage=storage, **o),
            "calculate_frames": lambda: g.calculate_texture_frames(graph, n, **o),
            "reload_texture": lambda: g.reload_texture(graph, n, **o)}
        if kind not in actions:
            raise ValueError(f"kind is one of {', '.join(actions)}")
        return invoke(actions[kind])

    @server.tool(annotations=edit)
    def vecto_graph_list_item(kind: str, graph: dict, node: str, expected: dict, type: str | None = None,
                              item: str | None = None, index: int | None = None,
                              operation_id: str | None = None) -> dict:
        """Items of a Field List / Effector List node, one undo step: kind add (type from the list kind's
        `item_types` in vecto_graph_catalog, e.g. field.linear, effector.random; returns the item ID in created),
        remove (item), move (item, index). Item settings are the node's item.<id>.<setting> parameters
        (vecto_graph_set, timeline keys); tracks follow the item when it moves. Refuses not_applicable (not a list),
        unknown_item, unknown_kind, out_of_range, limit_exceeded (64 items)."""
        g, o = graphs(), {"expected": expected, "operation_id": operation_id}
        actions = {"add": lambda: g.add_list_item(graph, node, type, **o),
                   "remove": lambda: g.remove_list_item(graph, node, item, **o),
                   "move": lambda: g.move_list_item(graph, node, item, index, **o)}
        if kind not in actions:
            raise ValueError(f"kind is one of {', '.join(actions)}")
        return invoke(actions[kind])

    @server.tool(annotations=edit)
    def vecto_graph_connect(graph: dict, connections: list[dict], expected: dict, disconnect: bool = False,
                            operation_id: str | None = None) -> dict:
        """Wire inputs in one undo step: connections [{node, port | property, source, socket?}] (socket names a
        named output of the source; a Material node with several results, such as Texture Coordinate, Image Texture
        or Light Path, always names one: graph_catalog and describe list its outputs). On an FX node, property "field:<parameter>" is that parameter's Field socket
        (wire a Field node or an Object Properties node's "field" socket; the Field drives it per pixel and its
        Mask/Value layer is in the node's Fields list) and property "<parameter>" lets a value wire drive it. On a
        Primitive node, property "field:<setting>" (one of its field_sockets, e.g. "field:primitive.grid.spacing.x")
        is that setting's Field socket: the Field varies it per element; edit the layer with the Fields tools, owner
        = the node id. Bend and deformer Modifier nodes list field_sockets the same way ("field:modifier.field_influence"
        for the deformation, "field:bend.start", ...): the Field varies the deformation per point. Generate nodes
        (Path Offset, Trim Curve, Rounding and the other path nodes, Extrude, Path Outline and the other Generate
        Modifier nodes) list the scene Generate modifier's targets ("field:generate.distance", "field:trim.end").
        disconnect=true clears [{node, port | property}]. Refuses unknown_node, unknown_port, unknown_socket,
        type_mismatch (Number and Vec2D accept each other) and cycle."""
        if disconnect:
            return invoke(graphs().disconnect, graph, connections, expected=expected, operation_id=operation_id)
        return invoke(graphs().connect, graph, connections, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_graph_set(addresses: list[dict], value: float | bool | str | dict, expected: dict,
                        operation_id: str | None = None) -> dict:
        """Set one value (number, Boolean, text or colour) on 1-64 graph parameter addresses [{target, property}]
        from vecto_graph_describe. Keys under Auto Key or on an existing enabled track, else edits the base value."""
        return invoke(graphs().set_values, addresses, value, expected=expected, operation_id=operation_id)

    @server.tool(annotations=edit)
    def vecto_graph_link(kind: str, expected: dict, addresses: list[dict] | None = None,
                         links: list[dict] | None = None, source: str | None = None, property: str | None = None,
                         mode: str | None = None, operation_id: str | None = None) -> dict:
        """Property links, one undo step: kind link (addresses [{target, property}]: one link graph each, no source; a Vec2D socket such as transform.position links the whole X/Y pair),
        source (links, source object id or null), source_property (links, property), mode (links,
        replace|add|multiply), reset (Output range back to Input range), reverse (swap endpoints, retain mapping and keys), unlink (links). links are graph refs
        {owner, graph}."""
        g, o, refs = graphs(), {"expected": expected, "operation_id": operation_id}, links or []
        actions = {
            "link": lambda: g.link(addresses or [], **o), "source": lambda: g.link_source(refs, source, **o),
            "source_property": lambda: g.link_source_property(refs, property, **o),
            "mode": lambda: g.link_mode(refs, mode, **o), "reset": lambda: g.reset_link_offsets(refs, **o),
            "reverse": lambda: g.reverse_links(refs, **o), "unlink": lambda: g.unlink(refs, **o)}
        if kind not in actions:
            raise ValueError(f"kind is one of {', '.join(actions)}")
        return invoke(actions[kind])
