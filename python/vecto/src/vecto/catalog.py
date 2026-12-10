"""Leaf classes generated at connect time from the native ``catalog`` (one source; no hand-maintained tables).

Each catalog type becomes a subclass of its family class (``Rectangle(Primitive)``, ``Cloner(Generator)``,
``LinearField(Field)``, …) with one attribute per applicable property address and one ``Choice`` enum per mode
property (``Cloner.Distribution.GRID``). The latest connected session's classes are reachable as ``vecto.<Name>``.
"""
import keyword
import re
import sys

from .families import FAMILIES, TYPES
from .node import Node, PropertyAttribute
from .values import identifier, make_enum

REGISTRY: dict = {}  # class name -> generated class of the most recently connected session
SHARED = "node."  # shared object properties win short names
_RESERVED = set(dir(Node)) | {"props", "transform", "family", "label", "id", "document", "session"}


def class_name(label: str, token: str) -> str:
    """``Rectangle``, ``LinearField``, ``Layer3D`` (a leading digit word moves to the end)."""
    for text in (label, token.rsplit(".", 1)[-1]):
        words = re.findall(r"[A-Za-z0-9]+", text)
        if words and words[0][0].isdigit():
            words = words[1:] + [words[0].upper()]
        name = "".join(w[0].upper() + w[1:] for w in words)
        if name.isidentifier() and not keyword.iskeyword(name) and not name[0].isdigit():
            return name
    return "Type_" + identifier(token)


def attribute_names(addresses: list) -> dict:
    """Shortest unique dotted suffix per address as an identifier: ``primitive.width`` -> ``width``,
    ``transform.position.x`` -> ``position_x``, ``node.opacity`` -> ``opacity`` beside ``cloner_opacity``."""
    parts = {a: [identifier(p) for p in a.split(".")] for a in addresses}
    # A one-letter component (x, y) keeps its owner: position_x/position_y, never a bare y.
    depth = {a: 2 if len(parts[a]) > 1 and len(parts[a][-1]) == 1 else 1 for a in addresses}
    while True:
        names = {a: "_".join(parts[a][-depth[a]:]) for a in addresses}
        seen = {}
        for address, name in names.items():
            seen.setdefault(name, []).append(address)
        clashes = []
        for group in seen.values():
            if len(group) > 1:
                # A shared object property (node.opacity) keeps the short name; family rows deepen (cloner_opacity).
                shared = [a for a in group if a.startswith(SHARED)]
                keep = shared[0] if len(shared) == 1 else None
                clashes += [a for a in group if a != keep and depth[a] < len(parts[a])]
        if not clashes:
            return {name: group[0] for name, group in seen.items() if len(group) == 1}
        for address in clashes:
            depth[address] += 1


class Catalog:
    """The native type catalog: per type token its family, label, create method and properties."""

    def __init__(self, data: dict):
        self.data = data
        self.properties = data["properties"]
        self.types = {entry["type"]: entry for entry in data["types"]}
        self.classes = {}
        names = {}
        package = vars(sys.modules[__package__])  # hand-written names win: vecto.Transform is the node transform
        for entry in data["types"]:
            name = class_name(entry["label"], entry["type"])
            taken = package.get(name)
            if name in names or (taken is not None and not (isinstance(taken, type) and
                                                              issubclass(self._base(entry), taken))):
                name += class_name(entry["family"], entry["family"])
            while name in names:
                name += "_"
            names[name] = self.classes[entry["type"]] = self._generate(name, entry)
        REGISTRY.clear()
        REGISTRY.update(names)

    @staticmethod
    def _base(entry: dict) -> type:
        return TYPES.get(entry["type"]) or FAMILIES.get(entry["family"], Node)

    def _generate(self, name: str, entry: dict) -> type:
        base = self._base(entry)
        namespace = {"__module__": "vecto", "type_token": entry["type"], "family": entry["family"],
                     "label": entry["label"], "_addresses": frozenset(entry["properties"]), "_attributes": {},
                     "_choices": {}, "__doc__": f"{entry['label']} (``{entry['type']}``, {entry['family']} family)."}
        for attribute, address in attribute_names(entry["properties"]).items():
            info = self.properties[address]
            choices = None
            if info["choices"]:
                enum_name = class_name(attribute, attribute)
                choices = make_enum(enum_name, info["choices"])
                if choices is not None:
                    namespace["_choices"][address] = choices
                    if enum_name not in _RESERVED and enum_name not in namespace and not hasattr(base, enum_name):
                        namespace[enum_name] = choices
            if attribute in _RESERVED or attribute.startswith("_") or attribute in namespace or hasattr(base, attribute):
                continue  # A Node/family member wins; still reachable as node.props[address].
            unit = f" ({info['unit']})" if info["unit"] else ""
            namespace["_attributes"][attribute] = address
            namespace[attribute] = PropertyAttribute(address, choices, f"{info['label']}{unit}: ``{address}``, "
                                                                       f"{info['type']}")
        return type(name, (base,), namespace)

    def node_class(self, type_token: str, family: str) -> type:
        """Most specific class: the generated leaf, else the hand-written type class, else the family class, else
        ``Node``."""
        return self.classes.get(type_token) or TYPES.get(type_token) or FAMILIES.get(family, Node)

    def create_spec(self, kind) -> dict:
        """The native create method and kind for a generated class, a single-type family class or a type token."""
        return self._entry(kind)["create"]

    def type_class(self, kind) -> type:
        """The generated class of a creatable ``kind`` (resolves value names for ``create(kind, **values)``)."""
        entry = self._entry(kind)
        return self.node_class(entry["type"], entry["family"])

    def _entry(self, kind) -> dict:
        if isinstance(kind, str):
            entry = self.types.get(kind)
        elif isinstance(kind, type) and issubclass(kind, Node) and kind.type_token:
            entry = self.types.get(kind.type_token)
        elif isinstance(kind, type) and issubclass(kind, Node):
            matches = [e for e in self.types.values() if FAMILIES.get(e["family"]) is kind]
            entry = matches[0] if len(matches) == 1 else None
            if len(matches) > 1:
                raise TypeError(f"{kind.__name__} has several types; pass one of them, e.g. "
                                f"vecto.{self.classes[matches[0]['type']].__name__}")
        else:
            entry = None
        if entry is None:
            raise TypeError(f"{kind!r} is not a creatable type of this desktop's catalog")
        return entry


__all__ = ["Catalog", "REGISTRY", "attribute_names", "class_name"]
