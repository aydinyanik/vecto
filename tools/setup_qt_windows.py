"""Build the locked Qt base libraries (Core, Gui, Widgets, Test) for Windows x64 with MSVC."""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tarfile
import urllib.request

import setup_qt_linux as shared

ROOT = shared.ROOT
LOCK = shared.LOCK
PROVENANCE = LOCK["binary_provenance"]
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent / ".vecto-sdk-cache"))
PREFIX = CACHE / PROVENANCE["cache_relative_install_path"]
BUILD = CACHE / PROVENANCE["cache_relative_build_path"]
SOURCE = CACHE / PROVENANCE["cache_relative_source_path"]
MODULES = ("qtbase", "LICENSES")
VSWHERE = Path(os.environ.get("ProgramFiles(x86)", "C:/Program Files (x86)")) / \
    "Microsoft Visual Studio/Installer/vswhere.exe"


def vcvars():
    install = subprocess.check_output([str(VSWHERE), "-latest", "-products", "*", "-requires",
                                       "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                                       "-property", "installationPath"], text=True).strip()
    script = Path(install) / "VC/Auxiliary/Build/vcvars64.bat"
    if not script.is_file():
        raise FileNotFoundError(script)
    return script


def in_msvc(command, cwd):
    """Run a command line inside the locked MSVC toolset environment."""
    line = f'"{vcvars()}" -vcvars_ver={PROVENANCE["toolset"]} && {command}'
    subprocess.run(line, cwd=cwd, shell=True, check=True)


def fetch_source():
    archive = CACHE / "archives/qt/qt-6.8.4.tar.xz"
    if not archive.is_file():
        archive.parent.mkdir(parents=True, exist_ok=True)
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(LOCK["source_url"], temporary)
        if shared.digest(temporary) != LOCK["sha256"]:
            raise RuntimeError("Qt archive checksum mismatch")
        temporary.replace(archive)
    if shared.digest(archive) != LOCK["sha256"]:
        raise RuntimeError("Qt archive checksum mismatch")
    missing = [m for m in MODULES if not (SOURCE / m).is_dir()]
    if missing:
        SOURCE.parent.mkdir(parents=True, exist_ok=True)
        with tarfile.open(archive) as tar:
            members = [m for m in tar.getmembers()
                       if len(Path(m.name).parts) > 1 and Path(m.name).parts[1] in missing]
            tar.extractall(SOURCE.parent, members=members, filter="data")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    if platform.system() != "Windows" or platform.machine() not in ("AMD64", "x86_64"):
        parser.error("This recipe requires Windows x64")
    receipt = PREFIX / "vecto-qt-sdk.json"
    if args.check:
        data = json.loads(receipt.read_text())
        if data["source_sha256"] != LOCK["sha256"]:
            raise RuntimeError("Qt source identity differs from the dependency lock")
        for relative, expected in data["files"].items():
            if shared.digest(PREFIX / relative) != expected:
                raise RuntimeError("Qt install changed: " + relative)
        print("Pinned Windows Qt SDK verified")
        return
    fetch_source()
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be a positive job count")
    if not (PREFIX / "lib/cmake/Qt6Gui").is_dir():
        BUILD.mkdir(parents=True, exist_ok=True)
        configure = SOURCE / "qtbase/configure.bat"
        in_msvc(f'"{configure}" -prefix "{PREFIX}" -opensource -confirm-license -release -shared '
                "-nomake examples -nomake tests", BUILD)
        in_msvc(f'cmake --build . --parallel {jobs}', BUILD)
        in_msvc("cmake --install .", BUILD)
    shutil.copytree(SOURCE / "qtbase/LICENSES", PREFIX / "LICENSES", dirs_exist_ok=True)
    data = {"source_sha256": LOCK["sha256"], "platform": "windows-x64",
            "toolset": PROVENANCE["toolset"],
            "files": {p.relative_to(PREFIX).as_posix(): shared.digest(p)
                      for p in sorted(PREFIX.rglob("*"))
                      if p.is_file() and p != receipt}}
    receipt.write_text(json.dumps(data, indent=2) + "\n")
    print("Locked Qt 6.8.4 built and installed for Windows: " + str(PREFIX))


if __name__ == "__main__":
    main()
