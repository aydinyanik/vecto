#!/usr/bin/env python3
"""Exercise production desktop glTF placement, paint, persistence and output."""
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
evidence = out / f'workflow-{time.time_ns()}'
evidence.mkdir()
env = os.environ.copy()
env.update({
    'QT_QPA_PLATFORM': 'xcb',
    'QT_SCALE_FACTOR': '1',
    'QT_SCREEN_SCALE_FACTORS': '1',
    'VK_ADD_LAYER_PATH': str(out / 'validation/root/usr/share/vulkan/explicit_layer.d'),
    'VK_INSTANCE_LAYERS': 'VK_LAYER_KHRONOS_validation',
    'VK_LAYER_ENABLES': 'VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT',
    'VK_LOADER_DEBUG': 'layer',
    'LD_LIBRARY_PATH': str(out / 'validation/root/usr/lib/x86_64-linux-gnu') + os.pathsep + env.get('LD_LIBRARY_PATH', ''),
})
def compiler_count():
    count = 0
    for entry in Path('/proc').glob('[0-9]*/comm'):
        try:
            count += entry.read_text().strip() in ('cc1plus', 'clang', 'clang++', 'cc1')
        except (FileNotFoundError, PermissionError, ProcessLookupError):
            pass
    return count

compilers_before = compiler_count()
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
log = evidence / 'desktop.log'
host_samples = []
with log.open('w') as stream:
    command = [str(root / 'out/build/linux-x64-release/vecto-gltf-workflow'), str(evidence), str(out / 'stress/qualification.glb')]
    if env.get('VECTO_GLTF_GDB'):
        command = ['gdb', '--batch', '-ex', 'run', '-ex', 'thread apply all bt 12', '--args'] + command
    if env.get('VECTO_GLTF_FILAMENT_PERFORMANCE_QUALIFY'):
        started = time.monotonic()
        with subprocess.Popen(command, cwd=root, env=env, stdout=stream, stderr=subprocess.STDOUT) as process:
            while True:
                gpu = subprocess.run(['nvidia-smi', '--query-gpu=utilization.gpu,memory.used', '--format=csv,noheader,nounits'], capture_output=True, text=True, check=False)
                host_samples.append({'elapsed_seconds': time.monotonic()-started, 'compilers': compiler_count(),
                                     'load_average': os.getloadavg(), 'device_gpu_utilization_and_mib': gpu.stdout.strip()})
                (evidence / 'host-load.json').write_text(json.dumps(host_samples, indent=2)+'\n')
                remaining = 1050-(time.monotonic()-started)
                if remaining <= 0:
                    process.kill(); process.wait()
                    raise subprocess.TimeoutExpired(command, 1050)
                try:
                    process.wait(timeout=min(30, remaining))
                    break
                except subprocess.TimeoutExpired:
                    pass
            result = subprocess.CompletedProcess(command, process.returncode)
    else:
        result = subprocess.run(command, cwd=root, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=240)

compilers_after = compiler_count()
text = log.read_text()
diagnostics = re.findall(r'(?im)^.*(?:Validation Error|Validation Warning|VUID-|glTF desktop workflow:|Missing production file browser|terminate called).*$', text)
loaded = 'Insert instance layer' in text and 'VK_LAYER_KHRONOS_validation' in text
expected = ('Diagnostic complete: Filament shared-scene timing' if env.get('VECTO_GLTF_FILAMENT_PERFORMANCE_DIAGNOSTIC') else
            'Success: Filament shared-scene performance' if env.get('VECTO_GLTF_FILAMENT_PERFORMANCE_QUALIFY') else
            'Success: Filament/native switching' if env.get('VECTO_GLTF_FILAMENT_QUALIFY') else 'Success: production Place')
passed = result.returncode == 0 and not diagnostics and loaded and expected in text
report = {'passed': passed, 'qualification': not bool(env.get('VECTO_GLTF_FILAMENT_PERFORMANCE_DIAGNOSTIC')), 'exit_code': result.returncode, 'validation_loaded': loaded,
          'diagnostics': diagnostics, 'evidence': str(evidence),
          'artifacts': [p.name for p in evidence.iterdir() if p.suffix in ('.png', '.vecto')]}
timing = re.search(r'^Desktop latency: (.*)$', text, re.MULTILINE)
report['desktop_timing'] = dict(re.findall(r'(\w+)=([^ ]+)', timing.group(1))) if timing else None
report['external_compilers_before_after'] = [compilers_before, compilers_after]
report['host_samples'] = host_samples
report['timing_scope'] = 'Sequential synthetic timeline request through first actual FIFO submission of sampled glTF revision and observed completion; not physical input-to-photon or the native 10x60s throughput gate.'
(evidence / 'report.json').write_text(json.dumps(report, indent=2)+'\n')
(out / ('workflow-debug-report.json'  if env.get('VECTO_GLTF_GDB') else 'workflow-report.json')).write_text(json.dumps(report, indent=2)+'\n')
if not passed:
    print(f'ERROR: glTF desktop workflow failed; inspect {log}', file=sys.stderr)
    print('\n'.join(diagnostics[:8]), file=sys.stderr)
    sys.exit(1)
print('Success: production glTF workflow; Vulkan validation clean.')
