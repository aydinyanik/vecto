"""Vecto's bundled FFmpeg policy. External, user-selected installations are separate."""
import argparse
import ctypes
import json
import os
from pathlib import Path
import re
import shlex
import subprocess

POLICY = "open-codecs-2"
# PNG, QuickTime Animation and CineForm are royalty-free intermediate codecs for MOV.
ENCODERS = ("libaom_av1", "libopus", "rawvideo", "pcm_f32le", "png", "qtrle", "cfhd")
DECODERS = ("libaom_av1", "av1", "vp8", "vp9", "ffv1", "rawvideo", "png", "qtrle", "cfhd", "libopus", "vorbis", "flac",
            "pcm_u8", "pcm_s16le", "pcm_s16be", "pcm_s24le", "pcm_s24be", "pcm_s32le", "pcm_s32be",
            "pcm_f32le", "pcm_f32be", "pcm_f64le", "pcm_f64be")
PARSERS = ("av1", "vp8", "vp9", "opus", "vorbis", "flac")
# The MP4 muxer requires AC-3 header parsing; no AC-3 encoder/decoder is built.
# Container metadata and bitstream helpers are not decoding implementations.
CONTAINER_PARSERS = ("ac3",)
MUXERS = ("webm", "mp4", "mov", "rawvideo", "null", "wav", "pcm_f32le", "nut")
CONFIGURE = (
    "--disable-autodetect", "--disable-everything", "--disable-gpl", "--disable-nonfree", "--disable-version3",
    "--disable-static", "--enable-shared", "--disable-doc", "--disable-debug", "--disable-network",
    "--disable-ffplay", "--disable-avdevice", "--enable-ffmpeg", "--enable-ffprobe",
    "--enable-libaom", "--enable-libopus", "--enable-zlib", "--enable-swscale", "--enable-swresample", "--enable-avfilter",
    "--enable-pthreads", "--enable-vulkan", "--enable-hwaccel=av1_vulkan",
    "--enable-encoder=" + ",".join(ENCODERS), "--enable-decoder=" + ",".join(DECODERS),
    "--enable-parser=" + ",".join(PARSERS),
    "--enable-demuxer=rawvideo,matroska,mov,wav,ogg,flac,avi,ivf,nut",
    "--enable-muxer=" + ",".join(MUXERS), "--enable-protocol=file,pipe",
    "--enable-filter=scale,format,null,aresample,aformat,anull", "--pkg-config-flags=--static",
)
if os.name == "nt":
    # MSVC builds have no pthreads; FFmpeg's native Win32 threads replace them.
    CONFIGURE = tuple("--enable-w32threads" if option == "--enable-pthreads" else option
                      for option in CONFIGURE)


VULKAN_POLICY = "open-codecs-3-vulkan-av1"


def enable_vulkan_av1():
    """Linux video profile: the same open codecs plus GPU AV1 and upload."""
    global POLICY, ENCODERS, CONFIGURE
    POLICY = VULKAN_POLICY
    ENCODERS = (*ENCODERS, "av1_vulkan")
    CONFIGURE = tuple(
        "--enable-encoder=" + ",".join(ENCODERS)
        if option.startswith("--enable-encoder=") else
        option + ",hwupload" if option.startswith("--enable-filter=") else option
        for option in CONFIGURE
    )


def names(values):
    return {name.replace("libaom_av1", "libaom-av1") for name in values}


def require_exact(label, actual, expected):
    if actual != expected:
        raise RuntimeError(f"Bundled FFmpeg {label} differ: unexpected={sorted(actual - expected)}, "
                           f"missing={sorted(expected - actual)}")


def audit_configuration(build):
    text = (build / "config_components.h").read_text()
    for kind, allowed in (("ENCODER", ENCODERS), ("DECODER", DECODERS), ("PARSER", PARSERS + CONTAINER_PARSERS),
                          ("HWACCEL", ("av1_vulkan",)), ("MUXER", MUXERS)):
        actual = set(re.findall(r"^#define CONFIG_(\w+)_" + kind + r" 1$", text, re.M))
        require_exact(kind.lower(), actual, {name.upper() for name in allowed})


def audit(prefix):
    """Inspect both executable registries and the actual shared codec library."""
    executable = prefix / ("bin/ffmpeg.exe" if os.name == "nt" else "bin/ffmpeg")
    expected = {"encoders": names(ENCODERS), "decoders": names(DECODERS)}
    inventories = {}
    for kind, allowed in expected.items():
        result = subprocess.run([str(executable), "-hide_banner", "-" + kind], check=True,
                                text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout
        actual = set(re.findall(r"^ [VAS][A-Z.]{5}\s+(\S+)\s", result, re.M)) - {"="}
        require_exact(kind, actual, allowed)
        inventories[kind] = sorted(actual)
    dll_directory = os.add_dll_directory(str(prefix / "bin")) if os.name == "nt" else None
    libraries = list((prefix / "bin").glob("avcodec-*.dll")) if os.name == "nt" else [prefix / "lib/libavcodec.so"]
    if len(libraries) != 1:
        raise RuntimeError("Expected exactly one bundled shared libavcodec")
    library = ctypes.CDLL(str(libraries[0]))
    if dll_directory:
        dll_directory.close()
    class Codec(ctypes.Structure):
        _fields_ = [("name", ctypes.c_char_p)]
    library.av_codec_iterate.argtypes = [ctypes.POINTER(ctypes.c_void_p)]
    library.av_codec_iterate.restype = ctypes.POINTER(Codec)
    library.av_codec_is_encoder.argtypes = [ctypes.POINTER(Codec)]
    library.av_codec_is_decoder.argtypes = [ctypes.POINTER(Codec)]
    library.avcodec_license.restype = ctypes.c_char_p
    library.avcodec_configuration.restype = ctypes.c_char_p
    if library.avcodec_license() != b"LGPL version 2.1 or later":
        raise RuntimeError("Bundled FFmpeg must be LGPL-2.1-or-later, without GPL/nonfree/version3 components")
    configuration = library.avcodec_configuration().decode()
    for option in CONFIGURE:
        if option not in shlex.split(configuration):
            raise RuntimeError("Bundled FFmpeg lacks required build option: " + option)
    state = ctypes.c_void_p()
    actual = {"encoders": set(), "decoders": set()}
    while codec := library.av_codec_iterate(ctypes.byref(state)):
        for kind, predicate in (("encoders", library.av_codec_is_encoder), ("decoders", library.av_codec_is_decoder)):
            if predicate(codec):
                actual[kind].add(codec.contents.name.decode())
    for kind, allowed in expected.items():
        require_exact("library " + kind, actual[kind], allowed)
    return {"policy": POLICY, **inventories, "configuration": configuration}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", type=Path)
    args = parser.parse_args()
    audit(args.prefix.resolve())
    print("Bundled FFmpeg compiled-codec policy verified")
