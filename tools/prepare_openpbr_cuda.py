"""Adapt CUDA function qualifiers in the pinned OpenPBR shader headers.

The upstream SDK remains untouched. This generated include tree changes only
declaration qualifiers, not BSDF equations or data. CPU compilation uses upstream
directly, and the integrated reference test compares both execution paths.
"""
from __future__ import annotations
import argparse
from pathlib import Path
import re


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    function = re.compile(r"^(?:float|bool|int|void|vec[234]|[Oo]pen[Pp][Bb][Rr]_\w+)\s+openpbr_\w+\s*\(", re.M)
    count = 0
    for source in sorted(args.source.rglob("*.h")):
        # UTF-8 on every host (the Windows default code page cannot read the headers).
        text = source.read_text(encoding="utf-8")
        matches = list(function.finditer(text))
        for match in reversed(matches):
            prefix = text[:match.start()].rstrip().rsplit("\n", 1)[-1]
            if prefix.startswith("OPENPBR_") and prefix.endswith("FUNCTION"):
                continue
            text = text[:match.start()] + "OPENPBR_INLINE_FUNCTION " + text[match.start():]
            count += 1
        output = args.destination / source.relative_to(args.source)
        output.parent.mkdir(parents=True, exist_ok=True)
        if not output.exists() or output.read_text(encoding="utf-8") != text:
            output.write_text(text, encoding="utf-8")
    if not count:
        raise RuntimeError("Pinned OpenPBR qualifier sites changed; requalify the CUDA adapter")
    (args.destination / ".ready").write_text(str(count))
    print(f"SUCCESS: generated CUDA declaration adapter ({count} function qualifiers)")


if __name__ == "__main__":
    main()
