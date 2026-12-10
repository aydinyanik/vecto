"""Field layers, remap profiles and the ``Field``/``Effector`` families (API-010).

``FieldOwner`` is shared by every family that carries a Fields tab (shapes, generators, modifiers, deformers,
Effectors, Fields): its ordered Field layers, replacing them and dropping a Field onto them. Field/Effector
parameters stay generated attributes; single-object references are ``Node.set_reference``.
"""
from ..errors import Refused
from ..node import Node, Record, node_id


class RemapPoint(Record):
    """A remap curve point: ``id``, ``position``, ``value``, ``in_handle``, ``out_handle``, ``linked``."""


class FieldLayer(Record):
    """One layer of an owner's Fields tab: ``id``, ``kind`` (source, group, remap, …), ``field`` (ID; ``source``
    is the Field node), ``parent``, ``enabled``, ``name``, ``mode``, ``blend``, ``strength``, ``attributes``, …"""

    @property
    def source(self):
        return self.node.document.node(self.data["field"]) if self.data.get("field") else None

    def spec(self, **changes) -> dict:
        """The ``set_field_layers`` entry keeping this layer (``id``) with ``changes`` applied."""
        spec = {"id": self.data["id"]}
        spec.update({key: (node_id(value) if isinstance(value, Node) else value) for key, value in changes.items()})
        return spec

    def set(self, **settings) -> "FieldLayer":
        """Change this layer's settings (the owner's list is replaced with every other layer kept; one step)."""
        specs = [layer.spec(**(settings if layer.id == self.id else {})) for layer in field_layers(self.node)]
        self.node.session.mutate(self.node.session.rpc.document.fields.set_layer_list, self.node.id, specs)
        return next(layer for layer in field_layers(self.node) if layer.id == self.id)

    def remove(self):
        specs = [layer.spec() for layer in field_layers(self.node) if layer.id != self.id]
        self.node.session.mutate(self.node.session.rpc.document.fields.set_layer_list, self.node.id, specs)


def field_target(node) -> dict:
    return node.session.call(node.session.rpc.document.fields.describe, [node.id])["targets"][0]


def field_layers(node) -> list:
    """The ordered Field layers of any node (``FieldOwner.field_layers``)."""
    return [FieldLayer(node, layer) for layer in field_target(node).get("layers") or ()]


class FieldOwner:
    """The Fields tab of a node."""

    def _field_target(self) -> dict:
        return field_target(self)

    @property
    def field_layers(self) -> list:
        return field_layers(self)

    def set_field_layers(self, layers: list):
        """Replace the ordered layer list: ``FieldLayer.spec()`` entries keep a layer (unspecified settings
        unchanged), dicts without ``id`` are new (``kind`` default source with ``field``); omitted layers go."""
        specs = []
        for layer in layers:
            spec = layer.spec() if isinstance(layer, FieldLayer) else dict(layer)
            if isinstance(spec.get("field"), Node):
                spec["field"] = spec["field"].id
            specs.append(spec)
        self.session.mutate(self.session.rpc.document.fields.set_layer_list, self.id, specs)
        return self

    def add_field(self, source, *, parent=None, index: int | None = None, attributes: list | None = None):
        """Drop ``source`` (a Field, or a path/primitive/image that becomes a Path/Image Field) onto this node's
        Fields at ``index`` inside ``parent`` (a group layer; default the end). Returns the new layer."""
        destination = {"owner": self.id}
        if parent is not None:
            destination["parent"] = parent.id if isinstance(parent, FieldLayer) else parent
        if index is not None:
            destination["index"] = index
        receipt = self.session.mutate(self.session.rpc.document.fields.assign, node_id(source), [destination],
                                      attributes=attributes)
        added = next(item["layer"] for item in receipt["added"] if item["owner"] == self.id)
        return next(layer for layer in self.field_layers if layer.id == added)


class _Remapped(FieldOwner):
    """Remap profiles and users of a Field or Effector."""

    @property
    def role(self) -> str:
        return self._field_target()["role"]

    @property
    def profiles(self) -> dict:
        """Remap curves by name (``remap``, ``along-remap``, …) as ``RemapPoint`` lists."""
        return {profile["name"]: [RemapPoint(self, point) for point in profile["points"]]
                for profile in self._field_target().get("profiles") or ()}

    @property
    def used_by(self) -> list:
        """The nodes whose Field layers or Effector lists use this object."""
        return [self.document.node(item["id"]) for item in self._field_target().get("used_by") or ()]

    def set_profile(self, profile: str, points: list, *, replace_values: bool = False):
        """Edit a remap curve: ``RemapPoint`` records (keep their IDs), dicts or ``(position, value)`` pairs."""
        self.document.nodes(self).set_profile(profile, points, replace_values=replace_values)
        return self


class Field(_Remapped, Node):
    family = "field"

    def depth_status(self) -> dict:
        """A Depth (AI) Field's analysis ``state``, ``analyzed``, ``total``, ``device`` and ``stored_bytes``."""
        return self.session.rpc.document.fields.depth_status([self.id])["fields"][0]

    def set_objects(self, list_name: str, objects: list) -> "_Remapped":
        """Replace an object list in one undo step: a Growth Field's ``sources``, ``seeds`` or ``bridges``,
        a Curvature Field's ``sources`` or ``occluders``, an Object Field's ``objects``."""
        self.session.mutate(self.session.rpc.document.fields.set_objects, self.id, list_name,
                            [node_id(item) for item in objects])
        return self

    def assign(self, *owners, attributes: list | None = None) -> list:
        """Add this Field to the end of each owner's Field layers in ONE edit; returns the new layers.

        Owners are nodes, IDs or FX (``Effect``). An FX given by its ID (``effect.id``) is not a node,
        so its entry in the result is the receipt's ``{"owner", "layer"}`` dict."""
        objects = {owner.id: owner for owner in owners if isinstance(owner, FieldOwner)}
        receipt = self.session.mutate(self.session.rpc.document.fields.assign, self.id,
                                      [owner.id if isinstance(owner, FieldOwner) else node_id(owner) for owner in owners],
                                      attributes=attributes)
        layers = []
        for item in receipt["added"]:
            owner = objects.get(item["owner"])
            if owner is None:
                try:
                    owner = self.document.node(item["owner"])
                except Refused:
                    layers.append(item)
                    continue
            layers.append(next(layer for layer in field_layers(owner) if layer.id == item["layer"]))
        return layers


class Effector(_Remapped, Node):
    family = "effector"


__all__ = ["Effector", "Field", "FieldLayer", "FieldOwner", "RemapPoint", "field_layers", "field_target"]
