"""Linux FFmpeg 9 Vulkan AV1 SDK, adopted after the recording feasibility gate.

Reuses setup_video_linux's acquisition, builds, warnings-as-errors, source bundle,
receipt verification and video_codec_policy's exact executable/library audits.
Run with --build or --check. The historical prefix name is retained; the policy is open-codecs-3-vulkan-av1.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

import setup_video_linux as recipe
import video_codec_policy as policy


LANE = "ffmpeg-9.0.2-vulkan-spike-linux-x64"
ROOT = recipe.sdk.CACHE / "build/video" / LANE
PREFIX = recipe.sdk.CACHE / "installed/video" / LANE
LOCK = {
    **recipe.LOCK,
    "ffmpeg": {
        "commit": "9.0.2",
        "source_url": "https://www.ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz",
        "sha256": "8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e",
        "license": "LGPL-2.1-or-later",
    },
    "vulkan_headers": {
        "commit": "1.4.321",
        "source_url": "https://codeload.github.com/KhronosGroup/Vulkan-Headers/tar.gz/refs/tags/v1.4.321",
        "sha256": "7c1874f9186d9e7d5245e279cdccaa77a66ed8f52871b428630aeb771dc7623c",
        "license": "Apache-2.0 OR MIT",
    },
    "spirv_headers": {
        "commit": "1.4.321.0",
        "source_url": "https://codeload.github.com/KhronosGroup/SPIRV-Headers/tar.gz/refs/tags/vulkan-sdk-1.4.321.0",
        "sha256": "5bbea925663d4cd2bab23efad53874f2718248a73dcaf9dd21dff8cb48e602fc",
        "license": "MIT",
    },
}
REFERENCE_PATCH = recipe.sdk.ROOT / "tools/patches/ffmpeg-vulkan-av1-primary-reference.patch"
CDF_PATCH = recipe.sdk.ROOT / "tools/patches/ffmpeg-vulkan-av1-cdf-rate-control.patch"
VIDEO_USAGE_PATCH = recipe.sdk.ROOT / "tools/patches/ffmpeg-vulkan-video-image-usage.patch"


def activate():
    # Keep other platforms and all existing 7.1.2 prefixes untouched.
    recipe.LOCK = LOCK
    recipe.BUILD = ROOT
    recipe.PREFIX = PREFIX
    recipe.sources.CACHE = ROOT / "cache"
    recipe.FFMPEG_PATCH = recipe.sdk.ROOT / "tools/patches/ffmpeg-9-restricted-warnings.patch"
    policy.enable_vulkan_av1()


def main():
    if "--prefix" in sys.argv:
        raise ValueError("The Vulkan video recipe uses its pinned prefix only")
    activate()
    check_base = recipe.check
    write_base = recipe.sdk.write_receipt
    acquire_base = recipe.sources.acquire

    def acquire(name, entry, offline):
        source = acquire_base(name, entry, offline)
        if name == "video-ffmpeg":
            for patch in (REFERENCE_PATCH, CDF_PATCH, VIDEO_USAGE_PATCH):
                command = ["patch", "--batch", "-p1", "--input", str(patch)]
                # --batch alone can silently undo --reverse on an unapplied patch.
                # Force the requested direction so the receipt proves real source changes.
                present = subprocess.run([*command, "--reverse", "--dry-run", "--force"], cwd=source,
                                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                if present.returncode:
                    subprocess.run([*command, "--forward"], cwd=source, check=True)
                else:
                    print(f"FFmpeg correction verified in source: {patch.name}")
        return source

    def check(prefix):
        check_base(prefix)
        receipt = json.loads((prefix / "vecto-video-sdk.json").read_text())
        if receipt.get("vulkan_recipe_sha256") != recipe.sdk.digest(Path(__file__)):
            raise RuntimeError("Vulkan video recipe changed; rebuild the SDK")
        if receipt.get("primary_reference_patch_sha256") != recipe.sdk.digest(REFERENCE_PATCH):
            raise RuntimeError("Vulkan AV1 reference patch changed; rebuild the isolated SDK")
        if receipt.get("cdf_patch_sha256") != recipe.sdk.digest(CDF_PATCH):
            raise RuntimeError("Vulkan AV1 CDF/rate-control patch changed; rebuild the isolated SDK")
        if receipt.get("video_usage_patch_sha256") != recipe.sdk.digest(VIDEO_USAGE_PATCH):
            raise RuntimeError("Vulkan video image-usage patch changed; rebuild the isolated SDK")
        binaries = [prefix / "bin/ffmpeg", prefix / "bin/ffprobe"]
        binaries.extend(sorted(path for path in (prefix / "lib").glob("*.so.*") if not path.is_symlink()))
        for binary in binaries:
            dynamic = subprocess.check_output(["readelf", "-d", str(binary)], text=True)
            paths = [line for line in dynamic.splitlines() if "(RUNPATH)" in line or "(RPATH)" in line]
            if len(paths) != 1 or "[$ORIGIN:$ORIGIN/../lib]" not in paths[0]:
                raise RuntimeError(f"Invalid isolated runtime search path in {binary}: {paths}")

    def write_receipt(prefix, name, lock, **extra):
        bundle = prefix / "sources"
        shutil.copy2(__file__, bundle / "tools" / Path(__file__).name)
        shutil.copy2(REFERENCE_PATCH, bundle / "tools/patches" / REFERENCE_PATCH.name)
        shutil.copy2(CDF_PATCH, bundle / "tools/patches" / CDF_PATCH.name)
        shutil.copy2(VIDEO_USAGE_PATCH, bundle / "tools/patches" / VIDEO_USAGE_PATCH.name)
        # setup_video_linux includes the production lock by default. This bundle
        # records the actual pinned sources used by the opt-in profile.
        dependencies = json.loads((bundle / "dependencies.lock.json").read_text())
        dependencies["av1_video"] = LOCK
        (bundle / "dependencies.lock.json").write_text(json.dumps(dependencies, indent=2) + "\n")
        rebuild = bundle / "REBUILD.txt"
        rebuild.write_text(rebuild.read_text().replace(
            "tools/setup_video_linux.py --build --offline",
            "tools/setup_video_vulkan.py --build --offline").replace(
            "mkdir -p cache/archives/image\n  cp archives/* cache/archives/image/",
            f"mkdir -p cache/build/video/{LANE}/cache/archives/image\n"
            f"  cp archives/* cache/build/video/{LANE}/cache/archives/image/"))
        write_base(prefix, name, lock, vulkan_recipe_sha256=recipe.sdk.digest(Path(__file__)),
                   primary_reference_patch_sha256=recipe.sdk.digest(REFERENCE_PATCH),
                   cdf_patch_sha256=recipe.sdk.digest(CDF_PATCH),
                   video_usage_patch_sha256=recipe.sdk.digest(VIDEO_USAGE_PATCH), **extra)

    recipe.check = check
    recipe.sdk.write_receipt = write_receipt
    recipe.sources.acquire = acquire
    if "--build" in sys.argv:
        source = recipe.sources.acquire("video-vulkan_headers", LOCK["vulkan_headers"],
                                        "--offline" in sys.argv)
        recipe.sdk.build(source, ROOT / "vulkan-headers", PREFIX, {
            "VULKAN_HEADERS_ENABLE_TESTS": False,
            "VULKAN_HEADERS_ENABLE_INSTALL": True,
        })
        source = recipe.sources.acquire("video-spirv_headers", LOCK["spirv_headers"],
                                        "--offline" in sys.argv)
        recipe.sdk.build(source, ROOT / "spirv-headers", PREFIX, {
            "SPIRV_HEADERS_ENABLE_TESTS": False,
            "SPIRV_HEADERS_ENABLE_INSTALL": True,
        })
        # FFmpeg loads libvulkan dynamically; only newer headers are required.
        os.environ["CFLAGS"] = f"-I{PREFIX}/include " + os.environ.get("CFLAGS", "")
    recipe.main()


if __name__ == "__main__":
    main()
