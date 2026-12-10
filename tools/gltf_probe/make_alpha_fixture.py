#!/usr/bin/env python3
"""Derive a BLEND fixture from the original bounded qualification GLB."""
import argparse
import json
from pathlib import Path
import struct


def make_alpha_fixture(source: Path, target: Path, collapsed_base_uv: bool = False):
    blob = source.read_bytes()
    if len(blob) < 20 or struct.unpack_from('<III', blob) != (0x46546C67, 2, len(blob)):
        raise ValueError('Expected a GLB 2 fixture')
    size, kind = struct.unpack_from('<II', blob, 12)
    if kind != 0x4E4F534A or 20 + size > len(blob):
        raise ValueError('Expected a complete leading GLB JSON chunk')
    model = json.loads(blob[20:20 + size])
    materials = model.get('materials', [])
    if not materials:
        raise ValueError('Qualification fixture must contain source materials')
    for material in materials:
        material['alphaMode'] = 'BLEND'
        pbr = material.setdefault('pbrMetallicRoughness', {})
        color = pbr.setdefault('baseColorFactor', [1, 1, 1, 1])
        color[3] = 0.45
        if collapsed_base_uv:
            texture = pbr.get('baseColorTexture')
            if texture is None:
                raise ValueError('Collapsed-UV qualification requires base textures')
            texture.setdefault('extensions', {})['KHR_texture_transform'] = {
                'offset': [0.3, 0.2], 'scale': [0, -1], 'rotation': 0.7}
    if collapsed_base_uv:
        extensions = model.setdefault('extensionsUsed', [])
        if 'KHR_texture_transform' not in extensions:
            extensions.append('KHR_texture_transform')
    encoded = json.dumps(model, separators=(',', ':')).encode()
    encoded += b' ' * (-len(encoded) % 4)
    chunks = struct.pack('<II', len(encoded), kind) + encoded + blob[20 + size:]
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(struct.pack('<III', 0x46546C67, 2, 12 + len(chunks)) + chunks)


def make_planar_fixture(target: Path, alpha: float, depth_layers: int = 1):
    """Unlit red alpha quad, or two overlapping asymmetric opaque oracle surfaces."""
    if not 0 <= alpha <= 1:
        raise ValueError('Planar fixture alpha must be within [0,1]')
    if depth_layers not in (1, 2):
        raise ValueError('Planar fixture supports one or two depth layers')
    positions = tuple(v for layer in range(depth_layers) for point in ((-1., -.25 if depth_layers == 2 else -1.), (1., -1.), (1., 1.), (-1., 1.)) for v in (*point, layer * .1))
    indices = tuple(layer * 4 + i for layer in range(depth_layers) for i in (0, 1, 2, 0, 2, 3))
    payload = struct.pack('<' + str(len(positions)) + 'f' + str(len(indices)) + 'H', *positions, *indices)
    model = {
        'asset': {'version': '2.0', 'generator': 'Vecto original alpha oracle'},
        'extensionsUsed': ['KHR_materials_unlit'],
        'buffers': [{'byteLength': len(payload)}],
        'bufferViews': [{'buffer': 0, 'byteOffset': 0, 'byteLength': 48 * depth_layers},
                        {'buffer': 0, 'byteOffset': 48 * depth_layers, 'byteLength': 12 * depth_layers}],
        'accessors': [
            {'bufferView': 0, 'componentType': 5126, 'count': 4 * depth_layers, 'type': 'VEC3',
             'min': [-1, -1, 0], 'max': [1, 1, (depth_layers - 1) * .1]},
            {'bufferView': 1, 'componentType': 5123, 'count': 6 * depth_layers, 'type': 'SCALAR'}],
        'materials': [{'name': 'Analytic red alpha', 'alphaMode': 'BLEND' if alpha < 1 else 'OPAQUE',
                       'doubleSided': True, 'extensions': {'KHR_materials_unlit': {}},
                       'pbrMetallicRoughness': {'baseColorFactor': [1, 0, 0, alpha],
                                              'metallicFactor': 0, 'roughnessFactor': 1}}],
        'meshes': [{'primitives': [{'attributes': {'POSITION': 0}, 'indices': 1, 'material': 0}]}],
        'nodes': [{'mesh': 0, 'name': 'Alpha oracle quad'}],
        'scenes': [{'nodes': [0]}], 'scene': 0}
    encoded = json.dumps(model, separators=(',', ':')).encode()
    encoded += b' ' * (-len(encoded) % 4)
    chunks = struct.pack('<II', len(encoded), 0x4E4F534A) + encoded
    chunks += struct.pack('<II', len(payload), 0x004E4942) + payload
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(struct.pack('<III', 0x46546C67, 2, 12 + len(chunks)) + chunks)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('target', type=Path)
    parser.add_argument('--collapsed-base-uv', action='store_true')
    args = parser.parse_args()
    make_alpha_fixture(args.source, args.target, args.collapsed_base_uv)
    print('Success: generated translucent glTF qualification fixture.')
