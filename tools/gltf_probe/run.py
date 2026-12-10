#!/usr/bin/env python3
"""Run the offline ring gate; validation diagnostics fail even with process exit 0."""
import argparse
import json
import hashlib
from preview import save_preview
import os
from pathlib import Path
import re
import resource
import subprocess
import sys
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scheduler", action="store_true", help="Exercise worker-owned frontend and UI-owned production Ganesh")
    parser.add_argument("--mode", choices=("single", "dedicated"), required=True)
    parser.add_argument("--paint", choices=("float", "solid", "vecto"), default="float")
    parser.add_argument("--scene", action="store_true")
    parser.add_argument("--msaa", action="store_true")
    parser.add_argument("--build-dir", default="ring-build")
    parser.add_argument("--hold-ms", type=int, choices=range(0,51), default=0)
    parser.add_argument("--unsafe-acquire", action="store_true", help="Reproduce unsupported acquire-failure behavior")
    parser.add_argument("--repetitions", type=int, choices=range(1,11), default=1)
    parser.add_argument("--vecto-device", action="store_true")
    parser.add_argument("--external", action="store_true")
    parser.add_argument("--large", action="store_true", help="Use bounded 1024/2048-pixel targets")
    parser.add_argument("--budget-mib", type=int, choices=range(64,2049), default=1280)
    args = parser.parse_args()
    if args.scheduler and not (args.external and args.scene and args.paint == "vecto"):
        raise RuntimeError("Scheduler requires --external --scene --paint vecto")
    root = Path(__file__).resolve().parents[2]
    output = root / "out/gltf-probe"
    layer = output / "validation/root/usr/share/vulkan/explicit_layer.d"
    library = output / "validation/root/usr/lib/x86_64-linux-gnu"
    if not (layer / "VkLayer_khronos_validation.json").is_file():
        raise RuntimeError("Local Khronos validation layer is required")
    executable = output / args.build_dir / "vecto-gltf-ring"
    sources = [*Path(__file__).parent.glob("*.cpp"), *Path(__file__).parent.glob("*.hpp"), Path(__file__).parent / "CMakeLists.txt"]
    if not executable.is_file() or any(path.stat().st_mtime_ns > executable.stat().st_mtime_ns for path in sources):
        raise RuntimeError("Probe executable is missing or older than its source; build successfully before running")
    freshness = subprocess.run(["ninja", "-C", str(executable.parent), "-n"],
        capture_output=True, text=True, timeout=15)
    if freshness.returncode or "ninja: no work to do." not in freshness.stdout:
        raise RuntimeError("Build dependencies changed; build successfully before running")
    with executable.open("rb") as binary:
        executable_sha256 = hashlib.file_digest(binary, "sha256").hexdigest()
    environment = os.environ.copy()
    environment.pop("VECTO_GLTF_PROBE_EXTERNAL",None)
    if args.external:
        if args.paint != "vecto" or args.vecto_device or args.mode != "single":
            raise RuntimeError("External bridge requires single private producer, production paint and no device leases")
        environment["VECTO_GLTF_PROBE_EXTERNAL"]="1"
    environment["VECTO_GLTF_PROBE_BUDGET_MIB"] = str(args.budget_mib)
    environment.pop("VECTO_GLTF_PROBE_LARGE", None)
    if args.large:
        environment["VECTO_GLTF_PROBE_LARGE"] = "1"
    environment.pop("VECTO_GLTF_PROBE_VECTO_DEVICE", None)
    if args.vecto_device:
        environment["VECTO_GLTF_PROBE_VECTO_DEVICE"] = "1"
    environment["VECTO_GLTF_PROBE_REPETITIONS"] = str(args.repetitions)
    environment.pop("VECTO_GLTF_PROBE_UNSAFE_ACQUIRE", None)
    if args.unsafe_acquire:
        environment["VECTO_GLTF_PROBE_UNSAFE_ACQUIRE"] = "1"
    environment.pop("VECTO_GLTF_PROBE_HOLD_MS", None)
    if args.hold_ms:
        environment["VECTO_GLTF_PROBE_HOLD_MS"] = str(args.hold_ms)
    environment.pop("VECTO_GLTF_PROBE_VECTO_PAINT", None)
    if args.paint == "vecto":
        environment["VECTO_GLTF_PROBE_VECTO_PAINT"] = "1"
    environment.pop("VECTO_GLTF_PROBE_MSAA", None)
    if args.msaa:
        environment["VECTO_GLTF_PROBE_MSAA"] = "1"
    environment.pop("VECTO_GLTF_PROBE_SCENE", None)
    if args.scene:
        environment["VECTO_GLTF_PROBE_SCENE"] = "1"
    environment.pop("VECTO_GLTF_PROBE_SOLID_PAINT", None)
    if args.paint == "solid":
        environment["VECTO_GLTF_PROBE_SOLID_PAINT"] = "1"
    environment["VK_ADD_LAYER_PATH"] = str(layer)
    environment["LD_LIBRARY_PATH"] = str(library) + os.pathsep + environment.get("LD_LIBRARY_PATH", "")
    environment["VK_INSTANCE_LAYERS"] = "VK_LAYER_KHRONOS_validation"
    environment["VK_LAYER_ENABLES"] = "VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT"
    environment["VK_LOADER_DEBUG"] = "layer"
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    try:
        result = subprocess.run([str(executable), "scheduler" if args.scheduler else args.mode],
            cwd=root, env=environment, capture_output=True, text=True, timeout=45 * args.repetitions)
        text = result.stdout + result.stderr
        code = result.returncode
    except subprocess.TimeoutExpired as error:
        text = (error.stdout or b"").decode(errors="replace") + (error.stderr or b"").decode(errors="replace")
        code = 124
    prefix = ("scheduler-" if args.scheduler else "") + ("external-" if args.external else "") + ("scene-" if args.scene else "ring-") + ("msaa-" if args.msaa else "") + ("held-" if args.hold_ms else "") + ("unsafe-" if args.unsafe_acquire else "") + ("repeat-" if args.repetitions>1 else "") + ("leased-" if args.vecto_device else "") + ("large-" if args.large else "")
    log = output / (prefix + args.mode + "-" + args.paint + "-" + str(time.time_ns()) + ".log")
    log.write_text(text)
    diagnostics = re.findall(r"(?im)^.*(?:Validation Error|Validation Warning|VUID-|Probe failure|Clear mismatch).*$", text)
    summary = re.search(r"Success: mode=([^\n]+)", text)
    layer_loaded = "VK_LAYER_KHRONOS_validation" in text and "Insert instance layer" in text
    passed = code == 0 and not diagnostics and summary is not None and layer_loaded
    previews = []
    if passed and args.scene and not args.scheduler:
        for extent in ((1024,2048) if args.large else (256,384)):
            destination = output / "scene/previews" / f"{log.stem}-{extent}.png"
            save_preview(output / f"scene/composited-{extent}.ppm", destination)
            previews.append(str(destination))
    materials = {}
    if args.scene:
        for name in ("fixture", "fixture_masked", "fixture_transparent"):
            package = output / "scene" / (name + ".filamat")
            materials[name] = hashlib.sha256(package.read_bytes()).hexdigest()
    fixture_manifest = json.loads((output / "scene/manifest.json").read_text()) if args.scene else None
    if fixture_manifest:
        for name, expected in fixture_manifest["sha256"].items():
            if hashlib.sha256((output / "scene" / name).read_bytes()).hexdigest() != expected:
                raise RuntimeError("Fixture manifest fingerprint mismatch: " + name)
    report = {"fixture_manifest": fixture_manifest, "material_packages_sha256": materials, "executable": str(executable), "executable_sha256": executable_sha256,
              "scheduler": args.scheduler, "previews": previews, "mode": args.mode, "paint": args.paint, "scene": args.scene, "msaa": args.msaa, "hold_ms": args.hold_ms, "admission": not args.unsafe_acquire, "repetitions": args.repetitions, "vecto_device": args.vecto_device, "external": args.external, "large": args.large, "budget_mib": args.budget_mib, "passed": passed, "exit_code": code,
              "validation_layer_loaded": layer_loaded, "diagnostics": diagnostics,
              "scope": ("Animated cgltf fixture" if args.scene else "F16 patches") + (" with production Vecto paint-tile renderer" if args.paint == "vecto" else " with synthetic Skia paint"),
              "summary": summary.group(1) if summary else None,
              "offline_checks": re.findall(r"(?m)^(?:Scheduler |Material |Offline |Imported camera|Exact repeated-seek|Vecto paint|Cached Vecto paint|Memory checkpoint|External |Production queue leases|Cancellation verified|Headless admission|Budget ledger)[^\n]+", text), "log": str(log)}
    (output / (prefix + args.mode + "-" + args.paint + ".json")).write_text(json.dumps(report, indent=2) + "\n")
    if not passed:
        print(f"ERROR: {args.mode} ring gate failed; inspect {log}", file=sys.stderr)
        for diagnostic in diagnostics[:8]:
            print(diagnostic, file=sys.stderr)
        return 1
    print(f"Success: {args.mode} {prefix[:-1]} gate; validation clean, offline checks completed.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        sys.exit(1)
