"""Build the locked Ganesh/Vulkan renderer with the Vecto Skia patches (PDF print,
RGBA_F32 surfaces) in a separate Linux SDK lane."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["skia"]
LANE = LOCK["patched_lane"]
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent / ".vecto-sdk-cache-linux-x64"))
PRISTINE = CACHE / "sources/skia" / LOCK["commit"]
# The patched tree is a separate worktree; the pristine checkout stays unmodified.
SOURCE = CACHE / "sources" / LANE["source_directory"] / LOCK["commit"]
BUILD = CACHE / "build/skia" / LOCK["commit"] / LANE["linux_build_variant"]
PATCHES = [ROOT / entry["path"] for entry in LANE["patches"]]


def run(*args, cwd=None):
    subprocess.run([str(a) for a in args], cwd=cwd, check=True)


def git_value(source, *args):
    return subprocess.check_output(["git", "-C", str(source), *args], text=True).strip()


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def patches_digest():
    for entry, path in zip(LANE["patches"], PATCHES):
        if digest(path) != entry["sha256"]:
            raise RuntimeError(path.name + " differs from its locked digest")
    return hashlib.sha256("".join(digest(p) for p in PATCHES).encode()).hexdigest()


def tree_diff():
    """The working-tree difference from the locked commit, new files included."""
    new = [line[3:] for line in git_value(SOURCE, "status", "--porcelain", "--untracked-files=all",
                                          "--", "include", "src", "gn").splitlines()
           if line.startswith("?? ")]
    if new:
        run("git", "-C", SOURCE, "add", "--intent-to-add", "--", *new)
    return subprocess.check_output(["git", "-C", str(SOURCE), "diff", "--no-color", "--no-ext-diff",
                                    "HEAD", "--", "include", "src", "gn"])


def file_diffs(diff):
    """Per-file sections, so patches may touch interleaved paths (git sorts by path).
    Abbreviated blob ids are dropped: git lengthens them to stay unique in each clone."""
    diff = re.sub(rb"(?m)^index [0-9a-f]+\.\.[0-9a-f]+", b"index", diff)
    sections = diff.split(b"diff --git ")
    return sorted(b"diff --git " + section for section in sections[1:])


def expected_diff():
    return [section for path in PATCHES for section in file_diffs(path.read_bytes())]


def verify_source():
    if git_value(SOURCE, "rev-parse", "HEAD") != LOCK["commit"] or \
            git_value(SOURCE, "rev-parse", "HEAD^{tree}") != LOCK["git_tree_sha1"]:
        raise RuntimeError("Patched Skia worktree is not based on the locked commit/tree")
    if file_diffs(tree_diff()) != sorted(expected_diff()):
        raise RuntimeError("Patched Skia worktree differs from the declared patch set")


def prepare_source(seed):
    if not (PRISTINE / ".git").exists():
        PRISTINE.parent.mkdir(parents=True, exist_ok=True)
        run("git", "-c", "core.autocrlf=false", "clone", "--no-hardlinks",
            "--no-checkout", seed or LOCK["source_url"], PRISTINE)
        run("git", "-C", PRISTINE, "config", "core.autocrlf", "false")
        run("git", "-C", PRISTINE, "checkout", "--detach", LOCK["commit"])
    if not SOURCE.exists():
        SOURCE.parent.mkdir(parents=True, exist_ok=True)
        run("git", "-C", PRISTINE, "worktree", "add", "--detach", SOURCE, LOCK["commit"])
    for patch in PATCHES:
        # Apply only patches the worktree does not already contain.
        applied = subprocess.run(["git", "-C", str(SOURCE), "apply", "--reverse", "--check", str(patch)],
                                 capture_output=True).returncode == 0
        if not applied:
            run("git", "-C", SOURCE, "apply", "--check", patch)
            run("git", "-C", SOURCE, "apply", patch)
    verify_source()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-repository", type=Path,
                        help="Seed from an existing checkout; its files are never modified")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        parser.error("This recipe requires Linux x86-64")
    receipt = BUILD / "vecto-skia-sdk.json"
    if args.check:
        data = json.loads(receipt.read_text())
        if data["commit"] != LOCK["commit"] or data["tree"] != LOCK["git_tree_sha1"]:
            raise RuntimeError("Skia receipt differs from the lock")
        if data.get("patch_sha256") != patches_digest():
            raise RuntimeError("Skia receipt was built from a different patch set")
        verify_source()
        for name, expected in data["files"].items():
            if digest(BUILD / name) != expected:
                raise RuntimeError("Skia build changed: " + name)
        print("Pinned patched Linux Ganesh/Vulkan SDK verified")
        return
    patch_sha = patches_digest()
    prepare_source(args.source_repository)
    dependency = "third_party/externals/vulkanmemoryallocator"
    match = re.search(r'"' + dependency + r'"\s*:\s*"([^"@]+)@([0-9a-f]+)"',
                      (SOURCE / "DEPS").read_text())
    if not match:
        raise RuntimeError("Pinned VMA dependency missing from Skia DEPS")
    url, revision = match.groups()
    target = SOURCE / dependency
    if not (target / ".git").exists():
        target.mkdir(parents=True, exist_ok=True)
        run("git", "init", target)
        run("git", "-C", target, "fetch", "--depth", "1", url, revision)
        run("git", "-C", target, "checkout", "--detach", "FETCH_HEAD")
    actual = subprocess.check_output(["git", "-C", str(target), "rev-parse", "HEAD"], text=True).strip()
    if actual != revision:
        raise RuntimeError("VMA source differs from Skia DEPS")
    run(sys.executable, SOURCE / "bin/fetch-gn", cwd=SOURCE)
    options = {key: value for key, value in LOCK["binary_provenance"]["gn_args"].items()
               if not key.startswith("win_")}
    options.update(skia_use_direct3d=False, skia_use_vulkan=True,
                   skia_use_partition_alloc=False,
                   cc="clang", cxx="clang++", extra_cflags=["-fPIC"])
    options.update(LANE["gn_args"])
    BUILD.mkdir(parents=True, exist_ok=True)
    (BUILD / "args.gn").write_text("\n".join(
        key + " = " + json.dumps(value) for key, value in options.items()) + "\n")
    run(SOURCE / "bin/gn", "gen", BUILD, cwd=SOURCE)
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be a positive job count")
    run("ninja", "-C", BUILD, "-j", jobs, "skia")
    receipt.write_text(json.dumps({"commit": LOCK["commit"], "tree": LOCK["git_tree_sha1"],
        "vma_commit": revision, "platform": "linux-x64", "backend": "Vulkan",
        "pdf_api_version": LANE["pdf_api_version"], "patch_sha256": patch_sha,
        "files": {name: digest(BUILD / name) for name in ("args.gn", "libskia.a")}}, indent=2) + "\n")
    print("Locked Ganesh/Vulkan Skia with Vecto patches built for Linux")


if __name__ == "__main__":
    main()
