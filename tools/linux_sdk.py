"""Shared build and receipt utilities for the native Linux SDK recipes."""
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess

ROOT = Path(__file__).resolve().parents[1]
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent / ".vecto-sdk-cache-linux-x64"))


# Distributed libraries must not contain the builder's folders (asserts, __FILE__).
NEUTRAL_CACHE = "/vecto-sdk"
PATH_MAP = f"-ffile-prefix-map={CACHE}={NEUTRAL_CACHE}"


def require_linux():
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        raise RuntimeError("This SDK recipe requires Linux x86-64")


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def build(source, directory, prefix, options, *, shared=False, dependencies=()):
    require_linux()
    values = {
        "CMAKE_BUILD_TYPE": "Release", "CMAKE_POSITION_INDEPENDENT_CODE": True,
        "CMAKE_INSTALL_PREFIX": prefix, "CMAKE_INSTALL_LIBDIR": "lib",
        "CMAKE_PREFIX_PATH": ";".join(map(str, (prefix, *dependencies))),
        "CMAKE_FIND_USE_PACKAGE_REGISTRY": False,
        "CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY": False,
        "BUILD_SHARED_LIBS": shared, "BUILD_TESTING": False,
        "CMAKE_BUILD_RPATH_USE_ORIGIN": True,
        "CMAKE_C_FLAGS": PATH_MAP, "CMAKE_CXX_FLAGS": PATH_MAP,
        "CMAKE_INSTALL_RPATH": ";".join(map(str, ("$ORIGIN", *(p / "lib" for p in dependencies)))),
        **options,
    }
    arguments = ["cmake", "-S", str(source), "-B", str(directory), "-G", "Ninja"]
    arguments += [f"-D{key}=" + ("ON" if value is True else "OFF" if value is False else str(value))
                  for key, value in values.items()]
    subprocess.run(arguments, check=True)
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be positive")
    subprocess.run(["cmake", "--build", str(directory), "--parallel", jobs,
                    "--target", "install"], check=True)


def write_receipt(prefix, name, lock, **extra):
    receipt = prefix / name
    data = {"lock": lock, "platform": "linux-x64", **extra,
            "files": {p.relative_to(prefix).as_posix(): digest(p)
                      for p in sorted(prefix.rglob("*")) if p.is_file() and p != receipt}}
    receipt.write_text(json.dumps(data, indent=2) + "\n")


def check_receipt(prefix, name, lock, required):
    receipt = prefix / name
    data = json.loads(receipt.read_text())
    if data["lock"] != lock or data["platform"] != "linux-x64":
        raise RuntimeError("SDK identity differs from the Linux dependency lock")
    if not set(required).issubset(data["files"]):
        raise RuntimeError("SDK receipt lacks required libraries, headers or notices")
    actual = {p.relative_to(prefix).as_posix() for p in prefix.rglob("*")
              if p.is_file() and p != receipt}
    if actual != set(data["files"]):
        raise RuntimeError("SDK installed file inventory changed")
    for relative, expected in data["files"].items():
        path = (prefix / relative).resolve()
        if not path.is_relative_to(prefix.resolve()) or digest(path) != expected:
            raise RuntimeError("SDK installed file changed: " + relative)
    return data
