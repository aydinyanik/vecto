#!/usr/bin/env python3
"""Regenerate the offline help, including the evaluated Lottie modifier examples.

Normal builds skip the examples until release (VECTO_BUILD_HELP_DEMOS=OFF). This
tool builds only the two help generators in an already configured build
directory, exports the manual with the examples and copies it beside the
desktop executable. Every heavy step runs in a memory-capped systemd scope with
swap disabled and a lowered priority, so a runaway step is killed instead of
pushing the desktop into swap.

Normal builds keep this manual until a help input changes (docs/help, the help
scripts or a relinked catalog); they then regenerate it without the examples.

Usage: python tools/regenerate_help.py [--preset linux-x64-debug] [--memory-limit 24]
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

import build_queue

ROOT = Path(__file__).resolve().parents[1]
GIB = 1024 ** 3


def default_preset() -> str:
    if sys.platform == "win32":
        return "windows-clang-debug"
    return "macos-arm64-debug" if sys.platform == "darwin" else "linux-x64-debug"


def total_memory_gib() -> int:
    try:
        return int(os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") / GIB)
    except (AttributeError, ValueError, OSError):
        return 0


def environment(jobs: int) -> dict[str, str]:
    """SDK cache tools (cargo/rustup) as scripts/vecto.ps1 resolves them, capped to the job budget."""
    env = os.environ.copy()
    if "VECTO_SDK_CACHE" not in env:
        name = ".vecto-sdk-cache-linux-x64" if sys.platform.startswith("linux") else ".vecto-sdk-cache"
        env["VECTO_SDK_CACHE"] = str((ROOT.parent / name).resolve())
    cache = Path(env["VECTO_SDK_CACHE"])
    if (cache / "cargo-home/bin").is_dir():
        env["PATH"] = str(cache / "cargo-home/bin") + os.pathsep + env.get("PATH", "")
        env.setdefault("CARGO_HOME", str(cache / "cargo-home"))
    if (cache / "rustup-home").is_dir():
        env.setdefault("RUSTUP_HOME", str(cache / "rustup-home"))
    env["CARGO_BUILD_JOBS"] = str(jobs)  # Nested builds share the outer budget.
    return env


def capped(command: list[str], limit_gib: int | None) -> list[str]:
    if limit_gib is None:
        return command
    return ["systemd-run", "--user", "--scope", "--quiet", "--nice=10",
            "-p", f"MemoryMax={limit_gib}G", "-p", "MemorySwapMax=0", "--"] + command


def run(label: str, command: list[str], env: dict[str, str], log: Path, limit_gib: int | None,
        verbose: bool) -> None:
    with log.open("a", encoding="utf-8") as stream:
        stream.write(f"\n==> {label}\n$ {' '.join(command)}\n")
        stream.flush()
        result = subprocess.run(capped(command, limit_gib), env=env, cwd=ROOT,
                                stdout=None if verbose else stream, stderr=subprocess.STDOUT if not verbose else None)
    if result.returncode == 0:
        return
    killed = result.returncode in (-9, 137)
    if not verbose:
        lines = log.read_text(encoding="utf-8", errors="replace").splitlines()
        print("\n".join(lines[-25:]), file=sys.stderr)
    reason = (f"killed at the {limit_gib} GiB memory cap; raise --memory-limit or lower --jobs"
              if killed and limit_gib else f"exit {result.returncode}")
    raise RuntimeError(f"{label} failed ({reason}); log: {log}")


def tool_config(build: Path, config: str | None) -> dict[str, str]:
    files = sorted(build.glob(f"help-tool-{config}.json" if config else "help-tool-*.json"))
    if len(files) != 1:
        raise RuntimeError(f"Expected one help-tool-<config>.json in {build}, found {len(files)}; "
                           "configure the build first or pass --config")
    return json.loads(files[0].read_text(encoding="utf-8"))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--preset", default=default_preset(), help="Configured CMake preset (default: %(default)s)")
    parser.add_argument("--build-dir", type=Path, help="Configured build directory (default: out/build/<preset>)")
    parser.add_argument("--config", help="Configuration for multi-config generators, e.g. Debug")
    memory = total_memory_gib()
    default_limit = max(4, min(32, memory // 4)) if memory else 16
    parser.add_argument("--memory-limit", type=int, default=default_limit,
                        help="Memory cap in GiB for each step, swap disabled (default: %(default)s)")
    parser.add_argument("--jobs", type=int, help="Build jobs (default: cores, at most one per 2 GiB of the cap)")
    parser.add_argument("--no-memory-cap", action="store_true",
                        help="Run without the cap where systemd-run is unavailable (not recommended)")
    parser.add_argument("--dry-run", action="store_true", help="Print the planned commands without running them")
    parser.add_argument("--verbose", action="store_true", help="Stream tool output instead of logging it")
    args = parser.parse_args()

    limit = None if args.no_memory_cap else args.memory_limit
    if limit is not None and (not sys.platform.startswith("linux") or not shutil.which("systemd-run")):
        parser.error("the memory cap needs systemd-run on Linux; pass --no-memory-cap to run without it")
    if limit is not None and limit < 2:
        parser.error("--memory-limit must be at least 2 GiB")
    jobs = args.jobs or max(1, min(os.cpu_count() or 1, (limit or memory or 16) // 2))
    build = (args.build_dir or ROOT / "out/build" / args.preset).resolve()
    if not (build / "CMakeCache.txt").is_file():
        print(f"ERROR: {build} is not configured; run scripts/vecto.ps1 configure -Preset {args.preset}",
              file=sys.stderr)
        return 1

    env = environment(jobs)
    log = ROOT / "out/agent-logs" / f"regenerate-help-{time.strftime('%Y%m%d-%H%M%S')}.log"
    targets = build_queue.queued(["cmake", "--build", str(build), "--target", "vecto-help-catalog",
                                  "vecto-help-demos", "--parallel", str(jobs)]
                                 + (["--config", args.config] if args.config else []))
    if args.dry_run:
        print(" ".join(capped(targets, limit)))
        print(" ".join(capped([sys.executable, "tools/help/build.py", "--catalog", "...", "--demos", "...",
                               "--output", str(build / "help-site"), "..."], limit)))
        print(f"copy {build / 'help-site'} -> <desktop>/help  (jobs {jobs}, cap {limit} GiB)")
        return 0
    try:
        log.parent.mkdir(parents=True, exist_ok=True)
        run("Build help generators", targets, env, log, limit, args.verbose)
        paths = tool_config(build, args.config)
        generate = [sys.executable, str(ROOT / "tools/help/build.py"), "--catalog", paths["catalog"],
                    "--output", paths["output"], "--qt-bin", paths["qt_bin"], "--demos", paths["demos"],
                    "--player", paths["player"]]
        run("Generate help with examples", generate, env, log, limit, args.verbose)
        app_help = Path(paths["app_help"])
        if app_help.parent.is_dir():
            shutil.rmtree(app_help, ignore_errors=True)
            shutil.copytree(paths["output"], app_help)
    except (OSError, RuntimeError, KeyError, ValueError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        return 1
    print(f"OK: help with modifier examples regenerated in {paths['output']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
