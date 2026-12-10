"""Provision the pinned, header-only Eigen SDK the camera solver (Ceres) builds against."""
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
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["eigen"]
LINUX = platform.system() == "Linux"
PLATFORM = "linux-x64" if LINUX else "msvc-x64"
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent /
                           (".vecto-sdk-cache-linux-x64" if LINUX else ".vecto-sdk-cache")))
LANE = f'eigen-{LOCK["version"]}-{PLATFORM}-headers'
PREFIX = CACHE / "installed/eigen" / LANE
RECEIPT = "vecto-eigen-sdk.json"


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
    owned_root = (CACHE / "installed/eigen").resolve()
    owned = resolved != owned_root and resolved.is_relative_to(owned_root)
    receipt = resolved / RECEIPT
    if not owned and receipt.is_file() and resolved != resolved.parent:
        data = json.loads(receipt.read_text())
        owned = data.get("platform") == PLATFORM and data.get("lock", {}).get("version") == LOCK["version"]
    if not owned:
        raise RuntimeError("Refusing to replace an unowned Eigen prefix: " + str(prefix))


def build_options(prefix):
    # Header-only install: no tests, docs, BLAS/LAPACK or pkg-config probing.
    return {"CMAKE_BUILD_TYPE": "Release", "CMAKE_INSTALL_PREFIX": str(prefix), "BUILD_TESTING": "OFF",
            "EIGEN_BUILD_DOC": "OFF", "EIGEN_BUILD_PKGCONFIG": "OFF", "EIGEN_TEST_NOQT": "ON",
            "CMAKE_FIND_USE_PACKAGE_REGISTRY": "OFF", "CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY": "OFF"}


def check(prefix=PREFIX, quick=False):
    data = json.loads((prefix / RECEIPT).read_text())
    if data["lock"] != LOCK or data["platform"] != PLATFORM or data["options"] != build_options(prefix):
        raise RuntimeError("Eigen SDK provenance differs from its receipt")
    if quick:
        if data.get("file_stamps") != stamps(prefix):
            raise RuntimeError("Eigen SDK files changed; run tools/setup_eigen.py --check")
    else:
        if data["files"] != inventory(prefix):
            raise RuntimeError("Eigen SDK content differs from receipt")
        data["file_stamps"] = stamps(prefix)
        (prefix / RECEIPT).write_text(json.dumps(data, indent=2) + "\n")
    required = {"licenses/eigen/COPYING.MPL2", "include/eigen3/Eigen/Core", "share/eigen3/cmake/Eigen3Config.cmake"}
    if not required.issubset(data["files"]):
        raise RuntimeError("Eigen SDK is missing its headers, CMake config or license")


def acquire(offline):
    archive = CACHE / "archives/eigen" / f'eigen-{LOCK["version"]}.tar.gz'
    if not archive.exists():
        if offline:
            raise RuntimeError("Missing offline source: " + str(archive))
        archive.parent.mkdir(parents=True, exist_ok=True)
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(LOCK["source_url"], temporary)
        if digest(temporary) != LOCK["sha256"]:
            raise RuntimeError("Eigen source checksum mismatch")
        temporary.replace(archive)
    if digest(archive) != LOCK["sha256"]:
        raise RuntimeError("Eigen source checksum mismatch")
    destination = CACHE / "sources/eigen"
    destination.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive) as tar:
        members = tar.getmembers()
        tar.extractall(destination, filter="data")
        return destination / members[0].name.split("/")[0]


def build(prefix, offline):
    guard_prefix(prefix)
    source = acquire(offline)
    options = build_options(prefix)
    directory = CACHE / "build/eigen" / LANE
    shutil.rmtree(prefix, ignore_errors=True)
    shutil.rmtree(directory, ignore_errors=True)
    generator = ["-G", "Ninja"] if LINUX else ["-G", "Visual Studio 18 2026", "-A", "x64",
        "-T", "v145,version=14.51.36231"]
    subprocess.run(["cmake", "-S", str(source), "-B", str(directory), *generator,
                    *(f"-D{k}={v}" for k, v in options.items())], check=True)
    # Installing headers compiles nothing; the job count is irrelevant here.
    subprocess.run(["cmake", "--install", str(directory), "--config", "Release"], check=True)
    licenses = prefix / "licenses/eigen"
    licenses.mkdir(parents=True, exist_ok=True)
    for name in ("COPYING.MPL2", "COPYING.BSD", "COPYING.APACHE", "COPYING.README"):
        shutil.copy2(source / name, licenses / name)
    (prefix / RECEIPT).write_text(json.dumps({"lock": LOCK, "platform": PLATFORM, "options": options,
        "files": inventory(prefix)}, indent=2) + "\n")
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
        raise RuntimeError("The Eigen SDK recipe supports Linux/Windows x64")
    if args.build:
        build(args.prefix, args.offline)
    else:
        check(args.prefix, quick=args.quick_check)
    print("Eigen camera-solver SDK verified")
