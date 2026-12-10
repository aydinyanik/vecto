"""Explicit, offline-capable provisioning of the pinned Ogawa-only Alembic SDK."""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tarfile
import urllib.request

from build_parallelism import msbuild_arguments
from linux_sdk import digest

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["alembic"]
LINUX = platform.system() == "Linux"
PLATFORM = "linux-x64" if LINUX else "windows-x64"
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent /
                           (".vecto-sdk-cache-linux-x64" if LINUX else ".vecto-sdk-cache")))
LANE = f'alembic-{LOCK["version"]}-' + ("linux-x64" if LINUX else "msvc-x64") + "-static-release"
PREFIX = CACHE / "installed/alembic" / LANE
COLOR = CACHE / "installed/color" / ("ocio-2.5.2-" +
        ("linux-x64" if LINUX else "msvc-x64") + "-shared-release")
RECEIPT = "vecto-alembic-sdk.json"


def acquire(offline):
    archive = CACHE / "archives/alembic" / f'alembic-{LOCK["commit"]}.tar.gz'
    if not archive.exists():
        if offline:
            raise RuntimeError("Missing offline source: " + str(archive))
        archive.parent.mkdir(parents=True, exist_ok=True)
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(LOCK["source_url"], temporary)
        if digest(temporary) != LOCK["sha256"]:
            raise RuntimeError("Alembic source checksum mismatch")
        temporary.replace(archive)
    if digest(archive) != LOCK["sha256"]:
        raise RuntimeError("Alembic source checksum mismatch")
    destination = CACHE / "sources/alembic"
    with tarfile.open(archive) as tar:
        members = tar.getmembers()
        destination.mkdir(parents=True, exist_ok=True)
        tar.extractall(destination, filter="data")
        for member in members:
            if member.isfile() and (destination / member.name).read_bytes() != tar.extractfile(member).read():
                raise RuntimeError("Extracted Alembic source differs: " + member.name)
        return destination / members[0].name.split("/")[0]


def inventory(prefix):
    return {p.relative_to(prefix).as_posix(): digest(p)
            for p in sorted(prefix.rglob("*")) if p.is_file() and p.name != RECEIPT}


def check(prefix):
    data = json.loads((prefix / RECEIPT).read_text())
    if data["lock"] != LOCK or data["platform"] != PLATFORM or data["files"] != inventory(prefix):
        raise RuntimeError("Alembic SDK identity or installed files differ from the receipt")
    required = {"include/Alembic/AbcGeom/ICamera.h", "lib/cmake/Alembic/AlembicConfig.cmake",
                "licenses/alembic/LICENSE.txt", "lib/libAlembic.a" if LINUX else "lib/Alembic.lib"}
    if not required.issubset(data["files"]):
        raise RuntimeError("Alembic SDK lacks libraries, headers or license")


def build(prefix, offline):
    if LINUX:
        import setup_color_linux as color
    else:
        import setup_ocio as color
    color.check(COLOR)
    source = acquire(offline)
    options = {
        "USE_HDF5": "OFF", "USE_TESTS": "OFF", "USE_BINARIES": "OFF",
        "USE_EXAMPLES": "OFF", "USE_PYALEMBIC": "OFF", "ALEMBIC_SHARED_LIBS": "OFF",
        "CMAKE_BUILD_TYPE": "Release", "CMAKE_POSITION_INDEPENDENT_CODE": "ON",
        "CMAKE_INSTALL_PREFIX": str(prefix), "CMAKE_INSTALL_LIBDIR": "lib",
        "CMAKE_PREFIX_PATH": str(COLOR), "Imath_DIR": str(COLOR / "lib/cmake/Imath"),
        "CMAKE_FIND_USE_PACKAGE_REGISTRY": "OFF", "CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY": "OFF",
    }
    directory = CACHE / "build/alembic" / LANE
    generator = ["-G", "Ninja"] if LINUX else ["-G", "Visual Studio 18 2026", "-A", "x64",
                 "-T", "v145,version=14.51.36231", "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
                 # Alembic declares CMake 3.13, before CMP0091; without NEW the runtime
                 # setting above is ignored and the library silently builds /MD.
                 "-DCMAKE_POLICY_DEFAULT_CMP0091=NEW"]
    subprocess.run(["cmake", "-S", str(source), "-B", str(directory), *generator,
                    *(f"-D{k}={v}" for k, v in options.items())], check=True)
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be positive")
    parallel = ["--parallel", jobs] if LINUX else msbuild_arguments()
    subprocess.run(["cmake", "--build", str(directory), "--config", "Release",
                    "--target", "install", *parallel], check=True)
    destination = prefix / "licenses/alembic"
    destination.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source / "LICENSE.txt", destination)
    (prefix / RECEIPT).write_text(json.dumps({"lock": LOCK, "platform": PLATFORM,
        "files": inventory(prefix)}, indent=2) + "\n")
    check(prefix)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--prefix", type=Path, default=PREFIX)
    args = parser.parse_args()
    if platform.system() not in ("Linux", "Windows") or platform.machine().lower() not in ("x86_64", "amd64"):
        raise RuntimeError("The Alembic SDK recipe supports Linux/Windows x64")
    if args.build:
        build(args.prefix, args.offline)
    else:
        check(args.prefix)
    print("Alembic Ogawa SDK verified")
