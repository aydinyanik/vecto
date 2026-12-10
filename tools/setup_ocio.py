"""Acquire/build/check the pinned OCIO closure. No system installs or package manager.

Acquisition is explicit; --offline uses verified cached archives only. Builds use
the Windows MSVC Release SDK lane and do not require a developer PATH at runtime.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import urllib.request

from build_parallelism import msbuild_arguments

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["opencolorio"]
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent / ".vecto-sdk-cache"))
PREFIX = CACHE / "installed/color/ocio-2.5.2-msvc-x64-shared-release"
BUILD = CACHE / "build/color/ocio-2.5.2-msvc-x64-shared-release"


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def acquire(name, entry, offline):
    archive = CACHE / "archives/color" / (name + "-" + entry["commit"] + ".tar.gz")
    if not archive.exists():
        if offline:
            raise RuntimeError("Missing offline source archive: " + str(archive))
        archive.parent.mkdir(parents=True, exist_ok=True)
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(entry["source_url"], temporary)
        if digest(temporary) != entry["sha256"]:
            raise RuntimeError("Source checksum mismatch: " + name)
        temporary.replace(archive)
    if digest(archive) != entry["sha256"]:
        raise RuntimeError("Source checksum mismatch: " + name)
    destination = CACHE / "sources/color" / name
    with tarfile.open(archive) as tar:
        members = tar.getmembers()
        top = members[0].name.split("/")[0]
        # Sources are never patched except pystring's missing CMakeLists.txt.
        # Re-extraction restores zlib's configure-time zconf.h rename safely.
        destination.mkdir(parents=True, exist_ok=True)
        tar.extractall(destination, filter="data")
        source = destination / top
        for member in members:
            if member.isfile():
                path = destination / member.name
                if not path.resolve().is_relative_to(destination.resolve()):
                    raise RuntimeError("Source path escaped cache")
                if path.read_bytes() != tar.extractfile(member).read():
                    raise RuntimeError("Extracted source differs: " + member.name)
    return source


def build(name, source, options, shared=False):
    parallel = msbuild_arguments()
    arguments = ["cmake", "-S", str(source), "-B", str(BUILD / name),
                 "-G", "Visual Studio 18 2026", "-A", "x64",
                 "-T", "v145,version=14.51.36231", "-DCMAKE_BUILD_TYPE=Release",
                 "-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
                 "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL",
                 "-DCMAKE_INSTALL_PREFIX=" + str(PREFIX),
                 "-DCMAKE_PREFIX_PATH=" + str(PREFIX),
                 "-DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF",
                 "-DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF",
                 "-DBUILD_SHARED_LIBS=" + ("ON" if shared else "OFF"),
                 "-DBUILD_TESTING=OFF"]
    arguments += ["-D" + key + "=" + str(value) for key, value in options.items()]
    subprocess.run(arguments, check=True)
    subprocess.run(["cmake", "--build", str(BUILD / name), "--config", "Release",
                    "--target", "install", *parallel], check=True)


def check(prefix=PREFIX):
    path = prefix / "vecto-color-sdk.json"
    if not path.exists():
        raise RuntimeError("OCIO SDK receipt missing; run setup_ocio.py --build")
    receipt = json.loads(path.read_text())
    if receipt["lock"] != LOCK:
        raise RuntimeError("OCIO SDK dependency identity changed")
    required = {"bin/OpenColorIO_2_5.dll", "lib/OpenColorIO.lib",
                "include/OpenColorIO/OpenColorIO.h",
                "lib/cmake/OpenColorIO/OpenColorIOConfig.cmake",
                "licenses/ocio-LICENSE", "licenses/expat-COPYING",
                "licenses/Imath-LICENSE.md", "licenses/minizip-ng-LICENSE",
                "licenses/pystring-LICENSE", "licenses/yaml-cpp-LICENSE", "licenses/zlib-LICENSE"}
    if not required.issubset(receipt["files"]):
        raise RuntimeError("OCIO SDK receipt lacks required runtime, headers or license notices")
    for relative, expected in receipt["files"].items():
        candidate = (prefix / relative).resolve()
        if not candidate.is_relative_to(prefix.resolve()) or not candidate.is_file():
            raise RuntimeError("OCIO SDK file missing: " + relative)
        if digest(candidate) != expected:
            raise RuntimeError("OCIO SDK file changed: " + relative)
    print("Pinned OCIO SDK and full recorded install verified")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--prefix", type=Path, default=PREFIX, help="Read-only receipt check override")
    args = parser.parse_args()
    if args.check or not args.build:
        check(args.prefix)
        return
    if os.name != "nt":
        raise RuntimeError("This SDK build recipe has only the recorded Windows MSVC lane")
    sources = {name: acquire(name, entry, args.offline)
               for name, entry in LOCK["dependencies"].items()}
    ocio = acquire("ocio", LOCK, args.offline)
    build("zlib", sources["zlib"], {"ZLIB_BUILD_EXAMPLES": "OFF"})
    build("expat", sources["expat"] / "expat", {
        "EXPAT_BUILD_DOCS": "OFF", "EXPAT_BUILD_EXAMPLES": "OFF",
        "EXPAT_BUILD_TESTS": "OFF", "EXPAT_BUILD_TOOLS": "OFF", "EXPAT_SHARED_LIBS": "OFF"})
    build("yaml-cpp", sources["yaml-cpp"], {
        "YAML_CPP_BUILD_TESTS": "OFF", "YAML_CPP_BUILD_TOOLS": "OFF", "YAML_CPP_BUILD_CONTRIB": "OFF"})
    shutil.copyfile(ocio / "share/cmake/projects/Buildpystring.cmake",
                    sources["pystring"] / "CMakeLists.txt")
    build("pystring", sources["pystring"], {})
    build("Imath", sources["Imath"], {"IMATH_BUILD_TESTS": "OFF", "PYTHON": "OFF"})
    options = {"MZ_" + key: "OFF" for key in [
        "OPENSSL", "LIBBSD", "BUILD_TESTS", "COMPAT", "BZIP2", "LZMA", "LIBCOMP",
        "ZSTD", "PKCRYPT", "WZAES", "SIGNING", "ICONV", "FETCH_LIBS", "FORCE_FETCH_LIBS"]}
    options.update({"MZ_ZLIB": "ON", "ZLIB_LIBRARY": str(PREFIX / "lib/zlibstatic.lib"),
                    "ZLIB_INCLUDE_DIR": str(PREFIX / "include")})
    build("minizip-ng", sources["minizip-ng"], options)
    options = {key: "ON" if value else "OFF" for key, value in LOCK["build_options"].items()}
    options.update({"OCIO_INSTALL_EXT_PACKAGES": "NONE", "ZLIB_USE_STATIC_LIBS": "ON"})
    build("ocio", ocio, options, shared=True)
    notices = PREFIX / "licenses"
    notices.mkdir(exist_ok=True)
    for name, source in {**sources, "ocio": ocio}.items():
        candidates = [p for p in source.iterdir() if p.is_file() and
                      (p.name.lower().startswith("license") or p.name == "COPYING")]
        if name == "zlib":
            candidates.append(source / "README")
        if not candidates:
            raise RuntimeError("Missing upstream license: " + name)
        for candidate in candidates:
            shutil.copyfile(candidate, notices / (name + "-" + candidate.name))
    receipt = {"lock": LOCK, "files": {str(p.relative_to(PREFIX)).replace("\\", "/"): digest(p)
                for p in PREFIX.rglob("*") if p.is_file() and p.name != "vecto-color-sdk.json"}}
    (PREFIX / "vecto-color-sdk.json").write_text(json.dumps(receipt, indent=2) + "\n")
    check()


if __name__ == "__main__":
    main()
