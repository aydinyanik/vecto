"""Build the locked Qt base libraries and Wayland client for Linux without touching the Windows SDK."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tarfile
import urllib.request

import linux_sdk

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["qt"]
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent / ".vecto-sdk-cache-linux-x64"))
PREFIX = CACHE / "installed/qt/6.8.4/linux-x64-shared-release"
BUILD = CACHE / "build/qt/6.8.4/linux-x64-shared-release"
WAYLAND_BUILD = CACHE / "build/qt/6.8.4/linux-x64-shared-release-qtwayland"
# Keep the build folder out of shipped libraries (assert __FILE__ strings).
PATH_FLAGS = ("-DCMAKE_C_FLAGS=" + linux_sdk.PATH_MAP, "-DCMAKE_CXX_FLAGS=" + linux_sdk.PATH_MAP)
MODULES = ("qtbase", "qtwayland", "LICENSES")
WAYLAND_PATCHES = tuple(ROOT / "tools/patches" / name for name in (
    "qtwayland-tablet-global-position.patch", "qtwayland-window-cursor.patch",
    "qtwayland-native-child-flush.patch"))


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def patches_digest():
    return hashlib.sha256("".join(digest(p) for p in WAYLAND_PATCHES).encode()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-archive", type=Path)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        parser.error("This recipe requires Linux x86-64; Windows recipes are unchanged")
    receipt = PREFIX / "vecto-qt-sdk.json"
    if args.check:
        data = json.loads(receipt.read_text())
        if data["source_sha256"] != LOCK["sha256"]:
            raise RuntimeError("Qt source identity differs from the dependency lock")
        if data.get("qtwayland_patch_sha256") != patches_digest():
            raise RuntimeError("Qt Wayland patches differ from the installed SDK")
        for relative, expected in data["files"].items():
            if digest(PREFIX / relative) != expected:
                raise RuntimeError("Qt install changed: " + relative)
        print("Pinned Linux Qt SDK verified")
        return
    archive = args.source_archive or CACHE / "archives/qt/qt-6.8.4.tar.xz"
    if not archive.is_file():
        if args.source_archive:
            raise FileNotFoundError(archive)
        archive.parent.mkdir(parents=True, exist_ok=True)
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(LOCK["source_url"], temporary)
        if digest(temporary) != LOCK["sha256"]:
            raise RuntimeError("Qt archive checksum mismatch")
        temporary.replace(archive)
    if digest(archive) != LOCK["sha256"]:
        raise RuntimeError("Qt archive checksum mismatch")
    sources = CACHE / "sources/qt/6.8.4"
    source = sources / "qt-everywhere-src-6.8.4"
    missing = [m for m in MODULES if not (source / m).is_dir()]
    if missing:
        sources.mkdir(parents=True, exist_ok=True)
        with tarfile.open(archive) as tar:
            members = [m for m in tar.getmembers()
                       if len(Path(m.name).parts) > 1 and Path(m.name).parts[1] in missing]
            tar.extractall(sources, members=members, filter="data")
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be a positive job count")
    if not (PREFIX / "lib/cmake/Qt6Gui").is_dir():
        BUILD.mkdir(parents=True, exist_ok=True)
        subprocess.run([str(source / "qtbase/configure"), "-prefix", str(PREFIX),
                        "-opensource", "-confirm-license", "-release", "-shared",
                        "-nomake", "examples", "-nomake", "tests", "--",
                        "-DCMAKE_INSTALL_LIBDIR=lib", *PATH_FLAGS], cwd=BUILD, check=True)
        subprocess.run(["cmake", "--build", str(BUILD), "--parallel", jobs], check=True)
        subprocess.run(["cmake", "--install", str(BUILD)], check=True)
    # Native Wayland sessions need the client platform plugin for HDR surfaces.
    wayland_source = source / "qtwayland"
    for wayland_patch in WAYLAND_PATCHES:
        patch = ["patch", "-p1", "--force", "--input", str(wayland_patch)]
        if subprocess.run([*patch, "--dry-run"], cwd=wayland_source, capture_output=True).returncode == 0:
            subprocess.run(patch, cwd=wayland_source, check=True)
        elif subprocess.run([*patch, "--reverse", "--dry-run"], cwd=wayland_source,
                            capture_output=True).returncode != 0:
            raise RuntimeError(wayland_patch.name + " neither applies nor is already applied")
    WAYLAND_BUILD.mkdir(parents=True, exist_ok=True)
    subprocess.run([str(PREFIX / "bin/qt-configure-module"), str(source / "qtwayland"),
                    "--", "-DFEATURE_wayland_server=OFF", "-DFEATURE_wayland_client=ON",
                    *PATH_FLAGS],
                   cwd=WAYLAND_BUILD, check=True)
    subprocess.run(["cmake", "--build", str(WAYLAND_BUILD), "--parallel", jobs], check=True)
    subprocess.run(["cmake", "--install", str(WAYLAND_BUILD)], check=True)
    shutil.copytree(source / "qtbase/LICENSES", PREFIX / "LICENSES", dirs_exist_ok=True)
    data = {"source_sha256": LOCK["sha256"], "platform": "linux-x64",
            "qtwayland_patch_sha256": patches_digest(),
            "files": {p.relative_to(PREFIX).as_posix(): digest(p)
                      for p in sorted(PREFIX.rglob("*"))
                      if p.is_file() and p != receipt}}
    receipt.write_text(json.dumps(data, indent=2) + "\n")
    print("Locked Qt 6.8.4 and Wayland client built and installed for Linux")


if __name__ == "__main__":
    main()
