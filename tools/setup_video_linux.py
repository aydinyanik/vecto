"""Build/check Vecto's restricted shared LGPL FFmpeg video/audio runtime."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess

import linux_sdk as sdk
import setup_oiio as sources
import video_codec_policy as policy

sources.CACHE = sdk.CACHE
LOCK = json.loads((sdk.ROOT / "dependencies.lock.json").read_text())["av1_video"]
PREFIX = sdk.CACHE / "installed/video/ffmpeg-7.1.2-open-linux-x64"
BUILD = sdk.CACHE / "build/video/ffmpeg-7.1.2-open-linux-x64"
OPUS_PATCH = sdk.ROOT / "tools/patches/opus-subframe-bounds.patch"
FFMPEG_PATCH = sdk.ROOT / "tools/patches/ffmpeg-restricted-warnings.patch"


def check(prefix):
    receipt = sdk.check_receipt(prefix, "vecto-video-sdk.json", LOCK,
        ("bin/ffmpeg", "bin/ffprobe", "lib/libavcodec.so", "licenses/ffmpeg-COPYING.LGPLv2.1",
         "licenses/aom-LICENSE", "licenses/opus-COPYING", "licenses/zlib-LICENSE", "codec-policy.json", "sources/build-recipe.json"))
    if receipt.get("recipe_sha256") != sdk.digest(Path(__file__)) or receipt.get("policy_sha256") != sdk.digest(Path(policy.__file__)):
        raise RuntimeError("FFmpeg build recipe/policy changed; rebuild the video SDK")
    if receipt.get("opus_patch_sha256") != sdk.digest(OPUS_PATCH):
        raise RuntimeError("Opus source patch changed; rebuild the video SDK")
    if receipt.get("ffmpeg_patch_sha256") != sdk.digest(FFMPEG_PATCH):
        raise RuntimeError("FFmpeg source patch changed; rebuild the video SDK")
    policy.audit(prefix)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--prefix", type=Path, default=PREFIX)
    args = parser.parse_args()
    sdk.require_linux()
    prefix = args.prefix.resolve()
    if args.build:
        acquired = {name: sources.acquire("video-" + name, entry, args.offline) for name, entry in LOCK.items()}
        jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
        if not jobs.isdecimal() or int(jobs) < 1:
            raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be positive")
        env = os.environ.copy()
        env["PATH"] = str(prefix / "bin") + os.pathsep + env.get("PATH", "")
        env["PKG_CONFIG_PATH"] = str(prefix / "lib/pkgconfig")
        # CMake seeds its flags from these; the Release type still adds -O3.
        env["CFLAGS"] = env["CXXFLAGS"] = sdk.PATH_MAP

        def run(command, directory):
            subprocess.run(list(map(str, command)), cwd=directory, env=env, check=True)

        nasm = BUILD / "nasm"
        nasm.mkdir(parents=True, exist_ok=True)
        run([acquired["nasm"] / "configure", "--prefix=" + str(prefix), "CFLAGS=-O2 " + sdk.PATH_MAP], nasm)
        run(["make", "-j", jobs], nasm)
        run(["make", "install"], nasm)
        previous_path = os.environ.get("PATH", "")
        os.environ["PATH"] = env["PATH"]
        try:
            run(["cmake", "-S", acquired["aom"], "-B", BUILD / "aom", "-G", "Ninja",
                 "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_INSTALL_PREFIX=" + str(prefix),
                 "-DCMAKE_INSTALL_LIBDIR=lib", "-DCMAKE_POSITION_INDEPENDENT_CODE=ON", "-DBUILD_SHARED_LIBS=OFF",
                 "-DENABLE_TESTS=OFF", "-DENABLE_EXAMPLES=OFF", "-DENABLE_TOOLS=OFF", "-DENABLE_DOCS=OFF",
                 "-DCONFIG_AV1_HIGHBITDEPTH=1", "-DCMAKE_COMPILE_WARNING_AS_ERROR=ON"], BUILD)
            run(["cmake", "--build", BUILD / "aom", "--parallel", jobs, "--target", "install"], BUILD)
        finally:
            os.environ["PATH"] = previous_path
        # PNG needs zlib; link it statically so the runtime never resolves a system libz.
        zlib = BUILD / "zlib-source"
        if zlib.exists():
            shutil.rmtree(zlib)
        shutil.copytree(acquired["zlib"], zlib)
        zlib_env = {**env, "CFLAGS": "-O2 -fPIC " + sdk.PATH_MAP}
        subprocess.run(["./configure", "--static", "--prefix=" + str(prefix)], cwd=zlib, env=zlib_env, check=True)
        subprocess.run(["make", "-j", jobs, "install"], cwd=zlib, env=zlib_env, check=True)
        ffmpeg = BUILD / "ffmpeg-patched"
        opus = BUILD / "opus-source"
        shutil.copytree(acquired["opus"], opus, dirs_exist_ok=True)
        run(["patch", "-p1", "--input", OPUS_PATCH], opus)
        sdk.build(opus, BUILD / "opus-patched", prefix, {"OPUS_BUILD_TESTING": False, "OPUS_BUILD_PROGRAMS": False,
                                                       "CMAKE_COMPILE_WARNING_AS_ERROR": True,
                                                       "CMAKE_C_FLAGS": sdk.PATH_MAP})
        ffmpeg.mkdir(parents=True, exist_ok=True)
        ffmpeg_source = BUILD / "ffmpeg-source"
        shutil.copytree(acquired["ffmpeg"], ffmpeg_source, dirs_exist_ok=True)
        run(["patch", "-p1", "--input", FFMPEG_PATCH], ffmpeg_source)
        command = [str(ffmpeg_source / "configure"), "--prefix=" + str(prefix), *policy.CONFIGURE,
                   "--extra-ldflags=-Wl,--fatal-warnings", "--fatal-warnings"]
        run(command, ffmpeg)
        policy.audit_configuration(ffmpeg)
        # The libraries report their configure line and data folder at run time.
        header = ffmpeg / "config.h"
        header.write_text(header.read_text().replace(str(sdk.CACHE), sdk.NEUTRAL_CACHE))
        # Feature probes deliberately compile incompatible declarations. Enforce
        # warnings as errors on production compilation, after those probes.
        with (ffmpeg / "ffbuild/config.mak").open("a") as config:
            config.write(f"\nCFLAGS += -Werror {sdk.PATH_MAP}\nLDFLAGS += -Wl,-rpath,'$$ORIGIN:$$ORIGIN/../lib'\n")
        run(["make", "-j", jobs], ffmpeg)
        run(["make", "install"], ffmpeg)
        licenses = prefix / "licenses"
        licenses.mkdir(parents=True, exist_ok=True)
        for name, source in acquired.items():
            for pattern in ("COPYING*", "LICENSE*", "PATENTS*", "*_COPYING"):
                for notice in source.glob(pattern):
                    if notice.is_file():
                        shutil.copy2(notice, licenses / (name + "-" + notice.name))
        source_bundle = prefix / "sources"
        if source_bundle.exists():
            shutil.rmtree(source_bundle)
        (source_bundle / "archives").mkdir(parents=True)
        (source_bundle / "tools/patches").mkdir(parents=True)
        for name, entry in LOCK.items():
            archive = sources.CACHE / "archives/image" / f'video-{name}-{entry["commit"]}.tar.gz'
            shutil.copy2(archive, source_bundle / "archives" / archive.name)
        for script in ("setup_video_linux.py", "video_codec_policy.py", "linux_sdk.py", "setup_oiio.py",
                       "setup_ocio.py", "build_parallelism.py"):
            shutil.copy2(sdk.ROOT / "tools" / script, source_bundle / "tools" / script)
        shutil.copy2(OPUS_PATCH, source_bundle / "tools/patches" / OPUS_PATCH.name)
        shutil.copy2(FFMPEG_PATCH, source_bundle / "tools/patches" / FFMPEG_PATCH.name)
        shutil.copy2(sdk.ROOT / "dependencies.lock.json", source_bundle / "dependencies.lock.json")
        (source_bundle / "REBUILD.txt").write_text(
            "Vecto restricted FFmpeg corresponding source (Linux x86-64)\n"
            "FFmpeg: LGPL-2.1-or-later; libaom, libopus, zlib and NASM have separate notices in ../.\n"
            "Original, checksum-verified source archives plus local changes are included.\n"
            "Prerequisites: Python 3.12+, C/C++ toolchain, make, CMake, Ninja, pkg-config,\n"
            "patch, Vulkan headers and loader development files.\n"
            "From this directory, without a source download:\n"
            "  export VECTO_SDK_CACHE=\"$PWD/cache\"\n"
            "  mkdir -p cache/archives/image\n"
            "  cp archives/* cache/archives/image/\n"
            "  python3 tools/setup_video_linux.py --build --offline\n"
            "The recipe defaults to all detected logical CPUs; CMAKE_BUILD_PARALLEL_LEVEL\n"
            "can explicitly limit the shared build budget. Build flags and changes are\n"
            "recorded in build-recipe.json; actual codec inventories are in ../codec-policy.json.\n"
            "Shared FFmpeg libraries remain replaceable. No patent clearance is asserted.\n")
        (source_bundle / "build-recipe.json").write_text(json.dumps({"configure": [part.replace(str(sdk.CACHE), sdk.NEUTRAL_CACHE) for part in command], "production_cflags": "-Werror",
            "source_changes": {"opus": "tools/patches/" + OPUS_PATCH.name, "ffmpeg": "tools/patches/" + FFMPEG_PATCH.name},
            "installed_rpath": "$ORIGIN:$ORIGIN/../lib",
            "production_ldflags": "-Wl,-rpath,'$$ORIGIN:$$ORIGIN/../lib' (in ffbuild/config.mak)",
            "parallel_jobs": int(jobs), "policy": policy.POLICY}, indent=2) + "\n")
        (prefix / "codec-policy.json").write_text(json.dumps(policy.audit(prefix), indent=2) + "\n")
        sdk.write_receipt(prefix, "vecto-video-sdk.json", LOCK, recipe_sha256=sdk.digest(Path(__file__)),
                          policy_sha256=sdk.digest(Path(policy.__file__)), opus_patch_sha256=sdk.digest(OPUS_PATCH),
                          ffmpeg_patch_sha256=sdk.digest(FFMPEG_PATCH))
    check(prefix)
    print("Restricted FFmpeg video/audio runtime verified")


if __name__ == "__main__":
    # The Linux CLI selects the adopted SDK. This module also supplies the shared
    # build/receipt machinery used by that profile; old prefixes are never rebuilt.
    from setup_video_vulkan import main as build_vulkan_video
    build_vulkan_video()
