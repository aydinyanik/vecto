#!/usr/bin/env python3
"""Validate the built manual's field anchors and offline asset closure."""
from __future__ import annotations

from html.parser import HTMLParser
import json
from pathlib import Path
import re
import sys
from urllib.parse import unquote, urlsplit


class Page(HTMLParser):
    def __init__(self) -> None:
        super().__init__()
        self.ids: set[str] = set()
        self.assets: list[str] = []
        self.links: list[str] = []
        self.text: list[str] = []

    def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        values = dict(attrs)
        if values.get("id"):
            self.ids.add(values["id"])
        if tag in {"script", "img", "iframe", "source"} and values.get("src"):
            self.assets.append(values["src"])
        if tag == "link" and values.get("rel") in {"stylesheet", "preload", "icon"} and values.get("href"):
            self.assets.append(values["href"])
        if tag == "a" and values.get("href"):
            self.links.append(values["href"])

    def handle_data(self, data: str) -> None:
        self.text.append(data)


def check(root: Path, demos_required: bool = True) -> int:
    pages: dict[str, Page] = {}
    errors: list[str] = []
    for file in root.rglob("*.html"):
        page = Page()
        page.feed(file.read_text(encoding="utf-8"))
        pages[file.relative_to(root).as_posix()] = page
        for asset in page.assets:
            url = urlsplit(asset)
            if url.scheme == "data":
                continue
            if url.scheme or url.netloc or asset.startswith("/"):
                errors.append(f"{file.name}: nonlocal asset {asset}")
            elif not (file.parent / unquote(url.path)).is_file():
                errors.append(f"{file.name}: missing asset {asset}")
        for link in page.links:
            url = urlsplit(link)
            if url.scheme or url.netloc or not url.path:
                continue
            target = file.parent / unquote(url.path)
            if target.is_dir():
                target /= "index.html"
            if not target.is_file():
                errors.append(f"{file.relative_to(root)}: missing linked page {link}")
    for file in root.rglob("*.css"):
        for asset in re.findall(r"url\(\s*['\"]?([^)'\"\s]+)", file.read_text(encoding="utf-8")):
            if asset.startswith(("http:", "https:", "//", "/")):
                errors.append(f"{file.name}: nonlocal CSS asset {asset}")
            elif not asset.startswith(("data:", "#")) and not (file.parent / unquote(urlsplit(asset).path)).is_file():
                errors.append(f"{file.name}: missing CSS asset {asset}")
    index = json.loads((root / "attribute-index.json").read_text(encoding="utf-8"))
    descriptions = json.loads((root / "attribute-tooltips.json").read_text(encoding="utf-8"))
    if index.keys() != descriptions.keys():
        errors.append("Attribute links and shared tooltip descriptions differ")
    page_text = {file: " ".join(" ".join(page.text).split()) for file, page in pages.items()}
    if not index:
        errors.append("Empty attribute index")
    for identifier, target in index.items():
        file, anchor = target.split("#", 1)
        if file not in pages or anchor not in pages[file].ids:
            errors.append(f"Missing attribute help target: {identifier} -> {target}")
        text = descriptions.get(identifier, "")
        if not text or " ".join(text.split()) not in page_text.get(file, ""):
            errors.append(f"Shared tooltip missing from attribute page: {identifier}")
    demos = json.loads((root / "modifier-demos.json").read_text(encoding="utf-8"))
    for kind in () if not demos_required else ("bend", "trim", "rounding", "wave", "twist", "taper", "envelope",
                 "perspective", "grid-warp", "spline", "curl", "bulge-pinch", "circle-inversion",
                 "mobius", "julia", "spirograph", "stroke-width", "grid-snap", "inflate", "angle-snap", "slice-extend"):
        selected = [item for item in demos if item["kind"] == kind]
        if not selected:
            errors.append(f"Missing modifier demonstration: {kind}")
        if kind in ("bend", "trim", "rounding"):
            covered = {item["property"] for item in selected}
            for identifier in index:
                if identifier.startswith(kind + ".") and identifier not in covered:
                    errors.append(f"Missing setting demonstration: {identifier}")
    for demo in demos:
        viewport = demo.get("viewport", {})
        if not all(isinstance(viewport.get(key), (int, float)) for key in ("x", "y", "scale")) or viewport.get("scale", 0) <= 0:
            errors.append(f"Missing preview framing metadata: {demo['id']}")
        if demo["property"] not in index:
            errors.append(f"Demo has no shared attribute description: {demo['property']}")
        if demo["kind"] in ("trim", "wave", "curl", "spirograph", "stroke-width") and not demo["strokeOnly"]:
            errors.append(f"This example must be stroke-only: {demo['id']}")
        for suffix in (".js", "-original.svg", "-45.svg"):
            if not (root / "assets/demos" / (demo["id"] + suffix)).is_file():
                errors.append(f"Missing local demo asset: {demo['id']}{suffix}")
    for required in ("index.html", "inspector-field.html", "js/field-context.js", "js/iframe-worker-shim.js", "search.js",
                     "js/modifier-demos.js", "assets/demos/lottie_svg.min.js", "assets/demos/lottie-web-LICENSE.txt"):
        if not (root / required).is_file():
            errors.append(f"Missing offline help asset: {required}")
    if errors:
        print("\n".join(f"ERROR: {error}" for error in errors), file=sys.stderr)
        return 1
    print(f"OK: {len(index)} attribute links and offline help assets")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(check(Path(sys.argv[1]), "--no-demos" not in sys.argv[2:]))
    except (OSError, ValueError, IndexError) as error:
        print(f"ERROR: help check: {error}", file=sys.stderr)
        raise SystemExit(1)
