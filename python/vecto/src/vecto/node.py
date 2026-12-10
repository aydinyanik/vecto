"""``Node``: one hierarchy object with its inspector properties, keys, hierarchy edits and sampled reads.

Every edit is one native command (one undo step) through the same ``vecto.rpc`` operation the flat API uses; the
session's state guard applies to each.
"""
from dataclasses import dataclass
from typing import TypeVar, overload

from .records import Entity, Record, node_id
from .tags import TagOwner
from .timeline import Key, Track
from .values import Vec2, decode, encode, encode_plain

_TRANSFORM = {"position": ("transform.position.x", "transform.position.y"),
              "scale": ("transform.scale.x", "transform.scale.y"),
              "origin": ("transform.origin.x", "transform.origin.y")}
NodeT = TypeVar("NodeT", bound="Node")  # creation returns the class it was given (IDE completion of leaf attributes)
_WORLD = ("transform.position.x", "transform.position.y", "transform.rotation", "transform.scale.x", "transform.scale.y")


class PropertyAttribute:
    """A generated attribute: reads the authored base value, writes through the inspector's edit command."""

    def __init__(self, address: str, choices=None, doc: str = ""):
        self.address, self.choices, self.__doc__ = address, choices, doc

    def __get__(self, node, owner=None):
        return self if node is None else node.props[self.address]

    def __set__(self, node, value):
        node.props[self.address] = value


class Node(TagOwner, Entity):
    """A hierarchy object. ``doc.node(id)`` returns the most specific class for the node's precise ``type``.

    ``node.width`` (generated attributes) and ``node.props["primitive.width"]`` read the authored base value;
    ``node.at(frame).width`` reads the sampled value. Setting an attribute or calling ``set`` follows the inspector's
    keying rule (Auto Key / keyed tracks at the current frame). Generated classes carry ``type_token``,
    ``properties`` (address -> attribute) and one ``Choice`` enum per mode property.
    """

    type_token: str | None = None
    family: str = "object"
    _attributes: dict = {}   # attribute -> address
    _addresses: frozenset = frozenset()
    _choices: dict = {}      # address -> generated Choice enum

    def __setattr__(self, name, value):
        if not hasattr(type(self), name):
            raise AttributeError(f"{type(self).__name__} has no property {name!r}; use node.props[address]")
        object.__setattr__(self, name, value)

    def interface(self, *, asset_interface: bool = False) -> dict:
        """The Custom or Asset interface definition, with stable control and row IDs."""
        return self.session.call(self.session.rpc.document.interfaces.describe, [self.id],
                                 asset_interface=asset_interface)["interfaces"][0]

    def set_interface(self, interface: dict, *, asset_interface: bool = False):
        """Edit the Custom or Asset interface in one undo step, preserving existing values and keys."""
        return self.session.mutate(self.session.rpc.document.interfaces.replace, [self.id], interface,
                                   asset_interface=asset_interface)

    # Hierarchy record.
    @property
    def record(self) -> dict:
        """The native ``query`` item of this node (from a snapshot refreshed whenever the document changes)."""
        return self.document._record(self.id)

    @property
    def type(self) -> str:
        return self.record["type"]

    @property
    def name(self) -> str:
        return self.record["name"]

    @name.setter
    def name(self, value: str):
        self.rename(value)

    @property
    def parent(self):
        parent = self.record["parent"]
        return None if parent is None else self.document.node(parent)

    @property
    def artboard(self):
        return self.document.artboard(self.record["artboard"])

    @property
    def children(self) -> list:
        return self.document._children(self.id)

    @property
    def index(self) -> int:
        record = self.record
        siblings = self.document._child_ids(record["parent"] or record["artboard"])
        return siblings.index(self.id)

    @property
    def visible(self) -> bool:
        return self.record["visible"]

    @visible.setter
    def visible(self, value: bool):
        self._edit(self.session.rpc.document.objects.set_visibility, "on" if value else "off")

    @property
    def enabled(self):
        return self.record["enabled"]

    @enabled.setter
    def enabled(self, value: bool):
        self._edit(self.session.rpc.document.objects.set_enabled, bool(value))

    @property
    def locked(self) -> bool:
        return self.record["locks"]["selection"]

    @locked.setter
    def locked(self, value: bool):
        self.session.mutate(self.session.rpc.document.objects.set_locks, [self.id], selection=bool(value))

    @property
    def selected(self) -> bool:
        return self.record["selected"]

    @property
    def precision(self) -> str:
        """General › Precision: ``inherit``, ``half`` (16-bit) or ``float`` (32-bit); not animated."""
        return self.document.color.describe(self.id)["objects"][0]["precision"]

    @precision.setter
    def precision(self, value: str):
        self.session.mutate(self.session.rpc.document.color.set_precision, [self.id], value)

    @property
    def effective_precision(self) -> str:
        """The precision this node's offscreen work uses (its own, an ancestor's, else the document's)."""
        return self.document.color.describe(self.id)["objects"][0]["effective"]

    # Properties.
    @property
    def props(self) -> "Props":
        return Props(self)

    @property
    def transform(self) -> "Transform":
        return Transform(self)

    @classmethod
    def address(cls, name: str) -> str:
        """The registry address for an attribute name, a full address or a unique dotted suffix (``position.x``)."""
        if name in cls._attributes:
            return cls._attributes[name]
        if name in cls._addresses:
            return name
        matches = [address for address in cls._addresses if address.endswith("." + name)]
        shared = [address for address in matches if address.startswith("node.")]
        if len(matches) > 1 and len(shared) == 1:
            return shared[0]
        if len(matches) == 1:
            return matches[0]
        if len(matches) > 1:
            raise KeyError(f"{name!r} is ambiguous for {cls.__name__}: {sorted(matches)}")
        if "." in name:
            return name  # Outside the default-instance catalog (e.g. a mode-dependent row): native validation decides.
        raise KeyError(f"{cls.__name__} has no property {name!r}")

    @classmethod
    def choices_of(cls, address: str):
        return cls._choices.get(address)

    @classmethod
    def _edits(cls, values: dict, mode: str = "absolute") -> list:
        """``property_edit`` edit objects for attribute names, addresses or dotted suffixes of this class."""
        edits = []
        for name, value in values.items():
            if isinstance(value, tuple) and len(value) == 2 and not isinstance(value, str):
                pair = _TRANSFORM.get(name) or (cls.address(name + ".x"), cls.address(name + ".y"))
                edits += [{"property": pair[0], "value": encode(value[0]), "mode": mode},
                          {"property": pair[1], "value": encode(value[1]), "mode": mode}]
            else:
                edits.append({"property": cls.address(name), "value": encode(value), "mode": mode})
        return edits

    def set(self, values: dict | None = None, /, **named):
        """Set several properties in one inspector edit (one undo step). Names are attributes, addresses or
        dotted suffixes; a ``Vec2`` sets an ``.x``/``.y`` pair (``position=Vec2(10, 20)``)."""
        edits = self._edits({**(values or {}), **named})
        if not edits:
            raise ValueError("Name at least one property")
        self.session.mutate(self.session.rpc.document.properties.edit, [self.id], edits, inapplicable="refuse")
        return self

    def reset(self, *names: str):
        """Reset properties to their defaults (one undo step)."""
        self.session.mutate(self.session.rpc.document.properties.reset, [self.id], [self.address(n) for n in names],
                            inapplicable="refuse")
        return self

    def at(self, frame: float) -> "Sampled":
        """Sampled reads at ``frame`` (any frame; the playhead does not move): ``node.at(10).width``."""
        return Sampled(self, frame)

    # Animation.
    def key(self, name: str, *, frame: int, value, interpolation: str | None = None):
        """Insert or update one key at an explicit frame without moving the playhead (one undo step)."""
        key = {"owner": self.id, "property": self.address(name), "frame": frame, "value": encode_plain(value)}
        if interpolation is not None:
            key["interpolation"] = interpolation
        self.session.mutate(self.session.rpc.document.timeline.set_keys, [key])
        return self

    def keys(self, name: str) -> "Track | None":
        """The animation track of one property (``None`` when it has no track)."""
        address = self.address(name)
        tracks = self.session.read("timeline_describe", {"targets": [self.id], "prefix": address})["tracks"]
        for track in tracks:
            if track["owner"] == self.id and track["property"] == address:
                return Track(self, track)
        return None

    # Hierarchy edits.
    def _edit(self, operation, *args, **kwargs):
        return self.session.mutate(operation, [self.id], *args, **kwargs)

    def rename(self, name: str):
        self._edit(self.session.rpc.document.objects.rename, name)
        return self

    def duplicate(self) -> "Node":
        receipt = self._edit(self.session.rpc.document.objects.duplicate)
        return self.document.node(receipt["created"][0])

    def delete(self):
        self._edit(self.session.rpc.document.objects.delete)

    def move_before(self, sibling):
        """Place directly before ``sibling`` (any parent; one Move Hierarchy step)."""
        self._edit(self.session.rpc.document.hierarchy.reorder, before=node_id(sibling))
        return self

    def move_after(self, sibling):
        self._edit(self.session.rpc.document.hierarchy.reorder, after=node_id(sibling))
        return self

    @overload
    def create_child(self, kind: "type[NodeT]", values: dict | None = None, /, **named) -> NodeT: ...
    @overload
    def create_child(self, kind: str, values: dict | None = None, /, **named) -> "Node": ...

    def create_child(self, kind, values: dict | None = None, /, **named) -> "Node":
        """Create ``kind`` under this node (a Shift-click creation: Fields/Effectors are assigned to its lists) with
        ``values`` set in the same undo step."""
        return self.document._create(kind, "child", [self.id], {**(values or {}), **named})

    @overload
    def create_sibling(self, kind: "type[NodeT]", values: dict | None = None, /, **named) -> NodeT: ...
    @overload
    def create_sibling(self, kind: str, values: dict | None = None, /, **named) -> "Node": ...

    def create_sibling(self, kind, values: dict | None = None, /, **named) -> "Node":
        return self.document._create(kind, "sibling", [self.id], {**(values or {}), **named})

    def create_instance(self) -> "Node":
        """A linked Instance of this node (Create Instance), placed after it."""
        receipt = self._edit(self.session.rpc.document.objects.create_instances)
        return self.document.node(receipt["created"][0])

    def attachment_points(self) -> list:
        """The points a Live Dimension can attach to on this object (API-043): ``object``, ``anchor`` or ``semantic``,
        1-based ``ordinal`` and world ``position``; pass one to ``Artboard.create_dimension``."""
        return self.session.call(self.session.rpc.document.dimensions.describe, [self.id])["objects"][0]["points"]

    def rasterize_object(self, *, keep_source: bool = False) -> "Node":
        """Edit › Rasterize (``keep_source``: Rasterize Copy): a new Paint Layer of this branch at the current frame,
        effects baked, in its place (API-043)."""
        return self.document.nodes(self).rasterize_objects(keep_source=keep_source)[0]

    def lock(self, **scopes):
        """Set lock scopes (``selection``, ``transform``, ``hierarchy``, ``full_branch``, and ``alpha`` = Protect
        Alpha on Paint Layers and Drawing Layers); others keep their state."""
        self.session.mutate(self.session.rpc.document.objects.set_locks, [self.id], **scopes)
        return self

    # Object references (picker properties, API-007).
    def references(self) -> list:
        """This node's reference properties as ``Reference`` records (``property``, ``value``, ``accepts``, …)."""
        target = self.session.call(self.session.rpc.document.references.describe, [self.id])["targets"][0]
        return [Reference(self, item) for item in target["references"]]

    def reference(self, property: str):
        """The node a reference property points at (``None`` when empty)."""
        for item in self.references():
            if item.property == property:
                return item.node_value
        raise KeyError(f"{self!r} has no reference property {property!r}")

    def set_reference(self, property: str, source, *, frame: float | None = None):
        """Point a reference property at ``source`` (a Node, ID or ``None`` to clear; Step-keyed like the picker)."""
        self._edit(self.session.rpc.document.references.set, property,
                   None if source is None else node_id(source), frame=frame)
        return self

    def move_to(self, parent, index: int | None = None):
        """Reparent under a Node, or to an Artboard's root (one Move Hierarchy step), at ``index`` (default last)."""
        from .document import Artboard  # noqa: PLC0415
        if isinstance(parent, Artboard):
            self._edit(self.session.rpc.document.hierarchy.reparent, None, index=index, artboard=parent.id)
        else:
            self._edit(self.session.rpc.document.hierarchy.reparent, node_id(parent), index=index)
        return self

    @overload
    def wrap(self, kind: "type[NodeT]", values: dict | None = None, /, **named) -> NodeT: ...
    @overload
    def wrap(self, kind: str, values: dict | None = None, /, **named) -> "Node": ...

    def wrap(self, kind, values: dict | None = None, /, **named) -> "Node":
        """Wrap this node in a new parent of ``kind`` (a generated class, family class or type token), as an Alt-click
        creation; ``values`` are set on the new parent in the same undo step."""
        return self.document._create(kind, "parent", [self.id], {**(values or {}), **named})


class Props:
    """``node.props[address]``: every registry address, authored base values."""

    def __init__(self, node: Node):
        self.node = node

    def describe(self, *names: str) -> list:
        addresses = [self.node.address(n) for n in names]
        return self.node.session.read("properties", {"targets": [self.node.id], "properties": addresses})["properties"]

    def _target(self, name: str) -> tuple:
        entry = self.describe(name)[0]
        target = entry["targets"][0]
        if not target["applicable"]:
            raise KeyError(f"{entry['id']} does not apply to {self.node!r}")
        return entry["id"], target

    def __getitem__(self, name: str):
        address, target = self._target(name)
        return decode(target["base"], self.node.choices_of(address))

    def __setitem__(self, name: str, value):
        self.node.set({name: value})

    def keyed(self, name: str) -> bool:
        return self._target(name)[1]["keyed"]


class Sampled:
    """Sampled values at one frame: ``node.at(frame).width``, ``node.at(frame).world``.

    Any frame samples the authored tracks there without moving the playhead (the playhead frame reads the evaluated
    frame, as the inspector shows it).
    """

    def __init__(self, node: Node, frame: float):
        object.__setattr__(self, "node", node)
        object.__setattr__(self, "frame", frame)

    def __getitem__(self, name: str):
        node = self.node
        entry = node.session.read("properties", {"targets": [node.id], "properties": [node.address(name)],
                                                 "frame": self.frame})["properties"][0]
        target = entry["targets"][0]
        if not target["applicable"]:
            raise KeyError(f"{entry['id']} does not apply to {node!r}")
        return decode(target["sampled"], node.choices_of(entry["id"]))

    @property
    def world(self) -> "WorldTransform":
        """The document-world transform at this frame."""
        return self.node.transform._world(self.frame)

    def __getattr__(self, name: str):
        if name.startswith("_"):
            raise AttributeError(name)
        try:
            return self[name]
        except KeyError as error:
            raise AttributeError(str(error)) from None


@dataclass(frozen=True)
class WorldTransform:
    """Document-world position (where the position channels map, as ``set(space="world")`` writes), rotation and
    scale (decomposed from the world matrix). ``None`` parts do not apply to the node."""

    position: Vec2 | None
    rotation: float | None
    scale: Vec2 | None


class Transform:
    """Position, rotation, scale and origin (parent-local channels); ``set(space="world")`` maps a document-world
    position through the parent."""

    def __init__(self, node: Node):
        self.node = node

    def _pair(self, name):
        x, y = _TRANSFORM[name]
        entries = {e["id"]: e for e in Props(self.node).describe(x, y)}
        return Vec2(decode(entries[x]["targets"][0]["base"]), decode(entries[y]["targets"][0]["base"]))

    position = property(lambda self: self._pair("position"), lambda self, v: self.set(position=v))
    scale = property(lambda self: self._pair("scale"), lambda self, v: self.set(scale=v))
    origin = property(lambda self: self._pair("origin"), lambda self, v: self.set(origin=v))
    rotation = property(lambda self: self.node.props["transform.rotation"], lambda self, v: self.set(rotation=v))

    @property
    def world(self) -> WorldTransform:
        """The document-world transform at the playhead (``node.at(frame).world`` at another frame)."""
        return self._world(None)

    def _world(self, frame) -> WorldTransform:
        node = self.node
        params = {"targets": [node.id], "properties": list(_WORLD), "space": "world"}
        if frame is not None:
            params["frame"] = frame
        values = {e["id"]: decode(e["targets"][0].get("world")) for e in node.session.read("properties", params)["properties"]}
        px, py, rotation, sx, sy = (values.get(address) for address in _WORLD)
        return WorldTransform(None if px is None or py is None else Vec2(px, py), rotation,
                              None if sx is None or sy is None else Vec2(sx, sy))

    def set(self, *, position=None, rotation=None, scale=None, origin=None, space: str = "local"):
        """One transform edit (one undo step)."""
        node = self.node
        node.session.mutate(node.session.rpc.document.transforms.set, [node.id], position=position,
                            rotation=rotation, scale=scale, origin=origin, space=space)
        return node

    def move(self, dx: float, dy: float, *, space: str = "local"):
        node = self.node
        node.session.mutate(node.session.rpc.document.transforms.move, [node.id], dx, dy, space=space)
        return node


class Reference(Record):
    """One reference property of a node (``reference_describe``): ``property``, ``label``, ``accepts``,
    ``required``, ``keyed``, ``value`` (ID) and ``node_value`` (the referenced Node or ``None``)."""

    @property
    def node_value(self):
        value = self.data.get("value")
        return self.node.document.node(value) if value else None

    def set(self, source, *, frame: float | None = None):
        self.node.set_reference(self.data["property"], source, frame=frame)

    def __eq__(self, other):
        return type(other) is type(self) and other.node == self.node and other.data["property"] == self.data["property"]

    def __hash__(self):
        return hash(self.data["property"])


__all__ = ["Entity", "Key", "Node", "PropertyAttribute", "Props", "Record", "Reference", "Sampled", "Track", "Transform",
           "WorldTransform", "node_id"]
