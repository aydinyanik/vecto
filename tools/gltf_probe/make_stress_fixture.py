#!/usr/bin/env python3
"""Original CC0 skeletal/morph/material qualification surface; no external assets."""
import array
import hashlib
import json
import math
from pathlib import Path
import struct
import sys
import zlib

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/gltf-probe/stress'
OUT.mkdir(parents=True, exist_ok=True)
blob = bytearray()
views = []
accessors = []

def view(data):
    while len(blob) % 4:
        blob.append(0)
    index = len(views)
    views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': len(data)})
    blob.extend(data)
    return index

def accessor(values, code, component, kind, components):
    data = array.array(code, values)
    if sys.byteorder != 'little':
        data.byteswap()
    entry = {'bufferView': view(data.tobytes()), 'componentType': component,
             'count': len(data) // components, 'type': kind}
    if kind == 'VEC3' and component == 5126:
        entry['min'] = [min(data[i::3]) for i in range(3)]
        entry['max'] = [max(data[i::3]) for i in range(3)]
    if kind == 'SCALAR' and component == 5126:
        entry['min'], entry['max'] = [min(data)], [max(data)]
    index = len(accessors)
    accessors.append(entry)
    return index

segments, rings, joint_count = 250, 200, 100
positions, normals, uvs, joints, weights = [], [], [], [], []
morphs = [[], [], [], []]
for row in range(rings + 1):
    height = 4 * row / rings
    radius = .4 + .16 * math.sin(math.pi * row / rings) ** 2
    joint = row / rings * (joint_count - 1)
    first = min(int(joint), joint_count - 2)
    blend = joint - first
    for column in range(segments + 1):
        angle = 2 * math.pi * column / segments
        x, z = math.cos(angle) * radius, math.sin(angle) * radius
        positions.extend((x, height, z))
        normals.extend((math.cos(angle), 0, math.sin(angle)))
        uvs.extend((column / segments, row / rings))
        joints.extend((first, first + 1, 0, 0))
        weights.extend((1 - blend, blend, 0, 0))
        morphs[0].extend((.12 * math.sin(height), 0, 0))
        morphs[1].extend((0, .08 * math.cos(angle * 3), 0))
        morphs[2].extend((0, 0, .1 * math.sin(height * 2)))
        morphs[3].extend((x * .1, 0, z * .1))
indices = []
for row in range(rings):
    for column in range(segments):
        a = row * (segments + 1) + column
        b = a + segments + 1
        indices.extend((a, b, a + 1, a + 1, b, b + 1))
attrs = {'POSITION': accessor(positions, 'f', 5126, 'VEC3', 3),
         'NORMAL': accessor(normals, 'f', 5126, 'VEC3', 3),
         'TEXCOORD_0': accessor(uvs, 'f', 5126, 'VEC2', 2),
         'JOINTS_0': accessor(joints, 'H', 5123, 'VEC4', 4),
         'WEIGHTS_0': accessor(weights, 'f', 5126, 'VEC4', 4)}
primitive = {'attributes': attrs, 'indices': accessor(indices, 'I', 5125, 'SCALAR', 1),
             'material': 0, 'targets': [{'POSITION': accessor(m, 'f', 5126, 'VEC3', 3)} for m in morphs]}
bind = []
for j in range(joint_count):
    y = 4 * j / (joint_count - 1)
    bind.extend((1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -y, 0, 1))
skin = {'joints': list(range(1, joint_count + 1)), 'inverseBindMatrices': accessor(bind, 'f', 5126, 'MAT4', 16)}
nodes = [{'name': '100k skeletal surface', 'mesh': 0, 'skin': 0}]
nodes.extend({'name': f'Joint {j:03d}', 'translation': [0, 4 * j / (joint_count - 1), 0]} for j in range(joint_count))
camera_node = len(nodes)
nodes.append({'name': 'Animated perspective camera', 'camera': 0, 'translation': [0, 2, 8]})
times = [i / 30 for i in range(301)]
time_accessor = accessor(times, 'f', 5126, 'SCALAR', 1)
samplers, channels = [], []
def channel(node, path, values, kind, components, interpolation='LINEAR'):
    index = len(samplers)
    samplers.append({'input': time_accessor, 'output': accessor(values, 'f', 5126, kind, components), 'interpolation': interpolation})
    channels.append({'sampler': index, 'target': {'node': node, 'path': path}})
for j in range(joint_count):
    values = []
    for t in times:
        angle = .12 * math.sin(t * 2 * math.pi / 10 + j * .04)
        values.extend((0, 0, math.sin(angle / 2), math.cos(angle / 2)))
    channel(j + 1, 'rotation', values, 'VEC4', 4)
values = []
for t in times:
    values.extend((.3 * math.sin(t * 2 * math.pi / 10), 2, 8))
channel(camera_node, 'translation', values, 'VEC3', 3)
values = []
for t in times:
    omega = 2 * math.pi / 10
    tangent = [.2 * omega * math.cos(t * omega + k) for k in range(4)]
    value = [.3 + .2 * math.sin(t * omega + k) for k in range(4)]
    values.extend(tangent + value + tangent)
channel(0, 'weights', values, 'SCALAR', 1, 'CUBICSPLINE')

def png(kind):
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))
    pixels = bytearray()
    for y in range(2048):
        pixels.append(0)
        for x in range(2048):
            checker = ((x // 128) + (y // 128)) % 2
            color = [(80 + checker * 100, 150, 110, 255), (128, 128, 255, 255),
                     (255, 100 + checker * 70, 90, 255), (checker * 48, 12, 4, 255)][kind]
            pixels.extend(color)
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 2048, 2048, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(pixels, 9)) + chunk(b'IEND', b'')
images = [{'bufferView': view(png(kind)), 'mimeType': 'image/png', 'name': name}
          for kind, name in enumerate(('Base color', 'Normal', 'Metallic roughness', 'Emission'))]
model = {'asset': {'version': '2.0', 'generator': 'Vecto original CC0 bounded glTF stress fixture'},
         'buffers': [{'byteLength': len(blob)}], 'bufferViews': views, 'accessors': accessors,
         'meshes': [{'name': '100000 triangles', 'weights': [.3] * 4, 'primitives': [primitive]}],
         'nodes': nodes, 'skins': [skin], 'cameras': [{'type': 'perspective', 'perspective': {'yfov': .7, 'aspectRatio': 16 / 9, 'znear': .1, 'zfar': 100}}],
         'animations': [{'name': 'Ten-second all-joint morph and camera clip', 'samplers': samplers, 'channels': channels}],
         'scenes': [{'name': 'Qualification surface', 'nodes': list(range(len(nodes)))}], 'scene': 0,
         'images': images, 'textures': [{'source': i} for i in range(4)],
         'materials': [{'name': 'Direct-lit textured material', 'pbrMetallicRoughness': {'baseColorTexture': {'index': 0}, 'metallicRoughnessTexture': {'index': 2}},
                        'normalTexture': {'index': 1}, 'emissiveTexture': {'index': 3}, 'emissiveFactor': [.25, .25, .25]}]}
while len(blob) % 4:
    blob.append(0)
encoded = json.dumps(model, separators=(',', ':')).encode()
encoded += b' ' * (-len(encoded) % 4)
glb = struct.pack('<III', 0x46546c67, 2, 28 + len(encoded) + len(blob)) + struct.pack('<II', len(encoded), 0x4e4f534a) + encoded + struct.pack('<II', len(blob), 0x004e4942) + blob
path = OUT / 'qualification.glb'
path.write_bytes(glb)
manifest = {'license': 'CC0-1.0', 'author': 'Original procedural fixture generated for Vecto',
            'asset': path.name, 'sha256': hashlib.sha256(glb).hexdigest(), 'triangles': len(indices) // 3,
            'vertices': len(positions) // 3, 'joints': joint_count, 'active_morphs': 4, 'texture_sizes': [[2048, 2048]] * 4,
            'clip_seconds': 10, 'channels': len(channels), 'limitations': ['Procedural skeletal surface, not a scanned human character', 'Ground and one/three direct lights supplied by renderer workload']}
(OUT / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
print('Success: original CC0 100k-triangle/100-joint/four-morph/four-2K GLB generated.')
