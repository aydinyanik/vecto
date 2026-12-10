"""Generates Vecto's procedural brush tip masks and records them in the catalog.

Usage, from the repository root:
    python3 -m tools.brush_tips.generate --family core_shapes
    python3 -m tools.brush_tips.generate --all
    python3 -m tools.brush_tips.generate --only soft-round --sheet /tmp/sheet.png

Each tip is a 512 x 512, 8-bit grayscale PNG under assets/brushes/<category>/tips.
White is paint. The seed of every tip comes from its name, so a run is repeatable.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib
import json
import multiprocessing
import os
import random
import sys
from pathlib import Path

from .raster import SIZE, encode_png

FAMILIES = ["core_shapes", "graphite", "dry_media", "ink", "markers", "oil", "watercolor", "printmaking"]
ASSET_ROOT = Path(__file__).resolve().parents[2] / "assets" / "brushes"


def family_specs(family):
    return importlib.import_module(f"{__package__}.{family}").TIPS


def render(job):
    family, index = job
    spec = family_specs(family)[index]
    mask = spec.build(random.Random(spec.seed))
    mask.fade_border()
    return family, index, mask.to_bytes()


def border_max(pixels):
    top, bottom = pixels[:SIZE], pixels[-SIZE:]
    left, right = pixels[::SIZE], pixels[SIZE - 1::SIZE]
    return max(max(top), max(bottom), max(left), max(right))


def catalog_entry(spec, pixels, png):
    return {
        "id": f"tip-{spec.slug}",
        "name": spec.name,
        "category": spec.category,
        "kind": "tip",
        "description": spec.description,
        "path": spec.path,
        "width": SIZE,
        "height": SIZE,
        "format": "PNG L8",
        "white_means": "paint coverage",
        "source": "original procedural",
        "import_support": "built-in tip (embedded)",
        "generation_method": f"tools/brush_tips: {spec.method}",
        "seed": spec.seed,
        "sha256": hashlib.sha256(png).hexdigest(),
        "mean_coverage": round(sum(pixels) / (255.0 * len(pixels)), 4),
        "border_max": border_max(pixels),
    }


def update_catalog(entries):
    catalog_path = ASSET_ROOT / "catalog.json"
    catalog = json.loads(catalog_path.read_text())
    by_id = {asset["id"]: position for position, asset in enumerate(catalog["assets"])}
    for entry in entries:
        if entry["id"] in by_id:
            catalog["assets"][by_id[entry["id"]]] = entry
        else:
            catalog["assets"].append(entry)
    catalog_path.write_text(json.dumps(catalog, indent=2) + "\n")


def contact_sheet(images, path, columns=4, cell=256):
    """Review sheet of the rendered tips, half size, in generation order."""
    step = SIZE // cell
    rows = (len(images) + columns - 1) // columns
    width = columns * cell
    sheet = bytearray(width * rows * cell)
    for position, pixels in enumerate(images):
        left, top = (position % columns) * cell, (position // columns) * cell
        for y in range(cell):
            source = y * step * SIZE
            target = (top + y) * width + left
            for x in range(cell):
                block = source + x * step
                if step == 1:
                    sheet[target + x] = pixels[block]
                else:
                    sheet[target + x] = (pixels[block] + pixels[block + 1]
                                         + pixels[block + SIZE] + pixels[block + SIZE + 1]) // 4
    # encode_png writes square images, so pad the sheet to a square.
    side = max(width, rows * cell)
    square = bytearray(side * side)
    for y in range(rows * cell):
        square[y * side:y * side + width] = sheet[y * width:(y + 1) * width]
    Path(path).write_bytes(encode_png(bytes(square), side))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--family", action="append", choices=FAMILIES, help="family module to generate")
    parser.add_argument("--all", action="store_true", help="generate every family")
    parser.add_argument("--only", action="append", help="tip slug to generate (repeatable)")
    parser.add_argument("--sheet", help="also write a contact sheet PNG here")
    parser.add_argument("--full-size", action="store_true", help="contact sheet at full size, two per row")
    parser.add_argument("--dry-run", action="store_true", help="render without writing assets or the catalog")
    args = parser.parse_args()

    families = FAMILIES if args.all else (args.family or [])
    jobs = [(family, index) for family in families for index, spec in enumerate(family_specs(family))
            if not args.only or spec.slug in args.only]
    if not jobs:
        parser.error("nothing selected; pass --family, --all or a matching --only")

    with multiprocessing.Pool(min(len(jobs), os.cpu_count() or 1)) as pool:
        rendered = pool.map(render, jobs)

    entries, images = [], []
    for family, index, pixels in rendered:
        spec = family_specs(family)[index]
        if border_max(pixels) != 0:
            sys.exit(f"{spec.slug}: paint touches the image border")
        png = encode_png(pixels, SIZE)
        if not args.dry_run:
            target = ASSET_ROOT / spec.path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(png)
        entries.append(catalog_entry(spec, pixels, png))
        images.append(pixels)
    if not args.dry_run:
        update_catalog(entries)
    if args.sheet:
        if args.full_size:
            contact_sheet(images, args.sheet, columns=2, cell=SIZE)
        else:
            contact_sheet(images, args.sheet)
    print(f"brush tips: {len(entries)} generated" + (" (dry run)" if args.dry_run else ""))


if __name__ == "__main__":
    main()
