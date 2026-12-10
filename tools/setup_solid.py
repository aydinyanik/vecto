"""Acquire or check the path-tracer SDK (OpenPBR, OptiX headers, GLM, Embree, OIDN and
the CUDA compiler) for Linux x86_64 or Windows x64 in Vecto's shared cache. No root or
administrator rights needed; configure is offline and only runs --check. Pins live in
dependencies.lock.json["solid_render"]; packages with a "platform" key are per host."""
from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import tarfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["solid_render"]
CUDA_COMPONENTS = ("cuda-nvcc", "cuda-cudart", "cuda-cccl", "cuda-crt", "cuda-nvvm")


def host_platform() -> str:
    machine = platform.machine().lower()
    if platform.system() == "Linux" and machine == "x86_64":
        return "linux-x64"
    if platform.system() == "Windows" and machine in ("amd64", "x86_64"):
        return "windows-x64"
    raise SystemExit("The path-tracer SDK provisioner requires Linux x86_64 or Windows x64")


def host_packages() -> list[dict[str, str]]:
    host = host_platform()
    return [package for package in LOCK["packages"] if package.get("platform", host) == host]


def default_cache() -> Path:
    # Windows SDKs share .vecto-sdk-cache; the Linux lane keeps its own cache.
    suffix = "" if host_platform() == "windows-x64" else "-linux-x64"
    return Path(os.environ.get("VECTO_SDK_CACHE", str(ROOT.parent / f".vecto-sdk-cache{suffix}")))


def install(cache: Path, package: dict[str, str]) -> None:
    name, url, expected = package["name"], package["url"], package["sha256"]
    archive = cache / "archives" / "solid-lab" / url.rsplit("/", 1)[-1]
    archive.parent.mkdir(parents=True, exist_ok=True)
    if not archive.exists():
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(url, temporary)
        temporary.replace(archive)
    with archive.open("rb") as source:
        digest = hashlib.file_digest(source, "sha256").hexdigest()
    if digest != expected:
        raise SystemExit(f"Checksum mismatch: {archive}")
    destination = cache / LOCK["install_directory"] / name
    marker = destination / ".vecto-archive-sha256"
    if marker.exists() and marker.read_text() == digest:
        return
    staging = destination.with_name(name + "-extract")
    if staging.exists():
        shutil.rmtree(staging)
    staging.mkdir(parents=True)
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as source:
            for member in source.namelist():
                target = (staging / member).resolve()
                if not target.is_relative_to(staging.resolve()):
                    raise SystemExit(f"Unsafe archive member {member} in {archive}")
            source.extractall(staging)
    else:
        with tarfile.open(archive) as source:
            source.extractall(staging, filter="data")
    roots = list(staging.iterdir())
    if destination.exists():
        shutil.rmtree(destination)
    if len(roots) == 1 and roots[0].is_dir():
        roots[0].rename(destination)
        staging.rmdir()
    else:
        staging.rename(destination)
    marker.write_text(digest)


def check(cache: Path) -> None:
    root = cache / LOCK["install_directory"]
    for package in host_packages():
        marker = root / package["name"] / ".vecto-archive-sha256"
        if not marker.exists() or marker.read_text() != package["sha256"]:
            raise SystemExit(f"Solid SDK package {package['name']} is missing or differs from its pin; "
                             "run python tools/setup_solid.py")
    nvcc = "cuda/bin/nvcc.exe" if host_platform() == "windows-x64" else "cuda/bin/nvcc"
    for header in ("openpbr/openpbr.h", "optix/include/optix.h", "glm/glm/glm.hpp",
                   "embree/include/embree4/rtcore.h", "cuda/include/cuda.h", nvcc,
                   "oidn/include/OpenImageDenoise/oidn.h"):
        if not (root / header).exists():
            raise SystemExit(f"Solid SDK is incomplete: {header}; run python tools/setup_solid.py")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, default=default_cache())
    parser.add_argument("--check", action="store_true", help="verify the installed SDK against the pins")
    args = parser.parse_args()
    host_platform()
    if args.check:
        check(args.cache)
        print("Solid SDK verified")
        return
    packages = host_packages()
    with concurrent.futures.ThreadPoolExecutor(max_workers=min(len(packages), os.cpu_count() or 1)) as pool:
        list(pool.map(lambda package: install(args.cache, package), packages))
    root = args.cache / LOCK["install_directory"]
    # NVIDIA redistributables are separate archives; nvcc expects one toolkit root.
    if (root / "cuda").exists():
        shutil.rmtree(root / "cuda")
    for component in CUDA_COMPONENTS:
        shutil.copytree(root / component, root / "cuda", dirs_exist_ok=True, symlinks=True)
    (root / "versions.json").write_text(json.dumps({
        "openpbr_commit": LOCK["openpbr_commit"], "optix_commit": LOCK["optix_commit"],
        "oidn_version": LOCK["oidn_version"], "packages": packages,
    }, indent=2) + "\n")
    check(args.cache)
    print(f"SUCCESS: solid SDK installed at {root}")


if __name__ == "__main__":
    main()
