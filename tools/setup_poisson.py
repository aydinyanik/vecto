"""Provision the pinned, header-only Poisson surface reconstruction SDK (Point Cloud > Mesh)."""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tarfile
import urllib.request

from linux_sdk import digest

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["poisson_recon"]
LINUX = platform.system() == "Linux"
PLATFORM = "linux-x64" if LINUX else "msvc-x64"
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent /
                           (".vecto-sdk-cache-linux-x64" if LINUX else ".vecto-sdk-cache")))
LANE = f'poisson-{LOCK["version"]}-{PLATFORM}-headers'
PREFIX = CACHE / "installed/poisson" / LANE
RECEIPT = "vecto-poisson-sdk.json"
# The library's own headers; its image codecs and command-line programs are left out.
HEADER_SUFFIXES = (".h", ".inl")
# Gives values to locals GCC proves can be read before they are set, and never destroys the
# thread list: a solve still running while Vecto quits would use it after its destruction.
PATCH = ROOT / "tools/patches/poisson-vecto.patch"


def file_stamp(path):
    stat = path.stat()
    return [stat.st_size, stat.st_mtime_ns]


def stamps(prefix):
    return {p.relative_to(prefix).as_posix(): file_stamp(p)
            for p in sorted(prefix.rglob("*")) if p.is_file() and p.name != RECEIPT}


def inventory(prefix):
    return {p.relative_to(prefix).as_posix(): digest(p)
            for p in sorted(prefix.rglob("*")) if p.is_file() and p.name != RECEIPT}


def guard_prefix(prefix):
    resolved = prefix.resolve()
    owned_root = (CACHE / "installed/poisson").resolve()
    owned = resolved != owned_root and resolved.is_relative_to(owned_root)
    receipt = resolved / RECEIPT
    if not owned and receipt.is_file() and resolved != resolved.parent:
        data = json.loads(receipt.read_text())
        owned = data.get("platform") == PLATFORM and data.get("lock", {}).get("commit") == LOCK["commit"]
    if not owned:
        raise RuntimeError("Refusing to replace an unowned Poisson prefix: " + str(prefix))


def check(prefix=PREFIX, quick=False):
    data = json.loads((prefix / RECEIPT).read_text())
    if data["lock"] != LOCK or data["platform"] != PLATFORM:
        raise RuntimeError("Poisson SDK provenance differs from its receipt")
    if data.get("patch_sha256") != digest(PATCH):
        raise RuntimeError("Poisson header patch changed; run tools/setup_poisson.py --build")
    if quick:
        if data.get("file_stamps") != stamps(prefix):
            raise RuntimeError("Poisson SDK files changed; run tools/setup_poisson.py --check")
    else:
        if data["files"] != inventory(prefix):
            raise RuntimeError("Poisson SDK content differs from receipt")
        data["file_stamps"] = stamps(prefix)
        (prefix / RECEIPT).write_text(json.dumps(data, indent=2) + "\n")
    required = {"licenses/poisson/LICENSE", "include/PoissonRecon/Reconstructors.h",
                "include/PoissonRecon/PreProcessor.h"}
    if not required.issubset(data["files"]):
        raise RuntimeError("Poisson SDK is missing its headers or license")


def acquire(offline):
    archive = CACHE / "archives/poisson" / f'PoissonRecon-{LOCK["commit"]}.tar.gz'
    if not archive.exists():
        if offline:
            raise RuntimeError("Missing offline source: " + str(archive))
        archive.parent.mkdir(parents=True, exist_ok=True)
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(LOCK["source_url"], temporary)
        if digest(temporary) != LOCK["sha256"]:
            raise RuntimeError("Poisson source checksum mismatch")
        temporary.replace(archive)
    if digest(archive) != LOCK["sha256"]:
        raise RuntimeError("Poisson source checksum mismatch")
    destination = CACHE / "sources/poisson"
    destination.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive) as tar:
        members = tar.getmembers()
        tar.extractall(destination, filter="data")
        return destination / members[0].name.split("/")[0]


def build(prefix, offline):
    guard_prefix(prefix)
    source = acquire(offline)
    shutil.rmtree(prefix, ignore_errors=True)
    include = prefix / "include/PoissonRecon"
    include.mkdir(parents=True)
    # Header-only: nothing is compiled here.
    for header in sorted((source / "Src").iterdir()):
        if header.is_file() and header.suffix in HEADER_SUFFIXES:
            shutil.copy2(header, include / header.name)
    # git is the one patch tool every platform has; the ceiling keeps it from treating the
    # folder as part of a surrounding repository, where it would skip the files.
    subprocess.run(["git", "apply", "--ignore-whitespace", "-p1", str(PATCH)], cwd=include, check=True,
                   env={**os.environ, "GIT_CEILING_DIRECTORIES": str(include.parent)})
    licenses = prefix / "licenses/poisson"
    licenses.mkdir(parents=True)
    shutil.copy2(source / "LICENSE", licenses / "LICENSE")
    receipt = {"lock": LOCK, "platform": PLATFORM, "files": inventory(prefix), "patch_sha256": digest(PATCH)}
    (prefix / RECEIPT).write_text(json.dumps(receipt, indent=2) + "\n")
    check(prefix)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--quick-check", action="store_true", help="Verify receipt and file sizes/mtimes without hashing")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--prefix", type=Path, default=PREFIX)
    args = parser.parse_args()
    if platform.system() not in ("Linux", "Windows") or platform.machine().lower() not in ("x86_64", "amd64"):
        raise RuntimeError("The Poisson SDK recipe supports Linux/Windows x64")
    if args.build:
        build(args.prefix, args.offline)
    else:
        check(args.prefix, quick=args.quick_check)
    print("Poisson surface reconstruction SDK verified")
