#!/usr/bin/env python3
"""Sets up and runs the Vecto Character example project headless.

  python runtime/godot/examples/run_examples.py --godot <godot editor> --vchar <vchar> \
      --addon <build>/addons/vecto_character [--setup-only]

1. Copies the built addon into examples/addons/vecto_character/.
2. Writes examples/characters/: each sample of runtime/samples/ the examples use, turned
   into the binary form with `vchar convert`, next to its atlas page.
3. Imports the project headless twice. The first editor run that registers an extension
   crashes on exit in Godot (see check_godot.py), so only the second run must be clean.
4. Runs run_examples.gd: every example scene for some frames at a fixed 60 fps, then the
   demo. Any script error, missing node or failed example stops with exit code 1.

With --setup-only it stops after step 2, so the project can be opened in the editor.
"""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
GODOT_DIR = HERE.parent
SAMPLES = GODOT_DIR.parent / 'samples'

sys.path.insert(0, str(GODOT_DIR))
import check_godot  # noqa: E402  (the test project's page generator and log check)

# The samples the examples use. The hand-written cutout_minimal sample has no page in
# runtime/samples; check_godot.py draws it.
CHARACTERS = (
    'cutout_minimal',
    'ik_arm',
    'spring_hair',
    'face_pose',
    'live_arm',
    'both_arm',
    'fold_arm',
    'drawing_swap',
    'clip_points',  # GAME-034
)
SUCCESS = 'Examples passed'


def run(command, timeout=300, check=True):
    print('$ ' + ' '.join(str(part) for part in command), flush=True)
    try:
        result = subprocess.run([str(part) for part in command], capture_output=True, text=True,
                                encoding='utf-8', errors='replace', timeout=timeout)
    except subprocess.TimeoutExpired:
        raise SystemExit(f'FAILED: no exit within {timeout} s')
    output = result.stdout + result.stderr
    if check and result.returncode != 0:
        print(output)
        raise SystemExit(f'FAILED: exit code {result.returncode}')
    return result.returncode, output


def setup(vchar, addon_source):
    addon = HERE / 'addons' / 'vecto_character'
    if addon.exists():
        shutil.rmtree(addon)
    shutil.copytree(addon_source, addon)
    characters = HERE / 'characters'
    if characters.exists():
        shutil.rmtree(characters)
    characters.mkdir(parents=True)
    for stem in CHARACTERS:
        run([vchar, 'convert', SAMPLES / f'{stem}.vchar.json', characters / f'{stem}.vchar'])
        page = f'{stem}@1x_0.png'
        if (SAMPLES / page).is_file():
            shutil.copyfile(SAMPLES / page, characters / page)
        else:
            (characters / page).write_bytes(check_godot.atlas_page())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--godot', type=Path, help='Godot editor binary (console build on Windows)')
    parser.add_argument('--vchar', required=True, type=Path, help='the vchar tool')
    parser.add_argument('--addon', required=True, type=Path, help='built addons/vecto_character directory')
    parser.add_argument('--setup-only', action='store_true', help='copy the addon and write characters/ only')
    args = parser.parse_args()

    shutil.rmtree(HERE / '.godot', ignore_errors=True)
    setup(args.vchar.resolve(), args.addon.resolve())
    if args.setup_only:
        print(f'Example project set up in {HERE}.')
        return 0
    if args.godot is None:
        parser.error('--godot is required unless --setup-only is given')
    godot = args.godot.resolve()

    code, _ = run([godot, '--headless', '--path', HERE, '--import'], check=False)
    print(f'First import exited with {code} (the known crash on exit is ignored).')
    _, output = run([godot, '--headless', '--path', HERE, '--import'])
    check_godot.check_log(output, 'examples import')

    _, output = run([godot, '--headless', '--path', HERE, '--fixed-fps', '60',
                     '--script', 'res://run_examples.gd'])
    print(output.strip())
    check_godot.check_log(output, 'run_examples.gd')
    if SUCCESS not in output:
        check_godot.fail('run_examples.gd did not report success')
    return 0


if __name__ == '__main__':
    sys.exit(main())
