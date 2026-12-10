"""Acquire or check the content-addressed Box2D SDK. Configure is offline."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import tarfile
import urllib.request

root = Path(__file__).resolve().parents[1]
lock = json.loads((root / "dependencies.lock.json").read_text())["box2d"]
cache = Path(os.environ.get("VECTO_SDK_CACHE", root.parent / ".vecto-sdk-cache"))
archive = cache / "archives" / "box2d" / (lock["commit"] + ".tar.gz")
sources = cache / "sources" / "box2d"
args = argparse.ArgumentParser()
args.add_argument("--check", action="store_true")
check = args.parse_args().check
if not archive.exists() and not check:
    archive.parent.mkdir(parents=True, exist_ok=True)
    temporary = archive.with_suffix(".download")
    urllib.request.urlretrieve(lock["source_url"], temporary)
    if hashlib.sha256(temporary.read_bytes()).hexdigest() != lock["sha256"]:
        raise SystemExit("Box2D download checksum mismatch")
    temporary.replace(archive)
if not archive.exists() or hashlib.sha256(archive.read_bytes()).hexdigest() != lock["sha256"]:
    raise SystemExit("Box2D archive missing or checksum mismatch")
with tarfile.open(archive) as tar:
    if not check:
        sources.mkdir(parents=True, exist_ok=True)
        tar.extractall(sources, filter="data")
    for member in tar:
        if not member.isfile():
            continue
        target = (sources / member.name).resolve()
        if not target.is_relative_to(sources.resolve()) or not target.is_file():
            raise SystemExit("Box2D source missing: " + member.name)
        if target.read_bytes() != tar.extractfile(member).read():
            raise SystemExit("Box2D source differs from archive: " + member.name)
print("Box2D 3.1.1 archive and source verified")
