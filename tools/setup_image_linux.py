"""Build/check the pinned OIIO closure for Linux, reusing the Linux OCIO SDK."""
import argparse
from pathlib import Path
import shutil

import linux_sdk as sdk
import setup_color_linux as color_sdk
import setup_oiio as source_sdk

source_sdk.CACHE = sdk.CACHE
LOCK = source_sdk.LOCK
PREFIX = sdk.CACHE / "installed/image/oiio-3.1.17.0-linux-x64-shared-release"
BUILD = sdk.CACHE / "build/image/oiio-3.1.17.0-linux-x64-shared-release"
OCIO = color_sdk.PREFIX


def check(prefix=PREFIX):
    color_sdk.check()
    data = sdk.check_receipt(prefix, "vecto-image-sdk.json", LOCK, (
        "lib/libOpenImageIO.so", "lib/libOpenImageIO_Util.so",
        "include/OpenImageIO/imageio.h", "licenses/openimageio-LICENSE.md"))
    if data["ocio_receipt_sha256"] != sdk.digest(OCIO / "vecto-color-sdk.json"):
        raise RuntimeError("OIIO's Linux OCIO dependency changed")
    print("Pinned Linux OIIO SDK verified")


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
    color_sdk.check()
    sources = {name: source_sdk.acquire(name, entry, args.offline)
               for name, entry in {**LOCK["dependencies"], "openimageio": LOCK}.items()}

    def build(name, options, shared=False):
        sdk.build(sources[name], BUILD / name, PREFIX, options,
                  shared=shared, dependencies=(OCIO,))

    zlib = {"ZLIB_LIBRARY": OCIO / "lib/libz.a", "ZLIB_INCLUDE_DIR": OCIO / "include"}
    build("png", {**zlib, "PNG_SHARED": False, "PNG_STATIC": True,
          "PNG_TESTS": False, "PNG_TOOLS": False, "PNG_EXECUTABLES": False})
    build("jpeg", {"ENABLE_SHARED": False, "ENABLE_STATIC": True,
          "WITH_TURBOJPEG": False, "WITH_TOOLS": False, "WITH_TESTS": False,
          "WITH_SIMD": False, "WITH_JPEG8": True})
    build("fmt", {"FMT_DOC": False, "FMT_TEST": False})
    build("robinmap", {"TSL_ROBIN_MAP_BUILD_TESTS": False})
    build("openexr", {"OPENEXR_FORCE_INTERNAL_DEFLATE": True,
          "OPENEXR_BUILD_TOOLS": False, "OPENEXR_BUILD_EXAMPLES": False,
          "OPENEXR_BUILD_PYTHON": False, "OPENEXR_INSTALL_TOOLS": False,
          "OPENEXR_INSTALL_DOCS": False, "OPENEXR_BUILD_WEBSITE": False,
          "Imath_DIR": OCIO / "lib/cmake/Imath"})
    jpeg = {"JPEG_LIBRARY": PREFIX / "lib/libjpeg.a", "JPEG_INCLUDE_DIR": PREFIX / "include"}
    build("tiff", {**zlib, **jpeg, "tiff-tools": False, "tiff-tests": False,
          "tiff-contrib": False, "tiff-docs": False, "libdeflate": False,
          "lzma": False, "zstd": False, "webp": False, "jbig": False, "lerc": False})
    build("webp", {"WEBP_BUILD_ANIM_UTILS": False, "WEBP_BUILD_CWEBP": False,
          "WEBP_BUILD_DWEBP": False, "WEBP_BUILD_GIF2WEBP": False,
          "WEBP_BUILD_IMG2WEBP": False, "WEBP_BUILD_VWEBP": False,
          "WEBP_BUILD_WEBPINFO": False, "WEBP_BUILD_EXTRAS": False,
          "WEBP_BUILD_WEBPMUX": False})
    build("openjpeg", {"BUILD_CODEC": False})
    options = {**LOCK["build_options"], **zlib, **jpeg,
               "OpenColorIO_DIR": OCIO / "lib/cmake/OpenColorIO",
               "Imath_DIR": OCIO / "lib/cmake/Imath", "STOP_ON_WARNING": False,
               "USE_OpenJPEG": True, "USE_WebP": True}
    for name in ("libuhdr", "libdeflate", "JXL", "Freetype", "OpenCV", "TBB",
                 "DCMTK", "FFmpeg", "GIF", "Libheif", "LibRaw", "openjph",
                 "OpenVDB", "Ptex", "R3DSDK", "Nuke", "CUDA"):
        options["USE_" + name] = False
    for directory in (sources["openimageio"] / "src").glob("*.imageio"):
        options["ENABLE_" + directory.stem] = True
    build("openimageio", options, shared=True)
    licenses = PREFIX / "licenses"
    licenses.mkdir(parents=True, exist_ok=True)
    for name, source in sources.items():
        for pattern in ("LICENSE*", "NOTICE*", "COPYING*", "README.ijg", "THIRD-PARTY.md", "PATENTS"):
            for notice in source.glob(pattern):
                if notice.is_file():
                    shutil.copy2(notice, licenses / (name + "-" + notice.name))
    for relative in ("external/deflate/COPYING", "external/OpenJPH/LICENSE"):
        destination = licenses / "openexr-vendored" / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(sources["openexr"] / relative, destination)
    sdk.write_receipt(PREFIX, "vecto-image-sdk.json", LOCK,
                      ocio_receipt_sha256=sdk.digest(OCIO / "vecto-color-sdk.json"))
    check()


if __name__ == "__main__":
    main()
