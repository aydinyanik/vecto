"""Create an animated rectangle in a new Vecto document and render frame 30."""
from __future__ import annotations

import argparse
from pathlib import Path

import vecto


def animate(session: vecto.Session, output: Path) -> vecto.Rectangle:
    """A blue rectangle keyed from x = 120 to x = 520 over frames 0-60; frame 30 is rendered to ``output``."""
    doc = session.new_document()  # A new tab keeps this exercise separate from your artwork.
    board = doc.active_artboard
    blue = vecto.Color.srgb(0.15, 0.55, 0.95)
    rect = board.create(vecto.Rectangle, {"appearance.base.fill.color": blue},
                        width=120, height=80, position=(120, 160))
    rect.key("position.x", frame=0, value=120, interpolation="linear")
    rect.key("position.x", frame=60, value=520, interpolation="linear")
    preview = doc.render(30, max_size=512, sample=rect).wait()
    output.write_bytes(preview.png)
    return rect


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("launch_id", nargs="?", help="Optional launch ID; omit when only one Vecto is open")
    parser.add_argument("--output", type=Path, default=Path("rectangle-frame-30.png"))
    args = parser.parse_args()
    with vecto.connect(args.launch_id) as session:
        rect = animate(session, args.output)
        print(f"Rectangle: {rect.id}, x at frame 30: {rect.at(30).position_x}")
        print(f"Saved frame 30: {args.output.resolve()}")
        print("The new document stays open. Save it from Vecto if you want to keep it.")


if __name__ == "__main__":
    main()
