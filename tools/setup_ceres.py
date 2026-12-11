"""Provision the pinned, minimal static Ceres Solver SDK for the optional camera solver."""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tarfile
import urllib.request

from build_parallelism import msbuild_arguments
import linux_sdk
from linux_sdk import digest
import setup_eigen as eigen

ROOT = Path(__file__).resolve().parents[1]
LOCK = json.loads((ROOT / "dependencies.lock.json").read_text())["ceres"]
LINUX = platform.system() == "Linux"
PLATFORM = "linux-x64" if LINUX else "msvc-x64"
CACHE = Path(os.environ.get("VECTO_SDK_CACHE", ROOT.parent /
                           (".vecto-sdk-cache-linux-x64" if LINUX else ".vecto-sdk-cache")))
LANE = f'ceres-{LOCK["version"]}-{PLATFORM}-static-release'
PREFIX = CACHE / "installed/ceres" / LANE
RECEIPT = "vecto-ceres-sdk.json"


def file_stamp(path):
    stat = path.stat()
    return [stat.st_size, stat.st_mtime_ns]


def stamps(prefix):
    return {p.relative_to(prefix).as_posix(): file_stamp(p)
            for p in sorted(prefix.rglob("*")) if p.is_file() and p.name != RECEIPT}


def inventory(prefix):
    return {p.relative_to(prefix).as_posix(): digest(p)
            for p in sorted(prefix.rglob("*")) if p.is_file() and p.name != RECEIPT}


def guard_prefix(prefix):
    resolved = prefix.resolve()
    owned_root = (CACHE / "installed/ceres").resolve()
    owned = resolved != owned_root and resolved.is_relative_to(owned_root)
    receipt = resolved / RECEIPT
    if not owned and receipt.is_file() and resolved != resolved.parent:
        data = json.loads(receipt.read_text())
        owned = data.get("platform") == PLATFORM and data.get("lock", {}).get("version") == LOCK["version"]
    if not owned:
        raise RuntimeError("Refusing to replace an unowned Ceres prefix: " + str(prefix))


def eigen_identity():
    # The verified Eigen headers this solver was compiled against (receipt inventory, not its stamps).
    data = json.loads((eigen.PREFIX / eigen.RECEIPT).read_text())
    return {"prefix": str(eigen.PREFIX), "lock": data["lock"], "files": data["files"]}


def build_options(prefix):
    # No SuiteSparse/CXSparse/METIS/LAPACK/CUDA/gflags/glog: Eigen's MPL2 dense and sparse
    # Cholesky back the Schur solvers, miniglog replaces glog. EIGEN_MPL2_ONLY turns any
    # inclusion of non-MPL2 Eigen code into a compile error.
    off = ("SUITESPARSE LAPACK USE_CUDA GFLAGS EIGENMETIS ACCELERATESPARSE BUILD_TESTING BUILD_EXAMPLES "
           "BUILD_BENCHMARKS BUILD_DOCUMENTATION BUILD_SHARED_LIBS EXPORT_BUILD_DIR PROVIDE_UNINSTALL_TARGET").split()
    options = {name: "OFF" for name in off}
    options.update({"MINIGLOG": "ON", "EIGENSPARSE": "ON", "SCHUR_SPECIALIZATIONS": "ON", "CUSTOM_BLAS": "ON",
                    "CMAKE_BUILD_TYPE": "Release", "CMAKE_POSITION_INDEPENDENT_CODE": "ON",
                    "CMAKE_INSTALL_PREFIX": str(prefix), "CMAKE_INSTALL_LIBDIR": "lib",
                    "Eigen3_DIR": str(eigen.PREFIX / "share/eigen3/cmake"),
                    # miniglog: warnings and errors only (no INFO / VLOG chatter on stderr).
                    "CMAKE_CXX_FLAGS": "-DEIGEN_MPL2_ONLY -DMAX_LOG_LEVEL=-1 " + linux_sdk.PATH_MAP if LINUX else
                    "/DEIGEN_MPL2_ONLY /DMAX_LOG_LEVEL=-1 /EHsc",
                    "CMAKE_FIND_USE_PACKAGE_REGISTRY": "OFF", "CMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY": "OFF"})
    if not LINUX:
        options["MSVC_USE_STATIC_CRT"] = "ON"
    return options


def check(prefix=PREFIX, quick=False):
    data = json.loads((prefix / RECEIPT).read_text())
    if data["lock"] != LOCK or data["platform"] != PLATFORM or data["options"] != build_options(prefix):
        raise RuntimeError("Ceres SDK provenance differs from its receipt")
    eigen.check(quick=quick)
    if data["eigen"] != eigen_identity():
        raise RuntimeError("Ceres SDK was built against another Eigen SDK")
    if quick:
        if data.get("file_stamps") != stamps(prefix):
            raise RuntimeError("Ceres SDK files changed; run tools/setup_ceres.py --check")
    else:
        if data["files"] != inventory(prefix):
            raise RuntimeError("Ceres SDK content differs from receipt")
        data["file_stamps"] = stamps(prefix)
        (prefix / RECEIPT).write_text(json.dumps(data, indent=2) + "\n")
    library = "lib/libceres.a" if LINUX else "lib/ceres.lib"
    required = {"licenses/ceres/LICENSE", "include/ceres/ceres.h", library}
    if not required.issubset(data["files"]):
        raise RuntimeError("Ceres SDK is missing its library, headers or license")
    if not any(p.endswith("CeresConfig.cmake") for p in data["files"]):
        raise RuntimeError("Ceres SDK has no CMake config")


def acquire(offline):
    archive = CACHE / "archives/ceres" / f'ceres-solver-{LOCK["version"]}.tar.gz'
    if not archive.exists():
        if offline:
            raise RuntimeError("Missing offline source: " + str(archive))
        archive.parent.mkdir(parents=True, exist_ok=True)
        temporary = archive.with_suffix(".download")
        urllib.request.urlretrieve(LOCK["source_url"], temporary)
        if digest(temporary) != LOCK["sha256"]:
            raise RuntimeError("Ceres source checksum mismatch")
        temporary.replace(archive)
    if digest(archive) != LOCK["sha256"]:
        raise RuntimeError("Ceres source checksum mismatch")
    destination = CACHE / "sources/ceres"
    destination.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive) as tar:
        members = tar.getmembers()
        tar.extractall(destination, filter="data")
        return destination / members[0].name.split("/")[0]


def build(prefix, offline):
    guard_prefix(prefix)
    eigen.check()
    source = acquire(offline)
    options = build_options(prefix)
    directory = CACHE / "build/ceres" / LANE
    # A receipt must describe only this recipe, never files left by a prior install.
    shutil.rmtree(prefix, ignore_errors=True)
    shutil.rmtree(directory, ignore_errors=True)
    generator = ["-G", "Ninja"] if LINUX else ["-G", "Visual Studio 18 2026", "-A", "x64",
        "-T", "v145,version=14.51.36231", "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded"]
    subprocess.run(["cmake", "-S", str(source), "-B", str(directory), *generator,
                    *(f"-D{k}={v}" for k, v in options.items())], check=True)
    jobs = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be positive")
    parallel = ["--parallel", jobs] if LINUX else msbuild_arguments()
    subprocess.run(["cmake", "--build", str(directory), "--config", "Release",
                    "--target", "install", *parallel], check=True)
    licenses = prefix / "licenses/ceres"
    licenses.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source / "LICENSE", licenses / "LICENSE")
    # The installed Eigen notices travel with the solver that compiles Eigen into Vecto.
    for notice in sorted((eigen.PREFIX / "licenses/eigen").glob("*")):
        shutil.copy2(notice, licenses / ("eigen-" + notice.name))
    (prefix / RECEIPT).write_text(json.dumps({"lock": LOCK, "platform": PLATFORM, "options": options,
        "eigen": eigen_identity(), "files": inventory(prefix)}, indent=2) + "\n")
    check(prefix)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--quick-check", action="store_true", help="Verify receipt and file sizes/mtimes without hashing")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--prefix", type=Path, default=PREFIX)
    args = parser.parse_args()
    if platform.system() not in ("Linux", "Windows") or platform.machine().lower() not in ("x86_64", "amd64"):
        raise RuntimeError("The Ceres SDK recipe supports Linux/Windows x64")
    if args.build:
        build(args.prefix, args.offline)
    else:
        check(args.prefix, quick=args.quick_check)
    print("Ceres camera-solver SDK verified")
