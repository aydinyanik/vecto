"""Generated leaf classes (``vecto.Rectangle``, ``vecto.Cloner``, …) for the class reference.

One source of truth: the checked-in native catalog snapshot ``python/vecto/src/vecto/catalog_snapshot.json``
(``tools/python_sdk_stubs.py``; ctest ``vecto.python.sdk_stubs`` fails when it is stale) turned into classes by the
SDK's own ``vecto.catalog.Catalog``, exactly as a connected session does. No native source is parsed here.
"""
from __future__ import annotations

from dataclasses import dataclass, field
import enum
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "python/vecto/src"
SNAPSHOT = SOURCE / "vecto/catalog_snapshot.json"
INPUTS = [SNAPSHOT]
FAMILY_GROUPS = {  # catalog family token -> navigation group, in navigation order
    "primitive": "Primitives", "group": "Groups", "boolean": "Live Boolean", "generator": "Generators",
    "modifier": "Generate modifiers", "deformer": "Deformers", "field": "Fields", "effector": "Effectors",
    "particles": "3D particles",
}
CREATION = {  # family token -> (route sentence, snippet lines; {name} is the class, {var} the variable)
    "primitive": ("Create it at the active artboard's root.", ["{var} = board.create(vecto.{name})"]),
    "group": ("Create it at the artboard root, or wrap existing nodes so they become its children.",
              ["{var} = board.create(vecto.{name})"]),
    "boolean": ("Wrap the operand nodes; they become its children.",
                ["shape = board.create(vecto.Rectangle, width=120, height=80)", "{var} = shape.wrap(vecto.{name})"]),
    "generator": ("Wrap the input node: generators consume nested children or explicit references, never siblings.",
                  ["shape = board.create(vecto.Rectangle, width=120, height=80)", "{var} = shape.wrap(vecto.{name})"]),
    "modifier": ("Wrap the source node: the hierarchy modifier stays procedural over its child.",
                 ["shape = board.create(vecto.Rectangle, width=120, height=80)", "{var} = shape.wrap(vecto.{name})"]),
    "deformer": ("Create it as a child of the object or group it deforms.",
                 ["shape = board.create(vecto.Rectangle, width=120, height=80)",
                  "{var} = shape.create_child(vecto.{name})"]),
    "field": ("Create it as a child of its owner (a generator, Effector, modifier or shape): the Field is assigned to "
              "the owner's Field list in the same undo step.",
              ["shape = board.create(vecto.Rectangle, width=120, height=80)",
               "cloner = shape.wrap(vecto.Cloner)", "{var} = cloner.create_child(vecto.{name})"]),
    "effector": ("Create it as a child of the generator it drives: it is added to that generator's Effector list.",
                 ["shape = board.create(vecto.Rectangle, width=120, height=80)",
                  "cloner = shape.wrap(vecto.Cloner)", "{var} = cloner.create_child(vecto.{name})"]),
    "particles": ("Create a 3D Particle System at the artboard root; its emitters, groups and operators are created "
                  "as children of the system.",
                  ["system = board.create(vecto.ParticleSystem3D)", "{var} = system.create_child(vecto.{name})"]),
}
VALUE_TYPES = {"number": "float", "boolean": "bool", "color": "Color", "visibility": "int", "string": "str"}


@dataclass
class Property:
    address: str
    info: dict
    attribute: str | None  # generated attribute name; None when only reachable as node.props[address]
    enum: str | None  # exposed Choice enum class name on the leaf class

    @property
    def python_type(self) -> str:
        return self.enum or VALUE_TYPES.get(self.info["type"], "Any")


@dataclass
class Leaf:
    name: str
    entry: dict
    base: type  # hand-written family/type class
    merged: bool  # the leaf shares its name with the public hand-written class it extends (vecto.Layer3D)
    properties: list = field(default_factory=list)
    enums: dict = field(default_factory=dict)  # enum class name -> (address, [(member, value, label)])

    @property
    def group(self) -> str:
        return FAMILY_GROUPS.get(self.entry["family"], self.entry["family"].title())


def _sdk():
    if str(SOURCE) not in sys.path:
        sys.path.insert(0, str(SOURCE))
    import vecto  # noqa: PLC0415 - the checkout's package
    from vecto.catalog import Catalog  # noqa: PLC0415
    if Path(vecto.__file__).resolve().parent != SOURCE / "vecto":
        raise ValueError(f"SDK docs imported {vecto.__file__}, expected the checkout's package")
    return vecto, Catalog


def leaves() -> list[Leaf]:
    """Every generated leaf class of the snapshot, as a connected session generates it."""
    vecto, Catalog = _sdk()
    data = json.loads(SNAPSHOT.read_text(encoding="utf-8"))
    if data.get("undescribed"):
        raise ValueError(f"Catalog snapshot has undescribed seeds: {data['undescribed']}")
    catalog = Catalog(data)
    result = []
    for entry in data["types"]:
        cls = catalog.classes[entry["type"]]
        base = cls.__mro__[1]
        leaf = Leaf(cls.__name__, entry, base, getattr(vecto, cls.__name__, None) is base)
        exposed = {id(value): name for name, value in vars(cls).items()
                   if isinstance(value, type) and issubclass(value, enum.Enum)}
        attributes = {address: attribute for attribute, address in cls._attributes.items()}
        for address in entry["properties"]:
            info = catalog.properties[address]
            choices = cls._choices.get(address)
            enum_name = exposed.get(id(choices)) if choices is not None else None
            if enum_name:
                labels = {c["value"]: c["label"] for c in info["choices"]}
                leaf.enums[enum_name] = (address, [(m.name, m.value, labels[m.value]) for m in choices])
            leaf.properties.append(Property(address, info, attributes.get(address), enum_name))
        result.append(leaf)
    return sorted(result, key=lambda leaf: (list(FAMILY_GROUPS).index(leaf.entry["family"])
                                            if leaf.entry["family"] in FAMILY_GROUPS else 99, leaf.name))


def _number(value) -> str:
    return f"{value:g}" if isinstance(value, float) else str(value)


def _cell(text: str) -> str:
    return text.replace("|", "&#124;").replace("\n", " ")


def property_rows(leaf: Leaf, enum_link, anchors=False) -> list[str]:
    rows = ["| Attribute | Address | Type | Unit | Range | Label |", "| --- | --- | --- | --- | --- | --- |"]
    for prop in sorted(leaf.properties, key=lambda p: (p.attribute is None, p.attribute or p.address)):
        info = prop.info
        name = f"`{prop.attribute}`" if prop.attribute else '<span class="sdk-missing">props only</span>'
        if anchors:
            name = f'<span id="property-{prop.address}"></span>' + name
        kind = enum_link(prop.enum) if prop.enum else f"`{prop.python_type}`"
        if info["choices"] and not prop.enum:
            kind += " (" + ", ".join(f"`{c['value']}`" for c in info["choices"]) + ")"
        span = f"{_number(info['minimum'])} … {_number(info['maximum'])}" if info["type"] == "number" else ""
        if info["type"] == "number" and info.get("display_scale", 1) not in (1, 1.0):
            span += f" (shown ×{_number(info['display_scale'])})"
        rows.append(f"| {name} | `{prop.address}` | {kind} | {_cell(info['unit'].strip())} | {span} | "
                    f"{_cell(info['label'])} |")
    return rows


def enum_sections(leaf: Leaf, level: str = "###") -> list[str]:
    lines = []
    for name, (address, members) in sorted(leaf.enums.items()):
        lines += [f"{level} `{leaf.name}.{name}` {{#enum-{name}}}",
                  f"A `Choice` enum for `{address}`; members compare equal to their native token and plain strings "
                  "are accepted too.", "| Member | Token | Label |", "| --- | --- | --- |"]
        lines += [f"| `{member}` | `{value}` | {_cell(label)} |" for member, value, label in members]
    return lines


def example(leaf: Leaf) -> str:
    route, snippet = CREATION.get(leaf.entry["family"], ("", ["{var} = board.create(vecto.{name})"]))
    if leaf.entry["type"] == "particles.system":
        route, snippet = "Create it at the active artboard's root.", ["{var} = board.create(vecto.{name})"]
    var = "node"
    lines = ["import vecto", "", 'with vecto.connect() as session:',
             "    board = session.document.active_artboard"]
    lines += ["    " + line.format(name=leaf.name, var=var) for line in snippet]
    named = [p for p in leaf.properties if p.attribute and not p.address.startswith(("node.", "transform."))]
    shown = [p.attribute for p in named[:2]] or ["name"]
    lines.append(f"    print({', '.join(f'{var}.{attribute}' for attribute in shown)})")
    choice = next((p for p in named if p.enum), None)
    if choice is not None:
        lines.append(f"    print({var}.{choice.attribute}, list(vecto.{leaf.name}.{choice.enum}))")
    return route, "\n".join(lines)


__all__ = ["FAMILY_GROUPS", "INPUTS", "Leaf", "Property", "enum_sections", "example", "leaves", "property_rows"]
