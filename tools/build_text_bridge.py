#!/usr/bin/env python3
"""Build a Rust codec bridge from the sealed SDK cache only."""

from __future__ import annotations

import argparse
import os
import pathlib
import subprocess


def cache_directory(root: pathlib.Path, names: tuple[str, ...], label: str) -> pathlib.Path:
    for name in names:
        candidate = root / name
        if candidate.is_dir():
            return candidate
    raise SystemExit(f"VECTO_SDK_CACHE lacks {label}: {' or '.join(names)}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=pathlib.Path, default=pathlib.Path.cwd())
    parser.add_argument("--target-dir", type=pathlib.Path, required=True)
    parser.add_argument("--target", required=True)
    parser.add_argument("--jobs", type=int, help="Worker budget; nested CMake builds pass one slot")
    parser.add_argument("--package", default="vecto-text-bridge", choices=("vecto-text-bridge", "vecto-svg-bridge"))
    args = parser.parse_args()
    if args.jobs is not None and args.jobs < 1:
        parser.error("--jobs must be positive")
    root = args.root.resolve()
    sdk_value = os.environ.get("VECTO_SDK_CACHE")
    if not sdk_value:
        raise SystemExit("VECTO_SDK_CACHE is required")
    sdk = pathlib.Path(sdk_value).resolve()
    cargo_home = cache_directory(sdk, ("cargo-home", ".cargo"), "cargo-home/.cargo")
    rustup_home = cache_directory(sdk, ("rustup-home", ".rustup"), "rustup-home/.rustup")
    environment = os.environ.copy()
    environment.setdefault("CARGO_BUILD_JOBS", str(os.cpu_count() or 1))
    if args.jobs is not None:
        environment["CARGO_BUILD_JOBS"] = str(args.jobs)
    environment.update({"CARGO_HOME": str(cargo_home), "RUSTUP_HOME": str(rustup_home),
                        "CARGO_TARGET_DIR": str(args.target_dir.resolve()),
                        # Encoded flags survive spaces in folder names. The remaps keep the
                        # builder's folders out of the panic messages in the library.
                        "CARGO_ENCODED_RUSTFLAGS": "\x1f".join((
                            "-C", "target-feature=+crt-static",
                            f"--remap-path-prefix={sdk}=/vecto-sdk",
                            f"--remap-path-prefix={root}=/vecto"))})
    version = subprocess.run(["rustc", "+1.88.0", "--version"], cwd=root, env=environment,
                             check=True, capture_output=True, text=True).stdout.strip()
    if not version.startswith("rustc 1.88.0 "):
        raise SystemExit(f"Expected Rust 1.88.0, found {version}")
    if os.name == "nt" and args.target != "x86_64-pc-windows-msvc":
        raise SystemExit(f"Windows x64 production Rust ABI must be x86_64-pc-windows-msvc, not {args.target}")
    subprocess.run(["rustc", "+1.88.0", "--target", args.target, "--print", "target-libdir"],
                   cwd=root, env=environment, check=True, capture_output=True, text=True)
    subprocess.run(["cargo", "+1.88.0", "build", "--release", "--locked", "--offline",
                    "--target", args.target, "-p", args.package],
                   cwd=root, env=environment, check=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
