"""Build/check the locked OCIO closure for Linux; preserve the MSVC recipe."""
import argparse
from pathlib import Path
import shutil

import linux_sdk as sdk
import setup_ocio as source_sdk

source_sdk.CACHE = sdk.CACHE
LOCK = source_sdk.LOCK
PREFIX = sdk.CACHE / "installed/color/ocio-2.5.2-linux-x64-shared-release"
BUILD = sdk.CACHE / "build/color/ocio-2.5.2-linux-x64-shared-release"


def check(prefix=PREFIX):
    sdk.check_receipt(prefix, "vecto-color-sdk.json", LOCK, (
        "lib/libOpenColorIO.so", "include/OpenColorIO/OpenColorIO.h",
        "lib/cmake/OpenColorIO/OpenColorIOConfig.cmake", "licenses/ocio-LICENSE"))
    print("Pinned Linux OCIO SDK verified")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--prefix", type=Path, default=PREFIX)
    args = parser.parse_args()
    sdk.require_linux()
    if args.check or not args.build:
        check(args.prefix)
        return
    sources = {name: source_sdk.acquire(name, entry, args.offline)
               for name, entry in LOCK["dependencies"].items()}
    ocio = source_sdk.acquire("ocio", LOCK, args.offline)

    def build(name, options, shared=False, source=None):
        sdk.build(source or sources[name], BUILD / name, PREFIX, options, shared=shared)

    build("zlib", {"ZLIB_BUILD_EXAMPLES": False})
    build("expat", {"EXPAT_BUILD_DOCS": False, "EXPAT_BUILD_EXAMPLES": False,
          "EXPAT_BUILD_TESTS": False, "EXPAT_BUILD_TOOLS": False,
          "EXPAT_SHARED_LIBS": False}, source=sources["expat"] / "expat")
    build("yaml-cpp", {"YAML_CPP_BUILD_TESTS": False, "YAML_CPP_BUILD_TOOLS": False,
                      "YAML_CPP_BUILD_CONTRIB": False})
    shutil.copyfile(ocio / "share/cmake/projects/Buildpystring.cmake",
                    sources["pystring"] / "CMakeLists.txt")
    build("pystring", {})
    build("Imath", {"IMATH_BUILD_TESTS": False, "PYTHON": False})
    options = {"MZ_" + key: False for key in (
        "OPENSSL", "LIBBSD", "BUILD_TESTS", "COMPAT", "BZIP2", "LZMA", "LIBCOMP",
        "ZSTD", "PKCRYPT", "WZAES", "SIGNING", "ICONV", "FETCH_LIBS", "FORCE_FETCH_LIBS")}
    options.update(MZ_ZLIB=True, ZLIB_LIBRARY=PREFIX / "lib/libz.a",
                   ZLIB_INCLUDE_DIR=PREFIX / "include")
    build("minizip-ng", options)
    build("ocio", {**LOCK["build_options"], "OCIO_INSTALL_EXT_PACKAGES": "NONE",
                   "ZLIB_USE_STATIC_LIBS": True}, shared=True, source=ocio)
    notices = PREFIX / "licenses"
    notices.mkdir(exist_ok=True)
    for name, source in {**sources, "ocio": ocio}.items():
        candidates = [p for p in source.iterdir() if p.is_file()
                      and (p.name.lower().startswith("license") or p.name == "COPYING")]
        if name == "zlib":
            candidates.append(source / "README")
        if not candidates:
            raise RuntimeError("Missing upstream license: " + name)
        for candidate in candidates:
            shutil.copyfile(candidate, notices / (name + "-" + candidate.name))
    sdk.write_receipt(PREFIX, "vecto-color-sdk.json", LOCK)
    check()


if __name__ == "__main__":
    main()
