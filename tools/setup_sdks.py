#!/usr/bin/env python3
"""Download and build every pinned dependency Vecto needs, in order.

Finished dependencies are verified and skipped, so an interrupted run can be repeated.
Everything goes into VECTO_SDK_CACHE, by default a folder next to the source checkout.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
RUST = "1.88.0"

# Recipe name and the arguments that build it. Later entries use earlier ones.
SOURCES = [("box2d", []), ("earcut", []), ("lcms2", []), ("zint", []), ("zstd", [])]
SHARED = [("otio", ["--build"]), ("alembic", ["--build"]), ("eigen", ["--build"]),
          ("ceres", ["--build"]), ("opencv", ["--build"]), ("poisson", ["--build"]),
          ("solid", [])]
WINDOWS = [*SOURCES, ("qt_windows", []), ("skia_windows", ["--compiler", "clang-cl"]),
           ("ocio", ["--build"]), ("oiio", ["--build"]), ("image_static_windows", ["--build"]),
           ("video_windows", ["--build"]), *SHARED, ("filament", ["--build"])]
LINUX = [*SOURCES, ("qt_linux", []), ("skia_linux", []), ("color_linux", ["--build"]),
         ("image_linux", ["--build"]), ("video_vulkan", ["--build"]), *SHARED]


def setup_rust(windows: bool, environment: dict[str, str], cache: Path) -> None:
    if not shutil.which("rustup"):
        raise SystemExit("rustup is not on PATH. Install it from https://rustup.rs and open a new terminal.")
    target = "x86_64-pc-windows-msvc" if windows else "x86_64-unknown-linux-gnu"
    environment = {**environment, "CARGO_HOME": str(cache / "cargo-home"),
                   "RUSTUP_HOME": str(cache / "rustup-home")}
    for command in (["rustup", "toolchain", "install", RUST, "--profile", "minimal"],
                    ["rustup", "target", "add", "--toolchain", RUST, target],
                    ["cargo", f"+{RUST}", "fetch", "--locked", "--target", target]):
        subprocess.run(command, cwd=ROOT, env=environment, check=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Only report what is missing")
    parser.add_argument("--jobs", type=int, default=min(os.cpu_count() or 1, 32),
                        help="Parallel compile jobs (default: CPU cores, at most 32)")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    windows = platform.system() == "Windows"
    if not windows and platform.system() != "Linux":
        parser.error("Vecto builds on Windows x64 and Linux x64")
    default = ROOT.parent / (".vecto-sdk-cache" if windows else ".vecto-sdk-cache-linux-x64")
    cache = Path(os.environ.get("VECTO_SDK_CACHE", default)).resolve()
    environment = {**os.environ, "VECTO_SDK_CACHE": str(cache),
                   "CMAKE_BUILD_PARALLEL_LEVEL": str(args.jobs)}
    print(f"SDK cache: {cache}", flush=True)

    missing = []
    recipes = WINDOWS if windows else LINUX
    for position, (name, arguments) in enumerate(recipes, 1):
        script = [sys.executable, str(ROOT / "tools" / f"setup_{name}.py")]
        compiler = arguments if "--compiler" in arguments else []
        verified = subprocess.run([*script, "--check", *compiler], cwd=ROOT, env=environment,
                                  capture_output=True).returncode == 0
        state = "ready" if verified else "missing" if args.check else "building"
        print(f"[{position}/{len(recipes)}] {name}: {state}", flush=True)
        if verified:
            continue
        missing.append(name)
        if not args.check and subprocess.run([*script, *arguments], cwd=ROOT, env=environment).returncode:
            raise SystemExit(f"{name} failed. Fix the error above and run this command again; "
                             "finished dependencies are kept.")
    if args.check:
        rust_ready = (cache / "cargo-home").is_dir() and (cache / "rustup-home").is_dir()
        print(f"rust: {'ready' if rust_ready else 'missing'}")
        return 1 if missing or not rust_ready else 0
    setup_rust(windows, environment, cache)
    print("All dependencies are ready.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
