#!/usr/bin/env python3
"""Embed original Lucide handle and viewport SVGs in the Skia renderer."""

import argparse
import json
from pathlib import Path
import sys
import xml.etree.ElementTree as ET


ICONS = {
    "radius": "radius", "width": "move-horizontal", "height": "move-vertical",
    "rounding": "spline", "count": "hash", "rotation": "angle",
    "spacing_x": "gap-horizontal", "spacing_y": "gap-vertical",
    "axes_xy": "move", "count_x": "ellipsis", "count_y": "ellipsis-vertical",
    "size_xy": "move-diagonal", "light": "sun", "anchor": "crosshair",
}


def svg_paths(file: Path) -> list[str]:
    root = ET.parse(file).getroot()
    expected = {"viewBox": "0 0 24 24", "fill": "none", "stroke": "currentColor",
                "stroke-width": "2", "stroke-linecap": "round", "stroke-linejoin": "round"}
    if any(root.get(key) != value for key, value in expected.items()):
        raise ValueError(f"{file}: unsupported Lucide SVG styling")
    paths = []
    for element in root:
        tag = element.tag.rsplit("}", 1)[-1]
        if tag == "path" and set(element.attrib) == {"d"}:
            paths.append(element.attrib["d"])
        elif tag == "circle" and set(element.attrib) == {"cx", "cy", "r"}:
            x, y, r = (float(element.attrib[key]) for key in ("cx", "cy", "r"))
            paths.append(f"M{x + r:g} {y:g}a{r:g} {r:g} 0 1 0 {-2*r:g} 0"
                         f"a{r:g} {r:g} 0 1 0 {2*r:g} 0Z")
        elif tag == "line" and set(element.attrib) == {"x1", "y1", "x2", "y2"}:
            paths.append("M{x1} {y1}L{x2} {y2}".format(**element.attrib))
        elif tag == "rect" and set(element.attrib) <= {"x", "y", "width", "height", "rx", "ry"}:
            x, y, w, h = (float(element.get(key, "0")) for key in ("x", "y", "width", "height"))
            rx = min(float(element.get("rx", element.get("ry", "0"))), w / 2)
            ry = min(float(element.get("ry", element.get("rx", "0"))), h / 2)
            right, bottom = x + w, y + h
            paths.append(f"M{x+rx:g} {y:g}H{right-rx:g}a{rx:g} {ry:g} 0 0 1 {rx:g} {ry:g}"
                         f"V{bottom-ry:g}a{rx:g} {ry:g} 0 0 1 {-rx:g} {ry:g}"
                         f"H{x+rx:g}a{rx:g} {ry:g} 0 0 1 {-rx:g} {-ry:g}"
                         f"V{y+ry:g}a{rx:g} {ry:g} 0 0 1 {rx:g} {-ry:g}Z")
        elif tag in ("polyline", "polygon") and set(element.attrib) == {"points"}:
            paths.append("M" + element.attrib["points"] + ("Z" if tag == "polygon" else ""))
        else:
            raise ValueError(f"{file}: unsupported SVG element {tag}")
    if not paths:
        raise ValueError(f"{file}: empty icon")
    return paths


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    lines = ["// Generated from original Lucide SVG assets (ISC). Do not edit.",
             '#include "renderer/skia_lucide_icons.hpp"',
             '#include "include/utils/SkParsePath.h"',
             '#include "include/core/SkPathBuilder.h"',
             '#include <array>', '#include <initializer_list>',
             'namespace vecto::renderer::detail { namespace {',
             'SkPath parse(std::initializer_list<const char*> fragments) {',
             '  SkPathBuilder path;',
             '  for (const auto* fragment : fragments)',
             '    path.addPath(SkParsePath::FromSVGString(fragment).value_or(SkPath{}));',
             '  return path.detach();', '}', '}']
    handles = [(f'static_cast<std::size_t>(ParameterHandleSymbol::{symbol})', asset)
               for symbol, asset in ICONS.items()]
    viewport = list(enumerate(("search", "hand", "video", "lock-open", "lock", "sparkles", "globe", "box", "settings")))
    for signature, size, icons in (
        ("parameter_symbol_path(ParameterHandleSymbol symbol)",
         "static_cast<std::size_t>(ParameterHandleSymbol::anchor) + 1", handles),
        ("spatial_view_icon(unsigned symbol)", "9", viewport),
    ):
        lines += [f'const SkPath& {signature} {{', '  static const auto paths = [] {',
                  f'    std::array<SkPath, {size}> result;']
        for index, asset in icons:
            paths = ", ".join(json.dumps(path) for path in svg_paths(args.assets / f"{asset}.svg"))
            lines.append(f'    result[{index}] = parse({{{paths}}});')
        lines += ['    return result;', '  }();',
                  '  const auto index = static_cast<std::size_t>(symbol);',
                  '  return paths[index < paths.size() ? index : 0];', '}']
    lines.append('}')
    output = "\n".join(lines) + "\n"
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text(encoding="utf-8") != output:
        args.output.write_text(output, encoding="utf-8")
    print("Success: embedded original Lucide canvas SVGs.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, ET.ParseError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        sys.exit(1)
