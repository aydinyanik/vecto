"""Document swatches and the user asset library as objects (API-019): ``doc.swatches`` and ``doc.libraries``."""
import os

from .errors import Refused
from .jobs import submit
from .records import Entity, Record, node_id
from .values import Color


def color_object(color) -> dict:
    """An API-014 colour object from a ``Color``, an sRGB ``(r, g, b, a)`` tuple or a colour dict."""
    if isinstance(color, dict):
        return dict(color)
    rgba = color.rgba if isinstance(color, Color) else tuple(color)
    return {"type": "color", "encoding": "srgb", "rgba": [float(c) for c in rgba]}


def _stops(stops):
    if stops is None:
        return None
    return [s if isinstance(s, dict) else {"offset": s[0], "color": color_object(s[1])} for s in stops]


def _entries(entries) -> list:
    """Appearance targets: ``AppearanceEntry`` records or ``{target, entry[, stop]}`` dicts."""
    result = []
    for e in entries:
        if isinstance(e, dict):
            result.append(dict(e))
        elif isinstance(e, Record):
            result.append({"target": e.node.id, "entry": e.data["id"]})
        else:
            result.append({"target": node_id(e[0]), "entry": e[1], **({"stop": e[2]} if len(e) > 2 else {})})
    return result


class Swatch(Record):
    """A document swatch: ``id``, ``name``, ``type`` (global, plain, spot), ``kind`` (color, gradient), ``group``,
    ``index``, ``color``, ``stops``, ``uses``, ``used_by``, ``animated``."""

    def __init__(self, swatches: "Swatches", data: dict):
        super().__init__(swatches.document, data)
        self.swatches = swatches

    def _edit(self, operation, *args, **kwargs) -> dict:
        return self.swatches.document.session.mutate(operation, *args, **kwargs)

    def _fresh(self, id: str | None = None) -> "Swatch":
        return self.swatches[id or self.data["id"]]

    @property
    def _s(self):
        return self.swatches._rpc

    def rename(self, name: str):
        self._edit(self._s.rename, self.data["id"], name)
        return self._fresh()

    def duplicate(self) -> "Swatch":
        return self._fresh(self._edit(self._s.duplicate, self.data["id"])["created"][0])

    def move(self, index: int, *, group: str = ""):
        """Into ``group`` (``""`` ungrouped) at ``index``."""
        self._edit(self._s.move, self.data["id"], index, group=group.id if isinstance(group, Record) else group)
        return self._fresh()

    def delete(self):
        """Linked uses become local with their current value."""
        self._edit(self._s.delete, [self.data["id"]])

    def set_type(self, type: str):
        self._edit(self._s.set_type, self.data["id"], type)
        return self._fresh()

    def set_color(self, color):
        self._edit(self._s.edit, [self.data["id"]], color=color_object(color))
        return self._fresh()

    def set_stops(self, stops):
        """A gradient swatch's 2-256 stops: ``(offset, Color)`` or ``{offset, color, interpolation, midpoint}``."""
        self._edit(self._s.edit, [self.data["id"]], stops=_stops(stops))
        return self._fresh()

    def apply(self, *entries, mode: str = "automatic"):
        """Onto fill/stroke entries (``AppearanceEntry`` or ``{target, entry[, stop]}``); Global/Spot link."""
        self._edit(self._s.apply, self.data["id"], _entries(entries), mode=mode)
        return self._fresh()

    def replace_with(self, other: "Swatch"):
        """Relink every use of this swatch to the Global/Spot swatch ``other``."""
        self._edit(self._s.replace, self.data["id"], other.id if isinstance(other, Record) else other)
        return self


class SwatchGroup(Record):
    """A swatch group: ``id``, ``name``, ``collapsed``."""

    def __init__(self, swatches: "Swatches", data: dict):
        super().__init__(swatches.document, data)
        self.swatches = swatches

    def _edit(self, operation, *args, **kwargs):
        self.swatches.document.session.mutate(operation, self.data["id"], *args, **kwargs)
        return next((g for g in self.swatches.groups if g.id == self.data["id"]), self)

    def rename(self, name: str):
        return self._edit(self.swatches._rpc.rename_group, name)

    def collapse(self, collapsed: bool = True):
        return self._edit(self.swatches._rpc.collapse_group, collapsed)

    def delete(self, *, delete_members: bool = False):
        self.swatches.document.session.mutate(self.swatches._rpc.delete_group, self.data["id"],
                                              delete_members=delete_members)


class Swatches:
    """The document's Swatches panel (``doc.swatches``): iterable ``Swatch`` records, groups and creation."""

    def __init__(self, document):
        self.document = document

    @property
    def _rpc(self):
        return self.document.session.rpc.document.swatches

    def _mutate(self, operation, *args, **kwargs) -> dict:
        return self.document.session.mutate(operation, *args, **kwargs)

    def describe(self) -> dict:
        """``groups``, ``swatches``, ``recent`` and derived ``document_colors``."""
        return self.document.session.call(self._rpc.describe)

    def _items(self) -> list:
        return [Swatch(self, s) for s in self.describe()["swatches"]]

    def __iter__(self):
        return iter(self._items())

    def __len__(self):
        return len(self.describe()["swatches"])

    def __getitem__(self, key) -> Swatch:
        """By ID, name or index."""
        items = self._items()
        if isinstance(key, int):
            return items[key]
        for swatch in items:
            if key in (swatch.id, swatch.name):
                return swatch
        raise KeyError(f"No swatch {key!r}")

    @property
    def groups(self) -> list:
        return [SwatchGroup(self, g) for g in self.describe()["groups"]]

    def create(self, name: str, color=None, *, stops=None, type: str = "global", group=None) -> Swatch:
        """A colour swatch (``color``) or a gradient swatch (``stops``)."""
        receipt = self._mutate(self._rpc.create, name, color=None if color is None else color_object(color),
                               stops=_stops(stops), type=type,
                               group=group.id if isinstance(group, Record) else group)
        return self[receipt["created"][0]]

    def create_group(self, name: str) -> SwatchGroup:
        created = self._mutate(self._rpc.create_group, name)["created"][0]
        return next(g for g in self.groups if g.id == created)

    def make_unique(self, *entries):
        """Unlink linked entry/stop colours, keeping their current value."""
        self._mutate(self._rpc.make_unique, _entries(entries))
        return self

    def link_colors(self, source, *entries):
        """Link the solid entry colours with ``source``'s colour through its Global swatch, or a new Global swatch
        the source links to as well (the Ctrl+Alt sampling link)."""
        refs = _entries((source, *entries))
        self._mutate(self._rpc.link_colors, refs[0], refs[1:])
        return self

    def convert(self, color, name: str) -> Swatch:
        """Convert to Global: a new Global swatch linked to every unlinked use of exactly ``color``."""
        return self[self._mutate(self._rpc.convert, color_object(color), name)["created"][0]]

    def sort(self, order: str = "hue_then_luma"):
        self._mutate(self._rpc.sort, order)
        return self

    def set_color(self, swatches, color):
        """One colour on 1-64 colour swatches in one step."""
        ids = [s.id if isinstance(s, Record) else s for s in swatches]
        self._mutate(self._rpc.edit, ids, color=color_object(color))
        return self

    def delete(self, *swatches):
        self._mutate(self._rpc.delete, [s.id if isinstance(s, Record) else s for s in swatches])

    def import_ase(self, path) -> list:
        """Import an absolute ``.ase`` file; returns the created swatches."""
        created = set(self._mutate(self._rpc.import_ase, os.fspath(path)).get("created") or ())
        return [s for s in self._items() if s.id in created]

    def export_ase(self, path, *, overwrite: bool = False) -> dict:
        """Write the colour swatches to an absolute ``.ase`` path; returns the ``file`` counts."""
        return self._mutate(self._rpc.export_ase, os.fspath(path), overwrite=overwrite).get("file")


class Asset(Record):
    """A user-library asset: ``id``, ``name``, ``kind`` (native, template, vector, image), ``file``, ``tags``,
    ``categories``, ``collection``, ``favorite``, ``placeable``, ``pose``, ``inputs`` (setup preset inputs), ``interface`` (setup preset widgets)."""

    def __init__(self, libraries: "Libraries", data: dict):
        super().__init__(libraries.document, data)
        self.libraries = libraries

    def place(self, *, mode: str = "normal", references=(), name: str | None = None, inputs=None, wait: bool = True):
        """Insert Native Asset as an editable hierarchy; returns the inserted nodes (``wait=False``: the ``Job``).
        A setup preset applies with ``inputs`` ({input id or name: nodes}); empty optional inputs keep defaults."""
        return self.libraries.place(self, mode=mode, references=references, name=name, inputs=inputs, wait=wait)

    def apply_pose(self, *nodes, mirrored: bool = False, amount: float = 1.0, **flags):
        """Apply this pose asset (``pose`` true) to rig objects (Apply Pose / Apply Pose Mirrored)."""
        return self.libraries.apply_pose(self, *nodes, mirrored=mirrored, amount=amount, **flags)

    def tag(self, *, add=(), remove=()) -> "Asset":
        """Add/remove tags (case-insensitive), keeping collection and favourite."""
        session = self.libraries.document.session
        session.mutate(session.rpc.document.libraries.tag, self.data["id"], add=list(add), remove=list(remove))
        return self.refresh()

    def refresh(self) -> "Asset":
        offset = 0
        while True:
            page = self.libraries.query(offset=offset, limit=200)
            for asset in page:
                if asset.id == self.data["id"]:
                    return asset
            if len(page) < 200:
                break
            offset += len(page)
        raise Refused("not_found", f"No library asset {self.data['id']}")


class Libraries:
    """The user asset library of the Assets panel (``doc.libraries``); queries, saves and places run as jobs."""

    def __init__(self, document):
        self.document = document

    @property
    def _rpc(self):
        return self.document.session.rpc.document.libraries

    def describe_inputs(self, target):
        """Describe the placed presets and their current input bindings on a node."""
        return self.document.session.call(self._rpc.describe_inputs, node_id(target))

    def unpack(self, target, placement: str):
        """Unpack a placement; retain ordinary controller groups, animation, links and artwork."""
        return self.document.session.mutate(self._rpc.unpack, node_id(target), placement)

    def query(self, text: str | None = None, *, tags=None, categories=None, kinds=None, favorites: bool = False,
              offset: int = 0, limit: int = 50) -> list:
        """One relevance-ranked page of ``Asset``s (a read-only job; blocks until it finishes)."""
        result = self.document.session.call(self._rpc.query, text, tags=tags, categories=categories, kinds=kinds,
                                            favorites=favorites, offset=offset, limit=limit)
        return [Asset(self, a) for a in result.get("assets") or ()]

    def save(self, nodes, name: str, *, tags=(), categories=(), collection: str | None = None, inputs=(),
             replace=None, exposed=(), interface: dict | None = None) -> Asset:
        """Save explicit hierarchy roots (one artboard) as an editable native asset (one undo step). ``inputs`` makes
        a setup preset: dicts with ``name``, ``defaults`` (nodes inside the roots), optional ``binding``
        (owned|referenced), ``required`` and ``collection``. ``replace`` (asset or id) updates that asset in place.
        ``exposed`` adds Interface widgets: dicts with ``object`` (node), ``property`` and optional ``label``/``group``.
        ``interface`` supplies controls with target mappings and groups with ``show_when`` conditions; target
        objects and Path ``media_targets`` accept nodes or IDs."""
        spec = [{**entry, "defaults": [node_id(n) for n in entry.get("defaults", ())]} for entry in inputs]
        layout = None if interface is None else {**interface, "controls": [
            {**control, **({"targets": [{**target, "object": node_id(target["object"])}
                                      for target in control["targets"]]} if "targets" in control else {}),
             **({"media_targets": [node_id(target) for target in control["media_targets"]]}
                if "media_targets" in control else {})} for control in interface.get("controls", ())]}
        job = submit(self.document.session, self._rpc.save, [node_id(n) for n in nodes], name, tags=list(tags),
                     categories=list(categories), collection=collection, inputs=spec or None,
                     replace=getattr(replace, "id", replace),
                     exposed=[{**entry, "object": node_id(entry["object"])} for entry in exposed] or None,
                     interface=layout)
        asset = job.wait()["asset"]
        return next((a for a in self.query(limit=200) if a.id == asset), Asset(self, {"id": asset, "name": name}))

    def place(self, asset, *, mode: str = "normal", references=(), name: str | None = None, inputs=None,
              wait: bool = True):
        """Insert a native asset; returns the inserted nodes (``wait=False``: the ``Job``). Setup presets take
        ``inputs`` as {input id or name: nodes}; names resolve through the asset's ``inputs``."""
        named = {}
        if inputs:
            declared = asset.data.get("inputs") or () if isinstance(asset, Record) else ()
            ids = {entry["name"]: entry["id"] for entry in declared}
            for key, nodes in inputs.items():
                nodes = [nodes] if isinstance(nodes, (str, Record)) or hasattr(nodes, "id") else nodes
                named[ids.get(key, key)] = [node_id(n) for n in nodes]
        job = submit(self.document.session, self._rpc.place, asset.id if isinstance(asset, Record) else asset,
                     mode=mode, references=[node_id(r) for r in references], name=name, inputs=named or None,
                     adopt=lambda record: [self.document.node(id) for id in record.get("created") or ()])
        return job.wait() if wait else job

    def save_pose(self, tag, pose, name: str, *, tags=(), categories=(), collection: str | None = None) -> Asset:
        """Save Pose to Library (API-042): one pose of a Poses tag as a pose asset (``pose`` true in queries)."""
        pose_id = pose["id"] if isinstance(pose, dict) else pose
        job = submit(self.document.session, self._rpc.save_pose, getattr(tag, "id", tag), pose_id, name,
                     tags=list(tags), categories=list(categories), collection=collection)
        asset = job.wait()["asset"]
        return next((a for a in self.query(limit=200) if a.id == asset), Asset(self, {"id": asset, "name": name}))

    def apply_pose(self, asset, *nodes, mirrored: bool = False, amount: float = 1.0, **flags):
        """Apply Pose (Mirrored) of a pose asset to rig objects and their descendants, matched by name; one step.
        ``setup``/``mirror_bones``/``mirror_posing`` set the desktop's rig session state for the edit."""
        job = submit(self.document.session, self._rpc.apply_pose, asset.id if isinstance(asset, Record) else asset,
                     [node_id(n) for n in nodes], mirrored=mirrored, amount=amount, **flags)
        return job.wait()


__all__ = ["Asset", "Libraries", "Swatch", "SwatchGroup", "Swatches", "color_object"]
