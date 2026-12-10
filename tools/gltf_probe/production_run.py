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
env['VECTO_GLTF_TIMING']='1'
env['VECTO_GLTF_PROBE_SOURCE'] = str(out / 'stress/qualification.glb')
stress = bool(env.get('VECTO_GLTF_PRODUCTION_STRESS'))
debug = bool(env.get('VECTO_GLTF_GDB') or env.get('VECTO_GLTF_BACKTRACE'))
log = out / f"production-{'debug' if debug else 'stress' if stress else 'smoke'}-{time.time_ns()}.log"
host_load = []
def sample_host(completed):
    census = subprocess.run(['ps', '-C', 'cc1plus,clang,clang-19,clang++,clang++-19,cmake,ninja',
                             '-o', 'comm=,pcpu='], capture_output=True, text=True, check=False)
    rows = [line.split() for line in census.stdout.splitlines()]
    compilers = [row for row in rows if row[0] not in ('cmake', 'ninja')]
    host_load.append({'elapsed_seconds':round(time.monotonic()-started, 3),
                     'completed_repetitions':completed, 'load_average':os.getloadavg(),
                     'compiler_processes':len(compilers),
                     'compiler_cpu_percent':round(sum(float(row[1]) for row in compilers), 1),
                     'build_drivers':len(rows)-len(compilers)})
started = time.monotonic()
sample_host(0)
with log.open('w') as stream:
    command = ['gdb','--batch','-ex','run','-ex','thread apply all bt 8','--args',str(exe),'production'] if env.get('VECTO_GLTF_GDB') else [str(exe),'production']
    with subprocess.Popen(command, cwd=root, env=env, stdout=stream, stderr=subprocess.STDOUT) as result, log.open() as progress:
        completed = 0
        while result.poll() is None:
            if time.monotonic()-started > (1050 if stress else 300):
                result.kill()
                result.wait()
                raise subprocess.TimeoutExpired(command, 1050 if stress else 300)
            try:
                result.wait(timeout=1)
            except subprocess.TimeoutExpired:
                pass
            count = progress.read().count('Production repetition:')
            if count:
                completed += count
                sample_host(completed)
        sample_host(completed)
text = log.read_text()
diagnostics = re.findall(r'(?im)^.*(?:Validation Error|Validation Warning|VUID-|Probe failure|terminate called).*$', text)
loaded = 'Insert instance layer' in text and 'VK_LAYER_KHRONOS_validation' in text
rows = re.findall(r'(?m)^Production repetition:.*$', text)
passed = result.returncode == 0 and not diagnostics and loaded and len(rows) == (10 if stress else 1) and 'Success: production glTF' in text
report = {'passed':passed,'debugger':debug,'exit_code':result.returncode,'validation_layer_loaded':loaded,'diagnostics':diagnostics,
          'host_load':host_load, 'host_compiler_contention_observed':any(sample['compiler_processes'] for sample in host_load),
           'executable_sha256':hashlib.sha256(exe.read_bytes()).hexdigest(),'log':str(log),'measurements':rows,'timing':re.findall(r'(?m)^Production (?:composition timing|renderer timing|ledger|correlation|paired input|cached paint|warmup|resource class):.*$',text),
          'output':re.findall(r'(?m)^Production output equivalence:.*$',text),
          'limits':['Synthetic input; physical input-to-photon is not measured','Correlated total measures synthetic paired requests through observed composition GPU completion; FIFO present latency is reported separately']}
(out / ('production-debug-report.json' if debug else 'production-stress-report.json' if stress else 'production-smoke-report.json')).write_text(json.dumps(report,indent=2)+'\n')
if not passed:
    print(f'ERROR: production glTF proof failed; inspect {log}',file=sys.stderr)
    print('\n'.join(diagnostics[:8]),file=sys.stderr)
    sys.exit(1)
print('Success: production glTF canvas, final output and two-reference light editing; validation clean.')
