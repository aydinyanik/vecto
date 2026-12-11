#!/usr/bin/env python3
"""Checks the Vecto Character Godot extension against the runtime's own `vchar` tool.

  python runtime/godot/check_godot.py --godot <godot editor> --vchar <vchar> \
      --addon <build>/addons/vecto_character [--live] [--render <dir>]

Steps (each failure stops the run with exit code 1):

1. Copies the built addon into runtime/godot/test_project/addons/vecto_character.
2. Generates test_project/characters/: hero.vchar (`vchar convert` of
   runtime/samples/cutout_minimal.vchar.json), hero.vchar.json (the sample itself), the
   atlas page cutout_minimal@1x_0.png, expected_walk_12.txt (`vchar pose hero.vchar walk
   12 --vertices`) and, for the live check, variants whose root sits 60 units lower.
3. Imports the project headless. The first editor run that registers an extension crashes
   on exit in Godot (known upstream; godot-cpp's CI ignores it too), so its exit code is
   ignored and the run is checked by its results instead.
4. Runs check_character.gd: the imported node's pose bounds and node world transforms
   at frame 12 of walk equal vchar's, and play() advances the action.
   GAME-030: the mixer plays a crossfade, a queued action and an additive track with the
   expected values. GAME-031: the event signal fires the expected events, in order, over
   a loop and from both sides of a crossfade, and not on a seek.
   GAME-010: then check_mesh.gd does the same for a skinned mesh attachment (arm.vchar,
   from runtime/samples/weighted_arm.vchar.json and its page, at frame 6 of bend).
   GAME-011: and for a Live Mesh character (live_arm.vchar, from
   runtime/samples/live_arm.vchar.json, at frame 6 of poses).
   GAME-013: and for a Corrections character (corrected_arm) and a Both character
   (both_arm) drawn with its Live Mesh data and with its corrections (the node's
   deformation property), each at frame 6 of sweep against `vchar pose --deformation`.
   GAME-014: and for a Curve Follow character (tail_follow, from
   runtime/samples/tail_follow.vchar.json, at frame 8 of wave).
   GAME-012: then check_order.gd: fold_arm.vchar (runtime/samples/fold_arm.vchar.json, a
   keyed In Front) draws, at frames 0 to 3 of fold, the index buffer `vchar pose --indices`
   gives, read back from the RenderingServer.
   GAME-051: then check_animation.gd: the animation library, an AnimationPlayer playing and
   seeking walk (against expected_walk_<frame>.txt), an AnimationTree blend against the
   mixer, and events through the generated method track.
   GAME-033: then check_sequence.gd does the same for a sequence attachment (swap.vchar,
   from runtime/samples/drawing_swap.vchar.json and its page, at frames 0, 2, 6 and 8).
   GAME-032: then check_skins.gd: skin names, setup/chosen/combined/no skin, set_attachment,
   set_slot_color and an Active Skin key, through the pose bounds of skins.vchar.
   GAME-044: then check_atlas.gd: atlas_sizes (1x and 2x pages) imports every page, the node
   draws the Size its atlas_size picks; straight_alpha's page is premultiplied on import.
5. --live: runs a headless editor with the live_reimport_check plugin (enabled in
   project.godot for that run only; the editor ignores override.cfg): hero.vchar and
   hero.vchar.json are replaced while character.tscn is open, and the nodes must follow.
   GAME-050: then a second headless editor run with the editor_check plugin on a generated
   editor_check.tscn: the inspector's editors and order (Mix Times in Godot's array editor),
   the Preview playing without touching the saved state or firing events, child and sibling
   Animation Players, and a save without Preview values or the generated animation library.
6. GAME-020: runs check_targets.gd on characters/ik_arm.vchar (`vchar convert` of
   runtime/samples/ik_arm.vchar.json): set_target moves the IK arm's End Target and every
   node's world transform equals `vchar pose ik_arm.vchar <action> 0 --target ...`.
6b. GAME-021: runs check_secondary.gd on characters/spring_hair.vchar (`vchar convert` of
   runtime/samples/spring_hair.vchar.json): after reset_secondary_motion() every node's world
   transform equals `vchar pose spring_hair.vchar <action> 0`; moving the node swings the hair,
   it settles when the node stands still, a jump past teleport_distance and an explicit
   reset start it at rest, and world_gravity changes where a rotated character's hair hangs.
6c. GAME-022: runs check_controls.gd on characters/face_pose.vchar (`vchar convert` of
   runtime/samples/face_pose.vchar.json): set_control changes the pose as
   `vchar pose face_pose.vchar <action> 0 --control ...` computes it.
6d. GAME-052: check_api.gd against expected_api.json (from `vchar pose`, including `--bone`):
   node and Bone queries in every space equal vchar's world transforms, set_bone poses as the
   core does (and survives a reload), flips mirror bounds, transforms and hit tests and take IK
   targets in node space, hit tests hit the slot an independent topmost-quad test finds, the
   culling rectangle is bounded and grows with targets, and get_deformation_in_effect reports
   the documented fallbacks; both_arm also draws with deformation 3 (Skinning only) against
   `vchar pose --deformation skinning`. check_lod.gd (fixed 60 fps frames): update_interval,
   update_rate and pause_when_off_screen pose as documented, counted by get_debug_pose_count.
   check_docs.gd: every registered method, property, signal and constant has class
   documentation.
   GAME-061: check_sleep.gd: a held character uploads nothing, answers queries and hit tests,
   and draws again after a flip, a mode change or a new time. check_setters.gd: assigning any
   property, control, target, bone override or track setting its current value every frame
   costs no pose and no upload.
6e. GAME-053: runs the example project (examples/run_examples.py: every example scene and
   the demo, headless) and the manual's check (runtime/docs/check_manual.py: links, anchors
   and that every code snippet is in an example script or the C API sample).
6f. GAME-034: runs check_clip.gd on characters/clip_points.vchar (`vchar convert` of
   runtime/samples/clip_points.vchar.json and a generated page): bounds hit tests, a clipped
   slot hit only inside its clip, attach-point frames at rest and after the Arm turns, and a
   VectoBoneFollower riding the attach point.
6g. GAME-035: runs check_draw_order.gd on characters/draw_order.vchar (`vchar convert` of
   runtime/samples/draw_order_minimal.vchar.json and a generated page): the order the slots'
   canvas items draw in at keyed Draw Order frames of a slot and of a Group.
7. --render <dir>: records 30 frames of character.tscn with Godot's movie writer in
   Forward+ and in Compatibility, for looking at. This opens a window (placed off screen),
   so it is meant for a desktop session, not for CI.
   GAME-034: and renders clip.tscn (clip_points at rest: the Glass square clipped to a
   diamond) in both methods and compares the last frame with test_project/golden/
   clip_<method>.png (each channel within GOLDEN_TOLERANCE). --write-golden writes the
   goldens instead; look at them before committing.
"""
import argparse
import json
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
RUNTIME = HERE.parent
SAMPLE = RUNTIME / 'samples' / 'cutout_minimal.vchar.json'
PAGE_NAME = 'cutout_minimal@1x_0.png'
SHIFT_Y = 60
IK_SAMPLE = RUNTIME / 'samples' / 'ik_arm.vchar.json'  # GAME-020
FACE_SAMPLE = RUNTIME / 'samples' / 'face_pose.vchar.json'  # GAME-022
# GAME-010: the skinned mesh sample, exported by Vecto (vecto-game-weighted-tests --write-samples).
MESH_SAMPLE = RUNTIME / 'samples' / 'weighted_arm.vchar.json'
MESH_PAGE_NAME = 'weighted_arm@1x_0.png'
# GAME-021: Spring Chain hair, exported by Vecto (vecto-game-secondary-tests --write-samples).
SECONDARY_SAMPLE = RUNTIME / 'samples' / 'spring_hair.vchar.json'
# GAME-011: the Live Mesh sample, exported by Vecto (vecto-game-livemesh-tests --write-samples).
LIVE_SAMPLE = RUNTIME / 'samples' / 'live_arm.vchar.json'
LIVE_PAGE_NAME = 'live_arm@1x_0.png'
# GAME-012: the keyed In Front sample, exported by Vecto (vecto-game-infront-tests --write-samples).
ORDER_SAMPLE = RUNTIME / 'samples' / 'fold_arm.vchar.json'
ORDER_PAGE_NAME = 'fold_arm@1x_0.png'
# GAME-033: the sequence sample, exported by Vecto (vecto-game-sequence-tests --write-samples).
SWAP_SAMPLE = RUNTIME / 'samples' / 'drawing_swap.vchar.json'
# GAME-044: 1x and 2x pages, and straight alpha, exported by Vecto (vecto-game-export-tests with
# VECTO_GAME_EXPORT_SAMPLE set); check_atlas.gd.
ATLAS_SAMPLES = (RUNTIME / 'samples' / 'atlas_sizes.vchar.json', RUNTIME / 'samples' / 'straight_alpha.vchar.json')
SWAP_PAGE_NAME = 'drawing_swap@1x_0.png'
# GAME-032: the hand-written skins sample; its 32 x 16 page is drawn here (skins_page).
SKINS_SAMPLE = RUNTIME / 'samples' / 'skins_minimal.vchar.json'
SKINS_PAGE_NAME = 'skins_minimal@1x_0.png'
SWAP_ACTION = 'face Clip'
SWAP_FRAMES = (0, 2, 6, 8)
# GAME-013: the Corrections and Both samples (vecto-game-corrections-tests --write-samples),
# checked with the node's deformation 0 (Automatic), 1 (Live Mesh) or 2 (Corrections).
CORRECTION_ACTION = 'sweep'
CORRECTION_CHECKS = (('corrected_arm', 0), ('both_arm', 1), ('both_arm', 2),
                     ('both_arm', 3))  # GAME-052: 3 Skinning only
# GAME-014: the Curve Follow sample (vecto-game-curve-follow-tests --write-samples).
FOLLOW_SAMPLE = RUNTIME / 'samples' / 'tail_follow.vchar.json'
FOLLOW_PAGE_NAME = 'tail_follow@1x_0.png'
FOLLOW_ACTION = 'wave'
FOLLOW_FRAME = 8
# GAME-034: clips, bounds and attach points (a hand-written sample; its page is generated).
CLIP_SAMPLE = RUNTIME / 'samples' / 'clip_points.vchar.json'
CLIP_PAGE_NAME = 'clip_points@1x_0.png'
# GAME-035: the hand-written Draw Order sample; its 16 x 8 page is drawn here (draw_order_page).
DRAW_ORDER_SAMPLE = RUNTIME / 'samples' / 'draw_order_minimal.vchar.json'
DRAW_ORDER_PAGE_NAME = 'draw_order_minimal@1x_0.png'
GOLDEN = HERE / 'test_project' / 'golden'
GOLDEN_TOLERANCE = 8  # per 8-bit channel: drivers may round edge coverage differently
# Checks that play a short one-shot action for 10 frames and expect it to still play: at real
# time a slow machine reaches the end of live_arm's 0.2 s action first.
STEADY = ['--fixed-fps', '60']


def run(command, timeout=300, check=True):
    print('$ ' + ' '.join(str(part) for part in command), flush=True)
    try:
        result = subprocess.run([str(part) for part in command], capture_output=True, text=True,
                                encoding='utf-8', errors='replace', timeout=timeout)
    except subprocess.TimeoutExpired as expired:
        partial = (expired.stdout or b'') + (expired.stderr or b'')
        print(partial.decode('utf-8', 'replace') if isinstance(partial, bytes) else partial)
        raise SystemExit(f'FAILED: no exit within {timeout} s')
    output = result.stdout + result.stderr
    if check and result.returncode != 0:
        print(output)
        raise SystemExit(f'FAILED: exit code {result.returncode}')
    return result.returncode, output


def fail(message):
    raise SystemExit('FAILED: ' + message)


def png_bytes(width, height, pixels):
    """RGBA8 PNG from a flat list of (r, g, b, a) tuples, rows top to bottom."""
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            rows.extend(pixels[y * width + x])

    def chunk(kind, data):
        body = kind + data
        return struct.pack('>I', len(data)) + body + struct.pack('>I', zlib.crc32(body) & 0xFFFFFFFF)

    header = struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) + chunk(b'IDAT', zlib.compress(bytes(rows), 9))
            + chunk(b'IEND', b''))


def atlas_page():
    """The sample's 64 x 64 page, premultiplied: one rectangle per region with a
    half-transparent one-texel rim (to show premultiplied edges) and a dark band on one
    side so orientation is visible."""
    width = height = 64
    pixels = [(0, 0, 0, 0)] * (width * height)

    def fill(x0, y0, w, h, color, band):
        for y in range(y0, y0 + h):
            for x in range(x0, x0 + w):
                rim = x in (x0, x0 + w - 1) or y in (y0, y0 + h - 1)
                r, g, b = color
                if band(x - x0, y - y0):
                    r, g, b = r // 3, g // 3, b // 3
                alpha = 128 if rim else 255
                pixels[y * width + x] = (r * alpha // 255, g * alpha // 255, b * alpha // 255, alpha)

    fill(0, 0, 16, 32, (70, 130, 220), lambda x, y: y < 4)          # body: dark top
    fill(16, 0, 8, 24, (235, 235, 235), lambda x, y: y < 4)         # arm, stored rotated
    fill(32, 0, 16, 16, (240, 200, 80), lambda x, y: 4 <= y < 7 and x in (4, 5, 10, 11))  # head, eyes
    fill(48, 0, 16, 16, (240, 200, 80), lambda x, y: y == 6 and 3 <= x <= 12)             # head, blink
    return png_bytes(width, height, pixels)


def skins_page():
    """GAME-032: the skins sample's 32 x 16 page: the Cap and Sword region (8 x 4) and the
    Helmet region (8 x 8), opaque."""
    width, height = 32, 16
    pixels = [(0, 0, 0, 0)] * (width * height)
    for y in range(height):
        for x in range(width):
            if (x < 8 and y < 4) or (8 <= x < 16 and y < 8):
                pixels[y * width + x] = (200, 160, 60, 255)
    return png_bytes(width, height, pixels)


def generate(vchar, characters):
    if characters.exists():
        shutil.rmtree(characters)
    characters.mkdir(parents=True)
    run([vchar, 'convert', SAMPLE, characters / 'hero.vchar'])
    shutil.copyfile(SAMPLE, characters / 'hero.vchar.json')
    (characters / PAGE_NAME).write_bytes(atlas_page())
    _, pose = run([vchar, 'pose', characters / 'hero.vchar', 'walk', '12', '--vertices'])
    (characters / 'expected_walk_12.txt').write_text(pose, encoding='utf-8', newline='\n')
    # GAME-051: more frames of walk for the AnimationPlayer check.
    for frame in (0, 7, 19):
        _, pose = run([vchar, 'pose', characters / 'hero.vchar', 'walk', str(frame), '--vertices'])
        (characters / f'expected_walk_{frame}.txt').write_text(pose, encoding='utf-8', newline='\n')

    # Variants for the live reimport check: the root rests SHIFT_Y lower. Their extensions
    # are unknown to Godot, so the editor ignores them until they are copied into place.
    moved = json.loads(SAMPLE.read_text(encoding='utf-8'))
    root = next(node for node in moved['nodes'] if node['parent'] is None)
    root['translate_y'] += SHIFT_Y
    moved_json = characters / 'hero_moved.vchar.json.src'
    moved_json.write_text(json.dumps(moved, indent=2) + '\n', encoding='utf-8', newline='\n')
    scratch = characters.parent / '.godot' / 'hero_moved.vchar.json'
    scratch.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(moved_json, scratch)
    run([vchar, 'convert', scratch, characters / 'hero_moved.vchar.bin'])
    scratch.unlink()
    generate_targets(vchar, characters)  # GAME-020
    generate_secondary(vchar, characters)  # GAME-021
    generate_controls(vchar, characters)  # GAME-022
    generate_api(vchar, characters)  # GAME-052
    generate_clip(vchar, characters)  # GAME-034
    # GAME-035: the Draw Order sample and its page.
    run([vchar, 'convert', DRAW_ORDER_SAMPLE, characters / 'draw_order.vchar'])
    (characters / DRAW_ORDER_PAGE_NAME).write_bytes(draw_order_page())


def clip_page():
    """GAME-034: the clip_points page, 64 x 32: the Body region (left) blue, the Glass region
    (right) yellow with a dark top band, both opaque."""
    width, height = 64, 32
    pixels = []
    for y in range(height):
        for x in range(width):
            if x < 32:
                pixels.append((70, 130, 220, 255))
            else:
                pixels.append((80, 66, 26, 255) if y < 4 else (240, 200, 80, 255))
    return png_bytes(width, height, pixels)


def generate_clip(vchar, characters):
    """GAME-034: characters/clip_points.vchar and its page (runtime/samples holds the page
    clip_page() draws, so the example project finds it too)."""
    run([vchar, 'convert', CLIP_SAMPLE, characters / 'clip_points.vchar'])
    shutil.copyfile(CLIP_SAMPLE.parent / CLIP_PAGE_NAME, characters / CLIP_PAGE_NAME)


def draw_order_page():
    """GAME-035: the Draw Order sample's 16 x 8 page: the square region (left) blue, the blade
    region (right) grey, both opaque."""
    width, height = 16, 8
    pixels = []
    for y in range(height):
        for x in range(width):
            pixels.append((70, 130, 220, 255) if x < 8 else (200, 200, 210, 255))
    return png_bytes(width, height, pixels)


def read_png(path):
    """GAME-034: a non-interlaced 8-bit RGB or RGBA PNG as (width, height, channels, rows)."""
    data = Path(path).read_bytes()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        fail(f'{path} is not a PNG')
    position, compressed, header = 8, b'', None
    while position < len(data):
        length, kind = struct.unpack('>I4s', data[position:position + 8])
        body = data[position + 8:position + 8 + length]
        if kind == b'IHDR':
            header = struct.unpack('>IIBBBBB', body)
        elif kind == b'IDAT':
            compressed += body
        position += 12 + length
    width, height, depth, color, _, _, interlace = header
    if depth != 8 or color not in (2, 6) or interlace != 0:
        fail(f'{path}: only 8-bit RGB or RGBA, not interlaced, is read here')
    channels = 3 if color == 2 else 4
    raw = zlib.decompress(compressed)
    stride = width * channels
    rows, previous = [], bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        kind, line = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = previous[i]
            corner = previous[i - channels] if i >= channels else 0
            if kind == 1:
                line[i] = (line[i] + left) & 255
            elif kind == 2:
                line[i] = (line[i] + up) & 255
            elif kind == 3:
                line[i] = (line[i] + (left + up) // 2) & 255
            elif kind == 4:
                p = left + up - corner
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - corner)
                line[i] = (line[i] + (left if pa <= pb and pa <= pc else up if pb <= pc else corner)) & 255
        rows.append(bytes(line))
        previous = line
    return width, height, channels, rows


def compare_golden(frame, golden):
    """GAME-034: the largest channel difference (RGB) between a rendered frame and its golden."""
    width, height, channels, rows = read_png(frame)
    golden_width, golden_height, golden_channels, golden_rows = read_png(golden)
    if (width, height) != (golden_width, golden_height):
        fail(f'{frame} is {width} x {height}, the golden {golden_width} x {golden_height}')
    largest = 0
    for y in range(height):
        for x in range(width):
            for c in range(3):
                a = rows[y][x * channels + c]
                b = golden_rows[y][x * golden_channels + c]
                largest = max(largest, abs(a - b))
    return largest


def generate_secondary(vchar, characters):
    """GAME-021: characters/spring_hair.vchar, its atlas page and expected_secondary.json, the
    output of `vchar pose` at frame 0 of its action: a fresh instance, the hair at rest."""
    run([vchar, 'convert', SECONDARY_SAMPLE, characters / 'spring_hair.vchar'])
    data = json.loads(SECONDARY_SAMPLE.read_text(encoding='utf-8'))
    page = data['pages'][0]['path']
    shutil.copyfile(SECONDARY_SAMPLE.parent / page, characters / page)
    nodes = {node['id']: node for node in data['nodes']}
    chain = next(entry for entry in data['constraints']['program'] if entry['kind'] == 'spring_chain')
    action = data['actions'][0]['name']
    _, text = run([vchar, 'pose', characters / 'spring_hair.vchar', action, '0'])
    transforms = {}
    names = {node['name'] for node in data['nodes']}
    for line in text.splitlines():
        parts = line.rsplit(' ', 6)
        if line and not line.startswith('#') and len(parts) == 7 and parts[0] in names:
            transforms[parts[0]] = [float(value) for value in parts[1:]]
    expected = {'action': action, 'tip': nodes[chain['end_bone']]['name'], 'transforms': transforms}
    (characters / 'expected_secondary.json').write_text(json.dumps(expected, indent=2) + '\n', encoding='utf-8',
                                                        newline='\n')


def generate_controls(vchar, characters):
    """GAME-022: characters/face_pose.vchar, its atlas page and expected_controls.json, the output of
    `vchar pose` with the face's control set to a few values."""
    run([vchar, 'convert', FACE_SAMPLE, characters / 'face_pose.vchar'])
    data = json.loads(FACE_SAMPLE.read_text(encoding='utf-8'))
    page = data['pages'][0]['path']
    shutil.copyfile(FACE_SAMPLE.parent / page, characters / page)
    control = data['controls']['controls'][0]
    action = data['actions'][0]['name']
    poses = []
    for value in (0.0, 0.5, 1.0):
        _, text = run([vchar, 'pose', characters / 'face_pose.vchar', action, '0', '--control', control['name'],
                       repr(value)])
        transforms = {}
        names = {node['name'] for node in data['nodes']}
        for line in text.splitlines():
            parts = line.rsplit(' ', 6)
            if line and not line.startswith('#') and len(parts) == 7 and parts[0] in names:
                transforms[parts[0]] = [float(number) for number in parts[1:]]
        poses.append({'value': value, 'transforms': transforms})
    expected = {'control': control['name'], 'action': action, 'range': control['range_x'], 'poses': poses}
    (characters / 'expected_controls.json').write_text(json.dumps(expected, indent=2) + '\n', encoding='utf-8',
                                                       newline='\n')


def generate_targets(vchar, characters):
    """GAME-020: characters/ik_arm.vchar, its atlas page and expected_targets.json, the output of
    `vchar pose` with the IK arm's End Target set to a few positions around its rest place."""
    run([vchar, 'convert', IK_SAMPLE, characters / 'ik_arm.vchar'])
    data = json.loads(IK_SAMPLE.read_text(encoding='utf-8'))
    page = data['pages'][0]['path']
    shutil.copyfile(IK_SAMPLE.parent / page, characters / page)
    nodes = {node['id']: node for node in data['nodes']}
    chain = next(entry for entry in data['constraints']['program'] if entry['kind'] == 'ik_chain')
    target = nodes[chain['end_target']]
    action = data['actions'][0]['name']
    poses = []
    for dx, dy in ((0.0, 0.0), (-30.0, -60.0), (20.0, 25.0)):
        x = target['translate_x'] + dx
        y = target['translate_y'] + dy
        _, text = run([vchar, 'pose', characters / 'ik_arm.vchar', action, '0', '--target', target['name'],
                       repr(x), repr(y)])
        transforms = {}
        for line in text.splitlines():
            if line and not line.startswith('#'):
                parts = line.rsplit(' ', 6)
                transforms[parts[0]] = [float(value) for value in parts[1:]]
        poses.append({'x': x, 'y': y, 'transforms': transforms})
    expected = {'target': target['name'], 'end_bone': nodes[chain['end_bone']]['name'], 'action': action,
                'poses': poses}
    (characters / 'expected_targets.json').write_text(json.dumps(expected, indent=2) + '\n', encoding='utf-8',
                                                      newline='\n')

    # GAME-010: the skinned mesh sample and vchar's pose at frame 6 of bend.
    run([vchar, 'convert', MESH_SAMPLE, characters / 'arm.vchar'])
    shutil.copyfile(MESH_SAMPLE, characters / 'arm.vchar.json')
    shutil.copyfile(MESH_SAMPLE.parent / MESH_PAGE_NAME, characters / MESH_PAGE_NAME)
    _, pose = run([vchar, 'pose', characters / 'arm.vchar', 'bend', '6', '--vertices'])
    rate = next(action['frame_rate'] for action in json.loads(MESH_SAMPLE.read_text(encoding='utf-8'))['actions']
                if action['name'] == 'bend')
    (characters / 'expected_bend_6.txt').write_text(pose + f'rate {rate}\n', encoding='utf-8', newline='\n')

    # GAME-011: the Live Mesh sample and vchar's pose at frame 6 of poses.
    run([vchar, 'convert', LIVE_SAMPLE, characters / 'live_arm.vchar'])
    shutil.copyfile(LIVE_SAMPLE, characters / 'live_arm.vchar.json')
    shutil.copyfile(LIVE_SAMPLE.parent / LIVE_PAGE_NAME, characters / LIVE_PAGE_NAME)
    _, pose = run([vchar, 'pose', characters / 'live_arm.vchar', 'poses', '6', '--vertices'])
    rate = next(action['frame_rate'] for action in json.loads(LIVE_SAMPLE.read_text(encoding='utf-8'))['actions']
                if action['name'] == 'poses')
    (characters / 'expected_poses_6.txt').write_text(pose + f'rate {rate}\n', encoding='utf-8', newline='\n')
    # GAME-013: the Corrections and Both samples and vchar's pose with each data set.
    for name in ('corrected_arm', 'both_arm'):
        sample = RUNTIME / 'samples' / f'{name}.vchar.json'
        run([vchar, 'convert', sample, characters / f'{name}.vchar'])
        shutil.copyfile(sample, characters / f'{name}.vchar.json')
        shutil.copyfile(sample.parent / f'{name}@1x_0.png', characters / f'{name}@1x_0.png')
    rate = next(action['frame_rate'] for action in json.loads(
        (RUNTIME / 'samples' / 'corrected_arm.vchar.json').read_text(encoding='utf-8'))['actions']
        if action['name'] == CORRECTION_ACTION)
    for name, deformation in CORRECTION_CHECKS:
        mode = ('automatic', 'live_mesh', 'corrections', 'skinning')[deformation]  # GAME-052: skinning
        _, pose = run([vchar, 'pose', characters / f'{name}.vchar', CORRECTION_ACTION, '6', '--vertices',
                       '--deformation', mode])
        (characters / f'expected_{name}_{CORRECTION_ACTION}_6_{deformation}.txt').write_text(
            pose + f'rate {rate}\n', encoding='utf-8', newline='\n')
    # GAME-014: the Curve Follow sample and vchar's pose at frame 8 of wave.
    run([vchar, 'convert', FOLLOW_SAMPLE, characters / 'tail_follow.vchar'])
    shutil.copyfile(FOLLOW_SAMPLE, characters / 'tail_follow.vchar.json')
    shutil.copyfile(FOLLOW_SAMPLE.parent / FOLLOW_PAGE_NAME, characters / FOLLOW_PAGE_NAME)
    _, pose = run([vchar, 'pose', characters / 'tail_follow.vchar', FOLLOW_ACTION, str(FOLLOW_FRAME), '--vertices'])
    rate = next(action['frame_rate'] for action in json.loads(FOLLOW_SAMPLE.read_text(encoding='utf-8'))['actions']
                if action['name'] == FOLLOW_ACTION)
    (characters / f'expected_{FOLLOW_ACTION}_{FOLLOW_FRAME}.txt').write_text(pose + f'rate {rate}\n', encoding='utf-8',
                                                                          newline='\n')
    # GAME-044: the atlas Size and straight-alpha samples with every page they list.
    for sample in ATLAS_SAMPLES:
        run([vchar, 'convert', sample, characters / sample.name.replace('.vchar.json', '.vchar')])
        for page in json.loads(sample.read_text(encoding='utf-8'))['pages']:
            shutil.copyfile(sample.parent / page['path'], characters / page['path'])
    # GAME-032: the skins sample and its page.
    run([vchar, 'convert', SKINS_SAMPLE, characters / 'skins.vchar'])
    (characters / SKINS_PAGE_NAME).write_bytes(skins_page())
    # GAME-033: the sequence sample and vchar's pose at the checked frames.
    run([vchar, 'convert', SWAP_SAMPLE, characters / 'swap.vchar'])
    shutil.copyfile(SWAP_SAMPLE, characters / 'swap.vchar.json')
    shutil.copyfile(SWAP_SAMPLE.parent / SWAP_PAGE_NAME, characters / SWAP_PAGE_NAME)
    rate = next(action['frame_rate'] for action in json.loads(SWAP_SAMPLE.read_text(encoding='utf-8'))['actions']
                if action['name'] == SWAP_ACTION)
    for frame in SWAP_FRAMES:
        _, pose = run([vchar, 'pose', characters / 'swap.vchar', SWAP_ACTION, str(frame), '--vertices'])
        (characters / f'expected_swap_{frame}.txt').write_text(pose + f'rate {rate}\n', encoding='utf-8',
                                                                newline='\n')

    # GAME-012: the keyed In Front sample and vchar's triangle order at frames 0 to 3 of fold.
    run([vchar, 'convert', ORDER_SAMPLE, characters / 'fold_arm.vchar'])
    shutil.copyfile(ORDER_SAMPLE.parent / ORDER_PAGE_NAME, characters / ORDER_PAGE_NAME)
    rate = next(action['frame_rate'] for action in json.loads(ORDER_SAMPLE.read_text(encoding='utf-8'))['actions']
                if action['name'] == 'fold')
    for frame in range(4):
        _, order = run([vchar, 'pose', characters / 'fold_arm.vchar', 'fold', str(frame), '--indices'])
        (characters / f'expected_order_{frame}.txt').write_text(order + f'rate {rate}\n', encoding='utf-8',
                                                                 newline='\n')


def parse_pose(text):
    """GAME-052: `vchar pose --vertices` output as ({node: [a, b, c, d, tx, ty]}, [node names],
    [(slot, [(x, y, a), ...]), ...] back to front)."""
    transforms = {}
    names = []
    draws = []
    for line in text.splitlines():
        if not line or line.startswith('#'):
            continue
        if line.startswith('  '):
            values = [float(value) for value in line.split()]
            draws[-1][1].append((values[0], values[1], values[7]))
        elif line.startswith('draw '):
            slot = line[len('draw '):].rsplit(' ', 3)[0]
            draws.append((slot, []))
        elif not draws:
            parts = line.rsplit(' ', 6)
            if len(parts) == 7:
                transforms[parts[0]] = [float(value) for value in parts[1:]]
                names.append(parts[0])
    return transforms, names, draws


def topmost_slot(draws, x, y):
    """GAME-052: the slot whose quad lies on top at (x, y): the hit test rule of
    runtime/spec/format.md section 19.5 (triangles 0 1 2 and 0 2 3 of each quad; a triangle with
    three fully transparent corners does not hit), computed independently of the runtime."""
    def inside(p0, p1, p2):
        d1 = (x - p1[0]) * (p0[1] - p1[1]) - (p0[0] - p1[0]) * (y - p1[1])
        d2 = (x - p2[0]) * (p1[1] - p2[1]) - (p1[0] - p2[0]) * (y - p2[1])
        d3 = (x - p0[0]) * (p2[1] - p0[1]) - (p2[0] - p0[0]) * (y - p0[1])
        return not ((d1 < 0 or d2 < 0 or d3 < 0) and (d1 > 0 or d2 > 0 or d3 > 0))
    for slot, corners in reversed(draws):
        for a, b, c in ((0, 1, 2), (0, 2, 3)):
            triangle = (corners[a], corners[b], corners[c])
            if all(corner[2] <= 0 for corner in triangle):
                continue
            if inside(*triangle):
                return slot
    return ''


def generate_api(vchar, characters):
    """GAME-052: expected_api.json for check_api.gd, from `vchar pose` (see that script)."""
    data = json.loads(SAMPLE.read_text(encoding='utf-8'))
    by_id = {node['id']: index for index, node in enumerate(data['nodes'])}
    walk = next(action for action in data['actions'] if action['name'] == 'walk')
    frame = 12
    _, text = run([vchar, 'pose', characters / 'hero.vchar', 'walk', str(frame), '--vertices'])
    transforms, names, draws = parse_pose(text)
    stretch = []
    for node in data['nodes']:
        value = node.get('stretch', 1.0)
        for track in walk['tracks']:
            if track.get('node') == node['id'] and track['channel'] == 'stretch':
                keyed = [key['value'] for key in track['keys'] if key['frame'] == frame]
                if not keyed:
                    fail('the API check needs a stretch key at the checked frame')
                value = keyed[0]
        if node.get('preserve_area', 0.0) != 0.0:
            fail('the API check assumes Preserve Area 0 on the hero')
        stretch.append(value)
    xs = [corner[0] for _, corners in draws for corner in corners]
    ys = [corner[1] for _, corners in draws for corner in corners]
    info = data['info']
    hits = []
    for slot, corners in draws:
        x = sum(corner[0] for corner in corners) / len(corners)
        y = sum(corner[1] for corner in corners) / len(corners)
        hits.append({'point': [x, y], 'slot': topmost_slot(draws, x, y)})
    hits.append({'point': [min(xs) - 50.0, min(ys) - 50.0], 'slot': ''})
    walk_expected = {
        'action': 'walk', 'time': frame / walk['frame_rate'], 'names': names, 'transforms': transforms,
        'bones': [node['name'] for node in data['nodes'] if node['kind'] == 'bone'],
        'parents': [by_id[node['parent']] if node['parent'] is not None else -1 for node in data['nodes']],
        'lengths': [node.get('length', 0.0) for node in data['nodes']], 'stretch': stretch,
        'bounds': [min(xs), min(ys), max(xs) - min(xs), max(ys) - min(ys)],
        'rest_bounds': [info['bounds_x'], info['bounds_y'], info['bounds_width'], info['bounds_height']],
    }
    bone = {'node': 'arm', 'position': [30.0, 4.0], 'degrees': 45.0, 'scale': [1.2, 0.8], 'weight': 0.5}
    _, text = run([vchar, 'pose', characters / 'hero.vchar', 'walk', str(frame), '--vertices', '--bone', bone['node'],
                   repr(bone['position'][0]), repr(bone['position'][1]), repr(bone['degrees']),
                   repr(bone['scale'][0]), repr(bone['scale'][1]), repr(bone['weight'])])
    bone['transforms'] = parse_pose(text)[0]
    if bone['transforms'] == transforms:
        fail('vchar pose --bone did not change the pose')
    targets = json.loads((characters / 'expected_targets.json').read_text(encoding='utf-8'))
    moved = targets['poses'][1]
    ik = {'action': targets['action'], 'target': targets['target'], 'end_bone': targets['end_bone'],
          'x': moved['x'], 'y': moved['y'], 'transforms': moved['transforms']}
    mesh_data = json.loads(MESH_SAMPLE.read_text(encoding='utf-8'))
    bend = next(action for action in mesh_data['actions'] if action['name'] == 'bend')
    _, text = run([vchar, 'pose', characters / 'arm.vchar', 'bend', '6', '--vertices'])
    mesh_slot, mesh_corners = parse_pose(text)[2][0]
    attachment = next(attachment['name'] for attachment in mesh_data['attachments'] if attachment['kind'] == 'mesh')
    mesh_point = {'action': 'bend', 'time': 6 / bend['frame_rate'], 'point': list(mesh_corners[0][:2]),
                  'slot': mesh_slot, 'attachment': attachment}
    # GAME-022 integration: a control set from script and a Path Follow, both checked flipped.
    face = json.loads(FACE_SAMPLE.read_text(encoding='utf-8'))
    face_control = face['controls']['controls'][0]['name']
    _, text = run([vchar, 'pose', characters / 'face_pose.vchar', face['actions'][0]['name'], '0', '--control',
                   face_control, '1.0'])
    control = {'action': face['actions'][0]['name'], 'control': face_control, 'value': 1.0,
               'transforms': parse_pose(text)[0]}
    rail = RUNTIME / 'samples' / 'rail_ride.vchar.json'
    rail_data = json.loads(rail.read_text(encoding='utf-8'))
    run([vchar, 'convert', rail, characters / 'rail_ride.vchar'])
    shutil.copyfile(rail.parent / rail_data['pages'][0]['path'], characters / rail_data['pages'][0]['path'])
    ride = rail_data['actions'][0]
    _, text = run([vchar, 'pose', characters / 'rail_ride.vchar', ride['name'], '2'])
    path_follow = {'action': ride['name'], 'time': 2 / ride['frame_rate'], 'transforms': parse_pose(text)[0]}
    expected = {'walk': walk_expected, 'bone': bone, 'hits': hits, 'ik': ik, 'mesh_point': mesh_point,
                'control': control, 'path_follow': path_follow}
    (characters / 'expected_api.json').write_text(json.dumps(expected, indent=2) + '\n', encoding='utf-8',
                                                  newline='\n')


def check_log(output, label):
    errors = [line for line in output.splitlines()
              if line.startswith(('ERROR', 'SCRIPT ERROR', 'USER ERROR', 'FAILED'))]
    if errors:
        print(output)
        fail(f'{label} printed errors: {errors[:5]}')


# GAME-050: the scene the editor check opens: a character with a child AnimationPlayer, Default
# Mix Time and a Mix Times row; one with a sibling player; one whose player has its own library.
EDITOR_CHECK_SCENE = '''[gd_scene load_steps=3 format=3]

[ext_resource type="VectoCharacterData" path="res://characters/hero.vchar" id="1_hero"]

[sub_resource type="AnimationLibrary" id="AnimationLibrary_own"]

[node name="EditorCheck" type="Node2D"]

[node name="Hero" type="VectoCharacter" parent="."]
character = ExtResource("1_hero")
action = "walk"
animation_player = NodePath("Player")
default_mix_time = 0.1
mix_count = 1
mix_0/from = "walk"
mix_0/to = "idle"
mix_0/time = 0.2

[node name="Player" type="AnimationPlayer" parent="Hero"]

[node name="Sibling" type="VectoCharacter" parent="."]
character = ExtResource("1_hero")
animation_player = NodePath("../SiblingPlayer")

[node name="SiblingPlayer" type="AnimationPlayer" parent="."]

[node name="Taken" type="VectoCharacter" parent="."]
character = ExtResource("1_hero")
animation_player = NodePath("../TakenPlayer")

[node name="TakenPlayer" type="AnimationPlayer" parent="."]
libraries = {
&"": SubResource("AnimationLibrary_own")
}
'''


def editor_check(godot, project):
    """GAME-050: the editor_check plugin in a headless editor (enabled for this run only)."""
    scene = project / 'editor_check.tscn'
    scene.write_text(EDITOR_CHECK_SCENE, encoding='utf-8', newline='\n')
    settings = project / 'project.godot'
    original = settings.read_bytes()
    settings.write_bytes(original + b'\n[editor_plugins]\n\n'
                         b'enabled=PackedStringArray("res://addons/editor_check/plugin.cfg")\n')
    try:
        code, output = run([godot, '--headless', '--editor', '--path', project], timeout=180, check=False)
    finally:
        settings.write_bytes(original)
        scene.unlink(missing_ok=True)
    print(output.strip())
    if code != 0 or 'EDITOR CHECK PASSED' not in output or 'EDITOR CHECK FAILED' in output:
        fail(f'editor check (exit code {code})')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--godot', required=True, type=Path, help='Godot editor binary (console build on Windows)')
    parser.add_argument('--vchar', required=True, type=Path, help='the vchar tool')
    parser.add_argument('--addon', required=True, type=Path, help='built addons/vecto_character directory')
    parser.add_argument('--project', type=Path, default=HERE / 'test_project')
    parser.add_argument('--live', action='store_true', help='run the live reimport check')
    parser.add_argument('--render', type=Path, help='record movie frames into this directory')
    parser.add_argument('--write-golden', action='store_true',
                        help='GAME-034: with --render, write the clip goldens instead of comparing')
    args = parser.parse_args()

    project = args.project.resolve()
    godot = args.godot.resolve()
    addon = project / 'addons' / 'vecto_character'
    if addon.exists():
        shutil.rmtree(addon)
    shutil.copytree(args.addon, addon)
    shutil.rmtree(project / '.godot', ignore_errors=True)
    generate(args.vchar.resolve(), project / 'characters')

    code, output = run([godot, '--headless', '--path', project, '--import'], check=False)
    print(f'First import exited with {code} (the known crash on exit is ignored).')
    extensions = (project / '.godot' / 'extension_list.cfg')
    if not extensions.is_file() or 'vecto_character.gdextension' not in extensions.read_text(encoding='utf-8'):
        print(output)
        fail('the first editor run did not register the extension')
    # Second run: the extension (and its import plugin) is loaded from the start.
    _, output = run([godot, '--headless', '--path', project, '--import'])
    check_log(output, 'import')
    import_file = project / 'characters' / 'hero.vchar.import'
    if not import_file.is_file() or 'importer="vecto.character"' not in import_file.read_text(encoding='utf-8'):
        fail('hero.vchar was not imported by the Vecto Character importer')
    page_import = (project / 'characters' / (PAGE_NAME + '.import')).read_text(encoding='utf-8')
    if 'process/fix_alpha_border=false' not in page_import:
        fail('the premultiplied atlas page was imported with Fix Alpha Border on')
    print('Imported: hero.vchar -> VectoCharacterData; the page has Fix Alpha Border off.')

    _, output = run([godot, '--headless', '--path', project, '--script', 'res://check_character.gd'])
    print(output.strip())
    check_log(output, 'check_character.gd')
    if 'VectoCharacter check passed' not in output:
        fail('check_character.gd did not report success')

    # GAME-020: an IK arm whose target the script moves.
    _, output = run([godot, '--headless', '--path', project, '--script', 'res://check_targets.gd'])
    print(output.strip())
    check_log(output, 'check_targets.gd')
    if 'VectoCharacter target check passed' not in output:
        fail('check_targets.gd did not report success')
    # GAME-021: Spring Chain hair on a character the script moves.
    _, output = run([godot, '--headless', '--path', project, '--script', 'res://check_secondary.gd'])
    print(output.strip())
    check_log(output, 'check_secondary.gd')
    if 'VectoCharacter secondary motion check passed' not in output:
        fail('check_secondary.gd did not report success')
    # GAME-022: a face whose control the script sets.
    _, output = run([godot, '--headless', '--path', project, '--script', 'res://check_controls.gd'])
    print(output.strip())
    check_log(output, 'check_controls.gd')
    if 'VectoCharacter control check passed' not in output:
        fail('check_controls.gd did not report success')
    # GAME-010: a skinned mesh attachment.
    _, output = run([godot, '--headless', '--path', project, *STEADY, '--script', 'res://check_mesh.gd'])
    print(output.strip())
    check_log(output, 'check_mesh.gd')
    if 'VectoCharacter mesh check passed' not in output:
        fail('check_mesh.gd did not report success')
    # GAME-011: a Live Mesh character (the runtime solves its mesh with runtime/solver).
    _, output = run([godot, '--headless', '--path', project, *STEADY, '--script', 'res://check_mesh.gd',
                     '++', 'live_arm', 'poses', '6'])
    print(output.strip())
    check_log(output, 'check_mesh.gd live_arm')
    if 'VectoCharacter mesh check passed: the live_arm mesh' not in output:
        fail('check_mesh.gd did not report success for live_arm')
    # GAME-013: a Corrections character, and a Both character told which data set to draw.
    for name, deformation in CORRECTION_CHECKS:
        _, output = run([godot, '--headless', '--path', project, *STEADY, '--script', 'res://check_mesh.gd',
                         '++', name, CORRECTION_ACTION, '6', str(deformation)])
        print(output.strip())
        check_log(output, f'check_mesh.gd {name} deformation {deformation}')
        if f'VectoCharacter mesh check passed: the {name} mesh' not in output:
            fail(f'check_mesh.gd did not report success for {name} with deformation {deformation}')
    # GAME-014: a Curve Follow character (the runtime bends its mesh with runtime/solver).
    _, output = run([godot, '--headless', '--path', project, *STEADY, '--script', 'res://check_mesh.gd',
                     '++', 'tail_follow', FOLLOW_ACTION, str(FOLLOW_FRAME)])
    print(output.strip())
    check_log(output, 'check_mesh.gd tail_follow')
    if 'VectoCharacter mesh check passed: the tail_follow mesh' not in output:
        fail('check_mesh.gd did not report success for tail_follow')
    # GAME-012: a keyed In Front re-stacks a Live Mesh attachment's index buffer.
    _, output = run([godot, '--headless', '--path', project, '--script', 'res://check_order.gd'])
    print(output.strip())
    check_log(output, 'check_order.gd')
    if 'VectoCharacter order check passed' not in output:
        fail('check_order.gd did not report success')

    # GAME-051: AnimationPlayer and AnimationTree with the character's animation library.
    _, output = run([godot, '--headless', '--path', project, '--script', 'res://check_animation.gd'])
    print(output.strip())
    check_log(output, 'check_animation.gd')
    if 'VectoCharacter animation check passed' not in output:
        fail('check_animation.gd did not report success')

    # GAME-033: a sequence attachment.
    _, output = run([godot, '--headless', '--path', project, *STEADY, '--script', 'res://check_sequence.gd'])
    print(output.strip())
    check_log(output, 'check_sequence.gd')
    if 'VectoCharacter sequence check passed' not in output:
        fail('check_sequence.gd did not report success')
    # GAME-044: a character with 1x and 2x pages and a straight-alpha character.
    straight_page = json.loads(ATLAS_SAMPLES[1].read_text(encoding='utf-8'))['pages'][0]['path']
    straight_import = (project / 'characters' / (straight_page + '.import')).read_text(encoding='utf-8')
    if 'process/premult_alpha=true' not in straight_import:
        fail('the straight-alpha page was not premultiplied on import')
    _, output = run([godot, '--headless', '--path', project, '--script', 'res://check_atlas.gd'])
    print(output.strip())
    check_log(output, 'check_atlas.gd')
    if 'VectoCharacter atlas check passed' not in output:
        fail('check_atlas.gd did not report success')
    # GAME-032: skins, set_attachment and slot colors.
    _, output = run([godot, '--headless', '--path', project, '--script', 'res://check_skins.gd'])
    print(output.strip())
    check_log(output, 'check_skins.gd')
    if 'VectoCharacter skins check passed' not in output:
        fail('check_skins.gd did not report success')

    # GAME-034: bounds, clips, attach points and VectoBoneFollower.
    _, output = run([godot, '--headless', '--path', project, '--script', 'res://check_clip.gd'])
    print(output.strip())
    check_log(output, 'check_clip.gd')
    if 'VectoCharacter clip check passed' not in output:
        fail('check_clip.gd did not report success')

    # GAME-035: Draw Order keys of a slot and of a Group.
    _, output = run([godot, '--headless', '--path', project, '--script', 'res://check_draw_order.gd'])
    print(output.strip())
    check_log(output, 'check_draw_order.gd')
    if 'VectoCharacter draw order check passed' not in output:
        fail('check_draw_order.gd did not report success')

    # GAME-052: the code API (queries, set_bone, flip, bounds, hit tests, deformation modes), the
    # level of detail (update interval and rate, off-screen pause, counted poses; fixed 60 fps
    # frames) and the class documentation.
    for script, success, extra in (('check_api.gd', 'VectoCharacter API check passed', []),
                                   ('check_lod.gd', 'VectoCharacter level of detail check passed',
                                    ['--fixed-fps', '60']),
                                   ('check_docs.gd', 'VectoCharacter documentation check passed', []),
                                   # GAME-061: the sleep check through the node.
                                   ('check_sleep.gd', 'VectoCharacter sleep check passed', []),
                                   ('check_setters.gd', 'VectoCharacter setter check passed',
                                    ['--fixed-fps', '60'])):
        _, output = run([godot, '--headless', '--path', project, *extra, '--script', 'res://' + script])
        print(output.strip())
        check_log(output, script)
        if success not in output:
            fail(f'{script} did not report success')

    if args.live:
        # The editor ignores override.cfg, so the test plugin is enabled in project.godot
        # for this one run and the file is restored afterwards.
        settings = project / 'project.godot'
        original = settings.read_bytes()
        settings.write_bytes(original + b'\n[editor_plugins]\n\n'
                             b'enabled=PackedStringArray("res://addons/live_reimport_check/plugin.cfg")\n')
        try:
            code, output = run([godot, '--headless', '--editor', '--path', project], timeout=180, check=False)
        finally:
            settings.write_bytes(original)
        print(output.strip())
        if code != 0 or 'LIVE REIMPORT PASSED' not in output:
            fail(f'live reimport check (exit code {code})')
        # Put the original character back for the render step.
        generate(args.vchar.resolve(), project / 'characters')
        run([godot, '--headless', '--path', project, '--import'])
        editor_check(godot, project)  # GAME-050

    # GAME-053: the example project and the manual's snippets and links.
    _, output = run([sys.executable, HERE / 'examples' / 'run_examples.py', '--godot', godot,
                     '--vchar', args.vchar.resolve(), '--addon', args.addon.resolve()], timeout=900)
    print(output.strip())
    _, output = run([sys.executable, RUNTIME / 'docs' / 'check_manual.py'])
    print(output.strip())

    if args.render:
        for method in ('forward_plus', 'gl_compatibility'):
            folder = (args.render / method).resolve()
            shutil.rmtree(folder, ignore_errors=True)
            folder.mkdir(parents=True)
            _, output = run([godot, '--path', project, '--rendering-method', method,
                             '--position', '-4000,-4000', '--resolution', '640x360',
                             '--write-movie', folder / 'frame.png', '--fixed-fps', '24', '--quit-after', '30',
                             'res://character.tscn'])
            check_log(output, f'render {method}')
            print(f'Rendered {len(list(folder.glob("frame*.png")))} frames with {method} into {folder}')
            # GAME-034: the golden picture of a clipped part.
            clip_folder = folder / 'clip'
            clip_folder.mkdir()
            _, output = run([godot, '--path', project, '--rendering-method', method,
                             '--position', '-4000,-4000', '--resolution', '320x180',
                             '--write-movie', clip_folder / 'frame.png', '--fixed-fps', '24', '--quit-after', '3',
                             'res://clip.tscn'])
            check_log(output, f'render clip {method}')
            frames = sorted(clip_folder.glob('frame*.png'))
            if not frames:
                fail(f'clip.tscn rendered no frame with {method}')
            golden = GOLDEN / f'clip_{method}.png'
            if args.write_golden:
                GOLDEN.mkdir(exist_ok=True)
                shutil.copyfile(frames[-1], golden)
                print(f'Wrote {golden}; look at it before committing.')
            else:
                largest = compare_golden(frames[-1], golden)
                if largest > GOLDEN_TOLERANCE:
                    fail(f'clip {method}: {frames[-1]} differs from {golden} by up to {largest} per channel')
                print(f'clip {method}: matches {golden.name} (largest channel difference {largest})')

    print('Godot checks passed.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
