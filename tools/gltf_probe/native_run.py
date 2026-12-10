#!/usr/bin/env python3
"""Native Linux canvas gate with correlated FIFO presentation completion polling."""
import hashlib
import json
import os
from pathlib import Path
import re
import resource
import subprocess
import sys
import time

root = Path(__file__).resolve().parents[2]
out = root / 'out/gltf-probe'
build = root / 'out/build/linux-x64-release'
exe = build / 'tools/gltf_probe/vecto-gltf-ring'
env = os.environ.copy()
env.update({
    'QT_QPA_PLATFORM': 'xcb',
    'QT_SCREEN_SCALE_FACTORS': '1',
    'QT_SCALE_FACTOR': '1',
    'QT_ENABLE_HIGHDPI_SCALING': '0',
    'VECTO_GLTF_PROBE_EXTERNAL': '1',
    'VECTO_GLTF_PROBE_SCENE': '1',
    'VECTO_GLTF_PROBE_VECTO_PAINT': '1',
    'VK_ADD_LAYER_PATH': str(out / 'validation/root/usr/share/vulkan/explicit_layer.d'),
    'VK_INSTANCE_LAYERS': 'VK_LAYER_KHRONOS_validation',
    'VK_LAYER_ENABLES': 'VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT',
    'VK_LOADER_DEBUG': 'layer',
    'LD_LIBRARY_PATH': str(out / 'validation/root/usr/lib/x86_64-linux-gnu') + os.pathsep + env.get('LD_LIBRARY_PATH', ''),
})
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
# Ninja dry-run cannot prove freshness for a root build with CONFIGURE_DEPENDS:
# its phony VerifyGlobs edge always predicts a CMake rerun. Check the complete
# source/header/build-script dependency scope against the qualified executable.
sources = [p for folder in ('src', 'include', 'cmake', 'tools/gltf_probe')
           for p in (root / folder).rglob('*') if p.is_file() and p.suffix in ('.cpp', '.hpp', '.inc', '.cmake', '.txt', '.mat')]
sources.append(root / 'CMakeLists.txt')
if not exe.is_file() or any(p.stat().st_mtime_ns > exe.stat().st_mtime_ns for p in sources):
    raise RuntimeError('Native executable is stale; build the target before qualification')
result = subprocess.run([str(exe), 'native'], cwd=root, env=env, text=True, capture_output=True, timeout=180)
text = result.stdout + result.stderr
prefix = 'general-native' if env.get('VECTO_GLTF_PROBE_SOURCE') else 'native'
log = out / f'{prefix}-{time.time_ns()}.log'
log.write_text(text)
diagnostics = re.findall(r'(?im)^.*(?:Validation Error|Validation Warning|VUID-|Probe failure).*$' ,text)
loaded = 'Insert instance layer' in text and 'VK_LAYER_KHRONOS_validation' in text
summary = re.search(r'(?m)^Success: native_queue_present=.*$', text)
completion = re.findall(r'(?m)^Native (?:request|paint)-to-present-completion-observed: extent=(1024|2048) samples=([1-9][0-9]*) ', text)
report = {
    'passed': result.returncode == 0 and not diagnostics and loaded and bool(summary) and len(completion) == 4,
    'exit_code': result.returncode,
    'validation_layer_loaded': loaded,
    'diagnostics': diagnostics,
    'executable': str(exe),
    'executable_sha256': hashlib.sha256(exe.read_bytes()).hexdigest(),
    'log': str(log),
    'measurements': re.findall(r'(?m)^(?:Native |Scheduler |Vecto paint|Budget ledger).*$', text),
    'summary': summary.group(0) if summary else None,
    'source_asset': env.get('VECTO_GLTF_PROBE_SOURCE'),
    'captures': [str(out / f'{prefix}-{size}.png') for size in (1024,2048)],
    'limits': ['Synthetic commands, not physical input-to-photon', 'FIFO vkWaitForPresentKHR completion observed; driver timing and polling delay are not precise scanout timestamps',
               'Existing native swapchain capacity growth/shutdown can drain GPU',
               'Paint renderer tiles, not pointer/tool stroke workflow', 'General imported asset' if env.get('VECTO_GLTF_PROBE_SOURCE') else 'Fixed fixture', 'Not hierarchy/importer UI adoption'],
}
(out / f'{prefix}-report.json').write_text(json.dumps(report, indent=2)+'\n')
if not report['passed']:
    print(f'ERROR: native proof failed; inspect {log}', file=sys.stderr)
    print('\n'.join(diagnostics[:8]), file=sys.stderr)
    sys.exit(1)
print('Success: native Linux canvas gate; validation clean, two offline native captures saved.')
