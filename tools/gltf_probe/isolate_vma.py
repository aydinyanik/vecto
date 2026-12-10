#!/usr/bin/env python3
"""Keep pinned Filament's VMA ABI private without modifying upstream sources."""
import argparse
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--nm', required=True)
parser.add_argument('--objcopy', required=True)
parser.add_argument('source', type=Path)
parser.add_argument('output', type=Path)
args = parser.parse_args()
result = subprocess.run([args.nm, '-g', '--defined-only', str(args.source)],
                        check=True, capture_output=True, text=True)
# Include C++ implementation symbols, not just the public C entry points:
# otherwise weak template/constructor definitions can still cross allocator ABIs.
symbols = sorted({line.split()[-1] for line in result.stdout.splitlines()
                  if len(line.split()) >= 3
                  and ('Vma' in line.split()[-1] or 'vma' in line.split()[-1])})
if 'vmaCreateAllocator' not in symbols:
    raise RuntimeError('Pinned backend archive has no VMA allocator definition')
args.output.parent.mkdir(parents=True, exist_ok=True)
mapping = args.output.with_suffix('.symbols')
mapping.write_text(''.join(f'{name} vecto_filament_{name}\n' for name in symbols))
subprocess.run([args.objcopy, '--redefine-syms=' + str(mapping),
                str(args.source), str(args.output)], check=True)
print(f'Success: isolated {len(symbols)} Filament VMA symbols.')
