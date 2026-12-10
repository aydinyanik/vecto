"""Build/check the pinned native OTIO SDK. Acquisition is explicit and offline-capable."""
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
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["opentimelineio"]
LINUX = platform.system() == "Linux"
PLATFORM = "linux-x64" if LINUX else "windows-x64"
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent /
                           (".vecto-sdk-cache-linux-x64" if LINUX else ".vecto-sdk-cache")))
LANE = "otio-0.18.1-" + ("linux-x64" if LINUX else "msvc-x64") + "-static-release"
PREFIX = CACHE / "installed/otio" / LANE
COLOR = CACHE / "installed/color" / ("ocio-2.5.2-" +
        ("linux-x64" if LINUX else "msvc-x64") + "-shared-release")
RECEIPT = "vecto-otio-sdk.json"


def acquire(name, offline):
    entry = LOCK[name]
    archive = CACHE / "archives/otio" / f'{name}-{entry["commit"]}.tar.gz'
    if not archive.exists():
        if offline:
            raise RuntimeError("Missing offline source: " + str(archive))
        archive.parent.mkdir(parents=True, exist_ok=True)
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(entry["source_url"], temporary)
        if digest(temporary) != entry["sha256"]:
            raise RuntimeError("Source checksum mismatch: " + name)
        temporary.replace(archive)
    if digest(archive) != entry["sha256"]:
        raise RuntimeError("Source checksum mismatch: " + name)
    destination = CACHE / "sources/otio" / name
    with tarfile.open(archive) as tar:
        members = tar.getmembers()
        destination.mkdir(parents=True, exist_ok=True)
        tar.extractall(destination, filter="data")
        for member in members:
            if member.isfile() and (destination / member.name).read_bytes() != tar.extractfile(member).read():
                raise RuntimeError("Extracted source differs: " + member.name)
        return destination / members[0].name.split("/")[0]


def inventory(prefix):
    return {p.relative_to(prefix).as_posix(): digest(p)
            for p in sorted(prefix.rglob("*")) if p.is_file() and p.name != RECEIPT}


def check(prefix):
    data = json.loads((prefix / RECEIPT).read_text())
    if data["lock"] != LOCK or data["platform"] != PLATFORM or data["files"] != inventory(prefix):
        raise RuntimeError("OTIO SDK identity or installed files differ from the receipt")
    required = {"include/opentimelineio/imageSequenceReference.h",
                "share/opentimelineio/OpenTimelineIOConfig.cmake", "licenses/otio/LICENSE.txt",
                "licenses/otio/NOTICE.txt", "licenses/rapidjson/license.txt"}
    required.update(("lib/libopentimelineio.a", "lib/libopentime.a") if LINUX else
                    ("lib/opentimelineio.lib", "lib/opentime.lib"))
    if not required.issubset(data["files"]):
        raise RuntimeError("OTIO SDK lacks native libraries, headers or notices")


def build(prefix, offline):
    if LINUX:
        import setup_color_linux as color
    else:
        import setup_ocio as color
    color.check(COLOR)
    sources = {name: acquire(name, offline) for name in ("otio", "rapidjson", "pybind11")}
    for name in ("rapidjson", "pybind11"):
        shutil.copytree(sources[name], sources["otio"] / "src/deps" / name, dirs_exist_ok=True)
    options = {
        "OTIO_CXX_INSTALL": "ON", "OTIO_SHARED_LIBS": "OFF", "OTIO_FIND_IMATH": "ON",
        "OTIO_PYTHON_INSTALL": "OFF", "OTIO_INSTALL_PYTHON_MODULES": "OFF",
        "OTIO_INSTALL_COMMANDLINE_TOOLS": "OFF", "OTIO_CXX_EXAMPLES": "OFF",
        "OTIO_DEPENDENCIES_INSTALL": "OFF", "OTIO_AUTOMATIC_SUBMODULES": "OFF",
        "FETCHCONTENT_FULLY_DISCONNECTED": "ON", "BUILD_TESTING": "OFF",
        "CMAKE_BUILD_TYPE": "Release", "CMAKE_INSTALL_PREFIX": str(prefix),
        "CMAKE_PREFIX_PATH": str(COLOR), "CMAKE_FIND_USE_PACKAGE_REGISTRY": "OFF",
        "CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY": "OFF", "CMAKE_POSITION_INDEPENDENT_CODE": "ON",
    }
    directory = CACHE / "build/otio" / LANE
    generator = ["-G", "Ninja"] if LINUX else ["-G", "Visual Studio 18 2026", "-A", "x64",
                 "-T", "v145,version=14.51.36231", "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded"]
    subprocess.run(["cmake", "-S", str(sources["otio"]), "-B", str(directory), *generator,
                    *(f"-D{k}={v}" for k, v in options.items())], check=True)
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be positive")
    parallel = ["--parallel", jobs] if LINUX else msbuild_arguments()
    subprocess.run(["cmake", "--build", str(directory), "--config", "Release",
                    "--target", "install", *parallel], check=True)
    for name, names in {"otio": ("LICENSE.txt", "NOTICE.txt"),
                        "rapidjson": ("license.txt",), "pybind11": ("LICENSE",)}.items():
        destination = prefix / "licenses" / name
        destination.mkdir(parents=True, exist_ok=True)
        for filename in names:
            shutil.copy2(sources[name] / filename, destination)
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
        raise RuntimeError("The current OTIO SDK recipe supports Linux/Windows x64")
    if args.build:
        build(args.prefix, args.offline)
    else:
        check(args.prefix)
    print("OTIO native SDK verified")
