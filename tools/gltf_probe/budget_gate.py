#!/usr/bin/env python3
"""Negative admission gate, separate from GPU/render/synchronization acceptance."""
import json
import os
from pathlib import Path
import subprocess


def main():
    root = Path(__file__).resolve().parents[2]
    binary = root / "out/gltf-probe/paint-build/vecto-gltf-ring"
    environment = os.environ.copy()
    environment["VECTO_GLTF_PROBE_BUDGET_MIB"] = "64"
    result = subprocess.run([str(binary), "dedicated"], cwd=root, env=environment,
                            capture_output=True, text=True, timeout=15)
    output = result.stdout + result.stderr
    passed = (result.returncode == 2 and "Budget rejected before engine/device creation:" in output
              and "FEngine" not in output)
    report = {"passed": passed, "exit_code": result.returncode, "budget_mib": 64,
              "scope": "CPU admission rejection only; no GPU validation claim", "output": output}
    (root / "out/gltf-probe/budget-rejection.json").write_text(json.dumps(report, indent=2) + "\n")
    if not passed:
        raise RuntimeError("Insufficient budget was not rejected before engine/device creation")
    print("Success: insufficient budget rejected before engine/device creation.")


if __name__ == "__main__":
    main()
