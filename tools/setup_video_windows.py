"""Build/check Vecto's restricted shared LGPL FFmpeg video/audio runtime for Windows x64.

MSVC compiles everything. MSYS2 (C:/msys64, or VECTO_MSYS2_ROOT) supplies only the
POSIX shell, make, pkgconf and perl that FFmpeg's configure and libaom's generators
need; no MSYS2 library is linked. Same locked sources, patches and codec allowlist
as the Linux recipe (tools/setup_video_linux.py, tools/video_codec_policy.py)."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import shlex
import shutil
import subprocess

import setup_oiio as sources
import video_codec_policy as policy

ROOT = Path(__file__).resolve().parents[1]
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent / ".vecto-sdk-cache"))
sources.CACHE = CACHE
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["av1_video"]
QT_TOOLSET = json.loads((ROOT / "dependencies.lock.json").read_text())["qt"]["binary_provenance"]["toolset"]
PREFIX = CACHE / "installed/video/ffmpeg-9.0.2-open-windows-x64"
BUILD = CACHE / "build/video/ffmpeg-9.0.2-open-windows-x64"
OPUS_PATCH = ROOT / "tools/patches/opus-subframe-bounds.patch"
FFMPEG_PATCH = ROOT / "tools/patches/ffmpeg-9-restricted-warnings.patch"
# The Linux recipe's FFmpeg 9 Vulkan corrections (tools/setup_video_vulkan.py), in its order.
# The first two only change the AV1 encoder, which this profile does not build; they are
# checked or applied so the third applies and both platforms ship the same FFmpeg source.
FFMPEG_VULKAN_PATCHES = tuple(ROOT / "tools/patches" / name for name in (
    "ffmpeg-vulkan-av1-primary-reference.patch",
    "ffmpeg-vulkan-av1-cdf-rate-control.patch",
    "ffmpeg-vulkan-video-image-usage.patch"))
MSYS2 = Path(os.environ.get("VECTO_MSYS2_ROOT", "C:/msys64"))
VSWHERE = Path(os.environ.get("ProgramFiles(x86)", "C:/Program Files (x86)")) / \
    "Microsoft Visual Studio/Installer/vswhere.exe"
RECEIPT = "vecto-video-sdk.json"
ZCONF_UNISTD = ("#ifdef HAVE_UNISTD_H ", "#if defined(HAVE_UNISTD_H) && HAVE_UNISTD_H ")
REQUIRED = ("bin/ffmpeg.exe", "bin/ffprobe.exe", "lib/avcodec.lib", "licenses/ffmpeg-COPYING.LGPLv2.1",
            "licenses/aom-LICENSE", "licenses/opus-COPYING", "licenses/zlib-LICENSE", "codec-policy.json",
            "sources/build-recipe.json")


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def msys(path):
    """K:\\a\\b -> /k/a/b for the MSYS2 shell."""
    path = Path(path).resolve()
    return str(PurePosixPath("/" + path.drive[0].lower(), *path.parts[1:]))


def msvc_environment():
    install = subprocess.check_output([str(VSWHERE), "-latest", "-products", "*", "-requires",
                                       "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                                       "-property", "installationPath"], text=True).strip()
    vcvars = Path(install) / "VC/Auxiliary/Build/vcvars64.bat"
    output = subprocess.check_output(f'"{vcvars}" -vcvars_ver={QT_TOOLSET} >nul && set',
                                     shell=True, text=True)
    # Windows variable names are case-insensitive; `set` prints Path, not PATH.
    env = {key.upper(): value for key, value in
           (line.split("=", 1) for line in output.splitlines() if "=" in line)}
    if "VCTOOLSINSTALLDIR" not in env:
        raise RuntimeError("MSVC environment unavailable")
    return env


def recipe_digests():
    return {"recipe_sha256": digest(Path(__file__)), "policy_sha256": digest(Path(policy.__file__)),
            "opus_patch_sha256": digest(OPUS_PATCH), "ffmpeg_patch_sha256": digest(FFMPEG_PATCH),
            "ffmpeg_vulkan_patches_sha256": {patch.name: digest(patch) for patch in FFMPEG_VULKAN_PATCHES}}


def inventory(prefix):
    receipt = prefix / RECEIPT
    return {p.relative_to(prefix).as_posix(): digest(p)
            for p in sorted(prefix.rglob("*")) if p.is_file() and p != receipt}


def check(prefix):
    data = json.loads((prefix / RECEIPT).read_text())
    if data["lock"] != LOCK or data["platform"] != "windows-x64":
        raise RuntimeError("SDK identity differs from the Windows dependency lock")
    for key, value in recipe_digests().items():
        if data.get(key) != value:
            raise RuntimeError("FFmpeg build recipe, policy or patches changed; rebuild the video SDK")
    if not set(REQUIRED).issubset(data["files"]):
        raise RuntimeError("SDK receipt lacks required libraries, headers or notices")
    if inventory(prefix) != data["files"]:
        raise RuntimeError("SDK installed files changed")
    policy.audit(prefix)


def build(prefix, offline):
    acquired = {name: sources.acquire("video-" + name, entry, offline) for name, entry in LOCK.items()}
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be positive")
    if not (MSYS2 / "usr/bin/bash.exe").is_file():
        raise FileNotFoundError("MSYS2 bash is required: " + str(MSYS2))
    env = msvc_environment()
    msvc_bin = Path(env["VCTOOLSINSTALLDIR"]) / "bin/Hostx64/x64"
    env["PATH"] = str(prefix / "bin") + os.pathsep + env["PATH"]
    # Python looks up child executables in its own PATH; resolve them in the MSVC one.
    if not (cl := shutil.which("cl", path=env["PATH"])) or Path(cl).parent.resolve() != msvc_bin.resolve():
        raise RuntimeError("The locked MSVC compiler is not first on the build PATH")
    for directory in ("bin", "lib", "include", "lib/pkgconfig"):
        (prefix / directory).mkdir(parents=True, exist_ok=True)
    BUILD.mkdir(parents=True, exist_ok=True)

    def run(command, directory):
        command = list(map(str, command))
        executable = shutil.which(command[0], path=env["PATH"])
        if not executable:
            raise FileNotFoundError(command[0] + " is not on the MSVC build PATH")
        subprocess.run([executable, *command[1:]], cwd=directory, env=env, check=True)

    def apply_patch(patch, directory):
        # GNU patch, as on Linux: the recorded patches rely on its default fuzz.
        subprocess.run([str(MSYS2 / "usr/bin/patch.exe"), "-p1", "--input", str(patch)],
                       cwd=directory, env=env, check=True)

    def fresh(name, source):
        target = BUILD / name
        if target.exists():
            shutil.rmtree(target)
        shutil.copytree(source, target)
        return target

    def cmake(name, source, options):
        directory = BUILD / name
        run(["cmake", "-S", source, "-B", directory, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
             "-DCMAKE_C_COMPILER=cl", "-DCMAKE_CXX_COMPILER=cl",
             "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded", "-DCMAKE_POLICY_DEFAULT_CMP0091=NEW",
             "-DCMAKE_INSTALL_PREFIX=" + prefix.as_posix(), "-DCMAKE_INSTALL_LIBDIR=lib",
             "-DBUILD_SHARED_LIBS=OFF", *("-D" + key + "=" + value for key, value in options.items())], BUILD)
        run(["cmake", "--build", directory, "--parallel", jobs], BUILD)
        return directory

    # NASM: its release archive carries generated sources, so MSVC nmake builds it alone.
    nasm = fresh("nasm-source", acquired["nasm"])
    run(["nmake", "/nologo", "/f", "Mkfiles/msvc.mak"], nasm)
    shutil.copy2(nasm / "nasm.exe", prefix / "bin/nasm.exe")
    perl = (MSYS2 / "usr/bin/perl.exe").as_posix()
    aom = cmake("aom", acquired["aom"], {
        "ENABLE_TESTS": "OFF", "ENABLE_EXAMPLES": "OFF", "ENABLE_TOOLS": "OFF", "ENABLE_DOCS": "OFF",
        "CONFIG_AV1_HIGHBITDEPTH": "1", "ENABLE_NASM": "ON", "PERL_EXECUTABLE": perl,
        "CMAKE_ASM_NASM_COMPILER": (prefix / "bin/nasm.exe").as_posix()})
    run(["cmake", "--install", aom], BUILD)
    # zlib: only the static library and headers. FFmpeg's MSVC toolchain maps -lz to zlib.lib.
    zlib = cmake("zlib", acquired["zlib"], {})
    stale = prefix / "lib/z.lib"
    if stale.exists():
        stale.unlink()
    shutil.copy2(zlib / "zlibstatic.lib", prefix / "lib/zlib.lib")
    shutil.copy2(acquired["zlib"] / "zlib.h", prefix / "include/zlib.h")
    # FFmpeg's config.h defines HAVE_UNISTD_H as 0; zconf.h only tests whether it is
    # defined and would then include <unistd.h>, which MSVC lacks. Test the value.
    zconf = (zlib / "zconf.h").read_text()
    if ZCONF_UNISTD[0] not in zconf:
        raise RuntimeError("zconf.h no longer has the expected HAVE_UNISTD_H test")
    (prefix / "include/zconf.h").write_text(zconf.replace(*ZCONF_UNISTD))
    opus_source = fresh("opus-source", acquired["opus"])
    apply_patch(OPUS_PATCH, opus_source)
    opus = cmake("opus-patched", opus_source, {"OPUS_BUILD_TESTING": "OFF", "OPUS_BUILD_PROGRAMS": "OFF",
                                                 # Opus overrides CMAKE_MSVC_RUNTIME_LIBRARY itself.
                                                 "OPUS_STATIC_RUNTIME": "ON"})
    run(["cmake", "--install", opus], BUILD)

    ffmpeg_source = fresh("ffmpeg-source", acquired["ffmpeg"])
    for patch in FFMPEG_VULKAN_PATCHES:
        # As in the Linux recipe: a release that already contains a correction verifies in
        # reverse and is left alone; --force keeps --batch from silently undoing the direction.
        command = [str(MSYS2 / "usr/bin/patch.exe"), "--batch", "-p1", "--input", str(patch)]
        present = subprocess.run([*command, "--reverse", "--dry-run", "--force"], cwd=ffmpeg_source, env=env,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if present.returncode:
            subprocess.run([*command, "--forward"], cwd=ffmpeg_source, env=env, check=True)
        else:
            print(f"FFmpeg correction verified in source: {patch.name}")
    apply_patch(FFMPEG_PATCH, ffmpeg_source)
    ffmpeg = BUILD / "ffmpeg-patched"
    if ffmpeg.exists():
        shutil.rmtree(ffmpeg)
    ffmpeg.mkdir(parents=True)
    vulkan = Path(env.get("VULKAN_SDK") or os.environ.get("VULKAN_SDK") or
                  subprocess.check_output(["powershell", "-NoProfile", "-Command",
                      "[Environment]::GetEnvironmentVariable('VULKAN_SDK','Machine')"], text=True).strip())
    if not (vulkan / "Include/vulkan/vulkan.h").is_file():
        raise FileNotFoundError("Vulkan SDK headers are required: " + str(vulkan))
    command = [msys(ffmpeg_source / "configure"), "--toolchain=msvc", "--prefix=" + prefix.as_posix(),
               *policy.CONFIGURE,
               "--extra-cflags=-I" + (prefix / "include").as_posix() + " -I" + (vulkan / "Include").as_posix(),
               "--extra-ldflags=-LIBPATH:" + (prefix / "lib").as_posix()]
    shell_env = {**env, "MSYS2_PATH_TYPE": "inherit", "CHERE_INVOKING": "1", "MSYSTEM": "MSYS",
                 "PKG_CONFIG_PATH": msys(prefix / "lib/pkgconfig")}
    # MSYS2's coreutils `link` would shadow MSVC's linker; put MSVC first.
    # The login profile resets PKG_CONFIG_PATH, so set it inside the shell.
    prologue = (f"export PATH={shlex.quote(msys(msvc_bin))}:{shlex.quote(msys(prefix / 'bin'))}:$PATH "
                f"PKG_CONFIG_PATH={shlex.quote(msys(prefix / 'lib/pkgconfig'))} && ")

    def bash(script):
        subprocess.run([str(MSYS2 / "usr/bin/bash.exe"), "-lc", prologue + script],
                       cwd=ffmpeg, env=shell_env, check=True)

    bash(" ".join(map(shlex.quote, command)))
    policy.audit_configuration(ffmpeg)
    bash(f"make -j{jobs}")
    bash("make install")
    # FFmpeg's MSVC install puts import libraries beside the DLLs; CMake links lib/*.lib.
    for library in ("avcodec", "avformat", "avfilter", "avutil", "swscale", "swresample"):
        shutil.move(prefix / "bin" / (library + ".lib"), prefix / "lib" / (library + ".lib"))

    licenses = prefix / "licenses"
    licenses.mkdir(parents=True, exist_ok=True)
    for name, source in acquired.items():
        for pattern in ("COPYING*", "LICENSE*", "PATENTS*", "*_COPYING"):
            for notice in source.glob(pattern):
                if notice.is_file():
                    shutil.copy2(notice, licenses / (name + "-" + notice.name))
    bundle = prefix / "sources"
    if bundle.exists():
        shutil.rmtree(bundle)
    (bundle / "archives").mkdir(parents=True)
    (bundle / "tools/patches").mkdir(parents=True)
    for name, entry in LOCK.items():
        archive = CACHE / "archives/image" / f'video-{name}-{entry["commit"]}.tar.gz'
        shutil.copy2(archive, bundle / "archives" / archive.name)
    for script in ("setup_video_windows.py", "video_codec_policy.py", "setup_oiio.py", "setup_ocio.py",
                   "build_parallelism.py"):
        shutil.copy2(ROOT / "tools" / script, bundle / "tools" / script)
    for patch in (OPUS_PATCH, FFMPEG_PATCH, *FFMPEG_VULKAN_PATCHES):
        shutil.copy2(patch, bundle / "tools/patches" / patch.name)
    shutil.copy2(ROOT / "dependencies.lock.json", bundle / "dependencies.lock.json")
    (bundle / "REBUILD.txt").write_text(
        "Vecto restricted FFmpeg corresponding source (Windows x64)\n"
        "FFmpeg: LGPL-2.1-or-later; libaom, libopus, zlib and NASM have separate notices in ../.\n"
        "Original, checksum-verified source archives plus local changes are included.\n"
        "Prerequisites: Python 3.12+, Visual Studio with MSVC " + QT_TOOLSET + ", CMake, Ninja, Git,\n"
        "the Vulkan SDK, and MSYS2 with make, pkgconf, perl and diffutils (shell tools only).\n"
        "From this directory, without a source download (PowerShell):\n"
        "  $env:VECTO_SDK_CACHE = \"$PWD\\cache\"\n"
        "  New-Item -ItemType Directory -Force cache\\archives\\image\n"
        "  Copy-Item archives\\* cache\\archives\\image\\\n"
        "  python tools\\setup_video_windows.py --build --offline\n"
        "Build flags and changes are recorded in build-recipe.json; actual codec inventories\n"
        "are in ../codec-policy.json. Shared FFmpeg DLLs remain replaceable.\n"
        "No patent clearance is asserted.\n")
    (bundle / "build-recipe.json").write_text(json.dumps({
        "configure": command, "toolchain": "msvc " + QT_TOOLSET, "msvc_runtime": "MultiThreaded",
        "shell": "MSYS2 (tools only)",
        "source_changes": {"opus": "tools/patches/" + OPUS_PATCH.name,
                           "ffmpeg": ["tools/patches/" + patch.name for patch in (*FFMPEG_VULKAN_PATCHES, FFMPEG_PATCH)],
                           "zlib": "installed zconf.h: '" + ZCONF_UNISTD[0].strip() + "' -> '"
                                   + ZCONF_UNISTD[1].strip() + "' (build-time header only)"},
        "parallel_jobs": int(jobs), "policy": policy.POLICY}, indent=2) + "\n")
    (prefix / "codec-policy.json").write_text(json.dumps(policy.audit(prefix), indent=2) + "\n")
    receipt = {"lock": LOCK, "platform": "windows-x64", **recipe_digests(), "files": inventory(prefix)}
    (prefix / RECEIPT).write_text(json.dumps(receipt, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--prefix", type=Path, default=PREFIX)
    args = parser.parse_args()
    if platform.system() != "Windows" or platform.machine() not in ("AMD64", "x86_64"):
        parser.error("This recipe requires Windows x64")
    prefix = args.prefix.resolve()
    if args.build:
        build(prefix, args.offline)
    check(prefix)
    print("Restricted FFmpeg video/audio runtime verified (Windows x64)")


if __name__ == "__main__":
    main()
