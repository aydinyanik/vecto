"""Acquire or verify the pinned Zint source. CMake configuration stays offline."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import tarfile
import urllib.request


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    lock = json.loads((root / "dependencies.lock.json").read_text())["zint"]
    cache = Path(os.environ.get("VECTO_SDK_CACHE", root.parent / ".vecto-sdk-cache"))
    archive = cache / "archives" / "zint" / (lock["commit"] + ".tar.gz")
    sources = cache / "sources" / "zint"
    if not archive.exists() and not args.check:
        archive.parent.mkdir(parents=True, exist_ok=True)
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(lock["source_url"], temporary)
        if hashlib.sha256(temporary.read_bytes()).hexdigest() != lock["sha256"]:
            raise SystemExit("Zint download checksum mismatch")
        temporary.replace(archive)
    if not archive.exists() or hashlib.sha256(archive.read_bytes()).hexdigest() != lock["sha256"]:
        raise SystemExit("Zint archive missing or checksum mismatch")
    with tarfile.open(archive) as package:
        if not args.check:
            sources.mkdir(parents=True, exist_ok=True)
            package.extractall(sources, filter="data")
        for member in package:
            if not member.isfile():
                continue
            target = (sources / member.name).resolve()
            if not target.is_relative_to(sources.resolve()) or not target.is_file():
                raise SystemExit("Zint source missing: " + member.name)
            if target.read_bytes() != package.extractfile(member).read():
                raise SystemExit("Zint source differs from archive: " + member.name)
    print("Zint " + lock["version"] + " archive and source verified")


if __name__ == "__main__":
    main()
