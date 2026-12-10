#!/usr/bin/env python3
"""Create the bounded, original block-character skin fixture (not a general importer)."""
import hashlib
import json
import math
from pathlib import Path
import struct


def main():
    out = Path(__file__).resolve().parents[2] / "out/gltf-probe/scene"
    out.mkdir(parents=True, exist_ok=True)
    blob = bytearray()
    views, accessors = [], []
    def accessor(values, width, kind="f"):
        while len(blob) % 4:
            blob.append(0)
        flat = [v for row in values for v in row]
        packed = struct.pack("<" + kind * len(flat), *flat)
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(packed)})
        blob.extend(packed)
        result = {"bufferView": len(views)-1, "componentType": {"f": 5126, "H": 5123}[kind],
                  "count": len(values), "type": {1: "SCALAR", 3: "VEC3", 4: "VEC4", 16: "MAT4"}[width]}
        if width == 3:
            result["min"] = [min(row[i] for row in values) for i in range(3)]
            result["max"] = [max(row[i] for row in values) for i in range(3)]
        accessors.append(result)
        return len(accessors)-1
    positions, normals, joints, weights, indices = [], [], [], [], []
    # Body, head, left/right arms, left/right legs; each box is rigidly weighted to a joint.
    boxes = [((0, 1.35, 0), (.4, .5, .2)), ((0, 2.05, 0), (.26, .26, .26)),
             ((-.62, 1.45, 0), (.18, .48, .18)), ((.62, 1.45, 0), (.18, .48, .18)),
             ((-.23, .45, 0), (.17, .45, .18)), ((.23, .45, 0), (.17, .45, .18))]
    faces = [(0, 1, 2), (0, -1, 2), (1, 1, 2), (1, -1, 2), (2, 1, 0), (2, -1, 0)]
    for bone, (center, half) in enumerate(boxes):
        for axis, sign, u in faces:
            if u == axis:
                u = (axis+1) % 3
            v = 3-axis-u
            corners = []
            for a, b in [(-1,-1), (1,-1), (1,1), (-1,1)]:
                point = list(center)
                point[axis] += sign * half[axis]
                point[u] += a * half[u]
                point[v] += b * half[v]
                corners.append(point)
            # Ensure face winding agrees with its outward normal.
            edge1 = [corners[1][i]-corners[0][i] for i in range(3)]
            edge2 = [corners[2][i]-corners[0][i] for i in range(3)]
            cross = [edge1[1]*edge2[2]-edge1[2]*edge2[1], edge1[2]*edge2[0]-edge1[0]*edge2[2], edge1[0]*edge2[1]-edge1[1]*edge2[0]]
            if cross[axis]*sign < 0:
                corners.reverse()
            base = len(positions)
            for point in corners:
                positions.append(point)
                normal = [0,0,0]; normal[axis] = sign; normals.append(normal)
                joints.append([bone,0,0,0]); weights.append([1,0,0,0])
            indices.extend([[base+i] for i in (0,1,2,0,2,3)])
    attributes = {"POSITION": accessor(positions,3), "NORMAL": accessor(normals,3),
                  "JOINTS_0": accessor(joints,4,"H"), "WEIGHTS_0": accessor(weights,4)}
    index = accessor(indices,1,"H")
    nodes, inverse = [], []
    for bone, (center, _) in enumerate(boxes):
        pivot = list(center)
        if bone in (2,3):
            pivot[1] = 1.85
        nodes.append({"name": "joint"+str(bone), "translation": pivot})
        matrix = [1,0,0,0,0,1,0,0,0,0,1,0,-pivot[0],-pivot[1],-pivot[2],1]
        inverse.append(matrix)
    inverse_accessor = accessor(inverse,16)
    times = accessor([[0],[.5],[1],[1.5],[2]],1)
    rotations = accessor([[0,0,math.sin(a/2),math.cos(a/2)] for a in [0,-.8,0,.8,0]],4)
    nodes.append({"mesh":0,"skin":0,"name":"Original block character"})
    # glTF metres, right-handed Y-up, camera local -Z forward/+Y up.
    yaw = math.atan2(3, 5)
    pitch = -math.atan2(1.8, math.sqrt(34))
    camera_rotation = [math.cos(yaw/2)*math.sin(pitch/2),
                       math.sin(yaw/2)*math.cos(pitch/2),
                       -math.sin(yaw/2)*math.sin(pitch/2),
                       math.cos(yaw/2)*math.cos(pitch/2)]
    camera_positions = [[3,2.8,5], [2.8,2.8,5], [3.2,2.8,5], [3.5,2.8,5], [4,2.8,5]]
    camera_translation = accessor(camera_positions,3)
    nodes.append({"camera":0,"name":"Original animated camera", "translation":camera_positions[0],
                  "rotation":camera_rotation})
    data = {"asset":{"version":"2.0","generator":"Vecto bounded probe"},
        "buffers":[{"uri":"character.bin","byteLength":len(blob)}], "bufferViews":views,
        "accessors":accessors, "meshes":[{"primitives":[{"attributes":attributes,"indices":index}]}],
        "skins":[{"joints":list(range(6)),"inverseBindMatrices":inverse_accessor}], "nodes":nodes,
        "cameras":[{"type":"perspective","perspective":{"yfov":math.pi/4,"aspectRatio":1,"znear":.1,"zfar":100}}],
        "scenes":[{"nodes":list(range(8))}],"scene":0,
        "animations":[{"samplers":[{"input":times,"output":rotations,"interpolation":"LINEAR"},
                                      {"input":times,"output":camera_translation,"interpolation":"LINEAR"}],
                       "channels":[{"sampler":0,"target":{"node":3,"path":"rotation"}},
                                    {"sampler":1,"target":{"node":7,"path":"translation"}}]}]}
    (out/"character.bin").write_bytes(blob)
    (out/"character.gltf").write_text(json.dumps(data,indent=2)+"\n")
    manifest = {"license":"CC0-1.0", "provenance":"Original generated Vecto test fixture; dedicated to the public domain under CC0-1.0 for unrestricted test use.",
                "generator":"tools/gltf_probe/make_fixture.py", "coordinates":"metres; right-handed Y-up; camera -Z forward, +Y up",
                "counts":{"vertices":len(positions),"indices":len(indices),"joints":6,"cameras":1,"animation_channels":2},
                "samples":{"seconds":[0,.5,1,1.5,2],"camera_translation":camera_positions,"joint3_z_rotation_radians":[0,-.8,0,.8,0]},
                "sampling":"LINEAR; quaternion shortest-path spherical interpolation; clamp inclusive source endpoints; no implicit looping",
                "sha256":{name:hashlib.sha256((out/name).read_bytes()).hexdigest() for name in ("character.gltf","character.bin")}}
    (out/"manifest.json").write_text(json.dumps(manifest,indent=2)+"\n")
    print("Success: generated original six-joint animated character fixture.")


if __name__ == "__main__":
    main()
