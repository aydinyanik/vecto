"""Build/check the static /MT copies of libjpeg-turbo and OpenEXR Core that Vecto links
directly on Windows (cmake/image_io.cmake: ICC-005 CMYK JPEG samples, PASS-001 render
passes). The OIIO SDK itself stays a /MD DLL (tools/setup_oiio.py); Vecto's own code is
/MT, and MSVC refuses to mix the two runtimes in one link. Same locked, verified
source archives as the OIIO SDK; no new download."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess

import setup_ocio
import setup_oiio
from build_parallelism import msbuild_arguments

ROOT = setup_oiio.ROOT
LOCK = setup_oiio.LOCK
CACHE = setup_oiio.CACHE
LANE = "oiio-3.1.17.0-msvc-x64-mt-static-direct"
PREFIX = CACHE / "installed/image" / LANE
BUILD = CACHE / "build/image" / LANE
RECEIPT = "vecto-image-static-sdk.json"
# vecto_image_io inflates Photoshop ZIP channels with zlib directly; same locked
# source as the OCIO SDK's (setup_ocio.py), whose copy is /MD.
ZLIB_LOCK = setup_ocio.LOCK["dependencies"]["zlib"]
# Imath is a static library in the OCIO SDK (/MD). Alembic, OTIO and image I/O link it
# into Vecto directly, so they use this /MT copy of the same locked source instead.
IMATH_LOCK = setup_ocio.LOCK["dependencies"]["Imath"]
REQUIRED = ("lib/zlibstatic.lib", "include/zlib.h", "include/zconf.h",
            "lib/cmake/Imath/ImathConfig.cmake", "include/Imath/ImathConfig.h",
            "lib/jpeg-static.lib", "lib/cmake/libjpeg-turbo/libjpeg-turboConfig.cmake",
            "lib/cmake/OpenEXR/OpenEXRConfig.cmake", "include/OpenEXR/openexr.h")


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def inventory():
    return {p.relative_to(PREFIX).as_posix(): digest(p)
            for p in sorted(PREFIX.rglob("*")) if p.is_file() and p.name != RECEIPT}


def build(name, source, options, targets=("install",), install=True):
    arguments = ["cmake", "-S", str(source), "-B", str(BUILD / name),
                 "-G", "Visual Studio 18 2026", "-A", "x64", "-T", "v145,version=14.51.36231",
                 "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
                 "-DCMAKE_POLICY_DEFAULT_CMP0091=NEW",
                 "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
                 "-DCMAKE_INSTALL_PREFIX=" + PREFIX.as_posix(),
                 "-DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF",
                 "-DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF",
                 "-DFETCHCONTENT_FULLY_DISCONNECTED=ON",
                 "-DBUILD_SHARED_LIBS=OFF", "-DBUILD_TESTING=OFF"]
    arguments += ["-D" + key + "=" + ("ON" if value is True else "OFF" if value is False
                  else value.as_posix() if isinstance(value, Path) else str(value))
                  for key, value in options.items()]
    subprocess.run(arguments, check=True)
    subprocess.run(["cmake", "--build", str(BUILD / name), "--config", "Release",
                    "--target", *targets, *msbuild_arguments()], check=True)
    if install and "install" not in targets:
        subprocess.run(["cmake", "--install", str(BUILD / name), "--config", "Release"], check=True)


def check():
    data = json.loads((PREFIX / RECEIPT).read_text())
    if (data["lock"] != LOCK or data.get("zlib_lock") != ZLIB_LOCK or data.get("imath_lock") != IMATH_LOCK
            or data["recipe_sha256"] != digest(Path(__file__))):
        raise RuntimeError("Static image SDK dependency/recipe identity changed")
    if not set(REQUIRED).issubset(data["files"]) or inventory() != data["files"]:
        raise RuntimeError("Static image SDK files changed; rerun --build")
    print("Pinned static /MT libjpeg-turbo and OpenEXR Core verified")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    if platform.system() != "Windows":
        parser.error("This recipe is for Windows; Linux links its image SDK directly")
    if args.check or not args.build:
        check()
        return
    deps = LOCK["dependencies"]
    zlib = setup_ocio.acquire("zlib", ZLIB_LOCK, args.offline)
    build("zlib", zlib, {"ZLIB_BUILD_EXAMPLES": False}, targets=("zlibstatic",), install=False)
    for header, origin in (("zlib.h", zlib), ("zconf.h", BUILD / "zlib")):
        (PREFIX / "include").mkdir(parents=True, exist_ok=True)
        (PREFIX / "include" / header).write_bytes((origin / header).read_bytes())
    (PREFIX / "lib").mkdir(parents=True, exist_ok=True)
    (PREFIX / "lib/zlibstatic.lib").write_bytes((BUILD / "zlib/Release/zlibstatic.lib").read_bytes())
    imath = setup_ocio.acquire("Imath", IMATH_LOCK, args.offline)
    # Same options as the OCIO SDK's Imath (setup_ocio.py); only the runtime differs.
    build("Imath", imath, {"IMATH_BUILD_TESTS": "OFF", "PYTHON": "OFF"})
    jpeg = setup_oiio.acquire("jpeg", deps["jpeg"], args.offline)
    openexr = setup_oiio.acquire("openexr", deps["openexr"], args.offline)
    # Same options as the OIIO SDK's copies, only the runtime differs.
    build("jpeg", jpeg, {"ENABLE_SHARED": False, "ENABLE_STATIC": True,
          "WITH_TURBOJPEG": False, "WITH_TOOLS": False, "WITH_TESTS": False,
          "WITH_SIMD": False, "WITH_JPEG8": True, "CMAKE_INSTALL_LIBDIR": "lib"})
    build("openexr", openexr, {"OPENEXR_FORCE_INTERNAL_DEFLATE": True,
          "OPENEXR_BUILD_TOOLS": False, "OPENEXR_BUILD_EXAMPLES": False,
          "OPENEXR_BUILD_PYTHON": False, "OPENEXR_INSTALL_TOOLS": False,
          "OPENEXR_INSTALL_DOCS": False, "OPENEXR_BUILD_WEBSITE": False,
          "Imath_DIR": PREFIX / "lib/cmake/Imath"},
          # Libraries only: OpenEXR always adds its website example program, which
          # links the /MD Imath of the OCIO SDK and cannot link under /MT.
          targets=("OpenEXRCore", "OpenEXR", "OpenEXRUtil", "Iex", "IlmThread"))
    receipt = {"lock": LOCK, "zlib_lock": ZLIB_LOCK, "imath_lock": IMATH_LOCK,
               "recipe_sha256": digest(Path(__file__)),
               "runtime": "MultiThreaded", "files": inventory()}
    (PREFIX / RECEIPT).write_text(json.dumps(receipt, indent=2) + "\n")
    check()


if __name__ == "__main__":
    main()
