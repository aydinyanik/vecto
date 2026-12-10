"""Build the locked Ganesh/Vulkan renderer with the Vecto Skia patches (PDF print,
RGBA_F32 surfaces) for Windows x64 with MSVC or clang-cl. Windows moved from Direct3D 12 to
Vulkan on 2026-11-18 (docs/architecture/windows-vulkan-plan.md)."""
import argparse
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys

import setup_skia_linux as shared

ROOT = shared.ROOT
LOCK = shared.LOCK
LANE = shared.LANE
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent / ".vecto-sdk-cache"))
# Skia's CPU raster pipeline is written for clang vector extensions; MSVC builds are slower.
VARIANTS = {"msvc": "msvc-x64-release-ganesh-vulkan-pdf",
            "clang-cl": "clangcl-v3"}
LLVM_ROOT = Path(os.environ.get("LLVM_ROOT", "C:/Program Files/LLVM"))

# The shared helpers read these module globals; point them at the Windows cache.
shared.CACHE = CACHE
shared.PRISTINE = CACHE / "sources/skia" / LOCK["commit"]
shared.SOURCE = CACHE / "sources" / LANE["source_directory"] / LOCK["commit"]
SOURCE = shared.SOURCE

# Third-party trees the Windows build compiles from source (Linux uses system zlib).
DEPENDENCIES = ("third_party/externals/vulkanmemoryallocator", "third_party/externals/zlib")


def sync_dependency(dependency):
    match = re.search(r'"' + dependency + r'"\s*:\s*"([^"@]+)@([0-9a-f]+)"',
                      (SOURCE / "DEPS").read_text())
    if not match:
        raise RuntimeError(dependency + " missing from Skia DEPS")
    url, revision = match.groups()
    target = SOURCE / dependency
    if not (target / ".git").exists():
        target.mkdir(parents=True, exist_ok=True)
        shared.run("git", "init", target)
        shared.run("git", "-C", target, "fetch", "--depth", "1", url, revision)
        shared.run("git", "-C", target, "checkout", "--detach", "FETCH_HEAD")
    if shared.git_value(target, "rev-parse", "HEAD") != revision:
        raise RuntimeError(dependency + " differs from Skia DEPS")
    return revision


def gn_args(compiler):
    options = dict(LOCK["binary_provenance"]["gn_args"])
    options.update(skia_use_direct3d=False, skia_use_vulkan=True, skia_use_partition_alloc=False)
    options.update(LANE["gn_args"])
    options.update(skia_use_system_zlib=False)
    if compiler == "clang-cl":
        if not (LLVM_ROOT / "bin/clang-cl.exe").exists():
            raise RuntimeError("clang-cl not found under " + str(LLVM_ROOT) + "; set LLVM_ROOT")
        options.update(clang_win=LLVM_ROOT.as_posix())
        # Skia's optimize config passes /O2; clang honours the last -O level, so this raises it.
        # x86-64-v3 matches VECTO_CPU_BASELINE (cmake/windows_clang_tuning.cmake); Skia keeps
        # its runtime AVX-512 dispatch.
        options.update(extra_cflags=["/clang:-O3", "/clang:-march=x86-64-v3"])
    return options


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-repository", type=Path,
                        help="Seed from an existing checkout; its files are never modified")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--compiler", choices=sorted(VARIANTS), default="msvc")
    args = parser.parse_args()
    build = CACHE / "build/skia" / LOCK["commit"] / VARIANTS[args.compiler]
    if platform.system() != "Windows" or platform.machine() not in ("AMD64", "x86_64"):
        parser.error("This recipe requires Windows x64")
    receipt = build / "vecto-skia-sdk.json"
    if args.check:
        data = json.loads(receipt.read_text())
        if data["commit"] != LOCK["commit"] or data["tree"] != LOCK["git_tree_sha1"]:
            raise RuntimeError("Skia receipt differs from the lock")
        if data.get("patch_sha256") != shared.patches_digest():
            raise RuntimeError("Skia receipt was built from a different patch set")
        shared.verify_source()
        for name, expected in data["files"].items():
            if shared.digest(build / name) != expected:
                raise RuntimeError("Skia build changed: " + name)
        print("Pinned patched Windows Ganesh/Vulkan SDK verified")
        return
    patch_sha = shared.patches_digest()
    shared.prepare_source(args.source_repository)
    revisions = {dependency: sync_dependency(dependency) for dependency in DEPENDENCIES}
    shared.run(sys.executable, SOURCE / "bin/fetch-gn", cwd=SOURCE)
    build.mkdir(parents=True, exist_ok=True)
    (build / "args.gn").write_text("\n".join(
        key + " = " + json.dumps(value) for key, value in gn_args(args.compiler).items()) + "\n")
    # GN's default python3 is the Microsoft Store alias on stock Windows.
    shared.run(SOURCE / "bin/gn.exe", "gen", build, "--script-executable=" + sys.executable,
               cwd=SOURCE)
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be a positive job count")
    shared.run("ninja", "-C", build, "-j", jobs, "skia")
    receipt.write_text(json.dumps({"commit": LOCK["commit"], "tree": LOCK["git_tree_sha1"],
        "dependencies": revisions, "platform": "windows-x64", "compiler": args.compiler,
        "backend": "Vulkan",
        "pdf_api_version": LANE["pdf_api_version"], "patch_sha256": patch_sha,
        "files": {name: shared.digest(build / name) for name in ("args.gn", "skia.lib")}},
        indent=2) + "\n")
    print("Locked Ganesh/Vulkan Skia with Vecto patches built for Windows: " + str(build))


if __name__ == "__main__":
    main()
