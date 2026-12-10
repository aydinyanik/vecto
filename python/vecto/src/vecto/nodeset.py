"""``NodeSet`` (several nodes, one native multi-target call per method) and ``Selection`` (``doc.selection``)."""
from .node import Node, node_id
from .nodeset_ops import SceneOps


class NodeSet(SceneOps):
    """Several nodes edited together: each call is ONE native multi-target operation (one undo step), as the
    desktop's command on a multi-selection; properties that do not apply to a member skip it."""

    def __init__(self, document, nodes: list):
        self.document, self.nodes = document, list(nodes)
        if not self.nodes:
            raise ValueError("A NodeSet needs at least one node")

    def __iter__(self):
        return iter(self.nodes)

    def __len__(self):
        return len(self.nodes)

    def __getitem__(self, index):
        return self.nodes[index]

    def __repr__(self):
        return f"NodeSet({self.nodes!r})"

    @property
    def ids(self) -> list:
        return [n.id for n in self.nodes]

    @property
    def _session(self):
        return self.document.session

    @property
    def _rpc(self):
        return self.document.session.rpc.document

    def _mutate(self, operation, *args, **kwargs) -> dict:
        return self._session.mutate(operation, self.ids, *args, **kwargs)

    def _created(self, receipt: dict, key: str = "created") -> list:
        return [self.document.node(id) for id in receipt.get(key) or ()]

    # Properties (API-004).
    def _edits(self, values: dict) -> list:
        merged = {}
        for name, value in values.items():
            resolved = None
            for node in self.nodes:
                try:
                    edits = node._edits({name: value})
                except KeyError:
                    continue
                if resolved is not None and [e["property"] for e in edits] != [e["property"] for e in resolved]:
                    raise KeyError(f"{name!r} names different properties across the set; use the full address")
                resolved = edits
            if resolved is None:
                raise KeyError(f"No node in the set has a property {name!r}")
            merged[name] = resolved
        return [edit for edits in merged.values() for edit in edits]

    def set(self, values: dict | None = None, /, **named):
        edits = self._edits({**(values or {}), **named})
        self._mutate(self._rpc.properties.edit, edits, inapplicable="skip")
        return self

    def reset(self, *names: str):
        addresses = [e["property"] for e in self._edits({n: 0.0 for n in names})]
        self._mutate(self._rpc.properties.reset, addresses, inapplicable="skip")
        return self

    def move(self, dx: float, dy: float, *, space: str = "local"):
        self._mutate(self._rpc.transforms.move, dx, dy, space=space)
        return self

    # Arrangement (the Align/Transform panel commands, API-004).
    def align(self, edge: str, *, reference: str = "selection"):
        """``edge``: left, horizontal_center, right, top, vertical_center, bottom; ``reference`` selection/artboard."""
        self._mutate(self._rpc.transforms.align, edge, reference=reference)
        return self

    def distribute(self, distribution: str):
        """horizontal_centers, vertical_centers, horizontal_gaps or vertical_gaps."""
        self._mutate(self._rpc.transforms.distribute, distribution)
        return self

    def mirror(self, axis: str = "horizontal"):
        self._mutate(self._rpc.transforms.mirror, axis)
        return self

    def rotate_90(self, direction: str = "clockwise"):
        self._mutate(self._rpc.transforms.rotate_90, direction)
        return self

    # Object Manager (API-005/006).
    def delete(self):
        self._mutate(self._rpc.objects.delete)

    def duplicate(self) -> "NodeSet":
        return NodeSet(self.document, self._created(self._mutate(self._rpc.objects.duplicate)))

    def create_instances(self) -> list:
        return self._created(self._mutate(self._rpc.objects.create_instances))

    def set_visible(self, visible: bool | None, *, frame: float | None = None):
        """``True``/``False`` or ``None`` (inherit); keyed like the Object Manager."""
        self._mutate(self._rpc.objects.set_visibility, {True: "on", False: "off", None: "inherit"}[visible],
                     frame=frame)
        return self

    def set_enabled(self, enabled: bool, *, frame: float | None = None):
        self._mutate(self._rpc.objects.set_enabled, enabled, frame=frame)
        return self

    def set_precision(self, value: str):
        """General › Precision (``inherit``, ``half``, ``float``) of every member in one step."""
        self._mutate(self._rpc.color.set_precision, value)
        return self

    def lock(self, **scopes):
        self._mutate(self._rpc.objects.set_locks, **scopes)
        return self

    def move_to(self, parent, index: int | None = None):
        from .document import Artboard  # noqa: PLC0415
        if isinstance(parent, Artboard):
            self._mutate(self._rpc.hierarchy.reparent, None, index=index, artboard=parent.id)
        else:
            self._mutate(self._rpc.hierarchy.reparent, node_id(parent), index=index)
        return self

    def wrap(self, kind, values: dict | None = None, /, **named) -> Node:
        """One new parent of ``kind`` around every node (Alt-click creation) with ``values`` in the same step."""
        return self.document._create(kind, "parent", self.ids, {**(values or {}), **named})

    # References and Instances (API-007).
    def set_reference(self, property: str, source, *, frame: float | None = None):
        self._mutate(self._rpc.references.set, property, None if source is None else node_id(source), frame=frame)
        return self

    def set_instance_source(self, source):
        self._mutate(self._rpc.references.set_instance_source, node_id(source))
        return self

    def localize(self, *properties: str):
        self._mutate(self._rpc.references.localize, list(properties))
        return self

    def unlocalize(self, *properties: str):
        """Follow the master again for ``properties`` (every localized field when none are named)."""
        self._mutate(self._rpc.references.unlocalize, list(properties) or None)
        return self

    def reset_overrides(self):
        self._mutate(self._rpc.references.reset_overrides)
        return self

    def clear_inactive_overrides(self):
        self._mutate(self._rpc.references.clear_inactive_overrides)
        return self

    # Curves (API-011/012).
    def convert_to_path(self, *, glyphs: bool = False) -> list:
        """Convert to Curves (primitives keep their IDs); returns the resulting Curves."""
        receipt = self._session.mutate(self._rpc.paths.convert, self.ids, glyphs=glyphs)
        return self._created(receipt, "selection") or [self.document.node(id) for id in self.ids]

    def convert_to_spline_3d(self) -> list:
        """Convert to 3D Spline: Curves and plain shapes that have 3D on become 3D Splines in place (same
        IDs, every point at local Z = 0); returns every node as it is now, the ones left as they were included."""
        self._session.mutate(self._rpc.paths.to_spline_3d, self.ids)
        return [self.document.node(id) for id in self.ids]

    def flatten_to_path(self, *, discard_depth: bool = False) -> list:
        """Flatten to Path: 3D Splines become Curves in place by dropping local Z; returns every node as it is
        now. Points off the plane or Z keys refuse the call unless ``discard_depth``."""
        self._session.mutate(self._rpc.paths.flatten, self.ids, discard_depth=discard_depth)
        return [self.document.node(id) for id in self.ids]

    def merge(self) -> Node:
        """Merge Curves into the last node (others are converted and joined)."""
        receipt = self._session.mutate(self._rpc.paths.merge, self.ids)
        return self.document.node((receipt.get("selection") or [self.ids[-1]])[0])

    def split(self) -> list:
        """One Curve per connected island of each node; returns every resulting Curve."""
        return self._created(self._session.mutate(self._rpc.paths.split, self.ids), "selection")

    def regions(self) -> dict:
        """The Shape Builder plan of these 1-8 sources (``revision``, ``regions`` with keys and world bounds)."""
        return self._session.call(self._rpc.paths.regions, self.ids)

    def shape_builder(self, mode: str = "create", *, regions: list | None = None, points: list | None = None,
                      revision: str | None = None) -> list:
        """Commit the Shape Builder (create/intersect/erase) on region keys (from ``regions()``) and/or world
        points ``(x, y)``; returns the selection it leaves."""
        points = [p if isinstance(p, dict) else {"x": p[0], "y": p[1]} for p in points or ()]
        receipt = self._session.mutate(self._rpc.paths.shape_builder, self.ids, mode, regions=regions, points=points,
                                       revision=revision)
        return self._created(receipt, "selection")

    def recognize_shapes(self) -> list:
        """Recognize Shapes: matching Curves become primitives with the same IDs."""
        self._session.mutate(self._rpc.strokes.recognize, self.ids)
        return [self.document.node(id) for id in self.ids]

    def apply_brush(self, preset: str, *, width: float | None = None, settings: dict | None = None,
                    keep_width: bool = False):
        """The Brushes panel's Apply on every node's topmost Stroke."""
        brush = {"preset": preset}
        if width is not None:
            brush["width"] = width
        if settings:
            brush["settings"] = dict(settings)
        self._session.mutate(self._rpc.strokes.apply_brush, self.ids, brush, keep_width=keep_width)
        return self

    # Appearance (API-014): the topmost fill/stroke entry of each node in one edit.
    def _entries(self, kind: str) -> list:
        described = self._session.call(self._rpc.appearance.describe, self.ids)["targets"]
        refs = []
        for target in described:
            entries = [e for e in target["entries"] if e["kind"] == kind]
            if entries:
                refs.append({"target": target["id"], "entry": entries[-1]["id"]})
        if not refs:
            raise KeyError(f"No node in the set has a {kind} entry")
        return refs

    def set_fill(self, **values):
        """Set ``enabled``/``color``/``opacity``/``blend_mode``/``overprint`` of each node's topmost fill."""
        from .families.shape import entry_values  # noqa: PLC0415
        self._session.mutate(self._rpc.appearance.set, self._entries("fill"), **entry_values(values))
        return self

    def set_stroke(self, **values):
        """Fill values plus Stroke values (``stroke_width``, ``stroke_cap``, …) of each node's topmost stroke."""
        from .families.shape import entry_values  # noqa: PLC0415
        self._session.mutate(self._rpc.appearance.set, self._entries("stroke"), **entry_values(values))
        return self

    # Generators, deformers and Fields (API-008/009/010).
    def collapse(self) -> list:
        """Collapse (Current Frame): each generator's result becomes editable curves or points (IDs kept)."""
        self._mutate(self._rpc.generators.collapse)
        return [self.document.node(id) for id in self.ids]

    def release(self, *, preserve_animation: bool = True) -> list:
        """Release generators/groups: their children move up; returns the released children."""
        return self._created(self._mutate(self._rpc.generators.release, preserve_animation=preserve_animation),
                             "selection")

    def boolean(self, operation: str = "union") -> Node:
        """Wrap the nodes in a Live Boolean (union, difference, intersection, xor, compound, punch)."""
        return self._created(self._session.mutate(self._rpc.generators.boolean, self.ids, operation))[0]

    def blend(self, *, primary=None) -> Node:
        """A Blend of these 2+ sources; ``primary`` (default the last) is the final source."""
        receipt = self._session.mutate(self._rpc.generators.blend, self.ids,
                                       primary=None if primary is None else node_id(primary))
        return self._created(receipt)[0]

    def fit_layout_items(self):
        self._mutate(self._rpc.generators.fit_layout_items)
        return self

    def reset_targets(self):
        """Reset each deformer's Affects to its kind's default."""
        self._mutate(self._rpc.deformers.reset_targets)
        return self

    def set_envelope_coordinates(self, mode: str):
        """``normalized`` or ``destinations`` for every Envelope, content kept in place."""
        return self._mutate(self._rpc.deformers.set_envelope_coordinates, mode)

    def reset_envelope_corner(self, component: int):
        self._mutate(self._rpc.deformers.reset_envelope_corner, component)
        return self

    def set_noise_remap(self, points: list, *, replace_values: bool = False):
        """The Noise value remap of every deformer (the first is primary; point IDs are the primary's)."""
        self._mutate(self._rpc.deformers.set_noise_remap, [_point(p) for p in points], replace_values=replace_values)
        return self

    def set_profile(self, profile: str, points: list, *, replace_values: bool = False):
        """A remap curve of every Field/Effector (the first is primary): ``remap``, ``along-remap``, …"""
        self._mutate(self._rpc.fields.set_profile, profile, [_point(p) for p in points],
                     replace_values=replace_values)
        return self


def _point(point) -> dict:
    """A remap point: a ``RemapPoint`` record, a dict or ``(position, value)``."""
    if isinstance(point, dict):
        return dict(point)
    if hasattr(point, "data"):
        return {k: v for k, v in point.data.items() if k in ("id", "position", "value", "in_handle", "out_handle",
                                                              "linked")}
    position, value = point
    return {"position": position, "value": value}


class Selection:
    """``doc.selection``: the desktop's object selection as a live NodeSet-like view. Reads ask the desktop; edits
    run its selection gestures (each records the desktop's "Select Objects" step); every ``NodeSet`` operation
    applies to the current selection (``doc.selection.align("left")``)."""

    def __init__(self, document):
        self.document = document

    def _ids(self) -> list:
        return list(self.document.session.read("document")["selection"])

    @property
    def nodes(self) -> list:
        return [self.document.node(id) for id in self._ids()]

    def __iter__(self):
        return iter(self.nodes)

    def __len__(self):
        return len(self._ids())

    def __getitem__(self, index):
        return self.nodes[index]

    def __contains__(self, node):
        return node_id(node) in self._ids()

    def __eq__(self, other):
        return list(self.nodes) == list(other)

    def __repr__(self):
        return f"Selection({self.nodes!r})"

    def as_set(self) -> NodeSet:
        return NodeSet(self.document, self.nodes)

    def __getattr__(self, name):
        if name.startswith("_") or not hasattr(NodeSet, name):
            raise AttributeError(name)
        return getattr(self.as_set(), name)

    def _edit(self, operation, *args, **kwargs):
        self.document.session.mutate(operation, *args, **kwargs)
        return self

    def replace(self, *nodes, primary=None):
        rpc = self.document.session.rpc.document.selection
        return self._edit(rpc.replace, [node_id(n) for n in _flat(nodes)],
                          primary=None if primary is None else node_id(primary))

    def add(self, *nodes):
        return self._edit(self.document.session.rpc.document.selection.add, [node_id(n) for n in _flat(nodes)])

    def toggle(self, *nodes):
        return self._edit(self.document.session.rpc.document.selection.toggle, [node_id(n) for n in _flat(nodes)])

    def clear(self):
        return self._edit(self.document.session.rpc.document.selection.clear)

    def set_primary(self, node):
        return self._edit(self.document.session.rpc.document.selection.set_primary, node_id(node))


def _flat(nodes) -> list:
    if len(nodes) == 1 and not isinstance(nodes[0], (str, Node)) and hasattr(nodes[0], "__iter__"):
        return list(nodes[0])
    return list(nodes)


__all__ = ["NodeSet", "Selection"]
