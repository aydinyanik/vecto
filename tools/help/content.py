"""Single-source tooltip resolution and nested, authored tool-page generation."""
from __future__ import annotations

from fnmatch import fnmatchcase
import html
import json
from pathlib import Path
import re
from demo_content import widget

ROOT = Path(__file__).resolve().parents[2]
CONTENT = ROOT / "docs/help/content"


def tooltip_rules() -> dict[str, str]:
    rules: dict[str, str] = {}
    for file in sorted((CONTENT / "tooltips").glob("*.json")):
        for identifier, text in json.loads(file.read_text(encoding="utf-8")).items():
            if identifier in rules or not text.strip():
                raise ValueError(f"Duplicate or empty tooltip: {identifier} in {file}")
            if not re.fullmatch(r"[a-zA-Z0-9_.*-]+", identifier):
                raise ValueError(f"Invalid tooltip pattern: {identifier}")
            rules[identifier] = text
    return rules


def resolve(identifier: str, rules: dict[str, str], depth: int = 0) -> str:
    if depth > 4:
        raise ValueError(f"Tooltip alias cycle: {identifier}")
    if identifier in rules:
        text = rules[identifier]
        return resolve(text[1:], rules, depth + 1) if text.startswith("@") else text
    for pattern in sorted((key for key in rules if "*" in key), key=lambda key: (-(len(key) - key.count("*")), key)):
        if fnmatchcase(identifier, pattern):
            if rules[pattern].startswith("@"):
                prefix, suffix = pattern.split("*")
                captured = identifier[len(prefix):len(identifier) - len(suffix) if suffix else None]
                return resolve(rules[pattern][1:].replace("*", captured), rules, depth + 1)
            return rules[pattern]
    return ""


def toml(value) -> str:
    if isinstance(value, str):
        return json.dumps(value, ensure_ascii=False)
    if isinstance(value, list):
        return "[" + ", ".join(toml(item) for item in value) + "]"
    return "{" + ", ".join(f"{toml(key)} = {toml(item)}" for key, item in value.items()) + "}"


def generate(catalog: dict, docs: Path, demos: list[dict]) -> tuple[dict, dict, list]:
    rules = tooltip_rules()
    attribute_groups = json.loads((CONTENT / "attribute-groups.json").read_text(encoding="utf-8"))
    entries = catalog["properties"] + json.loads((CONTENT / "attributes.json").read_text(encoding="utf-8"))
    properties = {item["id"]: item for item in entries}
    if len(properties) != len(entries):
        raise ValueError("Duplicate property in help catalog")
    descriptions = {identifier: resolve(identifier, rules) for identifier in properties}
    missing = [identifier for identifier, text in descriptions.items() if not text]
    if missing:
        raise ValueError("Missing authored tooltips: " + ", ".join(missing))
    categories = [(file.stem, json.loads(file.read_text(encoding="utf-8")))
                  for file in (CONTENT / "tools").glob("*.json")]
    order = ["primitives", "generators", "modifiers", "fx", "effectors", "fields", "physics", "appearance", "text", "animation", "scene"]
    categories.sort(key=lambda entry: (order.index(entry[0]) if entry[0] in order else len(order), entry[0]))
    tools = [(f"{category}/{tool['id']}", tool) for category, data in categories for tool in data["tools"]]
    routes: dict[str, str] = {}
    for identifier in properties:
        matches = [(len(pattern) - pattern.count("*"), path) for path, tool in tools
                   for pattern in tool.get("match", []) if fnmatchcase(identifier, pattern)]
        if not matches:
            raise ValueError(f"Attribute has no help category: {identifier}")
        routes[identifier] = sorted(matches, key=lambda value: (-value[0], value[1]))[0][1]
    index = {identifier: f"{path}.html#{identifier}" for identifier, path in routes.items()}
    previews = {item["id"]: item for item in catalog["primitives"]}
    illustrated: set[str] = set()
    nav: list = [{"Welcome": "index.md"}, {"Editing attributes": "editing-attributes.md"}]
    overview = ["# Browse the tools", "", "Choose a category, then a tool. Each page includes examples, attribute descriptions, and a practical recipe.", ""]
    for category, data in categories:
        folder = docs / category
        folder.mkdir(parents=True, exist_ok=True)
        landing = [f"# {data['title']}", "", data["intro"], "", '<div class="tool-cards">']
        children = [{"Overview": f"{category}/index.md"}]
        groups = {name: [] for name in dict.fromkeys(tool.get("group") for tool in data["tools"]) if name}
        if category == "modifiers":
            groups = {name: groups[name] for name in ("Deformation", "Path", "Structure", "Reference")}
        children.extend({name: entries} for name, entries in groups.items())
        cards = {name: [] for name in groups}
        overview += [f"## [{data['title']}]({category}/index.md)", "", data["intro"], ""]
        for tool in data["tools"]:
            if tool["id"] == "index":
                raise ValueError(f"Tool would overwrite its category overview: {category}/index")
            path = f"{category}/{tool['id']}"
            title = tool["title"]
            breadcrumb = f'<a href="index.html">{html.escape(data["title"])}</a>'
            if tool.get("group"):
                breadcrumb += f' <span aria-hidden="true">/</span> {html.escape(tool["group"])}'
            page = [f'<div class="help-breadcrumb">{breadcrumb}</div>', "", f"# {title}", "", tool["summary"], ""]
            page += ['<div class="how-to-panel" markdown="1">', "", "## How to use it", ""]
            page += [f"{number}. {step}" for number, step in enumerate(tool["steps"], 1)] + [""]
            page += ["</div>", ""]
            # Optional authored background (formulas, known limits) as Markdown paragraphs.
            for section in tool.get("sections", []):
                page += [f"## {section['title']}", ""]
                for paragraph in section["body"]:
                    page += [paragraph, ""]
            if demos and (kinds := tool.get("demos")):
                page += ["## Try it", "", widget(kinds, demos, descriptions, index), ""]
            card_image = ""
            if key := tool.get("preview"):
                illustrated.add(key)
                examples = previews[key]["examples"]
                if not examples:
                    raise ValueError(f"Primitive has no SVG preview: {key}")
                card_image = f'<img src="../assets/previews/{examples[0]["file"]}" alt="" loading="lazy">'
                page += ["## Preview" if len(examples) == 1 else "## Modes and examples", "",
                         '<div class="preview-gallery">']
                for example in examples:
                    label = html.escape(example["label"])
                    page += [f'<figure><img src="../assets/previews/{example["file"]}" alt="{label}" loading="lazy">'
                             f'<figcaption>{label}</figcaption></figure>']
                page += ["</div>", ""]
            (cards[tool["group"]] if tool.get("group") else landing).append(f'<a class="tool-card" href="{tool["id"]}.html">{card_image}'
                        f'<strong>{html.escape(title)}</strong><span>{html.escape(tool["summary"])}</span></a>')
            selected = [key for key in properties if routes[key] == path or key in tool.get("also", [])]
            if selected:
                page += ["## Attributes", "", "Hover the corresponding control in Vecto to read the same description.", ""]
            sections: dict[tuple, list[str]] = {}
            for identifier in selected:
                prop = properties[identifier]
                # Repeated palette slots and sound bands share a useful explanation,
                # while every concrete control keeps its own deep-link anchor.
                family = (re.sub(r"\d+", "*", identifier), descriptions[identifier],
                          json.dumps({key: value for key, value in prop.items() if key not in {"id", "label"}}, sort_keys=True))
                sections.setdefault(family, []).append(identifier)
            grouped = {}
            grouping = attribute_groups.get(path) if len(sections) > 12 else None
            if grouping:
                grouped = {group_title: [] for group_title in grouping["order"]}
                for identifiers in sections.values():
                    group_title = next(rule["title"] for rule in grouping["rules"]
                                 if any(fnmatchcase(identifiers[0], pattern) for pattern in rule["match"]))
                    grouped[group_title].append(identifiers)
            else:
                grouped = {"": list(sections.values())}
            for group_title, families in grouped.items():
                if not families:
                    continue
                if group_title:
                    page += ['<details class="attribute-group" markdown="1">',
                             f'<summary>{html.escape(group_title)} <span class="attribute-group-count">{len(families)}</span></summary>', ""]
                for identifiers in families:
                    identifier = identifiers[0]
                    prop = properties[identifier]
                    label = prop["label"] if len(identifiers) == 1 else re.sub(r"\d+", "", prop["label"]).strip() + " (per slot)"
                    anchors = "".join(f'<span id="{key}"></span>' for key in identifiers[1:])
                    schema_id = identifier if len(identifiers) == 1 else re.sub(r"\d+", "*", identifier)
                    kind = prop['type']
                    badges = f'<span class="attribute-badge attribute-badge--{kind.lower()}">{html.escape(kind)}</span>'
                    if "minimum" in prop:
                        badges += (f'<span class="attribute-badge attribute-badge--range" title="Inspector range">'
                                   f'{prop["minimum"]:g} – {prop["maximum"]:g}</span>')
                    badges += f'<code class="attribute-id" title="Property identifier">{html.escape(schema_id)}</code>'
                    heading_tag = 'div role="heading" aria-level="3"' if grouping else "h3"
                    heading_end = "div" if grouping else "h3"
                    page += [f'<{heading_tag} class="attribute-heading" id="{identifier}">{anchors}'
                             f'<span>{html.escape(label)}</span> {badges}</{heading_end}>', "",
                             f'<p class="attribute-description">{html.escape(descriptions[identifier])}</p>', ""]
                    if any(demo["property"] == identifier and demo["kind"] in tool.get("demos", []) for demo in demos):
                        page += [f'<button type="button" class="demo-jump" data-property="{identifier}">Try this setting ↑</button>', ""]
                    if prop.get("choices"):
                        page += ["**Choices:** " + " · ".join(html.escape(choice) for choice in prop["choices"]), ""]
                if group_title:
                    page += ["</details>", ""]
            (folder / f"{tool['id']}.md").write_text("\n".join(page), encoding="utf-8")
            (groups[tool["group"]] if tool.get("group") else children).append({title: path + ".md"})
        if cards:
            landing.pop()  # Group headings replace the ungrouped card container.
            for name, items in cards.items():
                landing += [f"## {name}", "", '<div class="tool-cards">', *items, "</div>", ""]
        else:
            landing += ["</div>", ""]
        (folder / "index.md").write_text("\n".join(landing), encoding="utf-8")
        nav.append({data["title"]: children})
    if set(previews) != illustrated:
        raise ValueError("Primitives without an illustrated page: " + ", ".join(sorted(set(previews) - illustrated)))
    (docs / "browse.md").write_text("\n".join(overview), encoding="utf-8")
    nav += [{"About this help": [{"Contextual fields": "inspector-field.md"}, {"Licenses": "third-party.md"}]}]
    return index, descriptions, nav
