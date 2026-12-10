"""Build/check IMAGE-001's locked Windows SDK. Default is read-only verification.

No package manager, implicit dependency downloads, system installation, or second
OCIO build. Source archives and a hashed SDK receipt support offline rebuilding.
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

import setup_ocio
from build_parallelism import msbuild_arguments

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["openimageio"]
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent / ".vecto-sdk-cache"))
LANE = "oiio-3.1.17.0-msvc-x64-shared-release"
PREFIX = CACHE / "installed/image" / LANE
BUILD = CACHE / "build/image" / LANE
OCIO = setup_ocio.PREFIX


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def acquire(name, entry, offline):
    archive = CACHE / "archives/image" / f'{name}-{entry["commit"]}.tar.gz'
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
    destination = CACHE / "sources/image" / name
    with tarfile.open(archive) as tar:
        members = tar.getmembers()
        top = members[0].name.split("/")[0]
        destination.mkdir(parents=True, exist_ok=True)
        tar.extractall(destination, filter="data")
        for member in members:
            if member.isfile():
                path = (destination / member.name).resolve()
                if not path.is_relative_to(destination.resolve()):
                    raise RuntimeError("Source escaped cache")
                if path.read_bytes() != tar.extractfile(member).read():
                    raise RuntimeError("Source differs from archive: " + member.name)
    return destination / top


def build(name, source, options, shared=False):
    parallel = msbuild_arguments()
    arguments = ["cmake", "-S", str(source), "-B", str(BUILD / name),
                 "-G", "Visual Studio 18 2026", "-A", "x64",
                 "-T", "v145,version=14.51.36231",
                 "-DCMAKE_BUILD_TYPE=Release",
                 "-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
                 "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL",
                 "-DCMAKE_INSTALL_PREFIX=" + str(PREFIX),
                 "-DCMAKE_PREFIX_PATH=" + str(PREFIX) + ";" + str(OCIO),
                 "-DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF",
                 "-DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF",
                 "-DFETCHCONTENT_FULLY_DISCONNECTED=ON",
                 "-DBUILD_SHARED_LIBS=" + ("ON" if shared else "OFF"),
                 "-DBUILD_TESTING=OFF"]
    arguments += ["-D" + key + "=" + ("ON" if value is True else
                  "OFF" if value is False else value.as_posix() if isinstance(value, Path)
                  else str(value)) for key, value in options.items()]
    subprocess.run(arguments, check=True)
    subprocess.run(["cmake", "--build", str(BUILD / name), "--config", "Release",
                    "--target", "install", *parallel], check=True)


def check(prefix=PREFIX):
    setup_ocio.check(OCIO)
    path = prefix / "vecto-image-sdk.json"
    if not path.exists():
        raise RuntimeError("OIIO SDK receipt missing; run setup_oiio.py --build")
    receipt = json.loads(path.read_text())
    if receipt["lock"] != LOCK or receipt["recipe_sha256"] != digest(Path(__file__)):
        raise RuntimeError("OIIO SDK dependency/recipe identity changed")
    if receipt["ocio_receipt_sha256"] != digest(OCIO / "vecto-color-sdk.json"):
        raise RuntimeError("OIIO's shared OCIO closure changed")
    required = {"bin/OpenImageIO.dll", "bin/OpenImageIO_Util.dll",
                "lib/OpenImageIO.lib", "include/OpenImageIO/imageio.h",
                "lib/cmake/OpenImageIO/OpenImageIOConfig.cmake",
                "licenses/openimageio-LICENSE.md", "licenses/png-LICENSE",
                "licenses/jpeg-LICENSE.md", "licenses/jpeg-README.ijg",
                "licenses/openexr-LICENSE.md", "licenses/fmt-LICENSE",
                "licenses/robinmap-LICENSE", "licenses/openimageio-THIRD-PARTY.md",
                "licenses/tiff-LICENSE.md", "licenses/webp-COPYING", "licenses/openjpeg-LICENSE",
                "licenses/openexr-vendored/external/deflate/COPYING",
                "licenses/openexr-vendored/external/OpenJPH/LICENSE"}
    if not required.issubset(receipt["files"]):
        raise RuntimeError("OIIO receipt lacks required library/headers/notices")
    actual = {p.relative_to(prefix).as_posix() for p in prefix.rglob("*")
              if p.is_file() and p != path}
    if actual != set(receipt["files"]):
        raise RuntimeError("OIIO install inventory changed")
    for relative, expected in receipt["files"].items():
        candidate = (prefix / relative).resolve()
        if not candidate.is_relative_to(prefix.resolve()) or not candidate.is_file():
            raise RuntimeError("OIIO SDK file missing: " + relative)
        if digest(candidate) != expected:
            raise RuntimeError("OIIO SDK file changed: " + relative)
    print("Pinned OIIO SDK and shared OCIO closure verified")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--prefix", type=Path, default=PREFIX,
                        help="Read-only receipt verification override")
    args = parser.parse_args()
    if args.check or not args.build:
        check(args.prefix)
        return
    setup_ocio.check(OCIO)
    entries = {**LOCK["dependencies"], "openimageio": LOCK}
    sources = {name: acquire(name, entry, args.offline) for name, entry in entries.items()}
    zlib = {"ZLIB_LIBRARY": OCIO / "lib/zlibstatic.lib", "ZLIB_INCLUDE_DIR": OCIO / "include"}
    build("png", sources["png"], {**zlib, "PNG_SHARED": False, "PNG_STATIC": True,
          "PNG_TESTS": False, "PNG_TOOLS": False, "PNG_EXECUTABLES": False})
    build("jpeg", sources["jpeg"], {"ENABLE_SHARED": False, "ENABLE_STATIC": True,
          "WITH_TURBOJPEG": False, "WITH_TOOLS": False, "WITH_TESTS": False,
          "WITH_SIMD": False, "WITH_JPEG8": True, "CMAKE_INSTALL_LIBDIR": "lib"})
    build("fmt", sources["fmt"], {"FMT_DOC": False, "FMT_TEST": False})
    build("robinmap", sources["robinmap"], {"TSL_ROBIN_MAP_BUILD_TESTS": False})
    build("openexr", sources["openexr"], {"OPENEXR_FORCE_INTERNAL_DEFLATE": True,
          "OPENEXR_BUILD_TOOLS": False, "OPENEXR_BUILD_EXAMPLES": False,
          "OPENEXR_BUILD_PYTHON": False, "OPENEXR_INSTALL_TOOLS": False,
          "OPENEXR_INSTALL_DOCS": False, "OPENEXR_BUILD_WEBSITE": False,
          "Imath_DIR": OCIO / "lib/cmake/Imath"})
    options = {**LOCK["build_options"], **zlib,
               "OpenColorIO_DIR": OCIO / "lib/cmake/OpenColorIO",
               "Imath_DIR": OCIO / "lib/cmake/Imath",
               "STOP_ON_WARNING": False}
    build("tiff", sources["tiff"], {**zlib, "tiff-tools": False,
          "tiff-tests": False, "tiff-contrib": False, "tiff-docs": False,
          "libdeflate": False, "lzma": False, "zstd": False, "webp": False,
          "jbig": False, "lerc": False,
          "JPEG_LIBRARY": PREFIX / "lib/jpeg-static.lib", "JPEG_INCLUDE_DIR": PREFIX / "include"})
    build("webp", sources["webp"], {"WEBP_BUILD_ANIM_UTILS": False,
          "WEBP_BUILD_CWEBP": False, "WEBP_BUILD_DWEBP": False,
          "WEBP_BUILD_GIF2WEBP": False, "WEBP_BUILD_IMG2WEBP": False,
          "WEBP_BUILD_VWEBP": False, "WEBP_BUILD_WEBPINFO": False,
          "WEBP_BUILD_EXTRAS": False, "WEBP_BUILD_WEBPMUX": False})
    build("openjpeg", sources["openjpeg"], {"BUILD_CODEC": False})
    # Product scope: CG defaults and built-in game formats; the owner excluded
    # exotic SDKs. Do not accidentally find unpinned optional system packages.
    for name in ["libuhdr", "libdeflate", "JXL", "Freetype", "OpenCV", "TBB",
                 "DCMTK", "FFmpeg", "GIF", "Libheif", "LibRaw",
                 "openjph", "OpenVDB", "Ptex", "R3DSDK", "Nuke", "CUDA"]:
        options["USE_" + name] = False
    options.update({"USE_OpenJPEG": True, "USE_WebP": True})
    for directory in (sources["openimageio"] / "src").glob("*.imageio"):
        options["ENABLE_" + directory.stem] = True
    build("openimageio", sources["openimageio"], options, shared=True)
    licenses = PREFIX / "licenses"
    licenses.mkdir(parents=True, exist_ok=True)
    for name, source in sources.items():
        for pattern in ("LICENSE*", "NOTICE*", "COPYING*", "README.ijg", "THIRD-PARTY.md", "PATENTS"):
            for notice in source.glob(pattern):
                if notice.is_file():
                    shutil.copy2(notice, licenses / (name + "-" + notice.name))
    # OpenEXR bundles support code; retain its third-party notices as well.
    for relative in ("external/deflate/COPYING", "external/OpenJPH/LICENSE"):
        notice = sources["openexr"] / relative
        destination = licenses / "openexr-vendored" / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(notice, destination)
    receipt = {"lock": LOCK, "recipe_sha256": digest(Path(__file__)),
               "ocio_receipt_sha256": digest(OCIO / "vecto-color-sdk.json"),
               "build_options": {k: str(v) for k, v in options.items()},
               "files": {p.relative_to(PREFIX).as_posix(): digest(p)
                         for p in sorted(PREFIX.rglob("*")) if p.is_file()
                         and p.name != "vecto-image-sdk.json"}}
    (PREFIX / "vecto-image-sdk.json").write_text(json.dumps(receipt, indent=2) + "\n")
    check()


if __name__ == "__main__":
    main()
