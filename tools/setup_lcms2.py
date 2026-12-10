"""Acquire or check the content-addressed LittleCMS 2 SDK. Configure is offline."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import tarfile
import urllib.request

root = Path(__file__).resolve().parents[1]
lock = json.loads((root / "dependencies.lock.json").read_text())["lcms2"]
cache = Path(os.environ.get("VECTO_SDK_CACHE", root.parent / ".vecto-sdk-cache"))
archive = cache / "archives" / "lcms2" / (lock["commit"] + ".tar.gz")
sources = cache / "sources" / "lcms2"
args = argparse.ArgumentParser()
args.add_argument("--check", action="store_true")
check = args.parse_args().check
if not archive.exists() and not check:
    archive.parent.mkdir(parents=True, exist_ok=True)
    temporary = archive.with_suffix(".download")
    urllib.request.urlretrieve(lock["source_url"], temporary)
    if hashlib.sha256(temporary.read_bytes()).hexdigest() != lock["sha256"]:
        raise SystemExit("LittleCMS download checksum mismatch")
    temporary.replace(archive)
if not archive.exists() or hashlib.sha256(archive.read_bytes()).hexdigest() != lock["sha256"]:
    raise SystemExit("LittleCMS archive missing or checksum mismatch")
with tarfile.open(archive) as tar:
    if not check:
        sources.mkdir(parents=True, exist_ok=True)
        tar.extractall(sources, filter="data")
    for member in tar:
        if not member.isfile():
            continue
        target = (sources / member.name).resolve()
        if not target.is_relative_to(sources.resolve()) or not target.is_file():
            raise SystemExit("LittleCMS source missing: " + member.name)
        if target.read_bytes() != tar.extractfile(member).read():
            raise SystemExit("LittleCMS source differs from archive: " + member.name)
print("LittleCMS " + lock["version"] + " archive and source verified")
