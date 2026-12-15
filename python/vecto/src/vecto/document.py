"""``Document``, ``Artboard`` and ``NodeSet``."""
import os
from typing import overload

from .color_management import ColorManagement
from .delivery import ArtboardDelivery
from .errors import Refused, StaleState
from .families.data import DataSources
from .families.dimension import ExtraCreation
from .families.media import MediaCreation
from .families.materials import Materials
from .families.output import Printing
from .families.physics import PhysicsCreation, prefixed
from .families.rigging import RigCreation, SceneCreation
from .jobs import Job, submit
from .library import Libraries, Swatches
from .node import Entity, Node, NodeT, Record, node_id
from .nodeset import NodeSet, Selection
from .timeline import Timeline


class Document:
    """The active document of a session: artboards, the node tree, selection, history and render jobs."""

    def __init__(self, session):
        self.session = session
        self._snapshot = None  # (state, records by id, child ids by parent/artboard)
        self.timeline = Timeline(self)
        self.swatches = Swatches(self)
        self.data = DataSources(self)
        self.materials = Materials(self)
        self.libraries = Libraries(self)
        self.color = ColorManagement(self)
        self.printing = Printing(self)

    # Snapshot of the node tree, refreshed whenever the desktop's state changes. Reads may retry a walk that the
    # desktop changed mid-way; mutations never retry.
    def _records(self):
        current = self.session.read("document")["state"]
        if self._snapshot is None or self._snapshot[0] != current:
            for attempt in range(3):
                try:
                    walked = self._walk()
                    break
                except StaleState:
                    if attempt == 2:
                        raise
            records = {item["id"]: item for item in walked["items"]}
            children = {}
            for item in walked["items"]:
                children.setdefault(item["parent"] or item["artboard"], []).append(item["id"])
            self._snapshot = (walked["state"], records, children)
        return self._snapshot

    def _walk(self) -> dict:
        page = self.session.read("query", {"scope": "subtree", "limit": 500})
        state, items = page["state"], list(page["items"])
        while page["next_cursor"]:
            page = self.session.read("query", {"scope": "subtree", "limit": 500, "cursor": page["next_cursor"]})
            items.extend(page["items"])
        return {"state": state, "items": items}

    def _record(self, id: str) -> dict:
        try:
            return self._records()[1][id]
        except KeyError:
            raise Refused("not_found", f"No node {id} in the document") from None

    def _child_ids(self, parent: str) -> list:
        return list(self._records()[2].get(parent, []))

    def _children(self, parent: str) -> list:
        return [self.node(id) for id in self._child_ids(parent)]

    def _wrap(self, record: dict) -> Node:
        return self.session.catalog.node_class(record["type"], record["family"])(self, record["id"])

    # Nodes.
    def node(self, id) -> Node:
        """The node with this ID as its most specific class (precise type, else family, else ``Node``)."""
        return self._wrap(self._record(node_id(id)))

    def trim_all(self, to: str = "artboard") -> dict:
        """Edit › Trim All: clear the pixels past the artboard or bleed edge (``to``) of every image and Paint Layer,
        each against its own artboard at the current frame, in one undo step. Video and image sequences are ignored.
        Returns the receipt with ``trimmed`` and ``skipped``."""
        return self.session.mutate(self.session.rpc.document.paint.trim, all=True, to=to)

    def nodes(self, *nodes) -> "NodeSet":
        """A heterogeneous set for one multi-target edit: ``doc.nodes(a, b).set(opacity=0.5)``."""
        if len(nodes) == 1 and not isinstance(nodes[0], (str, Entity)):
            nodes = tuple(nodes[0])
        return NodeSet(self, [n if isinstance(n, Node) else self.node(n) for n in nodes])

    def find(self, name: str | None = None, type=None) -> list:
        """Nodes in Object Manager order whose name and/or type match; ``type`` is a class or a type token."""
        token = type if isinstance(type, str) or type is None else None
        result = []
        for record in self._records()[1].values():
            if name is not None and record["name"] != name:
                continue
            if token is not None and record["type"] != token:
                continue
            node = self._wrap(record)
            if type is not None and token is None and not isinstance(node, type):
                continue
            result.append(node)
        return result

    @property
    def keep_children_in_place(self) -> bool:
        """The Move/Rotate/Scale tool's Keep Children in Place option (the checkbox beside the canvas mode switch):
        while True, canvas Move, Rotate and Scale gestures leave the transformed objects' unselected children where
        they are. A tool option, not a document edit (no undo step); scripted transform edits are not affected."""
        return bool(self.session.call(self.session.rpc.document.transforms.tool_settings)["keep_children_in_place"])

    @keep_children_in_place.setter
    def keep_children_in_place(self, enabled: bool):
        self.session.call(self.session.rpc.document.transforms.set_keep_children_in_place, bool(enabled))

    @property
    def selection(self) -> Selection:
        """The desktop's object selection: a live list-like view with ``replace``/``add``/``toggle``/``clear`` and
        every ``NodeSet`` operation (``doc.selection.align("left")``)."""
        return Selection(self)

    # Artboards.
    @property
    def artboards(self) -> list:
        items = self.session.call(self.session.rpc.document.artboards.list)
        return [Artboard(self, item["id"]) for item in items]

    def artboard(self, id) -> "Artboard":
        return Artboard(self, node_id(id))

    @property
    def artboard_columns(self) -> int:
        """Artboards per row of the artboard grid; artboards always lie in it, in list order."""
        items = self.session.call(self.session.rpc.document.artboards.list)
        return int(items[0]["grid_columns"])

    @artboard_columns.setter
    def artboard_columns(self, columns: int):
        self.set_artboard_columns(columns)

    def set_artboard_columns(self, columns: int):
        """Artboards per grid row, 1-64 (one undo step)."""
        self.session.mutate(self.session.rpc.document.artboards.set_columns, columns)
        return self

    @property
    def overwrite_sequences_without_asking(self) -> bool:
        """The project's "Don't ask again" answer to the image-sequence overwrite confirmation."""
        described = self.session.call(self.session.rpc.document.output.describe)
        return bool(described["overwrite_sequences_without_asking"])

    @overwrite_sequences_without_asking.setter
    def overwrite_sequences_without_asking(self, value: bool):
        self.set_overwrite_sequences_without_asking(value)

    def set_overwrite_sequences_without_asking(self, value: bool):
        """True lets ``collision="overwrite"`` renders replace existing frame files without asking (one undo step)."""
        self.session.mutate(self.session.rpc.document.output.set_overwrite_without_asking, value)
        return self

    def move_artboards(self, *artboards, index: int | None = None):
        """Move ``artboards`` (kept in list order) to grid position ``index`` among the others, as
        dragging them on the canvas does; without ``index`` they go to the end (one undo step)."""
        ids = [getattr(item, "id", item) for item in artboards]
        self.session.mutate(self.session.rpc.document.artboards.move, ids, index)
        return self

    @property
    def active_artboard(self) -> "Artboard":
        return Artboard(self, self.session.read("document")["state"]["artboard"])

    def create_artboard(self) -> "Artboard":
        """A new artboard after the active one; it becomes active (one undo step)."""
        return Artboard(self, self.session.mutate(self.session.rpc.document.artboards.create)["artboard"])

    # Document-level catalogs and creation outside the type catalog.
    def fonts(self, query: str = "", *, offset: int = 0, limit: int = 100) -> dict:
        """A page of installed font faces (``family``, ``style``, ``weight``, ``stretch``) for ``Text`` fonts."""
        return self.session.call(self.session.rpc.document.text.fonts, query, offset=offset, limit=limit)

    def brushes(self) -> dict:
        """The built-in brush catalog (``draw``/``apply_brush`` presets) and the brush setting names."""
        return self.session.call(self.session.rpc.document.strokes.catalog)

    def effect_kinds(self, *kinds: str) -> dict:
        """The FX catalog; naming up to 16 kinds adds their parameters."""
        return self.session.call(self.session.rpc.document.effects.catalog, list(kinds) or None)

    # Creation (Artboard.create, Node.wrap).
    def _create(self, kind, mode: str, references: list, values: dict) -> Node:
        """One creation; ``values`` are set on the created node in the same undo step (native create ``values``)."""
        catalog = self.session.catalog
        create = catalog.create_spec(kind)
        edits = catalog.type_class(kind)._edits(values) if values else None
        rpc = self.session.rpc.document
        if create["method"] == "dimension_create":
            raise Refused("invalid_request", "A Live Dimension needs two attachment points: use "
                          "Artboard.create_dimension(start, end)")
        operation = {"create": rpc.create.object, "generator_create": rpc.generators.create,
                     "field_create": rpc.fields.create, "particle_create": rpc.particles.create}[create["method"]]
        receipt = self.session.mutate(operation, create["kind"], mode=mode, references=references, values=edits)
        return self.node(receipt["created"][0])

    # Media, Live Fill and document-wide catalogs (SDK-2b).
    def place(self, files, **options):
        """Place files on the active artboard (``Artboard.place``)."""
        return self.active_artboard.place(files, **options)

    def media(self) -> list:
        """The first 64 media objects as their classes (Image, Video, Audio, GltfScene, GaussianSplat, Scan)."""
        return [self.node(m["id"]) for m in self.session.call(self.session.rpc.document.media.describe)["media"]]

    def live_fill(self, point, color=(0, 0, 0, 1), *, group=None, gap: float = 8.0, clear: bool = False,
                  space: str = "world") -> list:
        """Paint (or ``clear``) the Live Fill face at ``point`` (in ``group``, or a new Live Fill group from the
        line art under it); returns the created nodes."""
        rgba = color.rgba if hasattr(color, "rgba") else tuple(color)
        receipt = self.session.mutate(self.session.rpc.document.paint.live_fill,
                                      point if isinstance(point, dict) else {"x": point[0], "y": point[1]}, rgba,
                                      group=None if group is None else node_id(group), gap=gap, clear=clear,
                                      space=space)
        return [self.node(id) for id in receipt.get("created") or ()]

    def fill_new_layer(self, point, color=(0, 0, 0, 1), *, opacity: float = 1.0, space: str = "world") -> list:
        """The Fill tool with no Paint Layer selected: fill the region of the vector object at ``point`` that its own
        lines enclose as a new Paint Layer, or the artboard on the background; returns the created nodes."""
        rgba = color.rgba if hasattr(color, "rgba") else tuple(color)
        receipt = self.session.mutate(self.session.rpc.document.paint.fill_new_layer,
                                      point if isinstance(point, dict) else {"x": point[0], "y": point[1]}, rgba,
                                      opacity=opacity, space=space)
        return [self.node(id) for id in receipt.get("created") or ()]

    def graph_catalog(self, *kinds: str) -> dict:
        """Creatable node-graph ``kinds`` (ports/parameters for the kinds named) and the Node FX ``presets``."""
        return self.session.call(self.session.rpc.document.graphs.catalog, list(kinds) or None)

    def set_graph_values(self, addresses, value):
        """One value on 1-64 graph parameter addresses (``{target, property}``) in one step."""
        from .tags import plain  # noqa: PLC0415
        self.session.mutate(self.session.rpc.document.graphs.set_values, addresses, plain(value))
        return self

    def audio_catalog(self) -> dict:
        """Audio FX effect ``kinds`` with their members, the Curve Probe members and the Chorus presets."""
        return self.session.call(self.session.rpc.document.audio.catalog)

    @property
    def trackers(self) -> list:
        """Every Motion Tracker (≤ 16)."""
        return [self.node(t["id"]) for t in self.session.call(self.session.rpc.document.tracking.describe)["trackers"]]

    # Physics worlds (API-027).
    def physics_world(self, artboard=None) -> Record:
        """``gravity``, ``units_per_meter``, ``start_frame``, ``tick_rate``, ``substeps``, ``walls`` of an artboard's
        world (default the active one)."""
        board = node_id(artboard) if artboard is not None else self.session.state["artboard"]
        worlds = self.session.call(self.session.rpc.document.physics.describe, artboards=[board])["worlds"]
        return Record(self, next(w for w in worlds if w.get("artboard", board) == board))

    def set_physics_world(self, artboard=None, **values):
        """``gravity_x``/``gravity_y``, ``wall_left``…, ``units_per_meter``, ``start_frame``, ``tick_rate``,
        ``substeps``, ``multithreading`` (``physics.world.`` names) in one step."""
        self.session.mutate(self.session.rpc.document.physics.set_world, prefixed(values, "physics.world."),
                            artboard=None if artboard is None else node_id(artboard))
        return self

    def reset_physics(self):
        """Reset Simulation: stops playback, drops cached physics, playhead to the world start frame."""
        self.session.mutate(self.session.rpc.document.physics.reset)
        return self

    # Character templates (retargeting R1): chain names and part hints without object IDs.
    @property
    def character_templates(self) -> list:
        """The document's character templates (``id``, ``name``, ``size``, ``chains``); save one with
        ``save_character_template`` on a character root."""
        return self.session.call(self.session.rpc.document.characters.templates)

    def add_character_template(self, template: dict) -> str:
        """Adds a template (as ``character_templates`` returns it, from any document) under a new ID and a free
        name. Returns the new ID. One undo step."""
        return self.session.mutate(self.session.rpc.document.characters.add_template, dict(template))["template"]

    def rename_character_template(self, template: str, name: str):
        """Renames a character template (names are unique without case). One undo step."""
        self.session.mutate(self.session.rpc.document.characters.rename_template, template, name)
        return self

    def delete_character_template(self, template: str):
        """Deletes a character template; definitions made from it are unchanged. One undo step."""
        self.session.mutate(self.session.rpc.document.characters.remove_template, template)
        return self

    # Retarget Maps (retargeting R2); make one with ``new_retarget_map`` on a character root.
    @property
    def retarget_maps(self) -> list:
        """Every Retarget Map in the document (up to 64; ``CharacterRoot.retarget_maps`` filters by character),
        each with its ``report``."""
        return self.session.call(self.session.rpc.document.retarget_maps.describe)["maps"]

    def set_retarget_map(self, map: dict):
        """Replaces the whole map named by ``map["id"]`` (as ``retarget_maps`` returns it). One undo step."""
        self.session.mutate(self.session.rpc.document.retarget_maps.set, dict(map))
        return self

    def delete_retarget_map(self, map: str):
        """Deletes a Retarget Map; refused while a clip plays through it. One undo step."""
        self.session.mutate(self.session.rpc.document.retarget_maps.remove, map)
        return self

    def reverse_retarget_map(self, map: str) -> str:
        """Make Reverse Map: the other direction with the pairs swapped; returns its ID. One undo step."""
        return self.session.mutate(self.session.rpc.document.retarget_maps.reverse, map)["map"]

    def mirror_retarget_map(self, map: str):
        """Mirror: adds the mirrored partner of every pair whose chains have one on both characters. One undo
        step."""
        self.session.mutate(self.session.rpc.document.retarget_maps.mirror, map)
        return self

    # Output and editorial (API-017, API-024).
    def output_info(self) -> dict:
        """Every artboard's render settings, the render-settings ``history``, named ``presets`` and ``formats``."""
        return self.session.call(self.session.rpc.document.output.describe)

    def output_undo(self):
        """The Output window's own Undo (render-settings history)."""
        self.session.mutate(self.session.rpc.document.output.undo)
        return self

    def output_redo(self):
        self.session.mutate(self.session.rpc.document.output.redo)
        return self

    def export(self, path, *, kind: str = "still", artboard=None, **options) -> Job:
        """Export the active (or named) artboard: ``still``, ``sequence``, ``video`` or ``lottie``."""
        board = self.active_artboard if artboard is None else self.artboard(artboard)
        method = {"still": board.export_still, "sequence": board.export_sequence, "video": board.export_video,
                  "lottie": board.export_lottie}[kind]
        return method(path, **options)

    def set_clip_timing(self, *edits):
        """One ``Edit Clips`` step: ``(clip, {"start"?, "in"?, "out"?})`` pairs or ``{"clip", …}`` dicts."""
        native = [dict(e) if isinstance(e, dict) else {"clip": node_id(e[0]), **e[1]} for e in edits]
        self.session.mutate(self.session.rpc.document.editorial.set_clip_timing, native)
        return self

    def import_otio(self, path) -> Job:
        """Import OpenTimelineIO into a new artboard as a ``Job`` whose result is the new ``Artboard``."""
        return submit(self.session, self.session.rpc.document.editorial.import_otio, os.fspath(path),
                      adopt=lambda record: Artboard(self, record["artboard"]))

    # History and output.
    def undo(self):
        """Undo the newest document step (guarded like every mutation)."""
        return self.session.mutate(self.session.rpc.document.undo)

    def redo(self):
        return self.session.mutate(self.session.rpc.document.redo)

    def render(self, frame: int, *, max_size: int = 512, sample=None) -> Job:
        """A Final preview of the active artboard at ``frame`` as a ``Job`` whose ``wait()`` returns the PNG preview.

        The native preview contract (API-001) samples one primitive property alongside the pixels; ``sample`` picks
        that primitive (default: the first primitive in the document)."""
        if sample is None:
            sample = next((r["id"] for r in self._records()[1].values() if r["family"] == "primitive"), None)
            if sample is None:
                raise Refused("no_preview_sample", "Rendering needs one primitive in the document to sample")
        property_id = self.session.read("properties")["properties"][0]["id"]
        receipt = self.session.mutate(self.session.rpc.document.preview, frame,
                                      [{"owner": node_id(sample), "properties": [property_id]}], max_size=max_size)
        return Job(self.session, receipt["job_id"], preview=True, receipt=receipt)


class Artboard(MediaCreation, PhysicsCreation, SceneCreation, RigCreation, ExtraCreation, ArtboardDelivery,
               Entity):
    """One artboard: name, size, root children and creation onto it."""

    def _item(self) -> dict:
        for item in self.session.call(self.session.rpc.document.artboards.list):
            if item["id"] == self.id:
                return item
        raise Refused("not_found", f"No artboard {self.id}")

    name = property(lambda self: self._item()["name"], lambda self, value: self.rename(value))
    size = property(lambda self: (self._item()["width"], self._item()["height"]),
                    lambda self, value: self.resize(*value))
    active = property(lambda self: self._item()["active"])

    @property
    def index(self) -> int:
        return [a.id for a in self.document.artboards].index(self.id)

    @property
    def record(self) -> dict:
        """The native artboard ``query`` item."""
        return self._item()

    def resize(self, width: float, height: float, *, anchor: str = "center"):
        """Resize about ``anchor`` (center, top_left, …) as the Artboard tool does (one undo step)."""
        self.session.mutate(self.session.rpc.document.artboards.resize, self.id, width, height, anchor=anchor)
        return self

    def fit(self, *objects):
        """Edit › Resize Artboard: take the selection box of ``objects`` (nodes or IDs) at the current
        frame, or of everything this artboard shows when none are named (one undo step)."""
        ids = [getattr(item, "id", item) for item in objects]
        self.session.mutate(self.session.rpc.document.artboards.fit, self.id, ids or None)
        return self

    def duplicate(self) -> "Artboard":
        receipt = self.session.mutate(self.session.rpc.document.artboards.duplicate, self.id)
        return Artboard(self.document, receipt["artboard"])

    def reorder(self, index: int):
        self.session.mutate(self.session.rpc.document.artboards.reorder, self.id, index)
        return self

    @property
    def position(self) -> tuple:
        """The artboard's top-left corner on the canvas, set by the artboard grid."""
        item = self._item()
        return (item["x"], item["y"])

    def set_transparent(self, transparent: bool):
        """The page's transparent background toggle."""
        self.session.mutate(self.session.rpc.document.artboards.set_page, self.id, transparent=transparent)
        return self

    seamless = property(lambda self: self._item()["seamless"], lambda self, value: self.set_seamless(value))

    def set_seamless(self, seamless: str):
        """Seamless edges: ``off``, ``both``, ``horizontal`` or ``vertical``. Content crossing a
        repeating edge also draws on the opposite side, filters with Wrap Edges and Seamless noise
        repeat with the artboard (one undo step; not animated)."""
        self.session.mutate(self.session.rpc.document.artboards.set_page, self.id, seamless=seamless)
        return self

    @property
    def children(self) -> list:
        return self.document._children(self.id)

    def activate(self):
        self.session.mutate(self.session.rpc.document.artboards.activate, self.id)
        return self

    def rename(self, name: str):
        self.session.mutate(self.session.rpc.document.artboards.rename, self.id, name)
        return self

    def delete(self):
        self.session.mutate(self.session.rpc.document.artboards.delete, self.id)

    # Placement and storyboard shots (Stage 12b). Shots are this board's top-level Artboard Instances in
    # play order; ``index`` None appends. Each edit is one undo step and selects the new Artboard Instances.
    def place_artboard(self, source, *, parent=None, index: int | None = None) -> Node:
        """Place the artboard ``source`` as an Artboard Instance here, under ``parent`` (a node on this artboard;
        None: the root) at child ``index``, timed like Place Artboard. Returns the new instance."""
        receipt = self.session.mutate(self.session.rpc.document.artboards.place, self.id, node_id(source),
                                      parent=None if parent is None else node_id(parent), index=index)
        return self.document.node(receipt["created"][0])

    @property
    def shots(self) -> list:
        """The shots in play order as ``Shot`` records (at most 256)."""
        described = self.session.call(self.session.rpc.document.artboards.shots, self.id)
        return [Shot(self, item) for item in described["shots"]]

    @property
    def shot_vocabulary(self) -> list:
        """The shot detail groups (``token``, ``label``) with their ``choices`` (``token``, ``label``,
        ``abbreviation``, ``description``), in Storyboard flyout order."""
        return self.session.call(self.session.rpc.document.artboards.shots, self.id)["vocabulary"]

    def add_shots(self, *sources, index: int | None = None) -> list:
        """Add the artboards ``sources`` as shots at shot position ``index``; each lasts its source's
        playback range and the shots play end to end. Returns the new ``Shot`` records."""
        receipt = self.session.mutate(self.session.rpc.document.artboards.add_shots, self.id,
                                      [node_id(source) for source in sources], index=index)
        return self._shots_of(receipt["created"])

    def new_shot(self, *, index: int | None = None) -> "Shot":
        """A new artboard "Shot N" (the previous shot's settings and length, or 3 seconds) added as a shot
        at ``index``; ``shot.source`` is the new artboard's ID."""
        receipt = self.session.mutate(self.session.rpc.document.artboards.new_shot, self.id, index=index)
        return self._shots_of(receipt["created"])[0]

    def reorder_shots(self, *shots):
        """Play every shot (``Shot`` records or IDs) once in this order, end to end from the earliest Parent In."""
        ids = [shot.id if isinstance(shot, Shot) else node_id(shot) for shot in shots]
        self.session.mutate(self.session.rpc.document.artboards.reorder_shots, self.id, ids)
        return self

    def _shots_of(self, ids) -> list:
        by_id = {shot.id: shot for shot in self.shots}
        return [by_id[id] for id in ids if id in by_id]

    @overload
    def create(self, kind: "type[NodeT]", values: dict | None = None, /, **named) -> NodeT: ...
    @overload
    def create(self, kind: str, values: dict | None = None, /, **named) -> Node: ...

    def create(self, kind, values: dict | None = None, /, **named) -> Node:
        """Create ``kind`` (a generated class such as ``vecto.Rectangle``, a family class with one type, or a type
        token) at this artboard's root with the desktop's creation command and the values (attribute names or
        addresses) in the same undo step. The artboard must be the active one, as for desktop creation."""
        self._require_active()
        return self.document._create(kind, "normal", [], {**(values or {}), **named})

    def _require_active(self):
        if self.session.state["artboard"] != self.id:
            raise Refused("inactive_artboard", "Activate the artboard before creating on it (artboard.activate())")

    def create_text(self, content: str, *, position=None, frame=None, path=None, contour: str | None = None,
                    start: float = 0.0, font: dict | None = None, space: str = "artboard") -> Node:
        """Point Text at ``position`` ``(x, y)``, area Text in ``frame`` ``(x, y, width, height)`` or Artistic Text
        on a Curve ``path`` (from ``start`` 0-1); ``font`` is an installed face (``doc.fonts()``)."""
        self._require_active()
        kind = "artistic" if path is not None else "area" if frame is not None else "point"
        receipt = self.session.mutate(
            self.session.rpc.document.text.create, content, kind=kind,
            position=None if position is None else {"x": position[0], "y": position[1]},
            frame=None if frame is None else dict(zip(("x", "y", "width", "height"), frame)),
            path=None if path is None else node_id(path), contour=contour, start=start, font=font, space=space)
        return self.document.node(receipt["created"][0])

    def draw(self, samples: list, *, brush: str | dict | None = None, close: bool = False, smoothing: float = 50.0,
             zoom: float = 1.0, space: str = "artboard") -> Node:
        """A Pencil (or, with ``brush``, a brush) stroke through 2-128 samples ``(x, y[, pressure])`` or sample
        dicts, as one undo step; returns the new Curve."""
        self._require_active()
        points = [s if isinstance(s, dict) else dict(zip(("x", "y", "pressure"), s)) for s in samples]
        receipt = self.session.mutate(self.session.rpc.document.strokes.draw, points,
                                      brush={"preset": brush} if isinstance(brush, str) else brush, close=close,
                                      smoothing=smoothing, zoom=zoom, space=space)
        return self.document.node(receipt["created"][0])


__all__ = ["Artboard", "Document", "NodeSet", "Selection"]


class Shot(Record):
    """One storyboard shot (``Artboard.shots``): ``id`` (its Artboard Instance), ``name``, ``source`` and
    ``source_name`` (the shot's artboard), ``in_seconds``/``out_seconds``/``length`` in seconds, ``action``,
    ``dialogue``, ``voice``, ``voice_state``, ``details``, ``camera`` and ``locked``. ``node`` is the board. A snapshot; the setters edit
    through the board's storyboard commands, each one undo step."""

    @property
    def placement(self) -> Node:
        """The shot's Artboard Instance node."""
        return self.node.document.node(self.data["id"])

    @property
    def artboard(self) -> Artboard:
        """The artboard this shot plays."""
        return Artboard(self.node.document, self.data["source"])

    @property
    def action(self) -> str:
        """What happens in the shot (not animated)."""
        return self.data.get("action", "")

    @property
    def dialogue(self) -> str:
        """What is said in the shot (not animated)."""
        return self.data.get("dialogue", "")

    @property
    def voice(self) -> str:
        """The voice that speaks the dialogue (a Kokoro voice id such as ``af_heart``), or ``""`` for none."""
        return self.data.get("voice", "")

    @property
    def voice_state(self) -> str:
        """``none`` (no voice or dialogue), ``missing`` (not generated), ``current`` or ``stale`` (the dialogue,
        voice or length changed since Generate Voice)."""
        return self.data.get("voice_state", "none")

    @property
    def details(self) -> dict:
        """The set shot details: detail group token to choice token (``Artboard.shot_vocabulary`` lists them)."""
        return dict(self.data.get("details", {}))

    @property
    def camera(self) -> str:
        """The card's camera line built from the details, e.g. ``"MS · OTS · LA · Pan"``."""
        return self.data.get("camera", "")

    def edit(self, *, name: str | None = None, action: str | None = None, dialogue: str | None = None,
             details: dict | None = None, start: float | None = None, length: float | None = None,
             voice: str | None = None) -> "Shot":
        """Change any of the shot's fields in one undo step ("Edit Shot"). ``details`` maps group tokens to
        choice tokens (``None`` clears a group; groups not named keep theirs). ``start`` in seconds rolls the
        cut with the shot before (the first shot moves with every later shot); ``length`` ripples later shots."""
        board = self.node
        board.session.mutate(board.session.rpc.document.artboards.set_shot, board.id, self.data["id"], name=name,
                             action=action, dialogue=dialogue, details=details, start=start, length=length,
                             voice=voice)
        return self._refreshed()

    def set_name(self, name: str) -> "Shot":
        """A new shot name (nonblank, at most 256 bytes)."""
        return self.edit(name=name)

    def set_action(self, action: str) -> "Shot":
        """What happens in the shot (at most 4096 bytes)."""
        return self.edit(action=action)

    def set_dialogue(self, dialogue: str) -> "Shot":
        """What is said in the shot (at most 4096 bytes)."""
        return self.edit(dialogue=dialogue)

    def set_voice(self, voice: str) -> "Shot":
        """The voice that speaks the dialogue (``""`` for none); ``Artboard.generate_storyboard_voices`` speaks it."""
        return self.edit(voice=voice)

    def set_details(self, **details) -> "Shot":
        """Shot details by group, e.g. ``set_details(size="medium", angle="low", lens=None)``."""
        return self.edit(details=details)

    def set_start(self, seconds: float) -> "Shot":
        """A new start in seconds: the cut with the shot before moves (that shot ends there instead)."""
        return self.edit(start=seconds)

    def set_length(self, seconds: float) -> "Shot":
        """A new length in seconds; later shots move by the change (ripple)."""
        return self.edit(length=seconds)

    def _refreshed(self) -> "Shot":
        return next((shot for shot in self.node.shots if shot.id == self.data["id"]), self)
