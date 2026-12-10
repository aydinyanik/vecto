#!/usr/bin/env python3
"""Ten repetitions of the planned native 1080p workload, with validation logs."""
import json
import os
from pathlib import Path
import re
import resource
import subprocess
import sys
import time
root=Path(__file__).resolve().parents[2]
out=root/'out/gltf-probe'
env=os.environ.copy()
env.update({'QT_QPA_PLATFORM':'xcb','QT_SCALE_FACTOR':'1','QT_SCREEN_SCALE_FACTORS':'1',
 'QT_ENABLE_HIGHDPI_SCALING':'0','VECTO_GLTF_PROBE_EXTERNAL':'1','VECTO_GLTF_PROBE_SCENE':'1',
 'VECTO_GLTF_PROBE_VECTO_PAINT':'1','VECTO_GLTF_PROBE_SOURCE':str(out/'stress/qualification.glb'),
 'VK_ADD_LAYER_PATH':str(out/'validation/root/usr/share/vulkan/explicit_layer.d'),
 'VK_INSTANCE_LAYERS':'VK_LAYER_KHRONOS_validation',
 'VK_LAYER_ENABLES':'VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT',
 'VK_LOADER_DEBUG':'layer',
 'LD_LIBRARY_PATH':str(out/'validation/root/usr/lib/x86_64-linux-gnu')+os.pathsep+env.get('LD_LIBRARY_PATH','')})
resource.setrlimit(resource.RLIMIT_CORE,(0,0))
lights=3 if env.get('VECTO_GLTF_PROBE_THREE_LIGHTS') else 1
log=out/f'stress-{lights}-lights-{time.time_ns()}.log'
with log.open('w') as stream:
 result=subprocess.run([str(root/'out/build/linux-x64-release/tools/gltf_probe/vecto-gltf-ring'),'stress'],cwd=root,env=env,stdout=stream,stderr=subprocess.STDOUT,timeout=700)
text=log.read_text()
diagnostics=re.findall(r'(?im)^.*(?:Validation Error|Validation Warning|VUID-|Probe failure).*$',text)
rows=re.findall(r'(?m)^Stress repetition:.*$',text)
gpu=re.findall(r'(?m)^Scheduler GPU-frame:.*$',text)
passed=result.returncode==0 and not diagnostics and len(rows)==10 and bool(gpu) and 'Success: imported stress' in text and 'Insert instance layer' in text
report={'passed':passed,'exit_code':result.returncode,'log':str(log),'repetitions':rows,'gpu':gpu,'diagnostics':diagnostics,
 'limits':['One imported reference; several references and authored light edits remain unqualified','GPU frame time excludes Skia and native presentation','Synthetic commands, not physical input-to-photon']}
(out/f'stress-{lights}-lights-report.json').write_text(json.dumps(report,indent=2)+'\n')
if not passed:
 print(f'ERROR: repeated stress failed; inspect {log}',file=sys.stderr)
 sys.exit(1)
print(f'Success: ten native 60-second stress repetitions with {lights} lights; validation clean.')
