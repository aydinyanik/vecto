"""Node graphs as objects (API-020): ``node.graphs`` / ``node.add_graph()`` return ``Graph`` tags whose ``nodes``
are ``GraphNode`` records. A graph inside a node group is ``graph.enter(group_node)``. Every edit is one native
``graph_edit`` (one undo step) under the session's state guard."""
from .records import Record, node_id
from .tags import Tag, plain


def plain_stop(stop: dict) -> dict:
    """A stop with its color as a native value (Color objects or encoded dicts)."""
    return {key: plain(value) for key, value in stop.items()}


def _xy(point):
    return point if point is None or isinstance(point, dict) else {"x": point[0], "y": point[1]}


class Graph(Tag):
    """A node graph tag: ``ref`` (``{owner, graph, path?}``), ``name``, ``index``, ``enabled``, ``preset``,
    ``instance``, ``link``, interface ``inputs``/``outputs``, ``nodes`` and ``diagnostics``."""

    def __init__(self, owner, data: dict):
        super().__init__(owner, data.get("graph") or data["id"], data)

    @property
    def ref(self) -> dict:
        ref = {"owner": self.data.get("owner") or self.owner.id, "graph": self.id}
        if self.data.get("path"):
            ref["path"] = list(self.data["path"])
        return ref

    @property
    def _g(self):
        return self._rpc.graphs

    @property
    def nodes(self) -> list:
        return [GraphNode(self, item) for item in self.data.get("nodes") or ()]

    def node(self, name_or_id: str) -> "GraphNode":
        for item in self.nodes:
            if name_or_id in (item.id, item.name):
                return item
        raise KeyError(f"{self!r} has no graph node {name_or_id!r}")

    def refresh(self) -> "Graph":
        described = self.session.call(self._g.describe, graphs=[self.ref])["graphs"]
        return Graph(self.owner, described[0])

    def _edit(self, operation, *args, **kwargs) -> dict:
        return self.session.mutate(operation, self.ref, *args, **kwargs)

    def _created_nodes(self, receipt: dict) -> list:
        fresh = self.refresh()
        return [fresh.node(id) for id in receipt.get("created") or ()]

    # The graph tag.
    def remove(self):
        self._edit(self._g.remove)

    def move(self, index: int):
        """Reorder in the owner's stack (graphs evaluate top to bottom)."""
        self._edit(self._g.move, index)
        return self.refresh()

    def transfer(self, destination, *, copy: bool = False) -> "Graph":
        receipt = self._edit(self._g.transfer, node_id(destination), copy=copy)
        target = self.document.node(node_id(destination))
        created = (receipt.get("created") or [self.id])[0]
        return next(g for g in target.graphs if g.id == created)

    def instance_to(self, destination) -> "Graph":
        """An instance of this graph on ``destination``."""
        receipt = self._edit(self._g.instance, node_id(destination))
        target = self.document.node(node_id(destination))
        return next(g for g in target.graphs if g.id == receipt["created"][0])

    def reverse_link(self) -> "Graph":
        """Swap this property link's endpoints, preserving its mapping and animation."""
        fresh = self.refresh()
        destination = (fresh.data.get("link") or {}).get("source")
        self._edit(self._g.reverse_links)
        target = self.document.node(destination)
        return next(g for g in target.graphs if g.id == self.id)

    def make_unique(self):
        self._edit(self._g.make_unique)
        return self.refresh()

    def enter(self, group_node) -> "Graph":
        """The graph inside a group node (edits there use the entered path)."""
        path = [*(self.data.get("path") or ()), group_node.id if isinstance(group_node, GraphNode) else group_node]
        described = self.session.call(self._g.describe, graphs=[{**self.ref, "path": path}])["graphs"]
        return Graph(self.owner, {**described[0], "path": path})

    # Nodes and wiring.
    def add_node(self, kind: str, *, type: str | None = None, position=None, name: str | None = None) -> "GraphNode":
        """A catalog node (``doc.graph_catalog()``; ``type`` for primitive/modifier/field subtypes)."""
        receipt = self._edit(self._g.add_node, kind, type=type, position=_xy(position), name=name)
        return self._created_nodes(receipt)[0]

    # Image nodes (docs/features/procedural-materials.md, section 4): an object graph whose Image
    # Output draws in place of the object's fill and stroke.
    def add_object_image(self, source=None, *, stage: str | None = None, channel: str | None = None,
                         position=None) -> "GraphNode":
        """An Object Image node: ``source`` (a node or ID; ``None`` is this object) drawn as an image at its
        place in the document. ``stage`` is ``"original"`` (before its FX, the default) or ``"rendered"``;
        ``channel`` is ``"rgba"`` (default), ``"alpha"`` or ``"luma"`` (an opaque grey image of that value).
        Its settings are ``effect.<node id>.object_image.<source|stage|channel>`` parameters, keyable."""
        node = self.add_node("fx_stage", type="object_image", position=position)
        owner = self.data.get("owner") or self.owner.id
        values = [("source", None if source is None else node_id(source)), ("stage", stage), ("channel", channel)]
        for field, value in values:
            if value is None:
                continue
            target = [{"target": owner, "property": f"effect.{node.id}.object_image.{field}"}]
            self.session.mutate(self._g.set_values, target, value)
        return self.refresh().node(node.id)

    def add_rasterize(self, *, position=None) -> "GraphNode":
        """A Rasterize node: draws the geometry wired into its input with its own fills and strokes
        (``node.rasterize_appearance``). Wire geometry with ``connect`` and its image into FX or the Image Output."""
        return self.add_node("fx_rasterize", type="rasterize", position=position)

    def add_set_appearance(self, *, set_fill: bool | None = None, set_stroke: bool | None = None,
                           position=None) -> "GraphNode":
        """A Set Appearance node (docs/features/node-graphs.md): the geometry wired into its input is drawn with
        the node's own fills and strokes (``node.appearance``) in place of the object's, so one graph can draw
        several looks. ``set_fill=False`` / ``set_stroke=False`` keeps that half of the incoming look (an earlier
        Set Appearance, otherwise the object's). Wire geometry with ``connect`` and its output on to Combine
        Geometry or the Geometry Output; nodes that make new shapes (Boolean, Expand Stroke, Offset) drop the look.
        Port 1 is Selection: wire a Boolean worked out per curve (Shape Info, Element Context, a comparison) and
        only the curves that give True take the look; a partly selected shape is split in two. Ports 2 to 5 are
        Fill Color, Fill Opacity (0 to 1), Stroke Color and Stroke Width: wire a value, or one worked out per
        curve, to replace that value of the node's first fill or stroke per curve; unwired they keep the value
        set on the fill or stroke. Curves of one shape that get different values become separate shapes."""
        node = self.add_node("set_appearance", type="set_appearance", position=position)
        for field, value in (("set_fill", set_fill), ("set_stroke", set_stroke)):
            if value is not None:
                node = node.set(f"set_appearance.{field}", value)
        return node

    def add_rasterize_attribute(self, attribute: str | None = None, *, interpretation: str | None = None,
                                position=None) -> "GraphNode":
        """A Rasterize Attribute node (procedural-materials.md section 4.1): each curve of the geometry wired into
        its input filled with its named ``attribute`` (default ``"weight"``, as Store Named Attribute writes it).
        ``interpretation="data"`` keeps the numbers themselves (also below 0 and above 1); Color shows them as
        0-1 grey. Change both later with ``node.set_image_source``."""
        node = self.add_node("fx_rasterize", type="rasterize_attribute", position=position)
        if attribute is None and interpretation is None:
            return node
        return node.set_image_source(interpretation, attribute=attribute)

    def add_image_output(self, *, position=None, name: str | None = None) -> "GraphNode":
        """A named Image Output (procedural-materials.md section 5). A graph may have several, each with its own
        name (a free one when ``name`` is omitted); the first is Main, which the object draws in place of its fill
        and stroke and renders. Set Interpretation and Main with ``node.set_image_output``."""
        return self.add_node("fx_output", position=position, name=name)

    def add_combine_channels(self, red=None, green=None, blue=None, alpha=None, *, red_from: str | None = None,
                             green_from: str | None = None, blue_from: str | None = None,
                             alpha_from: str | None = None, position=None) -> "GraphNode":
        """A Combine Channels node (procedural-materials.md section 4.1): packs one channel of each of up to four
        image nodes into the red, green, blue and alpha of one Color image (packed maps such as AO / Roughness /
        Metallic). ``red``..``alpha`` are image nodes (or IDs) wired into its inputs (ports 0-3); ``*_from`` picks
        each input's channel: ``"red"``, ``"green"``, ``"blue"``, ``"alpha"`` or ``"luminance"`` (defaults: the
        same channel; a Data image gives its value whichever is picked). Unwired red/green/blue give 0, an unwired
        Alpha makes the result opaque. Its settings are ``effect.<node id>.combine_channels.<red|green|blue|
        alpha>_source`` parameters, keyable. Wiring and settings are separate undo steps after the add."""
        node = self.add_node("fx_stage", type="combine_channels", position=position)
        wires = [(node, port, source) for port, source in enumerate((red, green, blue, alpha)) if source is not None]
        if wires:
            self.connect(*wires)
        owner = self.data.get("owner") or self.owner.id
        for channel, value in (("red", red_from), ("green", green_from), ("blue", blue_from), ("alpha", alpha_from)):
            if value is None:
                continue
            target = [{"target": owner, "property": f"effect.{node.id}.combine_channels.{channel}_source"}]
            self.session.mutate(self._g.set_values, target, value)
        return self.refresh().node(node.id)

    def add_fx_node(self, effect: str, *, position=None) -> "GraphNode":
        """An FX node (``effect`` is an FX kind such as ``"gaussian_blur"``, or ``"merge"``, ``"fx_switch"``,
        ``"fx_repeat"``). Its settings are ``effect.<node id>.<field>`` parameters of this graph's object."""
        kind = "fx_merge" if effect == "merge" else "fx_stage"
        return self.add_node(kind, type=effect, position=position)

    def connect_field(self, fx_node, parameter: str, source, socket: str = ""):
        """Wires Field ``source`` (a Field node, or an Object Properties node's ``"field"`` socket) into FX node
        ``fx_node``'s Field socket for ``parameter`` (e.g. ``"blur_radius"``). The Field drives the parameter per
        pixel like a Field on the same Style FX; its layer (Mask/Value) is in the node's Fields list. One step.

        ``fx_node`` may also be a Primitive node and ``parameter`` one of its settings listed in the node's
        ``field_sockets`` (e.g. ``"primitive.grid.spacing.x"``): the Field then varies that setting per element,
        like a Field on the same Primitive object. A Bend node or a deformer Modifier node takes Fields on its
        ``field_sockets`` too (e.g. ``"modifier.field_influence"`` for the deformation itself, ``"bend.start"``):
        the Field varies its deformation per point like a Field on the same scene deformer. Generate nodes (Path
        Offset, Trim Curve, Rounding and the other path nodes, and Modifier nodes such as Extrude or Path Outline)
        list the targets of the same scene Generate modifier (e.g. ``"generate.distance"``, ``"trim.end"``). Edit
        its layer with the Fields API, owner = the node id."""
        item = {"node": _id(fx_node), "property": "field:" + parameter, "source": _id(source)}
        if socket:
            item["socket"] = socket
        self._edit(self._g.connect, [item])
        return self.refresh()

    def disconnect_field(self, fx_node, parameter: str):
        """Unwires FX, Primitive, Bend, Modifier or Generate node ``fx_node``'s Field socket for ``parameter``; its Field layer
        goes with it."""
        self._edit(self._g.disconnect, [{"node": _id(fx_node), "property": "field:" + parameter}])
        return self.refresh()

    def drive_fx(self, fx_node, parameter: str, source, socket: str = ""):
        """Wires value ``source`` (Number, Math...) into FX node ``fx_node``'s ``parameter``; it drives the
        parameter on every frame."""
        item = {"node": _id(fx_node), "property": parameter, "source": _id(source)}
        if socket:
            item["socket"] = socket
        self._edit(self._g.connect, [item])
        return self.refresh()

    def delete_nodes(self, *nodes):
        self._edit(self._g.delete_nodes, [_id(n) for n in nodes])
        return self.refresh()

    def duplicate_nodes(self, *nodes, offset=None, instance: bool = False) -> list:
        receipt = self._edit(self._g.duplicate_nodes, [_id(n) for n in nodes], offset=_xy(offset), instance=instance)
        return self._created_nodes(receipt)

    def make_nodes_unique(self, *nodes):
        self._edit(self._g.make_nodes_unique, [_id(n) for n in nodes])
        return self.refresh()

    def arrange(self, *nodes):
        """Auto Arrange: lays out two or more ``nodes`` (every node when none) left to right by
        data flow, like the graph editor's Arrange."""
        self._edit(self._g.arrange_nodes, [_id(n) for n in nodes])
        return self.refresh()

    def group(self, *nodes, name: str | None = None) -> "GraphNode":
        receipt = self._edit(self._g.group, [_id(n) for n in nodes], name=name)
        return self._created_nodes(receipt)[0]

    def ungroup(self, *nodes):
        self._edit(self._g.ungroup, [_id(n) for n in nodes])
        return self.refresh()

    def add_group(self, definition: str, *, position=None) -> "GraphNode":
        receipt = self._edit(self._g.add_group, definition, position=_xy(position))
        return self._created_nodes(receipt)[0]

    def expose_input(self, node, port: int):
        """Publish a node input on the interface of the group this graph enters."""
        self._edit(self._g.expose_input, _id(node), port)
        return self.refresh()

    def expose_output(self, node, socket: str = ""):
        self._edit(self._g.expose_output, _id(node), socket)
        return self.refresh()

    def connect(self, *connections):
        """``{node, port | property, source, socket?}`` dicts or ``(node, port, source[, socket])`` tuples, in one
        step (``GraphNode``s accepted)."""
        native = []
        for c in connections:
            if isinstance(c, dict):
                native.append({k: _id(v) if k in ("node", "source") else v for k, v in c.items()})
            else:
                node, port, source, *socket = c
                item = {"node": _id(node), ("property" if isinstance(port, str) else "port"): port,
                        "source": _id(source)}
                if socket:
                    item["socket"] = socket[0]
                native.append(item)
        self._edit(self._g.connect, native)
        return self.refresh()

    def disconnect(self, *inputs):
        """``{node, port | property}`` dicts or ``(node, port)`` tuples in one step."""
        native = [{k: _id(v) if k == "node" else v for k, v in i.items()} if isinstance(i, dict)
                  else {"node": _id(i[0]), ("property" if isinstance(i[1], str) else "port"): i[1]} for i in inputs]
        self._edit(self._g.disconnect, native)
        return self.refresh()

    # Link Property graphs.
    def link_source(self, source):
        """Pick the driving object (``None`` clears it)."""
        self.session.mutate(self._g.link_source, [self.ref], None if source is None else node_id(source))
        return self.refresh()

    def link_source_property(self, property: str):
        self.session.mutate(self._g.link_source_property, [self.ref], property)
        return self.refresh()

    def link_mode(self, mode: str):
        """``replace``, ``add`` or ``multiply``."""
        self.session.mutate(self._g.link_mode, [self.ref], mode)
        return self.refresh()

    def reset_link_offsets(self):
        self.session.mutate(self._g.reset_link_offsets, [self.ref])
        return self.refresh()

    def unlink(self):
        self.session.mutate(self._g.unlink, [self.ref])


def _id(node) -> str:
    return node.id if isinstance(node, GraphNode) else node


class GraphNode(Record):
    """One node of a graph: ``id``, ``kind``, ``type``, ``label``, ``name``, ``position``, ``inputs``, ``outputs``
    and ``parameters`` (``{target, property, field, type, value, animated}``)."""

    def __init__(self, graph: Graph, data: dict):
        super().__init__(graph.owner, data)
        self.graph = graph

    def rename(self, name: str):
        self.graph._edit(self.graph._g.rename_node, self.data["id"], name)
        return self.graph.refresh().node(self.data["id"])

    def set_gradient(self, stops: list[dict]):
        """A Gradient Ramp node's stops (Material graphs): ``[{id?, offset, color, interpolation?, midpoint?}]``."""
        self.graph._edit(self.graph._g.set_gradient, self.data["id"], [plain_stop(stop) for stop in stops])
        return self.graph.refresh().node(self.data["id"])

    @property
    def settings_on_card(self) -> bool:
        """Show Settings on Card: the card shows its setting rows while Node settings is In Attributes."""
        return bool(self.data.get("settings_on_card", False))

    def set_settings_on_card(self, on_card: bool = True):
        """Show this card's setting rows while Node settings is In Attributes (display state, not animated)."""
        self.graph._edit(self.graph._g.set_settings_on_card, [self.data["id"]], on_card)
        return self.graph.refresh().node(self.data["id"])

    def delete(self):
        self.graph.delete_nodes(self)

    def duplicate(self, *, offset=None, instance: bool = False) -> "GraphNode":
        return self.graph.duplicate_nodes(self, offset=offset, instance=instance)[0]

    def parameter(self, field: str) -> dict:
        for item in self.data.get("parameters") or ():
            if item["field"] == field or item["property"] == field:
                return item
        raise KeyError(f"{self!r} has no parameter {field!r}")

    def set(self, field: str, value):
        """One parameter (by ``field`` or full address) in one step; keys like the graph editor's fields."""
        item = self.parameter(field)
        self.graph.session.mutate(self.graph._g.set_values, [{"target": item["target"], "property": item["property"]}],
                                  plain(value))
        return self.graph.refresh().node(self.data["id"])

    # Image Outputs and Object Image reads of them (docs/features/procedural-materials.md, section 5).
    @property
    def image_output(self) -> dict | None:
        """An Image Output's ``{name, interpretation, main, precision, normal}``; ``None`` for other nodes."""
        return self.data.get("image_output")

    def set_image_output(self, *, interpretation: str | None = None, main: bool | None = None,
                         precision: int | None = None, normal: str | None = None) -> "GraphNode":
        """An Image Output's ``interpretation`` (``"color"`` or ``"data"``: Data keeps encoded values, 50 % grey
        is 0.5), ``main=True`` to make it the graph's Main output, a Data output's ``precision`` (16 or 8 bits
        of one-channel storage) and a Material Normal channel's ``normal`` convention (``"opengl"`` or
        ``"directx"``). Rename it with ``rename``."""
        self.graph._edit(self.graph._g.set_image_output, self.data["id"], interpretation=interpretation, main=main,
                         precision=precision, normal=normal)
        return self.graph.refresh().node(self.data["id"])

    def move_image_output(self, index: int) -> "GraphNode":
        """Move this Image Output to place ``index`` among the graph's Image Outputs (a Material's channel order)."""
        self.graph._edit(self.graph._g.move_image_output, self.data["id"], index)
        return self.graph.refresh().node(self.data["id"])

    @property
    def image_source(self) -> dict | None:
        """A Rasterize or Object Image node's ``{interpretation}`` (a Rasterize Attribute node's also its
        ``attribute``); ``None`` for other nodes."""
        return self.data.get("image_source")

    def set_image_source(self, interpretation: str | None = None, *, attribute: str | None = None) -> "GraphNode":
        """A Rasterize or Object Image node's ``interpretation``: ``"color"`` or ``"data"`` (the value you see, 50 %
        grey is 0.5, stored as one channel; the nodes after it work on Data too). ``attribute`` names the attribute
        a Rasterize Attribute node draws."""
        self.graph._edit(self.graph._g.set_image_source, self.data["id"], interpretation, attribute=attribute)
        return self.graph.refresh().node(self.data["id"])

    @property
    def reference(self) -> dict | None:
        """The object this node reads: ``{mode, object, relative_path, resolved}`` (``mode`` ``"absolute"`` or
        ``"relative"``, ``resolved`` the ID of the object it names now); ``None`` for nodes without an object
        reference."""
        return self.data.get("reference")

    def set_reference(self, target=None, *, relative_path: str | None = None) -> "GraphNode":
        """Point this node at another object, as picking one in its Reference row does: ``target`` is an object
        (or its ID); ``None`` clears the reference. ``relative_path`` instead makes the reference relative to the
        graph's own object: ``"Owner"`` (itself), ``"Owner/Parent"``, ``'Owner/Child("Name")'``. A Read node's
        property outputs then are those of the new object."""
        if relative_path is not None and target is not None:
            raise ValueError("Give target or relative_path, not both")
        self.graph._edit(self.graph._g.set_reference, [self.data["id"]],
                         object=None if target is None else node_id(target), relative_path=relative_path)
        return self.graph.refresh().node(self.data["id"])

    @property
    def texture_source(self) -> dict | None:
        """An Image or Canvas Texture node's source: ``{kind, target, channel?, bounds?}``; ``None`` for other
        nodes."""
        return self.data.get("texture_source")

    def set_texture_source(self, kind: str, target=None, *, channel: str | None = None, texture: int | None = None,
                           path=None, storage: str = "linked") -> "GraphNode":
        """Choose what an Image Texture or Canvas Texture node reads, as its Source button does: ``kind``
        ``"image"`` (a document Image), ``"imported"`` (texture number ``texture`` embedded in the glTF reference
        ``target``), ``"artboard"``, ``"group"`` (its current artwork bounds; set again to refresh them),
        ``"material_channel"`` (a 2D Material object and its ``channel``) or ``"none"``. For ``"image"``, ``path``
        reads a PNG or JPEG file from disk instead (``storage`` ``"linked"`` or ``"embedded"``); it becomes a hidden
        document Image, not a layer."""
        self.graph._edit(self.graph._g.set_texture_source, self.data["id"], kind,
                         target=None if target is None else node_id(target), channel=channel, texture=texture,
                         path=None if path is None else str(path), storage=storage)
        return self.graph.refresh().node(self.data["id"])

    def calculate_texture_frames(self) -> "GraphNode":
        """Calculate on an Image Texture: Frame Start and Frame End become the first and last numbers of the
        numbered file series its image belongs to, as its folder holds them now. Set Frame Rate yourself."""
        self.graph._edit(self.graph._g.calculate_texture_frames, [self.data["id"]])
        return self.graph.refresh().node(self.data["id"])

    def reload_texture(self) -> "GraphNode":
        """Reload on an Image Texture: reads its image file from disk again, and the frames of its numbered
        series when next shown."""
        self.graph._edit(self.graph._g.reload_texture, [self.data["id"]])
        return self.graph.refresh().node(self.data["id"])

    @property
    def graph_output(self) -> str:
        """The lower graph's output an Object Image node reads (``""``: its Source object)."""
        return self.data.get("graph_output") or ""

    def read_graph_output(self, name: str) -> "GraphNode":
        """Make this Object Image node read the Image Output ``name`` of a graph below this one on the same
        object, instead of its Source; ``""`` reads the Source again."""
        self.graph._edit(self.graph._g.set_graph_output, self.data["id"], name)
        return self.graph.refresh().node(self.data["id"])

    # Rasterize nodes (docs/features/procedural-materials.md, section 4.1).
    @property
    def rasterize_appearance(self) -> "RasterizeAppearance":
        """A Rasterize node's fills and strokes (``fills``, ``strokes``, ``add_fill``, ``add_stroke``), edited and
        keyed like a shape's own; their tracks belong to the graph's object."""
        if self.data.get("kind") != "fx_rasterize":
            raise ValueError(f"{self!r} is not a Rasterize node")
        return self.appearance

    @property
    def appearance(self) -> "RasterizeAppearance":
        """A Set Appearance or Rasterize node's fills and strokes (``fills``, ``strokes``, ``add_fill``,
        ``add_stroke``), edited and keyed like a shape's own; their tracks belong to the graph's object. A Set
        Appearance or Rasterize node inside a node group (``graph.enter(group)``) keeps them in the group's definition: every
        placement of the group shares them, and its target is ``"<object>:<placement>/<node>"``."""
        if self.data.get("kind") not in ("set_appearance", "fx_rasterize"):
            raise ValueError(f"{self!r} has no fills and strokes of its own")
        owner = self.graph.data.get("owner") or self.graph.owner.id
        steps = [*(self.graph.data.get("path") or ()), self.data["id"]]
        return RasterizeAppearance(self.graph.session, f"{owner}:{'/'.join(steps)}")

    # Field List / Effector List nodes.
    @property
    def items(self) -> list:
        """The list's items in order (``GraphListItem``: ``id``, ``type``, ``label``); empty for other nodes."""
        return [GraphListItem(self, item) for item in self.data.get("items") or ()]

    def item(self, item_id: str) -> "GraphListItem":
        for item in self.items:
            if item.id == item_id:
                return item
        raise KeyError(f"{self!r} has no list item {item_id!r}")

    def add_item(self, type: str) -> "GraphListItem":
        """Add a ``field.<kind>`` / ``effector.<kind>`` item (the list card's add menu; one undo step)."""
        receipt = self.graph._edit(self.graph._g.add_list_item, self.data["id"], type)
        return self.graph.refresh().node(self.data["id"]).item(receipt["created"][-1])


class GraphListItem(Record):
    """One item of a Field List / Effector List node: ``id``, ``type``, ``label``. Its settings are the node's
    ``item.<id>.<setting>`` parameters, addressed by the stable item ID so keys follow the item when it moves."""

    def __init__(self, node: GraphNode, data: dict):
        super().__init__(node.node, data)
        self.list_node = node

    @property
    def settings(self) -> dict:
        """``{setting: parameter}`` (parameter: ``target``, ``property``, ``type``, ``value``, ``animated``)."""
        prefix = f"item.{self.data['id']}."
        return {p["field"][len(prefix):]: p for p in self.list_node.data.get("parameters") or ()
                if p["field"].startswith(prefix)}

    def set(self, setting: str, value) -> "GraphListItem":
        """One item setting (``layer.blend``, ``layer.strength``, ``strength`` …) in one step; keys like the card."""
        self.list_node.set(f"item.{self.data['id']}.{setting}", value)
        return self._fresh()

    def remove(self):
        graph = self.list_node.graph
        graph._edit(graph._g.remove_list_item, self.list_node.id, self.data["id"])

    def move(self, index: int) -> "GraphListItem":
        """Reorder within the list (its settings, keys and wires follow it)."""
        graph = self.list_node.graph
        graph._edit(graph._g.move_list_item, self.list_node.id, self.data["id"], index)
        return self._fresh()

    def _fresh(self) -> "GraphListItem":
        return self.list_node.graph.refresh().node(self.list_node.id).item(self.data["id"])


__all__ = ["Graph", "GraphNode", "GraphListItem"]


def _appearance_base():
    from .families.shape import Appearance

    return Appearance


class RasterizeAppearance(_appearance_base()):
    """The fills and strokes of one Rasterize or Set Appearance node, addressed as ``"<object id>:<node id>"``
    (``"<object id>:<placement id>/<node id>"`` for a node inside a node group)."""

    def __init__(self, session, target: str):
        self.session = session
        self.id = target

    def __repr__(self) -> str:
        return f"RasterizeAppearance({self.id!r})"
