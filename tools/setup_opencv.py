"""Provision the optional, pinned, minimal static motion-analysis SDK explicitly."""
import argparse
import json
import os
import re
from pathlib import Path
import platform
import shutil
import subprocess
import tarfile
import urllib.request

from build_parallelism import msbuild_arguments
import linux_sdk
from linux_sdk import digest

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["opencv"]
LINUX = platform.system() == "Linux"
PLATFORM = "linux-x64" if LINUX else "msvc-x64"
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent /
                           (".vecto-sdk-cache-linux-x64" if LINUX else ".vecto-sdk-cache")))
LANE = f'opencv-{LOCK["version"]}-{PLATFORM}-static-release'
PREFIX = CACHE / "installed/opencv" / LANE
COLOR = CACHE / "installed/color" / f'ocio-2.5.2-{PLATFORM}-shared-release'
RECEIPT = "vecto-opencv-sdk.json"


# Windows: OpenCV is a /MT static library whose CMake export names its zlib, so it must
# be the /MT copy (tools/setup_image_static_windows.py), not OCIO's /MD zlibstatic.
ZLIB_ROOT = COLOR if LINUX else CACHE / "installed/image/oiio-3.1.17.0-msvc-x64-mt-static-direct"


def zlib_paths():
    return (ZLIB_ROOT / ("lib/libz.a" if LINUX else "lib/zlibstatic.lib"),
            ZLIB_ROOT / "include/zlib.h", ZLIB_ROOT / "include/zconf.h")


def zlib_identity():
    return {str(p): digest(p) for p in zlib_paths()}


def file_stamp(path):
    stat = path.stat()
    return [stat.st_size, stat.st_mtime_ns]


def stamps(prefix):
    return {p.relative_to(prefix).as_posix(): file_stamp(p)
            for p in sorted(prefix.rglob("*")) if p.is_file() and p.name != RECEIPT}


def guard_prefix(prefix):
    resolved = prefix.resolve()
    owned_root = (CACHE / "installed/opencv").resolve()
    owned = resolved != owned_root and resolved.is_relative_to(owned_root)
    receipt = resolved / RECEIPT
    if not owned and receipt.is_file() and resolved != resolved.parent:
        data = json.loads(receipt.read_text())
        owned = data.get("platform") == PLATFORM and data.get("lock", {}).get("version") == LOCK["version"]
    if not owned:
        raise RuntimeError("Refusing to replace an unowned OpenCV prefix: " + str(prefix))


def inventory(prefix):
    return {p.relative_to(prefix).as_posix(): digest(p)
            for p in sorted(prefix.rglob("*")) if p.is_file() and p.name != RECEIPT}


def build_options(prefix):
    off = "BUILD_SHARED_LIBS BUILD_TESTS BUILD_PERF_TESTS BUILD_EXAMPLES BUILD_opencv_apps BUILD_JAVA BUILD_opencv_python2 BUILD_opencv_python3 BUILD_ZLIB WITH_ADE WITH_IPP WITH_ITT WITH_OPENCL WITH_CUDA WITH_TBB WITH_OPENMP WITH_PTHREADS_PF ENABLE_PLUGINS PARALLEL_ENABLE_PLUGINS WITH_EIGEN WITH_LAPACK WITH_FFMPEG WITH_GSTREAMER WITH_GTK WITH_QT WITH_V4L WITH_OPENEXR WITH_JASPER WITH_JPEG WITH_PNG WITH_TIFF WITH_WEBP WITH_OPENJPEG WITH_AVIF WITH_PROTOBUF".split()
    options = {name: "OFF" for name in off}
    options.update({"BUILD_LIST": ",".join(LOCK["modules"]), "CMAKE_BUILD_TYPE": "Release",
                    "CMAKE_POSITION_INDEPENDENT_CODE": "ON", "CMAKE_INSTALL_PREFIX": str(prefix),
                    "CMAKE_INSTALL_LIBDIR": "lib", "OPENCV_FORCE_3RDPARTY_BUILD": "OFF",
                    "ZLIB_LIBRARY": zlib_paths()[0].as_posix(), "ZLIB_INCLUDE_DIR": (ZLIB_ROOT / "include").as_posix(),
                    "CMAKE_FIND_USE_PACKAGE_REGISTRY": "OFF",
                    "CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY": "OFF"})
    if LINUX:
        options.update({"CMAKE_C_FLAGS": linux_sdk.PATH_MAP, "CMAKE_CXX_FLAGS": linux_sdk.PATH_MAP})
    return options


def check(prefix, quick=False):
    data = json.loads((prefix / RECEIPT).read_text())
    if (data["lock"] != LOCK or data["platform"] != PLATFORM or
            data["options"] != build_options(prefix)):
        raise RuntimeError("OpenCV SDK provenance/files or reused zlib differ from receipt")
    if quick:
        if data.get("file_stamps") != stamps(prefix) or data.get("zlib_stamps") != {str(p): file_stamp(p) for p in zlib_paths()}:
            raise RuntimeError("OpenCV SDK files changed; run tools/setup_opencv.py --check")
    else:
        if data["zlib"] != zlib_identity() or data["files"] != inventory(prefix):
            raise RuntimeError("OpenCV SDK content differs from receipt")
        data["file_stamps"] = stamps(prefix)
        data["zlib_stamps"] = {str(p): file_stamp(p) for p in zlib_paths()}
        (prefix / RECEIPT).write_text(json.dumps(data, indent=2) + "\n")
    required = {"licenses/opencv/LICENSE", "include/opencv4/opencv2/core.hpp"} if LINUX else {
        "licenses/opencv/LICENSE", "include/opencv2/core.hpp"}
    if not required.issubset(data["files"]):
        raise RuntimeError("OpenCV SDK is missing its headers or license")
    if not any(p.endswith("OpenCVConfig.cmake") for p in data["files"]):
        raise RuntimeError("OpenCV SDK has no CMake config")
    for module in LOCK["modules"]:
        if not any(("opencv_" + module) in p and p.endswith((".a", ".lib")) for p in data["files"]):
            raise RuntimeError("Missing OpenCV static module: " + module)


def acquire(offline):
    archive = CACHE / "archives/opencv" / f'opencv-{LOCK["version"]}.tar.gz'
    if not archive.exists():
        if offline:
            raise RuntimeError("Missing offline source: " + str(archive))
        archive.parent.mkdir(parents=True, exist_ok=True)
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(LOCK["source_url"], temporary)
        if digest(temporary) != LOCK["sha256"]:
            raise RuntimeError("OpenCV source checksum mismatch")
        temporary.replace(archive)
    if digest(archive) != LOCK["sha256"]:
        raise RuntimeError("OpenCV source checksum mismatch")
    destination = CACHE / "sources/opencv"
    destination.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive) as tar:
        members = tar.getmembers()
        tar.extractall(destination, filter="data")
        return destination / members[0].name.split("/")[0]


def remove_local_paths(summary):
    """Drop this computer's folders from the build summary that OpenCV compiles into the library."""
    lines = summary.read_text(encoding="utf-8").splitlines(keepends=True)
    local = [str(path) for path in (Path.home(), ROOT, CACHE)]
    local = [path.replace("\\", "/").lower() for path in local]
    kept = [line for line in lines
            if not any(path in re.sub(r"\\+", "/", line).lower() for path in local)]
    summary.write_text("".join(kept), encoding="utf-8")


def build(prefix, offline):
    guard_prefix(prefix)
    if LINUX:
        import setup_color_linux as color
    else:
        import setup_ocio as color
    color.check(COLOR)
    reused_zlib = zlib_identity()
    source = acquire(offline)
    options = build_options(prefix)
    directory = CACHE / "build/opencv" / LANE
    # A receipt must describe only this recipe, never files left by a prior install.
    shutil.rmtree(prefix, ignore_errors=True)
    shutil.rmtree(directory, ignore_errors=True)
    generator = ["-G", "Ninja"] if LINUX else ["-G", "Visual Studio 18 2026", "-A", "x64",
        "-T", "v145,version=14.51.36231", "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded", "-DBUILD_WITH_STATIC_CRT=ON"]
    subprocess.run(["cmake", "-S", str(source), "-B", str(directory), *generator,
                    *(f"-D{k}={v}" for k, v in options.items())], check=True)
    remove_local_paths(directory / "modules/core/version_string.inc")
    if LINUX:
        # Core searches these folders for sample data, which Vecto never uses.
        data_paths = directory / "opencv_data_config.hpp"
        data_paths.write_text(data_paths.read_text().replace(str(CACHE), linux_sdk.NEUTRAL_CACHE))
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be positive")
    parallel = ["--parallel", jobs] if LINUX else msbuild_arguments()
    subprocess.run(["cmake", "--build", str(directory), "--config", "Release",
                    "--target", "install", *parallel], check=True)
    licenses = prefix / "licenses/opencv"
    licenses.mkdir(parents=True, exist_ok=True)
    notices = ["LICENSE", "modules/core/3rdparty/SoftFloat/COPYING.txt",
               "modules/features2d/3rdparty/mscr/chi_table_LICENSE.txt",
               "modules/flann/include/opencv2/flann/general.h"]
    for index, name in enumerate(notices):
        shutil.copy2(source / name, licenses / ("LICENSE" if index == 0 else f"{index}-{Path(name).name}"))
    # Notices must describe the zlib actually linked, not OpenCV's disabled bundled copy.
    reused_notices = sorted((COLOR / "licenses").glob("zlib-*"))
    if not reused_notices:
        raise RuntimeError("The reused zlib has no verified license notices")
    for notice in reused_notices:
        shutil.copy2(notice, licenses / notice.name)
    # Retain attribution headers for all selected modules, including bundled FLANN
    # contributions whose notices are embedded in source rather than LICENSE files.
    attributions = set()
    for module in LOCK["modules"]:
        for path in (source / "modules" / module).rglob("*"):
            if path.suffix not in (".hpp", ".h", ".cpp", ".c"):
                continue
            content = path.read_text(errors="replace")
            first = content.lstrip()
            if first.startswith("/*") and "*/" in first:
                notice = first[:first.index("*/") + 2]
                if "copyright" in notice.lower() or "license" in notice.lower():
                    attributions.add(notice)
    (licenses / "source-attributions.txt").write_text("\n\n".join(sorted(attributions)) + "\n")
    (prefix / RECEIPT).write_text(json.dumps({"lock": LOCK, "platform": PLATFORM,
        "options": options, "zlib": reused_zlib, "files": inventory(prefix)}, indent=2) + "\n")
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
        raise RuntimeError("The OpenCV SDK recipe supports Linux/Windows x64")
    if args.build:
        build(args.prefix, args.offline)
    else:
        check(args.prefix, quick=args.quick_check)
    print("OpenCV motion-analysis SDK verified")
