#!/usr/bin/env python3
"""Make color-only Light variants of the authored tool/selection SVGs."""

from pathlib import Path
import re


def main():
    source = Path(__file__).resolve().parents[1] / "assets/app/icons/rail"
    destination = source / "light"
    destination.mkdir(exist_ok=True)
    # Dark ink, vivid teal and burnt orange remain readable on warm paper.
    colors = {"#F4F4F4": "#243746", "#4FD1E8": "#007D92", "#F3A65A": "#BE570D"}
    count = 0
    for path in sorted(source.glob("*.svg")):
        original = path.read_text(encoding="utf-8")

        def recolor(match):
            color = match.group().upper()
            if color not in colors:
                raise ValueError(f"{path.name}: unrecognized rail color {color}")
            return colors[color]

        result = "<!-- Light palette variant; geometry preserved from ../" + path.name + ". -->\n"
        result += re.sub(r"#[0-9A-Fa-f]{6}\b", recolor, original)
        target = destination / path.name
        if not target.exists() or target.read_text(encoding="utf-8") != result:
            target.write_text(result, encoding="utf-8")
        count += 1
    print(f"Success: {count} Light tool/selection SVG variants generated.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from error
