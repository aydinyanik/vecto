"""Generate the SDK class reference as a class hierarchy: Session/Document/Artboard -> Node -> families -> generated
catalog classes -> Tags -> values/errors/jobs, and the low-level ``vecto.rpc`` section.

Hand-written classes come from ``python/vecto/src`` through Griffe (signatures and docstrings via mkdocstrings);
generated leaf classes come from the checked-in catalog snapshot through ``object_catalog.py``. Every class page
shows its inheritance tree and links each inherited member to the class that defines it.
"""
from __future__ import annotations

import ast
from dataclasses import dataclass, field
import html
import importlib.util
import json
from pathlib import Path
import posixpath
import re
import sys

from bs4 import BeautifulSoup, NavigableString
from griffe import load
from mkdocs.structure.files import File
from mkdocs.utils import get_relative_url

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "python/vecto/src"


def _module(name, file):
    spec = importlib.util.spec_from_file_location(name, Path(__file__).with_name(file))
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module  # dataclasses resolve annotations through sys.modules
    spec.loader.exec_module(module)
    return module


editorial = _module("sdk_class_help", "class_help.py")
catalog = _module("sdk_object_catalog", "object_catalog.py")
CATALOG_SECTION = "Catalog classes"
RPC_SECTION = "vecto.rpc (low level)"
EXCLUDED_MODULES = {"vecto.rpc.transport", "vecto.rpc.windows_pipe"}  # transport internals, not scripting API
PUBLIC_ALIASES = {"vecto.rpc.discovery.Instance": "vecto.Launch"}
EXTERNAL = {
    "object": "https://docs.python.org/3/library/functions.html#object",
    "BaseException": "https://docs.python.org/3/library/exceptions.html#BaseException",
    "Exception": "https://docs.python.org/3/library/exceptions.html#Exception",
    "RuntimeError": "https://docs.python.org/3/library/exceptions.html#RuntimeError",
    "tuple": "https://docs.python.org/3/library/stdtypes.html#tuple",
    "str": "https://docs.python.org/3/library/stdtypes.html#str",
    "enum.Enum": "https://docs.python.org/3/library/enum.html#enum.Enum",
}
EXTERNAL_BASES = {"RuntimeError": ["Exception"], "Exception": ["BaseException"], "BaseException": ["object"],
                  "tuple": ["object"], "str": ["object"], "enum.Enum": ["object"]}


@dataclass
class Entry:
    path: str  # canonical Python path; generated leaves use vecto.<Name>
    name: str
    url: str
    section: str = ""
    bases: list = field(default_factory=list)  # entry paths or EXTERNAL names, in declaration order
    griffe: object = None
    leaf: object = None  # object_catalog.Leaf for generated classes
    merged: object = None  # Leaf merged onto this hand-written class (vecto.Layer3D, vecto.LiveBoolean)
    shared: bool = False  # a mixin listed under "Shared bases"
    attributes: dict = field(default_factory=dict)  # own: name -> info
    methods: dict = field(default_factory=dict)  # own: name -> griffe Function


ENTRIES: dict[str, Entry] = {}
NAV_SECTIONS: dict[str, list] = {}
FIRST_PAGE: dict[str, str] = {}  # section -> its first navigation page (.md source path)
LINKS: dict[str, str] = {}  # class name -> url for prose/code links (SDK first)
RPC_LINKS: dict[str, str] = {}
CODE_LINKS: dict[str, str] = {}  # generated leaf names, linked inside code only


# ---------------------------------------------------------------------------------------------------- registry
def _walk(module):
    yield module
    for child in module.modules.values():
        yield from _walk(child)


def _assignments(target, value):
    if isinstance(target, (ast.Tuple, ast.List)) and isinstance(value, (ast.Tuple, ast.List)):
        for left, right in zip(target.elts, value.elts):
            yield from _assignments(left, right)
    elif isinstance(target, ast.Attribute) and isinstance(target.value, ast.Name) and target.value.id == "self":
        yield target.attr, ast.unparse(value) if value is not None else ""


def _attributes(cls):
    result = {name: {"type": str(attr.annotation) if attr.annotation else "", "value": str(attr.value or ""),
                     "help": attr.docstring.value if attr.docstring else ""}
              for name, attr in cls.attributes.items() if not name.startswith("_") and not attr.inherited}
    # Griffe does not collect tuple-assigned or object.__setattr__ instance attributes.
    module = ast.parse(Path(cls.filepath).read_text(encoding="utf-8"))
    node = next(item for item in ast.walk(module) if isinstance(item, ast.ClassDef) and item.name == cls.name)
    for function in node.body:
        if not isinstance(function, (ast.FunctionDef, ast.AsyncFunctionDef)):
            continue
        for statement in ast.walk(function):
            pairs = []
            if isinstance(statement, ast.Assign):
                pairs = [pair for target in statement.targets for pair in _assignments(target, statement.value)]
            elif (isinstance(statement, ast.Call) and ast.unparse(statement.func) == "object.__setattr__"
                  and len(statement.args) == 3 and isinstance(statement.args[1], ast.Constant)):
                pairs = [(statement.args[1].value, ast.unparse(statement.args[2]))]
            for name, value in pairs:
                if isinstance(name, str) and not name.startswith("_"):
                    result.setdefault(name, {"type": "", "value": value, "help": ""})
    return result


def _section(entry: Entry) -> str:
    for section, paths in editorial.SECTIONS.items():
        if entry.path in paths:
            return section
    for section, paths in editorial.SHARED_BASES.items():
        if entry.path in paths:
            entry.shared = True
            return section
    if entry.path.startswith("vecto.rpc."):
        return RPC_SECTION
    ancestry = set(_ancestors(entry.path))
    if "vecto.tags.Tag" in ancestry:
        return "Tags"
    if "vecto.node.Node" in ancestry:
        return "Families"
    return "Values, records, errors and jobs"


def _ancestors(path):
    entry = ENTRIES.get(path)
    for base in entry.bases if entry else []:
        yield base
        yield from _ancestors(base)


def build_registry():
    ENTRIES.clear()
    package = load("vecto", search_paths=[SOURCE], allow_inspection=False)
    for module in _walk(package):
        if module.path in EXCLUDED_MODULES:
            continue
        for cls in module.classes.values():
            if cls.is_alias or module.path == "vecto":
                continue  # vecto/__init__ defines no classes; its .pyi leaf stubs come from the catalog snapshot
            rpc = cls.path.startswith("vecto.rpc.")
            url = f"reference/rpc/{cls.name}/" if rpc else f"reference/{cls.name}/"
            if any(other.url == url for other in ENTRIES.values()):
                raise ValueError(f"Ambiguous SDK class page: {cls.path} and another class map to {url}")
            ENTRIES[cls.path] = Entry(cls.path, cls.name, url, griffe=cls, attributes=_attributes(cls),
                                      methods={n: f for n, f in cls.functions.items()
                                               if (not n.startswith("_") or n == "__init__") and not f.inherited})
    for entry in list(ENTRIES.values()):
        for base in entry.griffe.bases:
            target = getattr(base, "canonical_path", str(base))
            entry.bases.append(target if target in ENTRIES else str(base))
        entry.bases = entry.bases or ["object"]
    # Private implementation bases contribute public members, but are not API pages.
    private = {path for path, entry in ENTRIES.items() if entry.name.startswith("_")}

    def public_bases(path):
        if path not in private:
            return [path]
        return [base for parent in ENTRIES[path].bases for base in public_bases(parent)]

    for entry in list(ENTRIES.values()):
        if entry.path in private:
            continue
        for owner in reversed(mro(entry.path)[1:]):
            if owner in private:
                entry.attributes = {**ENTRIES[owner].attributes, **entry.attributes}
                entry.methods = {**ENTRIES[owner].methods, **entry.methods}
        entry.bases = list(dict.fromkeys(base for parent in entry.bases for base in public_bases(parent)))
    for path in private:
        del ENTRIES[path]
    public = {f"vecto.{name}" for name in _public_names()}
    for leaf in catalog.leaves():
        base = f"{leaf.base.__module__}.{leaf.base.__qualname__}"
        if leaf.merged:
            ENTRIES[base].merged = leaf
            continue
        path = f"vecto.{leaf.name}"
        if path in public:
            raise ValueError(f"Generated class {leaf.name} shadows a hand-written public SDK name")
        ENTRIES[path] = Entry(path, leaf.name, f"reference/catalog/{leaf.name}/", CATALOG_SECTION, [base], leaf=leaf)
    for entry in ENTRIES.values():
        entry.section = entry.section or _section(entry)
    LINKS.clear(), RPC_LINKS.clear(), CODE_LINKS.clear()
    for entry in ENTRIES.values():
        if entry.leaf is not None:
            CODE_LINKS[entry.name] = entry.url
        elif entry.path.startswith("vecto.rpc."):
            RPC_LINKS[entry.name] = entry.url
        elif not entry.name.startswith("_"):
            LINKS[entry.name] = entry.url
    LINKS["Launch"] = ENTRIES["vecto.rpc.discovery.Instance"].url
    for name, url in RPC_LINKS.items():  # SDK names win (vecto.Document, not the rpc Document)
        LINKS.setdefault(name, url)


def _public_names():
    init = ast.parse((SOURCE / "vecto/__init__.py").read_text(encoding="utf-8"))
    for statement in init.body:
        if isinstance(statement, ast.Assign) and any(getattr(t, "id", "") == "__all__" for t in statement.targets):
            return ast.literal_eval(statement.value)
    raise ValueError("vecto.__all__ not found")


# ----------------------------------------------------------------------------------------------------- members
def mro(path):
    """Python's method resolution order of an entry (internal entries only)."""
    entry = ENTRIES[path]
    if entry.griffe is not None:
        return [path] + [cls.path for cls in entry.griffe.mro() if cls.path in ENTRIES]
    return [path] + mro(entry.bases[0])


def all_attributes(path):
    result = {}
    for owner in reversed(mro(path)):
        for name, info in ENTRIES[owner].attributes.items():
            result[name] = (info, owner)
    return result


def all_methods(path):
    result = {}
    for owner in reversed(mro(path)):
        for name, function in ENTRIES[owner].methods.items():
            result[name] = (function, owner)
    return result


# --------------------------------------------------------------------------------------------------- rendering
def link(path, page_url, anchor="", text=None):
    if path in ENTRIES:
        target = get_relative_url(ENTRIES[path].url, page_url) + (f"#{anchor}" if anchor else "")
        label = text or ENTRIES[path].name
    else:
        target, label = EXTERNAL.get(path, EXTERNAL["object"]), text or path
    return f'<a href="{html.escape(target, quote=True)}">{html.escape(label)}</a>'


def md_link(path, page_url, anchor="", text=None):
    """A Markdown link between generated pages (mkdocs validates .md targets); ``page_url`` is the linking page's."""
    source = posixpath.dirname(_source(page_url))
    target = posixpath.relpath(_nav_page(ENTRIES[path]), source) + (f"#{anchor}" if anchor else "")
    return f"[{text or ENTRIES[path].name}]({target})"


def _source(page_url):
    """The .md source of a generated page URL (``reference/catalog/`` -> ``reference/catalog/index.md``)."""
    if page_url in ("reference/", "reference/catalog/", "reference/rpc/"):
        return page_url + "index.md"
    return page_url.rstrip("/") + ".md"


def _bases(path):
    return ENTRIES[path].bases if path in ENTRIES else EXTERNAL_BASES.get(path, [])


def _primary(path):
    """The primary base: the last hand-written base (earlier bases are shared-base mixins), else the last external."""
    bases = _bases(path)
    internal = [b for b in bases if b in ENTRIES]
    return (internal or bases or [None])[-1]


def inheritance(path, page_url):
    """The primary-base chain from ``object`` down to this class (mixins inline), plus its direct subclasses."""
    chain = [path]
    while (base := _primary(chain[0])) is not None:
        chain.insert(0, base)

    def label(current):
        entry = ENTRIES.get(current)
        if entry is not None and entry.leaf is not None:
            return '<span class="sdk-base-label">catalog class</span>'
        if entry is not None and (entry.name.startswith("_") or entry.shared):
            return '<span class="sdk-base-label">shared base</span>'
        return ""

    def item(current, inner="", parent=None):
        anchor = link(current, page_url)
        if current == path:
            anchor = anchor.replace("<a ", '<a aria-current="page" ', 1)
        mixins = [b for b in _bases(current) if b != (parent or _primary(current)) and b != "object"]
        extra = ('<span class="sdk-mixins">Also inherits: ' + ", ".join(link(m, page_url) for m in mixins) + "</span>"
                 if mixins else "")
        return (f'<div class="sdk-tree-item" role="listitem"><div class="sdk-tree-row">'
                f'{anchor}{label(current)}{extra}</div>{inner}</div>')

    children = sorted((e for e in ENTRIES.values() if path in e.bases), key=lambda e: e.name)
    inner = ('<div class="sdk-tree" role="list">' + "".join(item(c.path, parent=path) for c in children) + "</div>"
             if children else "")
    for current in reversed(chain):
        inner = '<div class="sdk-tree" role="list">' + item(current, inner) + "</div>"
    return inner


def normalize(text):
    return text.replace("``", "`").strip()


def summary(text):
    text = " ".join(normalize(text).split())
    text = re.split(r"(?<=[.!?])\s", text, maxsplit=1)[0] if text else "Explanation not yet documented."
    text = text.replace("`", "")
    return text if len(text) <= 160 else text[:157].rsplit(" ", 1)[0] + "…"


def cell(text):
    return text.replace("|", "&#124;").replace("\n", " ")


def class_summary(entry):
    if entry.leaf is not None:
        leaf = entry.leaf
        return (f"{leaf.entry['label']}: the catalog class of type `{leaf.entry['type']}` ({leaf.entry['family']} "
                f"family) with {sum(p.attribute is not None for p in leaf.properties)} typed attributes.")
    doc = entry.griffe.docstring.value if entry.griffe.docstring else ""
    return editorial.SUMMARIES.get(entry.path) or summary(doc)


def attribute_help(name, info):
    value_type = info["type"]
    constructor = info["value"].split("(", 1)[0]
    if not value_type and constructor in {e.name for e in ENTRIES.values()}:
        value_type = constructor
    description = info["help"] or editorial.ATTRIBUTE_HELP.get(name) or "Explanation not yet documented."
    return value_type or "Not annotated", description


def directive(path):
    return f"::: {path}\n    options:\n        members: false\n        heading_level: 3\n"


def example(entry):
    if entry.path in editorial.EXAMPLES:
        return editorial.EXAMPLES[entry.path]
    public = f"vecto.{entry.name}" if entry.name in _PUBLIC else None
    ancestry = set(_ancestors(entry.path))
    launch = editorial.LAUNCH
    if public and "vecto.node.Node" in ancestry | {entry.path}:
        return (f"import vecto\n\n{launch}\n    for node in session.document.find(type={public}):\n"
                f"        print(node.name, node.type)")
    if public and "vecto.tags.Tag" in ancestry | {entry.path}:
        return (f"import vecto\n\n{launch}\n    for node in session.document.find():\n        for tag in node.tags:\n"
                f"            if isinstance(tag, {public}):\n                print(node.name, tag.id)")
    module = entry.path.rsplit(".", 1)[0]
    return f"from {module} import {entry.name}\n\nhelp({entry.name})"


def render_class(entry):
    url = entry.url
    attributes = all_attributes(entry.path)
    methods = all_methods(entry.path)
    alias = PUBLIC_ALIASES.get(entry.path)
    path_line = html.escape(entry.path) + (f" · public as <code>{alias}</code>" if alias else "")
    lines = [f"# {entry.name}", f'<p class="sdk-class-path">{path_line}</p>',
             f'<div class="sdk-inheritance" aria-label="Inheritance tree">{inheritance(entry.path, url)}</div>',
             f'<p class="sdk-summary">{html.escape(class_summary(entry))}</p>', "## Attributes list"]
    rows = []
    for name, (info, owner) in sorted(attributes.items()):
        kind, help_text = attribute_help(name, info)
        inherited = f" Inherited from {md_link(owner, url, f'attribute-{name}')}." if owner != entry.path else ""
        rows.append(f"| [`{name}`](#attribute-{name}) | {cell(kind)} | {cell(summary(help_text))}{inherited} |")
    if entry.merged is not None:
        for prop in entry.merged.properties:
            if prop.attribute:
                rows.append(f"| [`{prop.attribute}`](#catalog-properties) | `{prop.python_type}` | "
                            f"{cell(prop.info['label'])}: catalog property `{prop.address}`. |")
    if rows:
        lines += ["| Attribute | Type | Description |", "| --- | --- | --- |"] + sorted(rows)
    else:
        lines.append("This class declares no public SDK attributes. See its linked base classes for Python's "
                     "built-in members.")
    lines += ["## Method list"]
    if methods:
        lines += ["| Method | Description |", "| --- | --- |"]
        for name, (function, owner) in sorted(methods.items()):
            text = summary(function.docstring.value if function.docstring else "")
            if name == "__init__":
                text = f"Construct {entry.name}; see the usage example for the recommended access path."
            if owner != entry.path:
                text += f" Inherited from {md_link(owner, url, f'{owner}.{name}')}."
            lines.append(f"| [`{name}()`](#{entry.path}.{name}) | {cell(text)} |")
    else:
        lines.append("This class declares no public SDK methods. See its linked base classes for Python's "
                     "built-in members.")
    doc = normalize(entry.griffe.docstring.value) if entry.griffe.docstring else ""
    lines += ["## Detailed help", editorial.HELP.get(entry.path) or doc or class_summary(entry)]
    if entry.merged is not None:
        leaf = entry.merged
        lines += ["### Catalog properties {#catalog-properties}",
                  f"Connected sessions return `{entry.name}` nodes as the class generated from catalog type "
                  f"`{leaf.entry['type']}`, which adds these typed attributes to this class:"]
        lines += catalog.property_rows(leaf, lambda name: f"[`{name}`](#enum-{name})")
        lines += catalog.enum_sections(leaf, level="####")
    lines += ["### Example usage", "Replace the launch ID with one from `vecto.instances()`.",
              "```python\n" + example(entry) + "\n```"]
    if attributes:
        lines += ["### Attribute details"]
        for name, (info, owner) in sorted(attributes.items()):
            kind, help_text = attribute_help(name, info)
            lines += [f"#### `{name}` {{#attribute-{name}}}", f"**Type:** {kind}", normalize(help_text)]
            if owner != entry.path:
                lines += [f"Inherited from {md_link(owner, url, f'attribute-{name}', f'{ENTRIES[owner].name}.{name}')}."]
    lines += ["## Method list detailed"]
    if not methods:
        lines += ["No public SDK methods are declared on this class."]
    for name, (function, owner) in sorted(methods.items()):
        if owner != entry.path:  # a local alias anchor; the definition stays on its owner's page
            lines += [f'<span id="{entry.path}.{name}"></span>', f"### `{name}()`",
                      f"Inherited from {md_link(owner, url, f'{owner}.{name}', f'{ENTRIES[owner].name}.{name}')}.",
                      normalize(function.docstring.value) if function.docstring else "Explanation not yet documented."]
        else:
            lines += [directive(f"{entry.path}.{name}")]
            if not function.docstring:
                lines += ["Use the access path in the example above." if name == "__init__"
                          else '<p class="sdk-missing">Detailed explanation not yet documented in the SDK source.</p>']
    return re.sub(r"(?<=\|)\n\n(?=\|)", "\n", "\n\n".join(lines)) + "\n"


def render_leaf(entry):
    leaf, url = entry.leaf, entry.url
    properties = {p.attribute for p in leaf.properties if p.attribute}
    attributes = {name: value for name, value in all_attributes(entry.path).items() if name not in properties}
    methods = {name: value for name, value in all_methods(entry.path).items() if name != "__init__"}
    lines = [f"# {entry.name}",
             f'<p class="sdk-class-path">vecto.{entry.name} · generated from catalog type '
             f'<code>{html.escape(leaf.entry["type"])}</code></p>',
             f'<div class="sdk-inheritance" aria-label="Inheritance tree">{inheritance(entry.path, url)}</div>',
             f'<p class="sdk-summary">{html.escape(class_summary(entry).replace("`", ""))}</p>',
             "## Attributes list", "| Attribute | Type | Description |", "| --- | --- | --- |"]
    for prop in sorted(leaf.properties, key=lambda p: p.attribute or p.address):
        name = prop.attribute or f'props["{prop.address}"]'
        kind = f"[{prop.python_type}](#enum-{prop.enum})" if prop.enum else prop.python_type
        lines.append(f"| [`{name}`](#property-{prop.address}) | {cell(kind)} | {cell(prop.info['label'])} |")
    for name, (info, owner) in sorted(attributes.items()):
        kind, help_text = attribute_help(name, info)
        lines.append(f"| [`{name}`](#attribute-{name}) | {cell(kind)} | {cell(summary(help_text))} "
                     f"Inherited from {md_link(owner, url)}. |")
    lines += ["## Method list", "| Method | Description |", "| --- | --- |"]
    for name, (function, owner) in sorted(methods.items()):
        text = summary(function.docstring.value if function.docstring else "")
        lines.append(f"| [`{name}()`](#{entry.path}.{name}) | {cell(text)} "
                     f"Inherited from {md_link(owner, url, f'{owner}.{name}')}. |")
    lines += ["## Detailed help",
              f"{entry.name} is a typed document node. Create it through the appropriate Artboard or Node "
              "creation method, then use its attributes to edit the corresponding Inspector properties. "
              "Its inheritance tree shows the family behaviour and shared node operations it provides.",
             "Each attribute reads the authored base value and writes through the Inspector's edit command "
             "(Auto Key and keyed tracks behave as on the desktop). Every address is also reachable as "
             "`node.props[\"address\"]`; `node.at(frame)` reads sampled values. Rows marked *props only* are "
             "shadowed by a member of a base class."]
    route, snippet = catalog.example(leaf)
    lines += ["### Example usage", route, "```python\n" + snippet + "\n```", "### Property details {#properties}"]
    lines += catalog.property_rows(leaf, lambda name: f"[`{entry.name}.{name}`](#enum-{name})", anchors=True)
    if leaf.enums:
        lines += ["### Choices"] + catalog.enum_sections(leaf, level="####")
    if attributes:
        lines += ["### Inherited attributes"]
    for name, (info, owner) in sorted(attributes.items()):
        kind, help_text = attribute_help(name, info)
        lines += [f"#### `{name}` {{#attribute-{name}}}", f"**Type:** {kind}", normalize(help_text),
                  f"Defined by {md_link(owner, url, f'attribute-{name}', f'{ENTRIES[owner].name}.{name}')}."]
    lines += ["## Method list detailed"]
    for name, (function, owner) in sorted(methods.items()):
        lines += [f"### `{name}()` {{#{entry.path}.{name}}}",
                  f"Inherited from {md_link(owner, url, f'{owner}.{name}', f'{ENTRIES[owner].name}.{name}')} "
                  "(full signature and parameter reference).",
                  normalize(function.docstring.value) if function.docstring else
                  "Detailed explanation not yet documented in the SDK source."]
    return re.sub(r"(?<=\|)\n\n(?=\|)", "\n", "\n\n".join(lines)) + "\n"


def _tree_overview(page_url):
    """The SDK hierarchy by primary base (the last hand-written base; earlier ones are shared-base mixins)."""
    children = {}
    leaves = {}
    for entry in ENTRIES.values():
        if entry.section == RPC_SECTION:
            continue
        internal = [b for b in entry.bases if b in ENTRIES]
        parent = internal[-1] if internal else None
        if entry.leaf is not None:
            leaves.setdefault(parent, []).append(entry)
        else:
            children.setdefault(parent, []).append(entry)

    def render(parent, depth):
        lines = []
        for entry in sorted(children.get(parent, []), key=lambda e: (e.name.startswith("_") or e.shared, e.name)):
            mixins = [b for b in entry.bases if b in ENTRIES][:-1]
            extra = f" (+ {', '.join(md_link(m, page_url) for m in mixins)})" if mixins else ""
            lines.append("    " * depth + f"- {md_link(entry.path, page_url)}{extra}")
            if leaves.get(entry.path):
                names = ", ".join(md_link(leaf.path, page_url) for leaf in sorted(leaves[entry.path], key=lambda e: e.name))
                lines.append("    " * (depth + 1) + f"- catalog classes: {names}")
            lines += render(entry.path, depth + 1)
        return lines

    return "\n".join(render(None, 0))


def write_indexes(files, config):
    counts = {section: 0 for section in editorial.SECTIONS}
    for entry in ENTRIES.values():
        counts[entry.section] += 1
    index = ["# Class reference",
             "The `vecto` SDK is a class tree: a Session attaches to one desktop; its Document holds Artboards and "
             "Nodes; every Node is an instance of its family class or of a catalog class generated from the "
             "desktop's native type catalog. This is Python inheritance; a node's Object Manager parent is a "
             "separate document hierarchy (`node.parent`).",
             "| Section | Classes | Contents |", "| --- | --- | --- |"]
    for section, count in counts.items():
        first = FIRST_PAGE.get(section)
        target = f"[{section}]({posixpath.relpath(first, 'reference')})" if first else section
        index.append(f"| {target} | {count} | {cell(editorial.SECTION_HELP[section])} |")
    index += ["## Class hierarchy",
              "Primary bases are nested; shared-base mixins are listed in parentheses. Catalog classes are listed "
              "under their family class.", _tree_overview("reference/")]
    files.append(File.generated(config, "reference/index.md", content=_join(index)))
    groups = {}
    for entry in ENTRIES.values():
        if entry.leaf is not None:
            groups.setdefault(entry.leaf.group, []).append(entry)
    merged = [e for e in ENTRIES.values() if e.merged is not None]
    rows = ["# Catalog classes", editorial.SECTION_HELP[CATALOG_SECTION],
            "Regenerate the snapshot and the IDE stubs with `python tools/python_sdk_stubs.py` after adding native "
            "kinds or properties; ctest `vecto.python.sdk_stubs` fails while they are stale.",
            "`board.create(vecto.Rectangle, width=120)`, `shape.wrap(vecto.Cloner)` and "
            "`cloner.create_child(vecto.LinearField)` take these classes; `doc.node(id)` returns them."]
    for group, entries in groups.items():
        rows += [f"## {group}", "| Class | Type token | Base | Attributes | Choices |", "| --- | --- | --- | --- | --- |"]
        for entry in sorted(entries, key=lambda e: e.name):
            leaf = entry.leaf
            rows.append(f"| {md_link(entry.path, 'reference/catalog/')} | `{leaf.entry['type']}` | "
                        f"{md_link(entry.bases[0], 'reference/catalog/')} | "
                        f"{sum(p.attribute is not None for p in leaf.properties)} | {len(leaf.enums)} |")
    if merged:
        rows += ["## Merged into hand-written classes",
                 "These catalog types extend a hand-written class of the same name; their typed attributes are "
                 "listed on that class page.", "| Class | Type token |", "| --- | --- |"]
        rows += [f"| {md_link(e.path, 'reference/catalog/', 'catalog-properties')} | `{e.merged.entry['type']}` |"
                 for e in sorted(merged, key=lambda e: e.name)]
    files.append(File.generated(config, "reference/catalog/index.md", content=_join(rows)))
    rpc = ["# vecto.rpc (low level)", editorial.SECTION_HELP[RPC_SECTION],
           "| Class | Module | Description |", "| --- | --- | --- |"]
    for entry in sorted((e for e in ENTRIES.values() if e.path.startswith("vecto.rpc.")), key=lambda e: e.name):
        rpc.append(f"| {md_link(entry.path, 'reference/rpc/')} | `{entry.path.rsplit('.', 1)[0]}` | "
                   f"{cell(class_summary(entry))} |")
    files.append(File.generated(config, "reference/rpc/index.md", content=_join(rpc)))
    report = {section: sorted(ENTRIES[p].url for p in ENTRIES if ENTRIES[p].section == section)
              for section in editorial.SECTIONS}
    files.append(File.generated(config, "reference/sections.json", content=json.dumps(report, indent=1)))


def _join(lines):
    return re.sub(r"(?<=\|)\n\n(?=\|)", "\n", "\n\n".join(lines)) + "\n"


def _nav_page(entry):
    return f"{entry.url.rstrip('/')}.md"


def build_nav():
    NAV_SECTIONS.clear()
    FIRST_PAGE.clear()
    for section, ordered in editorial.SECTIONS.items():
        members = [e for e in ENTRIES.values() if e.section == section]
        rank = {path: i for i, path in enumerate(ordered)}
        main = sorted((e for e in members if not e.shared and e.leaf is None),
                      key=lambda e: (rank.get(e.path, len(rank)), e.name.startswith("_"), e.name))
        pages = []
        if section == CATALOG_SECTION:
            pages.append({"All catalog classes": "reference/catalog/index.md"})
            groups = {}
            for entry in members:
                groups.setdefault(entry.leaf.group, []).append(entry)
            for group, entries in groups.items():
                pages.append({group: [{e.name: _nav_page(e)} for e in sorted(entries, key=lambda e: e.name)]})
        elif section == RPC_SECTION:
            pages.append({"All rpc classes": "reference/rpc/index.md"})
        label = lambda e: "Launch (rpc Instance)" if e.path == "vecto.rpc.discovery.Instance" else e.name  # noqa: E731
        pages += [{label(e): _nav_page(e)} for e in main]
        shared = [e for e in members if e.shared]
        if shared:
            pages.append({"Shared bases": [{e.name: _nav_page(e)} for e in sorted(shared, key=lambda e: e.name)]})
        NAV_SECTIONS[section] = pages
        FIRST_PAGE[section] = next(v for p in pages for v in p.values() if isinstance(v, str))
    return [{"Class hierarchy": "reference/index.md"}] + [{s: NAV_SECTIONS[s]} for s in editorial.SECTIONS]


# ------------------------------------------------------------------------------------------------------- hooks
_PUBLIC = set()


def on_config(config):
    config.plugins["mkdocstrings"].config.handlers["python"]["paths"] = [str(SOURCE)]
    config.watch.append(str(SOURCE))
    config.watch.extend(str(path) for path in catalog.INPUTS)
    return config


def on_files(files, config):
    _PUBLIC.clear()
    _PUBLIC.update(_public_names())
    build_registry()
    reference_nav = build_nav()
    for entry in ENTRIES.values():
        content = render_leaf(entry) if entry.leaf is not None else render_class(entry)
        files.append(File.generated(config, _nav_page(entry), content=content))
    write_indexes(files, config)
    config.nav = [{"Start here": "index.md"}, {"Create and animate a shape": "first-script.md"},
                  {"Objects and the API": "object-model.md"}, {"What can I create?": "objects/index.md"},
                  {"Class reference": reference_nav}]
    return files


def on_page_markdown(markdown, page, config, files):
    def include(match):
        source = (Path(config.docs_dir) / "examples" / f"{match[1]}.py").read_text(encoding="utf-8")
        return "```python\n" + source.rstrip("\n") + "\n```"
    return re.sub(r"<!-- example: (\w+) -->", include, markdown)


def on_page_context(context, page, config, nav):
    src = page.file.src_uri
    for entry in ENTRIES.values():
        if _nav_page(entry) == src:
            page.meta["sdk_inheritance"] = inheritance(entry.path, page.url)
    return context


def on_post_page(output, page, config):
    """Link SDK and generated class mentions in prose and code, keeping existing links."""
    soup = BeautifulSoup(output, "html.parser")
    content = soup.select_one('[role="main"]')
    if content is None:
        return output
    rpc_page = page.url.startswith("reference/rpc/")
    prose = {**CODE_LINKS, **LINKS, **(RPC_LINKS if rpc_page else {})}
    code = dict(prose, **CODE_LINKS)
    names = sorted(set(code) | (set(EXTERNAL) - {"object", "str", "tuple", "enum.Enum"}), key=len, reverse=True)
    pattern = re.compile(r"(?<![\w.])((?:vecto\.(?:\w+\.)*)?)(" + "|".join(map(re.escape, names)) + r")(?![\w])")
    for node in list(content.find_all(string=True)):
        if node.find_parent(["a", "script", "style", "h1"]):
            continue
        in_code = node.find_parent("code") is not None
        text = str(node)
        matches = [m for m in pattern.finditer(text)
                    if m[2] in EXTERNAL or m[2] in (code if in_code else prose)]
        if not matches:
            continue
        start = 0
        for match in matches:
            node.insert_before(NavigableString(text[start:match.start()]))
            name = match[2]
            if name in EXTERNAL:
                href = EXTERNAL[name]
            else:
                url = RPC_LINKS.get(name) if match[1].startswith("vecto.rpc.") and name in RPC_LINKS else \
                    (code if in_code else prose)[name]
                href = get_relative_url(url, page.url)
            anchor = soup.new_tag("a", href=href)
            anchor["class"] = "sdk-symbol"
            anchor.string = match[0]
            node.insert_before(anchor)
            start = match.end()
        node.insert_before(NavigableString(text[start:]))
        node.extract()
    return str(soup)
