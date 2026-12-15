"""Node graphs on explicit objects through the desktop's own graph commands (API-020)."""


def _ref(graph):
    """A graph ref ``{owner, graph, path?}``; ``path`` enters group nodes."""
    if not isinstance(graph, dict) or "owner" not in graph or "graph" not in graph:
        raise ValueError("A graph ref is {owner, graph, path?}")
    return {key: graph[key] for key in ("owner", "graph", "path") if graph.get(key) is not None}


def _addresses(addresses):
    """``{target, property}`` dicts or ``(target, property)`` pairs."""
    return [dict(a) if isinstance(a, dict) else {"target": a[0], "property": a[1]} for a in addresses]


class Graphs:
    """Node graph tags on objects (Node FX), their nodes, wiring, parameters and property links.

    A graph ref is ``{owner, graph, path?}``: the object carrying the graph tag, the tag ID and, to edit inside a
    node group, the group node IDs entered from the attached graph. Each edit records one undo step (``Add Node
    Graph``, ``Edit Node Graph``, ``Edit Node Graph Parameter``, ``Link Property`` ...); refusals change nothing.
    Parameter values set with ``set_values`` key like the graph editor's fields (Auto Key or an existing enabled
    track); explicit-frame keys use ``timeline.set_keys`` on the same ``graph.<tag>.<node>.<field>`` addresses.
    """

    def __init__(self, connection):
        self.connection = connection

    def _state(self, expected):
        return expected if expected is not None else self.connection.call("document")["state"]

    def _edit(self, kind, params, expected, options):
        params = {key: value for key, value in params.items() if value is not None}
        params.update(kind=kind, expected=self._state(expected))
        return self.connection.mutate("graph_edit", params, **options)

    def catalog(self, kinds: list[str] | None = None):
        """Creatable node ``kinds`` (kind, type, label, family, category, inputs, output, ``reference``: whether
        the node reads an object set with ``set_reference``; ``ports`` and native
        ``parameters`` for the kinds named) and the Node FX ``presets``."""
        return self.connection.call("graph_catalog", {"kinds": list(kinds)} if kinds else {})

    def describe(self, targets: list[str] | None = None, graphs: list[dict] | None = None):
        """The graph tags of ``targets`` (objects) or explicit ``graphs`` refs: nodes with ports (types,
        connections), parameter addresses and base values, interface sockets, link and diagnostics."""
        params = {}
        if targets:
            params["targets"] = list(targets)
        if graphs:
            params["graphs"] = [_ref(g) for g in graphs]
        return self.connection.call("graph_describe", params)

    # Graph tags.
    def add(self, targets, *, expected: dict | None = None, **options):
        """Attach the default graph (Vector2 -> Write Property on Position) to 1-16 objects; they become selected."""
        targets = [targets] if isinstance(targets, str) else list(targets)
        return self._edit("add_graph", {"targets": targets}, expected, options)

    def apply_preset(self, addresses, preset: str, *, component_only: bool = False, expected: dict | None = None,
                     **options):
        """A Node FX preset on Number/Vec2D addresses such as ``(object, "transform.position.x")``."""
        return self._edit("apply_preset", {"addresses": _addresses(addresses), "preset": preset,
                                           "component_only": component_only}, expected, options)

    def remove(self, graph: dict, *, expected: dict | None = None, **options):
        return self._edit("remove_graph", {"graph": _ref(graph)}, expected, options)

    def move(self, graph: dict, index: int, *, expected: dict | None = None, **options):
        """Reorder the graph in its object's stack (graphs evaluate top to bottom)."""
        return self._edit("move_graph", {"graph": _ref(graph), "index": index}, expected, options)

    def transfer(self, graph: dict, destination: str, *, copy: bool = False, expected: dict | None = None, **options):
        """Move the graph to ``destination`` (``copy`` keeps the original and returns the copy)."""
        return self._edit("transfer_graph", {"graph": _ref(graph), "destination": destination, "copy": copy},
                          expected, options)

    def instance(self, graph: dict, destination: str, *, expected: dict | None = None, **options):
        return self._edit("instance_graph", {"graph": _ref(graph), "destination": destination}, expected, options)

    def make_unique(self, graph: dict, *, expected: dict | None = None, **options):
        return self._edit("make_graph_unique", {"graph": _ref(graph)}, expected, options)

    # Nodes.
    def add_node(self, graph: dict, kind: str, *, type: str | None = None, position: dict | None = None,
                 name: str | None = None, expected: dict | None = None, **options):
        """A catalog node (``type`` for primitive/modifier/field subtypes); Loop Begin adds its Loop End."""
        return self._edit("add_node", {"graph": _ref(graph), "node_kind": kind, "type": type, "position": position,
                                       "name": name}, expected, options)

    def rename_node(self, graph: dict, node: str, name: str, *, expected: dict | None = None, **options):
        return self._edit("rename_node", {"graph": _ref(graph), "nodes": [node], "name": name}, expected, options)

    def set_gradient(self, graph: dict, node: str, stops: list[dict], *, expected: dict | None = None, **options):
        """A Material graph Gradient Ramp's stops (docs/features/shader-graph.md 12): ``[{id?, offset, color,
        interpolation?, midpoint?}]``, the shape ``particles.set_gradient`` takes. A given ``id`` keeps that stop
        and its keys; stops without one are new. Stop values also key at ``graph.<tag>.<node>.stop.<id>.<field>``."""
        return self._edit("set_gradient", {"graph": _ref(graph), "nodes": [node], "stops": list(stops)}, expected, options)

    def set_settings_on_card(self, graph: dict, nodes: list[str], on_card: bool, *, expected: dict | None = None,
                             **options):
        """The node cards' "Show Settings on Card" (MAT-010c): their setting rows show on the card while the Node
        settings preference is In Attributes. Display state saved with each node (instances keep their own); not
        animated; one undo step. Describe lists ``settings_on_card`` per node."""
        return self._edit("set_settings_on_card", {"graph": _ref(graph), "nodes": list(nodes), "value": bool(on_card)},
                          expected, options)

    def set_image_output(self, graph: dict, node: str, *, interpretation: str | None = None, main: bool | None = None,
                         precision: int | None = None, normal: str | None = None, expected: dict | None = None,
                         **options):
        """An object graph's Image Output structure: ``interpretation`` ``"color"`` or ``"data"``, ``main=True``
        to make it the graph's Main output (the one the object draws and renders), a Data output's
        ``precision`` (16 or 8: its kept result stored as one channel at that many bits) and, for a Material's
        Normal channel, its ``normal`` convention ``"opengl"`` or ``"directx"``. Its name is the node name
        (``rename_node``), unique in the graph. Not animated; one undo step."""
        return self._edit("set_image_output", {"graph": _ref(graph), "nodes": [node], "interpretation": interpretation,
                                               "main": main, "precision": precision, "normal": normal},
                          expected, options)

    def add_material_channel(self, graph: dict, name: str, *, interpretation: str | None = None,
                             expected: dict | None = None, **options):
        """A Material's Add Channel on its channel graph: a Rasterize node with a Solid fill of the Material's own
        geometry feeding a new Image Output named ``name`` (made unique). ``"Emissive"`` (Color, black) and
        ``"Opacity"`` (Data, 1) use their presets, other names a Data channel holding 0.5; ``interpretation``
        overrides it. Returns the created node IDs; one undo step."""
        return self._edit("add_material_channel", {"graph": _ref(graph), "name": name,
                                                   "interpretation": interpretation}, expected, options)

    def move_image_output(self, graph: dict, node: str, index: int, *, expected: dict | None = None, **options):
        """Move an Image Output to place ``index`` among the graph's Image Outputs: a Material's channel order
        (channel list, Channel Picker). Other nodes keep their order; one undo step."""
        return self._edit("move_image_output", {"graph": _ref(graph), "nodes": [node], "index": index},
                          expected, options)

    def set_image_source(self, graph: dict, node: str, interpretation: str | None = None, *,
                         attribute: str | None = None, expected: dict | None = None, **options):
        """A Rasterize, Rasterize Attribute or Object Image node's ``interpretation``: ``"color"`` passes its drawing
        on in working color, ``"data"`` the value you see (50 % grey is 0.5), stored as one channel; nodes after it
        inherit Data. ``attribute`` names the attribute a Rasterize Attribute node draws (Data: the numbers
        themselves). Not animated; one undo step. Describe lists ``image_source`` per node."""
        params = {"graph": _ref(graph), "nodes": [node]}
        if interpretation is not None:
            params["interpretation"] = interpretation
        if attribute is not None:
            params["attribute"] = attribute
        return self._edit("set_image_source", params, expected, options)

    def set_reference(self, graph: dict, nodes: list[str], *, object: str | None = None,
                      relative_path: str | None = None, expected: dict | None = None, **options):
        """The object ``nodes`` read (the Reference row of a property Read/Write, query or object-reading modifier
        node; the catalog and describe list ``reference`` for them). Without ``relative_path`` the reference
        becomes absolute: ``object`` is the object's ID, ``None`` clears it. ``relative_path`` makes it relative to
        the graph's object: ``"Owner"``, ``"Owner/Parent"``, ``'Owner/Child("Name")'``, steps chained. One undo
        step. Refuses not_found (no such object), not_applicable (a node without an object reference, a track node,
        a Sample Field given an object that is no Field) and cycle."""
        if relative_path is not None and object is not None:
            raise ValueError("Give object or relative_path, not both")
        # An explicit null object clears the reference, so the request is not built by _edit (it drops None).
        params = {"kind": "set_reference", "graph": _ref(graph), "nodes": list(nodes),
                  "expected": self._state(expected)}
        if relative_path is not None:
            params["relative_path"] = relative_path
        else:
            params["object"] = object
        return self.connection.mutate("graph_edit", params, **options)

    def set_texture_source(self, graph: dict, node: str, texture_kind: str, *, target: str | None = None,
                           channel: str | None = None, texture: int | None = None, path: str | None = None,
                           storage: str = "linked",
                           expected: dict | None = None, **options):
        """The source an Image Texture or Canvas Texture node of a Material graph reads (shader-graph.md 5.5):
        ``texture_kind`` ``"image"`` (Image Texture; ``target`` a document Image), ``"artboard"`` or ``"group"``
        (Canvas Texture; a group takes its current artwork bounds, so setting it again refreshes them),
        ``"material_channel"`` (Canvas Texture; ``target`` a 2D Material object, ``channel`` such as
        ``"Roughness"``), ``"imported"`` (Image Texture; ``target`` a glTF reference Image, ``texture`` the index of
        a texture its file embeds) or ``"none"``. One undo step. Refuses invalid_source (missing, the wrong kind for the node,
        an unsupported image or an artwork dependency cycle) and not_applicable (not a texture node). With
        ``texture_kind="image"`` a PNG or JPEG ``path`` replaces ``target``: the file becomes a hidden document Image
        (``storage`` ``"linked"`` or ``"embedded"``), as dropping it on the graph does; no layer is placed."""
        params = {"graph": _ref(graph), "nodes": [node], "texture_kind": texture_kind}
        if target is not None:
            params["target"] = target
        if channel is not None:
            params["channel"] = channel
        if texture is not None:
            params["texture"] = texture
        if path is not None:
            params["path"] = str(path)
            params["storage"] = storage
        return self._edit("set_texture_source", params, expected, options)

    def calculate_texture_frames(self, graph: dict, nodes: list[str], *, expected: dict | None = None, **options):
        """Calculate on Image Texture nodes of a Material graph: ``shader.frame_start`` and ``shader.frame_end``
        become the first and last numbers of the numbered file series each node's image belongs to
        (``wood_0001.png`` to ``wood_0120.png`` gives 1 and 120), as the folder holds them now.
        ``shader.frame_rate`` is not changed. One undo step. Refuses invalid_source (no image file, or a name
        without a frame number) and not_applicable (not an Image Texture)."""
        return self._edit("calculate_texture_frames", {"graph": _ref(graph), "nodes": list(nodes)}, expected, options)

    def reload_texture(self, graph: dict, nodes: list[str], *, expected: dict | None = None, **options):
        """Reload on Image Texture nodes of a Material graph: each image file the nodes read is read from disk
        again (an embedded image from the file it came from), and cached frames of its numbered series are
        read again when next shown. One undo step; an unchanged file leaves the document unchanged. Refuses
        invalid_source (no image file, or the file cannot be read) and not_applicable (not an Image Texture)."""
        return self._edit("reload_texture", {"graph": _ref(graph), "nodes": list(nodes)}, expected, options)

    def set_graph_output(self, graph: dict, node: str, name: str, *, expected: dict | None = None, **options):
        """Make an Object Image node read the lower graph's Image Output named ``name`` (graphs below this one on
        the same object) instead of its Source object; ``""`` reads the Source again."""
        return self._edit("set_graph_output", {"graph": _ref(graph), "nodes": [node], "name": name}, expected, options)

    def delete_nodes(self, graph: dict, nodes: list[str], *, expected: dict | None = None, **options):
        return self._edit("delete_nodes", {"graph": _ref(graph), "nodes": list(nodes)}, expected, options)

    def duplicate_nodes(self, graph: dict, nodes: list[str], *, offset: dict | None = None, instance: bool = False,
                        expected: dict | None = None, **options):
        return self._edit("duplicate_nodes", {"graph": _ref(graph), "nodes": list(nodes), "offset": offset,
                                              "instance": instance}, expected, options)

    def make_nodes_unique(self, graph: dict, nodes: list[str], *, expected: dict | None = None, **options):
        return self._edit("make_nodes_unique", {"graph": _ref(graph), "nodes": list(nodes)}, expected, options)

    def arrange_nodes(self, graph: dict, nodes: list[str] | None = None, *, expected: dict | None = None,
                      **options):
        """Auto Arrange: lays out two or more ``nodes`` (every node when none) by data flow, as the
        graph editor's Arrange does. Moves nodes only."""
        return self._edit("arrange_nodes", {"graph": _ref(graph), "nodes": list(nodes or [])}, expected, options)

    def group(self, graph: dict, nodes: list[str], *, name: str | None = None, expected: dict | None = None,
              **options):
        return self._edit("group_nodes", {"graph": _ref(graph), "nodes": list(nodes), "name": name}, expected, options)

    def ungroup(self, graph: dict, nodes: list[str], *, expected: dict | None = None, **options):
        return self._edit("ungroup_nodes", {"graph": _ref(graph), "nodes": list(nodes)}, expected, options)

    def add_group(self, graph: dict, definition: str, *, position: dict | None = None, expected: dict | None = None,
                  **options):
        return self._edit("add_group", {"graph": _ref(graph), "definition": definition, "position": position},
                          expected, options)

    def expose_input(self, graph: dict, node: str, port: int, *, expected: dict | None = None, **options):
        """Publish a node input on the interface of the group ``graph['path']`` enters."""
        return self._edit("expose_input", {"graph": _ref(graph), "nodes": [node], "port": port}, expected, options)

    def expose_output(self, graph: dict, node: str, socket: str = "", *, expected: dict | None = None, **options):
        return self._edit("expose_output", {"graph": _ref(graph), "nodes": [node], "socket": socket},
                          expected, options)

    # Wiring and values.
    # Field List / Effector List items (the list card's add menu, item menu and drag).
    def add_list_item(self, graph: dict, node: str, type: str, *, expected: dict | None = None, **options):
        """Add an item of ``type`` (``catalog`` lists a list kind's ``item_types``, such as ``field.linear`` or
        ``effector.random``) at the end of a Field List / Effector List node; ``created`` holds the item ID. Its
        settings are the node's ``item.<id>.<setting>`` parameters (``set_values``, timeline keys)."""
        return self._edit("add_list_item", {"graph": _ref(graph), "nodes": [node], "type": type}, expected, options)

    def remove_list_item(self, graph: dict, node: str, item: str, *, expected: dict | None = None, **options):
        """Remove a list item with its settings and wires."""
        return self._edit("remove_list_item", {"graph": _ref(graph), "nodes": [node], "item": item}, expected, options)

    def move_list_item(self, graph: dict, node: str, item: str, index: int, *, expected: dict | None = None,
                       **options):
        """Move a list item to ``index`` in the item order; its settings, keys and wires follow it."""
        return self._edit("move_list_item", {"graph": _ref(graph), "nodes": [node], "item": item, "index": index},
                          expected, options)

    def connect(self, graph: dict, connections: list[dict], *, expected: dict | None = None, **options):
        """``[{node, port | property, source, socket?}]`` in one step; type, cycle and unknown refusals."""
        return self._edit("connect", {"graph": _ref(graph), "connections": list(connections)}, expected, options)

    def disconnect(self, graph: dict, inputs: list[dict], *, expected: dict | None = None, **options):
        """``[{node, port | property}]`` in one step."""
        return self._edit("disconnect", {"graph": _ref(graph), "connections": list(inputs)}, expected, options)

    def set_values(self, addresses, value, *, expected: dict | None = None, **options):
        """One value on 1-64 graph parameter addresses from ``describe`` (``{target, property}``)."""
        return self._edit("set_values", {"addresses": _addresses(addresses), "value": value}, expected, options)

    # Property links.
    def link(self, addresses, *, expected: dict | None = None, **options):
        """Link Property: a link graph per address with no source yet; returns the link graph IDs."""
        return self._edit("link", {"addresses": _addresses(addresses)}, expected, options)

    def link_data(self, addresses, source: str, *, column: str | None = None, column_position: int | None = None,
                  row_by: str = "index", row: float = 0, key_column: str | None = None, key: str | None = None,
                  path: str | None = None, interpolate: bool = False, factorize: bool = False, remap: bool = False, rows: str = "same",
                  expected: dict | None = None, **options):
        """Link to Data Source (DATA-001): a data link graph per address reading one cell of ``source``.

        ``row_by`` is ``index`` (``row``, 0 = the first data row) or ``key`` (the row whose ``key_column`` is
        ``key``) or, for JSON sources, ``path`` (the single value at ``path``, such as ``match.home.score``; no column). ``rows="one_per_object"`` gives each object the next row in Object Manager order.
        ``rows="per_clone"`` (Fixed Row off, DATA-002b) adds a Data Source Field instead: each clone reads its own
        row from ``row`` on, through the target's own Fields list (Text Content and an image's
        ``image.source`` read text) or, for a clone's
        position, rotation, scale or opacity, a Plain Effector on the nearest Cloner. Remap adds a Curve Map
        (Number targets). One undo step."""
        data = {"source": source, "column": column, "column_position": column_position, "row_by": row_by,
                "row": row, "key_column": key_column, "key": key, "path": path, "interpolate": interpolate,
                "factorize": factorize, "remap": remap, "rows": rows}
        data = {name: value for name, value in data.items() if value is not None}
        return self._edit("link_data", {"addresses": _addresses(addresses), "data": data}, expected, options)

    def _links(self, kind, links, params, expected, options):
        links = [links] if isinstance(links, dict) else list(links)
        params.update(graphs=[_ref(g) for g in links])
        return self._edit(kind, params, expected, options)

    def link_source(self, links, source: str | None, *, expected: dict | None = None, **options):
        """Pick the driving object (``None`` clears it); the driven value is kept through the Output range."""
        links = [links] if isinstance(links, dict) else list(links)
        # Sent explicitly: a null source clears the pick (_edit drops None values).
        params = {"kind": "link_source", "graphs": [_ref(g) for g in links], "source": source,
                  "expected": self._state(expected)}
        return self.connection.mutate("graph_edit", params, **options)

    def link_source_property(self, links, property: str, *, expected: dict | None = None, **options):
        return self._links("link_source_property", links, {"property": property}, expected, options)

    def link_mode(self, links, mode: str, *, expected: dict | None = None, **options):
        """``replace``, ``add`` or ``multiply``."""
        return self._links("link_mode", links, {"mode": mode}, expected, options)

    def reset_link_offsets(self, links, *, expected: dict | None = None, **options):
        return self._links("link_reset", links, {}, expected, options)

    def unlink(self, links, *, expected: dict | None = None, **options):
        return self._links("unlink", links, {}, expected, options)

    def reverse_links(self, links, *, expected: dict | None = None, **options):
        """Swap link endpoints, retaining mapping and animation; moves tags to their new owners."""
        return self._links("link_reverse", links, {}, expected, options)
