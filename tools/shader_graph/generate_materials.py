"""Generate the Material graph Filament packages (docs/features/shader-graph.md 7.3).

Filament materials cannot #include, so the six packages (lit/unlit x opaque/mask/blend) are
written from one template: the opcode defines of include/vecto/core/shader_program_opcodes.hpp,
the GLSL interpreter src/renderer/gltf/shader_program.glsl, the Field program interpreter
src/renderer/linux/particles_3d_kernels/field_program.glsl (shared with the particle kernels)
and a variant tail.

    python tools/shader_graph/generate_materials.py <opcodes.hpp> <shader_program.glsl>
        <field_program.glsl> <out-dir>
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

VARIANTS = [
    (shading, alpha)
    for shading in ("lit", "unlit")
    for alpha in ("opaque", "mask", "blend")
]

BLENDING = {"opaque": "opaque", "mask": "masked"}

COMMON_PARAMETERS = """\
        { type : sampler2d, format : uint, precision : high, name : shaderCode },
        { type : float4[256], name : shaderPool },
        { type : int2, name : shaderSegment },
        { type : int4, name : shaderDisplacement },
        { type : float4, name : displacement },
        { type : int4, name : shaderOutputs0 },
        { type : int4, name : shaderOutputs1 },
        { type : int4, name : shaderOutputs2 },
        { type : int4, name : shaderOutputs3 },
        { type : uint, name : shaderInputs },
        { type : mat4, name : documentFromWorld },
        { type : float3, name : objectAxes },
        { type : float3, name : objectPosition },
        { type : float, name : objectRandom },
        { type : float4[6], name : cloneRows },
        { type : float4, name : baseColor },
        { type : float3, name : emission },
        { type : float, name : metallic },
        { type : float, name : roughness },
        { type : float, name : coat },
        { type : float, name : occlusion },
        { type : float3, name : uvRow0 },
        { type : float3, name : uvRow1 },
        { type : int, name : uvSet },
        { type : float3, name : generatedScale },
        { type : float3, name : generatedOffset },
        { type : float4, name : cameraRow0 },
        { type : float4, name : cameraRow1 },
        { type : float4, name : cameraRow2 },
        { type : float4, name : cameraProjection },
        { type : float, name : cameraMode },
        { type : sampler2d, name : sgTexture0 },
        { type : sampler2d, name : sgTexture1 },
        { type : sampler2d, name : sgTexture2 },
        { type : sampler2d, name : sgTexture3 },
        { type : sampler2d, name : sgTexture4 },
        { type : sampler2d, name : sgTexture5 },
        { type : sampler2d, name : sgTexture6 },
        { type : sampler2d, name : sgTexture7 },
        { type : bool, name : fieldMapping },
        { type : float4, name : fieldScaleRange },
        { type : float4, name : fieldRange },
        { type : float2, name : fieldRotationRange },
        { type : float2, name : tagScale },
        { type : float2, name : tagOffset },
        { type : float, name : tagRotation },
        { type : float3, name : fieldRow0 },
        { type : float3, name : fieldRow1 },
        { type : float3, name : fieldRow2 },
        { type : float3, name : fieldFilm0 },
        { type : float3, name : fieldFilm1 },
        { type : float4, name : fieldLens },
        { type : float3, name : fieldRadial },
        { type : float2, name : fieldTangential },
        { type : float, name : fieldLensLimit }"""

# Texture slots (7.3): the first SG_VIEWPORT_TEXTURES slots have samplers; later slots read the
# neutral value (D3). A tag with a Field map (decision D5) holds slots 6 and 7 for the map and its
# scale map, so the program's slots 6 and 7 read white. Placed above the interpreter, which
# calls it.
TEXTURES = """\
    vec4 sgSampleSlot(uint slot, vec2 uv, vec2 dx, vec2 dy) {
        if (slot >= 6u && materialParams.fieldMapping) {
            return vec4(1.0);
        }
        switch (slot) {
            case 0u: return textureGrad(materialParams_sgTexture0, uv, dx, dy);
            case 1u: return textureGrad(materialParams_sgTexture1, uv, dx, dy);
            case 2u: return textureGrad(materialParams_sgTexture2, uv, dx, dy);
            case 3u: return textureGrad(materialParams_sgTexture3, uv, dx, dy);
            case 4u: return textureGrad(materialParams_sgTexture4, uv, dx, dy);
            case 5u: return textureGrad(materialParams_sgTexture5, uv, dx, dy);
            case 6u: return textureGrad(materialParams_sgTexture6, uv, dx, dy);
            case 7u: return textureGrad(materialParams_sgTexture7, uv, dx, dy);
        }
        return vec4(1.0);
    }
"""

BLEND_PARAMETERS = """,
        { type : bool, name : coverageEnabled },
        { type : uint, name : coverageSample },
        { type : uint, name : coverageSeed },
        { type : bool, name : coverageFirstHit }"""

COVERAGE = """\
    // Deterministic independent coverage for a pixel, sample and source surface (as the
    // fixed-slot blend packages).
    uint coverageHash(uint value) { value^=value>>16; value*=0x7feb352du; value^=value>>15; value*=0x846ca68bu; return value^(value>>16); }
    float coverageRandom() {
        uvec3 position=floatBitsToUint(getWorldPosition());
        uint seed=coverageHash(uint(gl_FragCoord.x))^coverageHash(uint(gl_FragCoord.y)+0x9e3779b9u);
        if (!materialParams.coverageFirstHit) seed^=coverageHash(position.x)^coverageHash(position.y+0x85ebca6bu)^coverageHash(position.z+0xc2b2ae35u);
        seed^=coverageHash(materialParams.coverageSeed);
        return float(coverageHash(seed^coverageHash(materialParams.coverageSample))>>8)*(1.0/16777216.0);
    }
"""

# The tag's Field mapping (decision D5): the Field map at the pixel's film position gives an
# offset, rotation and scale that drive the tag's Mapping on the UV inputs, as the path tracer's
# source_local_mapping does with an identity material transform (solid/render/
# source_texture_sampling.hpp). Outside the map's domain the plain tag Mapping applies.
FIELD_MAPPING = """\
    vec3 sgFieldValues(out vec2 scale) {
        scale = vec2(1.0);
        vec2 viewport = getNormalizedViewportCoord().xy;
        vec3 film = vec3(viewport.x, 1.0 - viewport.y, 1.0);
        // Same ideal-to-raw equation as lens_model.hpp, before document placement.
        if (materialParams.fieldLens.w > 0.0) {
            vec2 ideal = vec2(dot(materialParams.fieldFilm0, film), dot(materialParams.fieldFilm1, film));
            vec2 q = (ideal - materialParams.fieldLens.xy) / materialParams.fieldLens.z;
            float r = length(q);
            if (r > materialParams.fieldLensLimit) {
                return vec3(0.0);
            }
            if (materialParams.fieldLens.w > 1.5 && r > 0.000001) {
                float theta = atan(r);
                q *= materialParams.fieldLens.w < 2.5 ? theta / r : 2.0 * sin(theta * 0.5) / r;
            }
            float r2 = dot(q, q);
            vec3 k = materialParams.fieldRadial;
            vec2 t = materialParams.fieldTangential;
            vec2 raw = q * (1.0 + r2 * (k.x + r2 * (k.y + r2 * k.z))) +
                       vec2(2.0 * t.x * q.x * q.y + t.y * (r2 + 2.0 * q.x * q.x),
                            t.x * (r2 + 2.0 * q.y * q.y) + 2.0 * t.y * q.x * q.y);
            film = vec3(materialParams.fieldLens.xy + materialParams.fieldLens.z * raw, 1.0);
        }
        float w = dot(materialParams.fieldRow2, film);
        if (!(w > 0.00000001)) {
            return vec3(0.0);
        }
        vec2 uv = vec2(dot(materialParams.fieldRow0, film), dot(materialParams.fieldRow1, film)) / w;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) {
            return vec3(0.0);
        }
        vec2 delta = textureLod(materialParams_sgTexture7, uv, 0.0).rg;
        scale += materialParams.fieldScaleRange.xz + materialParams.fieldScaleRange.yw * delta;
        vec3 values = textureLod(materialParams_sgTexture6, uv, 0.0).rgb;
        return vec3(materialParams.fieldRange.xz + materialParams.fieldRange.yw * values.rg,
                    materialParams.fieldRotationRange.x + materialParams.fieldRotationRange.y * values.b);
    }
    // The tag's scale and rotation with the Field's, without the offset (also maps footprints).
    vec2 sgFieldLinear(vec2 uv, float rotation, vec2 scale) {
        float r = radians(materialParams.tagRotation + rotation);
        float c = cos(r);
        float s = sin(r);
        uv *= materialParams.tagScale * scale;
        return vec2(c * uv.x - s * uv.y, s * uv.x + c * uv.y);
    }
"""

INPUTS = """\
    // Built-in inputs in document space (5.2): pixels, Y down, Z away from the viewer.
    void sgFillInputs() {
        uint mask = materialParams.shaderInputs;
        mat4 toDocument = materialParams.documentFromWorld;
        vec3 world = getWorldPosition() + getWorldOffset();
        sgInputPositionWorld = vec4((toDocument * vec4(world, 1.0)).xyz, 0.0);
        // Object space: the mesh-local position the vertex stage passes in document pixels of the
        // mesh's own frame (solid::Material::program_object).
        sgInputPositionObject = vec4(variable_localPosition.xyz * materialParams.objectAxes, 0.0);
        mat3 directions = mat3(toDocument);
        vec3 normal = directions * getWorldTangentFrame()[2];
        sgInputNormal = vec4(dot(normal, normal) > 0.0 ? normalize(normal) : vec3(0.0), 0.0);
        vec3 view = directions * getWorldViewVector();
        sgInputViewDirection = vec4(dot(view, view) > 0.0 ? normalize(view) : vec3(0.0), 0.0);
        // Light Path Ray Length: the camera ray's distance to the point, in document units.
        sgInputRayLength = vec4(length(directions * (getWorldCameraPosition() - getWorldPosition())), 0.0, 0.0, 0.0);
        // UVs after the resolving tag's Mapping (5.2): its UV set override, then its transform.
        int set = materialParams.uvSet;
        vec2 uv0 = set == 1 ? getUV1() : getUV0();
        vec2 uv1 = set == 0 ? getUV0() : getUV1();
        // Raw footprints in uniform control flow, before any branch (8.2).
        vec2 dx0 = dFdx(uv0);
        vec2 dy0 = dFdy(uv0);
        vec2 dx1 = dFdx(uv1);
        vec2 dy1 = dFdy(uv1);
        if (materialParams.fieldMapping) {
            vec2 scale;
            vec3 field = sgFieldValues(scale);
            vec2 offset = materialParams.tagOffset + field.xy;
            sgInputUv0 = vec4(sgFieldLinear(uv0, field.z, scale) + offset, 0.0, 0.0);
            sgInputUv1 = vec4(sgFieldLinear(uv1, field.z, scale) + offset, 0.0, 0.0);
            sgFootprintX[0] = sgFieldLinear(dx0, field.z, scale);
            sgFootprintY[0] = sgFieldLinear(dy0, field.z, scale);
            sgFootprintX[1] = sgFieldLinear(dx1, field.z, scale);
            sgFootprintY[1] = sgFieldLinear(dy1, field.z, scale);
        } else {
            mat3x2 tag = mat3x2(materialParams.uvRow0.x, materialParams.uvRow1.x, materialParams.uvRow0.y,
                                materialParams.uvRow1.y, materialParams.uvRow0.z, materialParams.uvRow1.z);
            mat2 linear = mat2(tag[0], tag[1]);
            sgInputUv0 = vec4(tag * vec3(uv0, 1.0), 0.0, 0.0);
            sgInputUv1 = vec4(tag * vec3(uv1, 1.0), 0.0, 0.0);
            sgFootprintX[0] = linear * dx0;
            sgFootprintY[0] = linear * dy0;
            sgFootprintX[1] = linear * dx1;
            sgFootprintY[1] = linear * dy1;
        }
        sgInputObjectRandom = vec4(materialParams.objectRandom);
        sgInputObjectPosition = vec4(materialParams.objectPosition, 0.0);
        for (int row = 0; row < 6; ++row) {
            sgInputClone[row] = materialParams.cloneRows[row];
        }
        vec3 localNormal = variable_localNormal.xyz / materialParams.objectAxes;
        sgInputNormalObject = vec4(dot(localNormal, localNormal) > 0.0 ? normalize(localNormal) : vec3(0.0), 0.0);
        mat3 frame = getWorldTangentFrame();
        vec3 tangent = directions * frame[0];
        float handedness = dot(cross(frame[2], frame[0]), frame[1]) < 0.0 ? -1.0 : 1.0;
        sgInputTangent = vec4(dot(tangent, tangent) > 0.0 ? normalize(tangent) : vec3(1.0, 0.0, 0.0), handedness);
        // Position footprints are isotropic lengths in Object document pixels.
        sgFootprintX[2] = vec2(length(dFdx(sgInputPositionObject.xyz)), 0.0);
        sgFootprintY[2] = vec2(0.0, length(dFdy(sgInputPositionObject.xyz)));
        // Bump offsets (SG_INPUT_BUMP_*): one pixel along each screen axis, still in uniform
        // control flow (the branches above test uniforms only).
        sgInputBumpDxWorld = vec4(dFdx(sgInputPositionWorld.xyz), 0.0);
        sgInputBumpDyWorld = vec4(dFdy(sgInputPositionWorld.xyz), 0.0);
        sgInputBumpDxObject = vec4(dFdx(sgInputPositionObject.xyz), 0.0);
        sgInputBumpDyObject = vec4(dFdy(sgInputPositionObject.xyz), 0.0);
        sgInputBumpDxUv = vec4(dFdx(sgInputUv0.xy), dFdx(sgInputUv1.xy));
        sgInputBumpDyUv = vec4(dFdy(sgInputUv0.xy), dFdy(sgInputUv1.xy));
        // Texture Coordinate (5.3): Generated on the undisplaced surface in the mesh's box, and
        // the rendering camera.
        if ((mask & (1u << SG_INPUT_GENERATED)) != 0u) {
            highp vec3 base = variable_basePosition.xyz * materialParams.objectAxes;
            sgGeneratedScale = materialParams.generatedScale;
            sgInputGenerated = vec4(base * sgGeneratedScale + materialParams.generatedOffset, 0.0);
        }
        if ((mask & ((1u << SG_INPUT_CAMERA) | (1u << SG_INPUT_WINDOW))) != 0u) {
            sgFillCamera(toDocument);
        }
        // Wireframe (5.3): the mask is uniform, so the derivatives stay in uniform control flow.
        if ((mask & (1u << SG_INPUT_WIREFRAME)) != 0u) {
            sgFillWireframe(sgInputBumpDxWorld.xyz, sgInputBumpDyWorld.xyz);
        }
    }
"""

# Wireframe (SG_INPUT_WIREFRAME, shader_program_opcodes.hpp): a Wireframe mesh has one vertex per
# triangle corner whose CUSTOM4 holds the corner's barycentric coordinates and 16 + the triangle's
# hidden-edge bits (renderer/gltf/geometry.hpp). Elsewhere CUSTOM4 aliases the vertex color
# (w below 16): no edges. Bit k hides the edge from corner k to corner k + 1, the edge opposite
# corner k + 2. Distances come from the screen derivatives of the coordinates: in pixels from
# their screen gradient, in World document units from their gradient along the surface.
WIREFRAME = """\
    void sgFillWireframe(highp vec3 dpx, highp vec3 dpy) {
        highp vec4 wire = variable_wireframe;
        highp vec3 b = wire.xyz;
        highp vec3 bx = dFdx(b);
        highp vec3 by = dFdy(b);
        highp float a = dot(dpx, dpx);
        highp float c = dot(dpx, dpy);
        highp float e = dot(dpy, dpy);
        highp float det = a * e - c * c;
        highp float pixel = det > 0.0 ? sqrt(sqrt(det)) : 0.0;
        if (!(wire.w > 15.5)) {
            sgInputWireframe[0] = vec4(0.0);
            sgInputWireframe[1] = vec4(0.0);
            return;
        }
        int bits = int(floor(wire.w - 16.0 + 0.5));
        highp vec4 every = vec4(1e30, 1e30, pixel, 1.0);
        highp vec4 polygon = vec4(1e30, 1e30, pixel, 1.0);
        bool visible = false;
        for (int corner = 0; corner < 3; ++corner) {
            highp float weight = max(b[corner], 0.0);
            highp vec2 g = vec2(bx[corner], by[corner]);
            highp float screen = length(g);
            highp float pixels = screen > 0.0 ? weight / screen : 1e30;
            highp float surface = det > 0.0 ? (e * g.x * g.x - 2.0 * c * g.x * g.y + a * g.y * g.y) / det : 0.0;
            highp float world = surface > 0.0 ? weight * inversesqrt(surface) : pixels * pixel;
            every.xy = min(every.xy, vec2(world, pixels));
            // The edge opposite this corner.
            int edge = (corner + 1) % 3;
            if (((bits >> edge) & 1) == 0) {
                polygon.xy = min(polygon.xy, vec2(world, pixels));
                visible = true;
            }
        }
        sgInputWireframe[0] = every;
        sgInputWireframe[1] = visible ? polygon : vec4(0.0);
    }
"""

# Texture Coordinate's camera (core::shader::ShaderCamera): the 3D Layer's, which the path
# tracer renders with (materialParams, layer_scene.cpp); cameraMode 0 (no 3D Layer camera: the
# glTF reference renderer) takes this view's own camera. Filament's view space is Y up and -Z
# forward in World units (document / 100); clip x and y are OpenGL's.
CAMERA = """\
    void sgFillCamera(mat4 toDocument) {
        if (materialParams.cameraMode != 0.0) {
            sgCameraRow0 = materialParams.cameraRow0;
            sgCameraRow1 = materialParams.cameraRow1;
            sgCameraRow2 = materialParams.cameraRow2;
            sgCameraProjection = materialParams.cameraProjection;
            sgCameraMode = materialParams.cameraMode;
            return;
        }
        highp mat4 fromDocument = inverse(toDocument);
        fromDocument[3].xyz -= getWorldOffset();
        highp mat4 flip = mat4(vec4(100.0, 0.0, 0.0, 0.0), vec4(0.0, -100.0, 0.0, 0.0),
                               vec4(0.0, 0.0, -100.0, 0.0), vec4(0.0, 0.0, 0.0, 1.0));
        highp mat4 camera = flip * getViewFromWorldMatrix() * fromDocument;
        sgCameraRow0 = vec4(camera[0][0], camera[1][0], camera[2][0], camera[3][0]);
        sgCameraRow1 = vec4(camera[0][1], camera[1][1], camera[2][1], camera[3][1]);
        sgCameraRow2 = vec4(camera[0][2], camera[1][2], camera[2][2], camera[3][2]);
        highp mat4 clip = getClipFromViewMatrix();
        if (clip[3][3] == 1.0) {
            // Orthographic: clip from view units; Camera is in document pixels (x 100).
            sgCameraMode = 2.0;
            sgCameraProjection = vec4(0.005 * clip[0][0], 0.005 * clip[1][1],
                                      0.5 + 0.5 * clip[3][0], 0.5 - 0.5 * clip[3][1]);
        } else {
            sgCameraMode = 1.0;
            sgCameraProjection = vec4(0.5 * clip[0][0], 0.5 * clip[1][1],
                                      0.5 - 0.5 * clip[2][0], 0.5 + 0.5 * clip[2][1]);
        }
    }
"""


# Displacement (SG-007) in the vertex stage: the displacement segment with the built-in inputs a
# vertex has (no Field mapping, level-0 texture reads, zero Bump offsets).
VERTEX_TEXTURES = """\
    vec4 sgSampleSlot(uint slot, vec2 uv, vec2 dx, vec2 dy) {
        switch (slot) {
            case 0u: return textureLod(materialParams_sgTexture0, uv, 0.0);
            case 1u: return textureLod(materialParams_sgTexture1, uv, 0.0);
            case 2u: return textureLod(materialParams_sgTexture2, uv, 0.0);
            case 3u: return textureLod(materialParams_sgTexture3, uv, 0.0);
            case 4u: return textureLod(materialParams_sgTexture4, uv, 0.0);
            case 5u: return textureLod(materialParams_sgTexture5, uv, 0.0);
            case 6u: return textureLod(materialParams_sgTexture6, uv, 0.0);
            case 7u: return textureLod(materialParams_sgTexture7, uv, 0.0);
        }
        return vec4(1.0);
    }
"""

# displacement.x: Scale (document units), .y: Midlevel, .z: a constant Displacement's offset
# (document units, moves base vertices only), .w: 1 on a diced mesh (renderer/gltf/
# dicing_mesh.hpp). shaderDisplacement: first texel, instruction count, output register (-1:
# none), first Field texel. Filament world is document / 100 (materials.cpp documentFromWorld).
VERTEX = """\
    // The displacement segment at a point of the base surface, in document units along the
    // displacement direction: (Displacement - Midlevel) x Scale.
    float sgDisplacementAt(vec3 world, vec3 local, vec3 normal, vec3 localNormal, vec2 uv0, vec2 uv1) {
        mat4 toDocument = materialParams.documentFromWorld;
        mat3 directions = mat3(toDocument);
        sgInputPositionWorld = vec4((toDocument * vec4(world + getWorldOffset(), 1.0)).xyz, 0.0);
        sgInputPositionObject = vec4(local * materialParams.objectAxes, 0.0);
        vec3 documentNormal = directions * normal;
        sgInputNormal = vec4(dot(documentNormal, documentNormal) > 0.0 ? normalize(documentNormal) : vec3(0.0), 0.0);
        sgInputViewDirection = vec4(0.0, 0.0, -1.0, 0.0);
        int set = materialParams.uvSet;
        vec2 first = set == 1 ? uv1 : uv0;
        vec2 second = set == 0 ? uv0 : uv1;
        mat3x2 tag = mat3x2(materialParams.uvRow0.x, materialParams.uvRow1.x, materialParams.uvRow0.y,
                            materialParams.uvRow1.y, materialParams.uvRow0.z, materialParams.uvRow1.z);
        sgInputUv0 = vec4(tag * vec3(first, 1.0), 0.0, 0.0);
        sgInputUv1 = vec4(tag * vec3(second, 1.0), 0.0, 0.0);
        sgInputObjectRandom = vec4(materialParams.objectRandom);
        sgInputObjectPosition = vec4(materialParams.objectPosition, 0.0);
        for (int row = 0; row < 6; ++row) {
            sgInputClone[row] = materialParams.cloneRows[row];
        }
        vec3 objectNormal = localNormal / materialParams.objectAxes;
        sgInputNormalObject = vec4(dot(objectNormal, objectNormal) > 0.0 ? normalize(objectNormal) : vec3(0.0), 0.0);
        sgInputTangent = vec4(1.0, 0.0, 0.0, 1.0);
        // Texture Coordinate: Generated at this base point; no camera renders displacement.
        sgGeneratedScale = materialParams.generatedScale;
        sgInputGenerated = vec4(sgInputPositionObject.xyz * sgGeneratedScale + materialParams.generatedOffset, 0.0);
        sgCameraMode = 0.0;
        sgInputBumpDxWorld = vec4(0.0);
        sgInputBumpDyWorld = vec4(0.0);
        sgInputBumpDxObject = vec4(0.0);
        sgInputBumpDyObject = vec4(0.0);
        sgInputBumpDxUv = vec4(0.0);
        sgInputBumpDyUv = vec4(0.0);
        for (int i = 0; i < 3; ++i) {
            sgFootprintX[i] = vec2(0.0);
            sgFootprintY[i] = vec2(0.0);
        }
        vec4 settings = materialParams.displacement;
        sgRun(materialParams.shaderDisplacement.x, materialParams.shaderDisplacement.y);
        float value = sgOutput(materialParams.shaderDisplacement.z, vec4(settings.y)).x;
        float offset = (value - settings.y) * settings.x;
        return offset - offset == 0.0 ? offset : 0.0;
    }

    // Moves the vertex along its normal: a constant offset on base meshes, the displacement
    // segment on diced meshes. A diced vertex carries the steps one micro-edge along two edges
    // of its canonical base triangle (custom0 and custom1: local position; custom2: UV0 steps;
    // custom3: UV1 steps), so the displaced normal comes from the segment at two more points.
    void sgDisplace(inout MaterialVertexInputs material) {
        vec4 settings = materialParams.displacement;
        vec3 normal = material.worldNormal;
        if (!(dot(normal, normal) > 0.0)) {
            return;
        }
        normal = normalize(normal);
        mat3 worldFromLocal = mat3(getWorldFromModelMatrix());
        if (settings.w < 0.5) {
            if (settings.z != 0.0) {
                vec3 shift = normal * (settings.z * 0.01);
                material.worldPosition.xyz += shift;
                material.localPosition.xyz += inverse(worldFromLocal) * shift;
            }
            return;
        }
        if (materialParams.shaderDisplacement.y <= 0) {
            return;
        }
        vec3 local = getPosition().xyz;
        vec3 localNormal = material.localNormal.xyz;
        vec3 world = material.worldPosition.xyz;
        vec3 localA = getCustom0().xyz;
        vec3 localB = getCustom1().xyz;
        vec4 uvA = getCustom2();
        vec4 uvB = getCustom3();
        vec3 worldA = worldFromLocal * localA;
        vec3 worldB = worldFromLocal * localB;
        float here = sgDisplacementAt(world, local, normal, localNormal, material.uv0, material.uv1);
        float alongA = sgDisplacementAt(world + worldA, local + localA, normal, localNormal,
                                        material.uv0 + uvA.xy, material.uv1 + uvB.xy);
        float alongB = sgDisplacementAt(world + worldB, local + localB, normal, localNormal,
                                        material.uv0 + uvA.zw, material.uv1 + uvB.zw);
        vec3 shift = normal * (here * 0.01);
        vec3 edgeA = worldA + normal * ((alongA - here) * 0.01);
        vec3 edgeB = worldB + normal * ((alongB - here) * 0.01);
        vec3 displaced = cross(edgeA, edgeB);
        float area = dot(displaced, displaced);
        if (area > 1e-30 && area - area == 0.0) {
            displaced *= inversesqrt(area);
            normal = dot(displaced, normal) < 0.0 ? -displaced : displaced;
        }
        material.worldPosition.xyz += shift;
        material.localPosition.xyz += inverse(worldFromLocal) * shift;
        material.worldNormal = normal;
    #if defined(MATERIAL_NEEDS_TBN)
        // Keep the tangent frame orthonormal around the displaced normal.
        vec3 tangent = vertex_worldTangent.xyz - normal * dot(normal, vertex_worldTangent.xyz);
        if (dot(tangent, tangent) > 1e-12) {
            vertex_worldTangent.xyz = normalize(tangent);
        }
    #endif
    }
"""


def vertex(opcodes: str, interpreter: str) -> str:
    # Lit and unlit packages both displace: Displacement moves geometry, not shading.
    lines = ["vertex {", defines(opcodes), "", VERTEX_TEXTURES, interpreter, "", VERTEX]
    lines += [
        "    void materialVertex(inout MaterialVertexInputs material) {",
        "        material.localPosition = vec4(getPosition().xyz, 0.0);",
        "        // Texture Coordinate Generated reads the undisplaced surface (sgDisplace moves localPosition).",
        "        material.basePosition = vec4(getPosition().xyz, 0.0);",
        "        // Wireframe: barycentric corner and hidden-edge bits (CUSTOM4; sgFillWireframe).",
        "        material.wireframe = getCustom4();",
        "        // Object-space normal for Triplanar: the inverse of the normal matrix is the",
        "        // transpose of the model matrix's 3x3.",
        "        material.localNormal = vec4(transpose(mat3(getWorldFromModelMatrix())) * material.worldNormal, 0.0);",
        "        sgDisplace(material);",
        "    }",
        "}",
    ]
    return "\n".join(lines) + "\n"


def body(shading: str, alpha: str) -> str:
    lines = [
        "    void material(inout MaterialInputs material) {",
        "        sgFillInputs();",
        "        sgRun(materialParams.shaderSegment.x, materialParams.shaderSegment.y);",
        "        ivec4 o0 = materialParams.shaderOutputs0;",
        "        ivec4 o1 = materialParams.shaderOutputs1;",
        "        ivec4 o2 = materialParams.shaderOutputs2;",
    ]
    if shading == "lit":
        lines += [
            "        // Normal (World, document space) into the tangent frame, before prepareMaterial.",
            "        if (o2.y >= 0 && o2.y < int(SG_MAX_REGISTERS)) {",
            "            vec3 normal = sgRead(uint(o2.y)).xyz;",
            "            vec3 world = transpose(mat3(materialParams.documentFromWorld)) * normal;",
            "            vec3 tangent = transpose(getWorldTangentFrame()) * world;",
            "            material.normal = dot(tangent, tangent) > 1e-12 ? normalize(tangent) : vec3(0.0, 0.0, 1.0);",
            "        }",
            "        // Coat Normal likewise; unconnected, the coat keeps the surface normal.",
            "        ivec4 o3 = materialParams.shaderOutputs3;",
            "        if (o3.x >= 0 && o3.x < int(SG_MAX_REGISTERS)) {",
            "            vec3 coatNormal = sgRead(uint(o3.x)).xyz;",
            "            vec3 coatWorld = transpose(mat3(materialParams.documentFromWorld)) * coatNormal;",
            "            vec3 coatTangent = transpose(getWorldTangentFrame()) * coatWorld;",
            "            material.clearCoatNormal = dot(coatTangent, coatTangent) > 1e-12 ? normalize(coatTangent)",
            "                                                                             : vec3(0.0, 0.0, 1.0);",
            "        }",
        ]
    lines += [
        "        prepareMaterial(material);",
        "        vec3 base = sgOutput(o0.x, vec4(materialParams.baseColor.rgb, 1.0)).rgb;",
        "        float opacity = sgOutput(o2.x, vec4(materialParams.baseColor.a)).x;",
        "        // Opacity is the graph's alone (OpenPBR geometry_opacity, as the path tracer reads it):",
        "        // the vertex color tints Base Color but never changes coverage.",
        "        material.baseColor = vec4(clamp(base, 0.0, 1.0) * getColor().rgb, clamp(opacity, 0.0, 1.0));",
    ]
    if alpha == "blend":
        lines += [
            "        if (materialParams.coverageEnabled) {",
            "            if (coverageRandom() >= material.baseColor.a) discard;",
            "            material.baseColor.a = 1.0;",
            "        }",
            "        material.baseColor.rgb *= material.baseColor.a;",
        ]
    if shading == "lit":
        lines += [
            "        material.metallic = clamp(sgOutput(o0.y, vec4(materialParams.metallic)).x, 0.0, 1.0);",
            "        material.roughness = clamp(sgOutput(o0.z, vec4(materialParams.roughness)).x, 0.0, 1.0);",
            "        material.reflectance = 0.5;",
            # Coat as OpenPBR's (roughness 0). Filament's default clearCoatNormal is the
            # interpolated vertex normal, which the path tracer's coat uses too (Normal output
            # bends only the base, as Blender's unconnected Coat Normal); a connected Coat
            # Normal sets clearCoatNormal above.
            "        material.clearCoat = clamp(sgOutput(o0.w, vec4(materialParams.coat)).x, 0.0, 1.0);",
            "        material.clearCoatRoughness = 0.0;",
            "        material.ambientOcclusion = clamp(sgOutput(o2.z, vec4(materialParams.occlusion)).x, 0.0, 1.0);",
            "        material.emissive = vec4(max(sgOutput(o1.w, vec4(materialParams.emission, 0.0)).rgb, vec3(0.0)), 0.0);",
        ]
    lines.append("    }")
    return "\n".join(lines)


def defines(opcodes: str) -> str:
    # Plain integer defines only; the comments and #pragma stay in the C++ header.
    out = []
    for name, value in re.findall(r"^#define (SG_[A-Z0-9_]+) ([0-9]+u)\s*$", opcodes, re.MULTILINE):
        out.append(f"    #define {name} {value}")
    return "\n".join(out)


def package(shading: str, alpha: str, opcodes: str, interpreter: str) -> str:
    blending = BLENDING.get(alpha, "fade" if shading == "lit" else "transparent")
    parameters = COMMON_PARAMETERS + (BLEND_PARAMETERS if alpha == "blend" else "")
    extra = "    transparentShadow : true,\n" if alpha == "blend" and shading == "lit" else ""
    indented = "\n".join(("    " + line) if line else "" for line in interpreter.splitlines())
    return (
        "// Generated by tools/shader_graph/generate_materials.py; do not edit.\n"
        "material {\n"
        f"    name : ShaderGraph_{shading}_{alpha},\n"
        f"    shadingModel : {shading},\n"
        f"{extra}"
        f"    blending : {blending},\n"
        "    doubleSided : true,\n"
        "    flipUV : false,\n"
        "    requires : [ uv0, uv1, color, tangents, custom0, custom1, custom2, custom3, custom4 ],\n"
        "    variables : [ localPosition, localNormal, basePosition, wireframe ],\n"
        "    parameters : [\n"
        f"{parameters}\n"
        "    ]\n"
        "}\n"
        f"{vertex(opcodes, indented)}"
        "fragment {\n"
        f"{defines(opcodes)}\n\n"
        f"{TEXTURES}\n"
        f"{indented}\n\n"
        f"{FIELD_MAPPING}\n"
        f"{CAMERA}\n"
        f"{WIREFRAME}\n"
        f"{INPUTS}\n"
        f"{COVERAGE if alpha == 'blend' else ''}"
        f"{body(shading, alpha)}\n"
        "}\n"
    )


def main(argv: list[str]) -> int:
    if len(argv) != 5:
        print(__doc__, file=sys.stderr)
        return 2
    opcodes = Path(argv[1]).read_text(encoding="utf-8")
    # The Field interpreter follows the shader interpreter, whose end defines its hooks.
    interpreter = Path(argv[2]).read_text(encoding="utf-8").rstrip("\n") + "\n\n"
    # Interpreter parts in their own files (shader_program_<name>.glsl beside it, declared in
    # shader_program.glsl) follow it, before the Field interpreter.
    for part in sorted(Path(argv[2]).parent.glob("shader_program_*.glsl")):
        interpreter += part.read_text(encoding="utf-8").rstrip("\n") + "\n\n"
    interpreter += Path(argv[3]).read_text(encoding="utf-8")
    out = Path(argv[4])
    out.mkdir(parents=True, exist_ok=True)
    for shading, alpha in VARIANTS:
        text = package(shading, alpha, opcodes, interpreter)
        target = out / f"shader_{shading}_{alpha}.mat"
        if not target.exists() or target.read_text(encoding="utf-8") != text:
            target.write_text(text, encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
