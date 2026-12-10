// The shader program interpreter for the Filament viewport (docs/features/shader-graph.md
// 7.1, 7.3). GLSL twin of src/solid/render/shader_program.hpp: keep both in step; the parity
// tests compare them. tools/shader_graph/generate_materials.py places the opcode defines of
// include/vecto/core/shader_program_opcodes.hpp above this text and wraps it in the six
// Filament material packages. Filament materials cannot #include.
//
// Layout measured in SG-000 (7.3): registers are named variables behind switch access (a
// dynamically indexed array spills to local memory) and the opcode dispatch is two-level.
// Code: one RG32UI texel per instruction (materialParams_shaderCode, row-major, 512 wide),
// then the fields part, two words per texel. Pool: materialParams.shaderPool[256].
// generate_materials.py appends src/renderer/linux/particles_3d_kernels/field_program.glsl
// after this text; the Field hooks at the end of this file serve it.
//
// The particle kernels include this file too (SG-005, particle_material.glsl). They define
// SG_HOST_HOOKS and, before the include, their own sgCodeWord, sgPool, sgSampleSlot and Field
// hooks over the Frames table; the Filament definitions below are skipped then.

highp float fieldStack(highp uint base, highp float initial, highp vec3 world, highp vec3 velocity, highp float age,
                       highp float lifetime, highp uint low, highp uint high);

uvec2 sgCodeWord(int index);
vec4 sgPool(uint row);

vec4 sgR0;
vec4 sgR1;
vec4 sgR2;
vec4 sgR3;
vec4 sgR4;
vec4 sgR5;
vec4 sgR6;
vec4 sgR7;
vec4 sgR8;
vec4 sgR9;
vec4 sgR10;
vec4 sgR11;
vec4 sgR12;
vec4 sgR13;
vec4 sgR14;
vec4 sgR15;

vec4 sgRead(uint i) {
    switch (i) {
        case 0u: return sgR0;
        case 1u: return sgR1;
        case 2u: return sgR2;
        case 3u: return sgR3;
        case 4u: return sgR4;
        case 5u: return sgR5;
        case 6u: return sgR6;
        case 7u: return sgR7;
        case 8u: return sgR8;
        case 9u: return sgR9;
        case 10u: return sgR10;
        case 11u: return sgR11;
        case 12u: return sgR12;
        case 13u: return sgR13;
        case 14u: return sgR14;
    }
    return sgR15;
}

void sgWrite(uint i, vec4 v) {
    switch (i) {
        case 0u: sgR0 = v; break;
        case 1u: sgR1 = v; break;
        case 2u: sgR2 = v; break;
        case 3u: sgR3 = v; break;
        case 4u: sgR4 = v; break;
        case 5u: sgR5 = v; break;
        case 6u: sgR6 = v; break;
        case 7u: sgR7 = v; break;
        case 8u: sgR8 = v; break;
        case 9u: sgR9 = v; break;
        case 10u: sgR10 = v; break;
        case 11u: sgR11 = v; break;
        case 12u: sgR12 = v; break;
        case 13u: sgR13 = v; break;
        case 14u: sgR14 = v; break;
        default: sgR15 = v; break;
    }
}

// Built-in inputs, filled by the material before sgRun for the bits of its inputs mask.
vec4 sgInputPositionWorld;
vec4 sgInputPositionObject;
vec4 sgInputNormal;
vec4 sgInputUv0;
vec4 sgInputUv1;
vec4 sgInputViewDirection;
vec4 sgInputObjectRandom;
vec4 sgInputObjectPosition;
// Clone Info (SG_INPUT_CLONE): one row per SG_CLONE_* channel; the defaults of an object
// outside any Cloner until the material sets them.
vec4 sgInputClone[6] = vec4[6](vec4(1.0), vec4(0.0, 0.0, 0.0, 1.0), vec4(0.0, 1.0, 0.0, 0.0),
                                vec4(0.0), vec4(0.0), vec4(1.0, 1.0, 1.0, 0.0));
vec4 sgInputNormalObject;
vec4 sgInputTangent;
// Bump offsets (SG_INPUT_BUMP_*): one pixel along the screen axes in the fragment stage
// (dFdx / dFdy, taken in uniform control flow), zero in the vertex stage.
vec4 sgInputBumpDxWorld;
vec4 sgInputBumpDyWorld;
vec4 sgInputBumpDxObject;
vec4 sgInputBumpDyObject;
vec4 sgInputBumpDxUv;
vec4 sgInputBumpDyUv;
// Texture Coordinate (SG_INPUT_GENERATED / CAMERA / WINDOW; shader_interpreter.hpp
// coordinate_input): Generated at the point and its change per Object unit, and the rendering
// camera (core::shader::ShaderCamera: rows of camera_from_world, projection, mode 0 none,
// 1 perspective, 2 orthographic). Set by the host before sgRun.
highp vec4 sgInputGenerated = vec4(0.5, 0.5, 0.5, 0.0);
highp vec3 sgGeneratedScale = vec3(0.0);
highp vec4 sgCameraRow0 = vec4(1.0, 0.0, 0.0, 0.0);
highp vec4 sgCameraRow1 = vec4(0.0, 1.0, 0.0, 0.0);
highp vec4 sgCameraRow2 = vec4(0.0, 0.0, 1.0, 0.0);
highp vec4 sgCameraProjection = vec4(0.0, 0.0, 0.5, 0.5);
float sgCameraMode = 0.0;
// Light Path (SG_INPUT_RAY_*): rasterizers shade camera rays (RAY_TYPE CAMERA, every depth 0);
// the particle shadow pass sets SHADOW. The material or particle kernel sets the distance from
// the camera in x (document units).
float sgRayType = float(SG_RAY_CAMERA);
vec4 sgInputRayLength = vec4(0.0);
// Wireframe (SG_INPUT_WIREFRAME): one row per SG_WIREFRAME_* channel, set by the material from
// the triangle's barycentric coordinates. Zero (w 0) means no edges: particles, displacement.
vec4 sgInputWireframe[2] = vec4[2](vec4(0.0), vec4(0.0));

// The shaded particle (SG-005, SG_INPUT_PARTICLE_*): set by the particle kernels before sgRun.
// Filament never shades particles; zero there. The Random and Particle Property Field sources
// read them too.
vec3 sgParticleVelocity = vec3(0.0);
float sgParticleAge = 0.0;
float sgParticleLife = 0.0;
float sgParticleId = 0.0;
float sgParticleRandom = 0.0;
uint sgParticleLow = 0u;
uint sgParticleHigh = 0u;

// Screen-space footprints of the base coordinates (8.2), computed before the loop: lookups
// inside it cannot use implicit derivatives. Index = SG_FOOTPRINT_*.
vec2 sgFootprintX[3];
vec2 sgFootprintY[3];

// SG_OP_TEXTURE: slot imm & 15 at a.xy, the footprint of class (imm >> 4) & 3 scaled by b.x.
// sgSampleSlot is the package's (one sampler per slot, generate_materials.py).
vec4 sgTexture(uint imm, vec4 a, vec4 b) {
    uint kind = min((imm >> 4u) & 3u, 2u);
    float scale = abs(b.x);
    return sgSampleSlot(imm & 15u, a.xy, sgFootprintX[kind] * scale, sgFootprintY[kind] * scale);
}

#ifndef SG_HOST_HOOKS
vec4 sgPool(uint row) {
    return row < SG_MAX_POOL_ROWS ? materialParams.shaderPool[row] : vec4(0.0);
}

// One instruction: texel `index` of the code texture.
uvec2 sgCodeWord(int index) {
    return texelFetch(materialParams_shaderCode, ivec2(index % 512, index / 512), 0).xy;
}
#endif

float sgFinite(float v) {
    return (v == v && v <= 3.0e38 && v >= -3.0e38) ? v : 0.0;
}

vec4 sgFinite4(vec4 v) {
    return vec4(sgFinite(v.x), sgFinite(v.y), sgFinite(v.z), sgFinite(v.w));
}

float sgDivide(float a, float b) {
    return b == 0.0 ? 0.0 : sgFinite(a / b);
}

float sgPower(float a, float b) {
    if (a < 0.0 && floor(b) != b) {
        return 0.0;
    }
    if (a == 0.0 && b <= 0.0) {
        return 0.0;
    }
    return sgFinite(pow(a, b));
}

float sgModulo(float a, float b) {
    return b == 0.0 ? 0.0 : a - b * floor(a / b);
}

float sgRound(float v) {
    return v < 0.0 ? -floor(-v + 0.5) : floor(v + 0.5);
}

float sgSmooth(float edge0, float edge1, float v) {
    float t = clamp(sgDivide(v - edge0, edge1 - edge0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

float sgCompare(float a, float b, uint mode) {
    bool result = false;
    switch (mode) {
        case SG_COMPARE_LESS: result = a < b; break;
        case SG_COMPARE_LESS_EQUAL: result = a <= b; break;
        case SG_COMPARE_GREATER: result = a > b; break;
        case SG_COMPARE_GREATER_EQUAL: result = a >= b; break;
        case SG_COMPARE_EQUAL: result = a == b; break;
        case SG_COMPARE_NOT_EQUAL: result = a != b; break;
    }
    return result ? 1.0 : 0.0;
}

float sgBlendChannel(float a, float b, uint mode) {
    switch (mode) {
        case SG_BLEND_ADD: return a + b;
        case SG_BLEND_MULTIPLY: return a * b;
        case SG_BLEND_SCREEN: return 1.0 - (1.0 - a) * (1.0 - b);
        case SG_BLEND_OVERLAY: return a < 0.5 ? 2.0 * a * b : 1.0 - 2.0 * (1.0 - a) * (1.0 - b);
        case SG_BLEND_DARKEN: return min(a, b);
        case SG_BLEND_LIGHTEN: return max(a, b);
        case SG_BLEND_DIFFERENCE: return abs(a - b);
        case SG_BLEND_SUBTRACT: return a - b;
    }
    return b;
}

vec4 sgRgbToHsv(vec4 c) {
    float high = max(c.x, max(c.y, c.z));
    float low = min(c.x, min(c.y, c.z));
    float delta = high - low;
    float hue = 0.0;
    if (delta > 0.0) {
        if (high == c.x) {
            hue = sgModulo((c.y - c.z) / delta, 6.0);
        } else if (high == c.y) {
            hue = (c.z - c.x) / delta + 2.0;
        } else {
            hue = (c.x - c.y) / delta + 4.0;
        }
        hue /= 6.0;
    }
    float saturation = high > 0.0 ? delta / high : 0.0;
    return vec4(hue, saturation, high, c.w);
}

vec4 sgHsvToRgb(vec4 c) {
    float hue = sgModulo(c.x, 1.0) * 6.0;
    float chroma = c.z * clamp(c.y, 0.0, 1.0);
    float second = chroma * (1.0 - abs(sgModulo(hue, 2.0) - 1.0));
    float base = c.z - chroma;
    vec3 rgb;
    if (hue < 1.0) {
        rgb = vec3(chroma, second, 0.0);
    } else if (hue < 2.0) {
        rgb = vec3(second, chroma, 0.0);
    } else if (hue < 3.0) {
        rgb = vec3(0.0, chroma, second);
    } else if (hue < 4.0) {
        rgb = vec3(0.0, second, chroma);
    } else if (hue < 5.0) {
        rgb = vec3(second, 0.0, chroma);
    } else {
        rgb = vec3(chroma, 0.0, second);
    }
    return vec4(rgb + base, c.w);
}

float sgRampBlend(vec4 to, float amount) {
    if (to.y == 4.0) {
        return 0.0;
    }
    float u = to.z == 1.0 ? amount : pow(amount, to.z);
    if (to.y == 1.0) {
        return u * u * (3.0 - 2.0 * u);
    }
    if (to.y == 2.0) {
        return u * u;
    }
    if (to.y == 3.0) {
        return 1.0 - (1.0 - u) * (1.0 - u);
    }
    return u;
}

vec4 sgRamp(float t, uint first, uint count) {
    if (count == 0u) {
        return vec4(0.0);
    }
    vec4 head = sgPool(first);
    if (!(t > head.x)) {
        return sgPool(first + 1u);
    }
    for (uint stop = 1u; stop < count; ++stop) {
        vec4 next = sgPool(first + stop * 2u);
        if (t < next.x) {
            vec4 low = sgPool(first + (stop - 1u) * 2u + 1u);
            vec4 high = sgPool(first + stop * 2u + 1u);
            float u = sgRampBlend(next, clamp(sgDivide(t - head.x, next.x - head.x), 0.0, 1.0));
            return low + (high - low) * u;
        }
        head = next;
    }
    return sgPool(first + (count - 1u) * 2u + 1u);
}

float sgCurve(float position, uint first, uint count) {
    if (count == 0u) {
        return position;
    }
    float x = clamp(position, 0.0, 1.0);
    vec4 head = sgPool(first);
    vec4 tail = sgPool(first + (count - 1u) * 2u);
    if (x <= head.x) {
        return head.y;
    }
    if (x >= tail.x) {
        return tail.y;
    }
    uint end = 1u;
    while (end < count - 1u && sgPool(first + end * 2u).x < x) {
        ++end;
    }
    vec4 start = sgPool(first + (end - 1u) * 2u);
    vec4 startOut = sgPool(first + (end - 1u) * 2u + 1u);
    vec4 stop = sgPool(first + end * 2u);
    float span = stop.x - start.x;
    if (span <= 0.0) {
        return stop.y;
    }
    float local = (x - start.x) / span;
    float t = local;
    float outX = startOut.x;
    float inX = stop.z;
    if (outX != span / 3.0 || inX != -span / 3.0) {
        float c = 3.0 * outX / span;
        float b = 3.0 * (1.0 + inX / span) - 2.0 * c;
        float a = 1.0 - b - c;
        float low = 0.0;
        float high = 1.0;
        for (int iteration = 0; iteration < 40; ++iteration) {
            float error = ((a * t + b) * t + c) * t - local;
            if (error == 0.0) {
                break;
            }
            if (error < 0.0) {
                low = t;
            } else {
                high = t;
            }
            float derivative = (3.0 * a * t + 2.0 * b) * t + c;
            float next = (low + high) * 0.5;
            if (iteration < 8 && derivative > 0.0) {
                float candidate = t - error / derivative;
                if (candidate > low && candidate < high) {
                    next = candidate;
                }
            }
            bool converged = abs(next - t) <= 1e-12;
            t = next;
            if (converged) {
                break;
            }
        }
    }
    float u = 1.0 - t;
    float a = start.y;
    float d = stop.y;
    return u * u * u * a + 3.0 * u * u * t * (a + startOut.y) + 3.0 * u * t * t * (d + stop.w) + t * t * t * d;
}

uint sgHashWord(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float sgHash01(vec4 v) {
    uint h = sgHashWord(floatBitsToUint(v.x));
    h = sgHashWord(h ^ floatBitsToUint(v.y));
    h = sgHashWord(h ^ floatBitsToUint(v.z));
    h = sgHashWord(h ^ floatBitsToUint(v.w));
    return float(h >> 8u) * (1.0 / 16777216.0);
}

// Brick Texture (SG_OP_BRICK): Cycles' svm_brick with its integer brick noise. Twin of
// include/vecto/core/shader_brick.hpp; highp because the noise needs full 32-bit integers.
// GLSL ES leaves % undefined for negative operands, so the row number's sign is dropped
// first (Cycles only asks whether the remainder is zero).
highp int sgBrickFloor(highp float v) {
    return int(clamp(floor(v), -1.0e9, 1.0e9));
}

highp float sgBrickNoise(highp uint n) {
    n = (n + 1013u) & 0x7fffffffu;
    n = (n >> 13u) ^ n;
    highp uint nn = (n * (n * n * 60493u + 19990303u) + 1376312589u) & 0x7fffffffu;
    return 0.5 * (float(nn) / 1073741824.0);
}

highp vec4 sgBrick(highp vec4 a, highp vec4 b, highp vec4 c) {
    highp float brickWidth = max(b.w, 1.0e-6);
    highp float rowHeight = max(c.x, 1.0e-6);
    highp int offsetFrequency = sgBrickFloor(max(a.w, 1.0));
    highp int squashFrequency = sgBrickFloor(max(c.w, 1.0));
    highp int rownum = sgBrickFloor(a.y / rowHeight);
    highp int row = abs(rownum);
    brickWidth *= (row % squashFrequency) != 0 ? 1.0 : c.z;
    brickWidth = max(brickWidth, 1.0e-6);
    highp float offset = (row % offsetFrequency) != 0 ? 0.0 : brickWidth * c.y;
    highp int bricknum = sgBrickFloor((a.x + offset) / brickWidth);
    highp float x = (a.x + offset) - brickWidth * float(bricknum);
    highp float y = a.y - rowHeight * float(rownum);
    highp uint seed = (uint(rownum) << 16u) + (uint(bricknum) & 0xffffu);
    highp float tint = clamp(sgBrickNoise(seed) + b.z, 0.0, 1.0);
    highp float minDist = min(min(x, y), min(brickWidth - x, rowHeight - y));
    highp float mortarSize = b.x;
    highp float mortarSmooth = b.y;
    highp float mortar = 0.0;
    if (minDist >= mortarSize) {
        mortar = 0.0;
    } else if (mortarSmooth == 0.0) {
        mortar = 1.0;
    } else {
        minDist = 1.0 - minDist / mortarSize;
        if (minDist < mortarSmooth) {
            highp float t = minDist / mortarSmooth;
            highp float tt = t * t;
            mortar = 3.0 * tt - 2.0 * tt * t;
        } else {
            mortar = 1.0;
        }
    }
    return vec4(tint, mortar, 0.0, 0.0);
}

float sgLatticeGradient(int x, int y, int z, float fx, float fy, float fz) {
    uint h = sgHashWord(uint(x) * 73856093u ^ sgHashWord(uint(y) * 19349663u ^ sgHashWord(uint(z) * 83492791u)));
    switch (h % 12u) {
        case 0u: return fx + fy;
        case 1u: return -fx + fy;
        case 2u: return fx - fy;
        case 3u: return -fx - fy;
        case 4u: return fx + fz;
        case 5u: return -fx + fz;
        case 6u: return fx - fz;
        case 7u: return -fx - fz;
        case 8u: return fy + fz;
        case 9u: return -fy + fz;
        case 10u: return fy - fz;
    }
    return -fy - fz;
}

float sgFade(float t) {
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

float sgGradientNoise(vec3 p) {
    vec3 cell = floor(p);
    int x = int(cell.x);
    int y = int(cell.y);
    int z = int(cell.z);
    vec3 f = p - cell;
    float u = sgFade(f.x);
    float v = sgFade(f.y);
    float w = sgFade(f.z);
    float n000 = sgLatticeGradient(x, y, z, f.x, f.y, f.z);
    float n100 = sgLatticeGradient(x + 1, y, z, f.x - 1.0, f.y, f.z);
    float n010 = sgLatticeGradient(x, y + 1, z, f.x, f.y - 1.0, f.z);
    float n110 = sgLatticeGradient(x + 1, y + 1, z, f.x - 1.0, f.y - 1.0, f.z);
    float n001 = sgLatticeGradient(x, y, z + 1, f.x, f.y, f.z - 1.0);
    float n101 = sgLatticeGradient(x + 1, y, z + 1, f.x - 1.0, f.y, f.z - 1.0);
    float n011 = sgLatticeGradient(x, y + 1, z + 1, f.x, f.y - 1.0, f.z - 1.0);
    float n111 = sgLatticeGradient(x + 1, y + 1, z + 1, f.x - 1.0, f.y - 1.0, f.z - 1.0);
    return mix(mix(mix(n000, n100, u), mix(n010, n110, u), v),
               mix(mix(n001, n101, u), mix(n011, n111, u), v), w);
}

float sgNoise(vec4 p, float evolution, uint row) {
    vec4 shape = sgPool(row);
    vec4 offset = sgPool(row + 1u);
    int octaves = int(min(max(shape.y, 1.0), 8.0));
    vec3 q = vec3(p.x * shape.x + offset.x + offset.w * 17.13,
                  p.y * shape.x + offset.y + offset.w * 3.71,
                  p.z * shape.x + offset.z + evolution * 0.618);
    float amplitude = 1.0;
    float total = 0.0;
    float weight = 0.0;
    for (int octave = 0; octave < octaves; ++octave) {
        total += sgGradientNoise(q) * amplitude;
        weight += amplitude;
        amplitude *= shape.z;
        q *= shape.w;
    }
    return clamp(0.5 + 0.5 * sgDivide(total, weight), 0.0, 1.0);
}

// Texture Coordinate's derived inputs at the shading point (offset 0) or a Bump offset point
// (1: X, 2: Y), as the C++ interpreter's coordinate_input.
vec4 sgCoordinate(uint which, uint offset) {
    if (which == SG_INPUT_GENERATED) {
        if (offset == 0u) {
            return sgInputGenerated;
        }
        vec4 d = offset == 1u ? sgInputBumpDxObject : sgInputBumpDyObject;
        return vec4(sgInputGenerated.xyz + d.xyz * sgGeneratedScale, 0.0);
    }
    if (sgCameraMode == 0.0) {
        return vec4(0.0);
    }
    highp vec4 p = vec4(sgInputPositionWorld.xyz, 1.0);
    if (offset != 0u) {
        p.xyz += (offset == 1u ? sgInputBumpDxWorld : sgInputBumpDyWorld).xyz;
    }
    highp vec3 view = vec3(dot(sgCameraRow0, p), dot(sgCameraRow1, p), dot(sgCameraRow2, p));
    if (which == SG_INPUT_CAMERA) {
        return vec4(view, 0.0);
    }
    highp vec2 ratio = sgCameraMode == 2.0 ? view.xy : vec2(sgDivide(view.x, view.z), sgDivide(view.y, view.z));
    return vec4(sgCameraProjection.xy * ratio + sgCameraProjection.zw, 0.0, 0.0);
}

vec4 sgInput(uint which) {
    switch (which) {
        case SG_INPUT_GENERATED:
        case SG_INPUT_CAMERA:
        case SG_INPUT_WINDOW: return sgCoordinate(which, 0u);
        case SG_INPUT_POSITION_WORLD: return sgInputPositionWorld;
        case SG_INPUT_POSITION_OBJECT: return sgInputPositionObject;
        case SG_INPUT_NORMAL: return sgInputNormal;
        case SG_INPUT_UV0: return sgInputUv0;
        case SG_INPUT_UV1: return sgInputUv1;
        case SG_INPUT_VIEW_DIRECTION: return sgInputViewDirection;
        case SG_INPUT_OBJECT_RANDOM: return sgInputObjectRandom;
        case SG_INPUT_OBJECT_POSITION: return sgInputObjectPosition;
        case SG_INPUT_NORMAL_OBJECT: return sgInputNormalObject;
        case SG_INPUT_TANGENT: return sgInputTangent;
        case SG_INPUT_FACING: return vec4(abs(dot(sgInputNormal.xyz, sgInputViewDirection.xyz)));
        case SG_INPUT_BUMP_DX_WORLD: return sgInputBumpDxWorld;
        case SG_INPUT_BUMP_DY_WORLD: return sgInputBumpDyWorld;
        case SG_INPUT_BUMP_DX_OBJECT: return sgInputBumpDxObject;
        case SG_INPUT_BUMP_DY_OBJECT: return sgInputBumpDyObject;
        case SG_INPUT_BUMP_DX_UV: return sgInputBumpDxUv;
        case SG_INPUT_BUMP_DY_UV: return sgInputBumpDyUv;
        case SG_INPUT_RAY_TYPE: return vec4(sgRayType);
        case SG_INPUT_RAY_DEPTH: return vec4(0.0);
        case SG_INPUT_RAY_LENGTH: return sgInputRayLength;
        case SG_INPUT_PARTICLE_AGE: return vec4(sgParticleAge);
        case SG_INPUT_PARTICLE_LIFE: return vec4(sgParticleLife);
        case SG_INPUT_PARTICLE_VELOCITY: return vec4(sgParticleVelocity, 0.0);
        case SG_INPUT_PARTICLE_ID: return vec4(sgParticleId);
        case SG_INPUT_PARTICLE_RANDOM: return vec4(sgParticleRandom);
    }
    return vec4(0.0);
}

float sgComponent(vec4 v, uint index) {
    switch (index & 3u) {
        case 0u: return v.x;
        case 1u: return v.y;
        case 2u: return v.z;
    }
    return v.w;
}

// Procedural Noise (SG_OP_SCALAR_NOISE): the volume noise families live in
// shader_program_noise.glsl. One sample in -1..1 at noise-domain point p (object units).
highp float sgnSample(highp uint row, highp vec4 p, highp float w, highp uint axis);

// Opcodes below SG_OP_DOT: data and per-component arithmetic.
vec4 sgExecuteLow(uint op, uint imm, vec4 a, vec4 b, vec4 c, vec4 d) {
    switch (op) {
        case SG_OP_LOAD: return sgPool(imm);
        case SG_OP_MOVE: return a;
        case SG_OP_SWIZZLE:
            return vec4(sgComponent(a, imm), sgComponent(a, imm >> 2u), sgComponent(a, imm >> 4u), sgComponent(a, imm >> 6u));
        case SG_OP_COMBINE: return vec4(a.x, b.x, c.x, d.x);
        case SG_OP_INPUT: return sgInput(imm);
        case SG_OP_ADD: return a + b;
        case SG_OP_SUBTRACT: return a - b;
        case SG_OP_MULTIPLY: return a * b;
        case SG_OP_DIVIDE: return vec4(sgDivide(a.x, b.x), sgDivide(a.y, b.y), sgDivide(a.z, b.z), sgDivide(a.w, b.w));
        case SG_OP_MULTIPLY_ADD: return a * b + c;
        case SG_OP_NEGATE: return -a;
        case SG_OP_ABS: return abs(a);
        case SG_OP_MIN: return min(a, b);
        case SG_OP_MAX: return max(a, b);
        case SG_OP_FLOOR: return floor(a);
        case SG_OP_CEIL: return ceil(a);
        case SG_OP_ROUND: return vec4(sgRound(a.x), sgRound(a.y), sgRound(a.z), sgRound(a.w));
        case SG_OP_FRACT: return a - floor(a);
        case SG_OP_MODULO: return vec4(sgModulo(a.x, b.x), sgModulo(a.y, b.y), sgModulo(a.z, b.z), sgModulo(a.w, b.w));
        case SG_OP_POWER: return vec4(sgPower(a.x, b.x), sgPower(a.y, b.y), sgPower(a.z, b.z), sgPower(a.w, b.w));
        case SG_OP_SQRT: return sqrt(max(a, vec4(0.0)));
        case SG_OP_EXP: return sgFinite4(exp(a));
        case SG_OP_LOG:
            return vec4(a.x > 0.0 ? log(a.x) : 0.0, a.y > 0.0 ? log(a.y) : 0.0, a.z > 0.0 ? log(a.z) : 0.0, a.w > 0.0 ? log(a.w) : 0.0);
        case SG_OP_SINE: return sin(a);
        case SG_OP_COSINE: return cos(a);
        case SG_OP_TANGENT: return sgFinite4(tan(a));
        case SG_OP_ARCTANGENT2: return vec4(atan(a.x, b.x), atan(a.y, b.y), atan(a.z, b.z), atan(a.w, b.w));
        case SG_OP_SIGN: return sign(a);
        case SG_OP_STEP: return step(a, b);
        case SG_OP_SMOOTHSTEP:
            return vec4(sgSmooth(a.x, b.x, c.x), sgSmooth(a.y, b.y, c.y), sgSmooth(a.z, b.z, c.z), sgSmooth(a.w, b.w, c.w));
        case SG_OP_CLAMP: return min(max(a, b), c);
        case SG_OP_LERP: return a + (b - a) * c.x;
        case SG_OP_COMPARE: return vec4(sgCompare(a.x, b.x, imm));
        case SG_OP_SELECT: return c.x >= 0.5 ? b : a;
    }
    return vec4(0.0);
}

// Flakes (SG_OP_FLAKES): defined in shader_program_flakes.glsl, which follows this file.
highp vec4 sgFlakes(highp vec4 a, highp vec4 b, highp uint row);

// Opcodes from SG_OP_DOT: vector, color, tables and procedural.
vec4 sgExecuteHigh(uint op, uint imm, uint count, vec4 a, vec4 b, vec4 c) {
    switch (op) {
        case SG_OP_DOT: return vec4(dot(a.xyz, b.xyz));
        case SG_OP_CROSS: return vec4(cross(a.xyz, b.xyz), 0.0);
        case SG_OP_LENGTH: return vec4(length(a.xyz));
        case SG_OP_NORMALIZE: {
            float l = length(a.xyz);
            return l > 0.0 ? vec4(a.xyz / l, 0.0) : vec4(0.0);
        }
        case SG_OP_DISTANCE: return vec4(distance(a.xyz, b.xyz));
        case SG_OP_REFLECT: return vec4(a.xyz - 2.0 * dot(a.xyz, b.xyz) * b.xyz, 0.0);
        case SG_OP_LUMINANCE: return vec4(dot(a.xyz, vec3(0.2126, 0.7152, 0.0722)));
        case SG_OP_RGB_TO_HSV: return sgRgbToHsv(a);
        case SG_OP_HSV_TO_RGB: return sgHsvToRgb(a);
        case SG_OP_BLEND: {
            vec3 blended = vec3(sgBlendChannel(a.x, b.x, imm), sgBlendChannel(a.y, b.y, imm), sgBlendChannel(a.z, b.z, imm));
            return vec4(a.xyz + (blended - a.xyz) * c.x, a.w);
        }
        case SG_OP_RAMP: return sgRamp(a.x, imm, count);
        case SG_OP_CURVE: return vec4(sgCurve(a.x, imm, count));
        case SG_OP_NOISE: return vec4(sgNoise(a, b.x, imm));
        case SG_OP_HASH: return vec4(sgHash01(a));
        case SG_OP_BRICK: return sgBrick(a, b, c);
        case SG_OP_FLAKES: return sgFlakes(a, b, imm);
        case SG_OP_SCALAR_NOISE: return vec4(sgnSample(imm, a, b.x, count));
        case SG_OP_TEXTURE: return sgTexture(imm, a, b);
        case SG_OP_BEVEL: {
            // Bevel traces probe rays only in the path tracer (shader_bevel.hpp): the viewport and
            // particles return the Normal input, normalized, so edges stay sharp here.
            float l = length(a.xyz);
            return l > 0.0 ? vec4(a.xyz / l, 0.0) : vec4(0.0);
        }
        case SG_OP_FIELD:
            return vec4(fieldStack(imm, 1.0, a.xyz, sgParticleVelocity, sgParticleAge, sgParticleLife, sgParticleLow,
                                   sgParticleHigh));
    }
    return vec4(0.0);
}

// Runs `count` instructions from texel `first` of the code texture.
void sgRun(int first, int count) {
    sgR0 = vec4(0.0);
    sgR1 = vec4(0.0);
    sgR2 = vec4(0.0);
    sgR3 = vec4(0.0);
    sgR4 = vec4(0.0);
    sgR5 = vec4(0.0);
    sgR6 = vec4(0.0);
    sgR7 = vec4(0.0);
    sgR8 = vec4(0.0);
    sgR9 = vec4(0.0);
    sgR10 = vec4(0.0);
    sgR11 = vec4(0.0);
    sgR12 = vec4(0.0);
    sgR13 = vec4(0.0);
    sgR14 = vec4(0.0);
    sgR15 = vec4(0.0);
    int last = first + min(count, int(SG_MAX_INSTRUCTIONS));
    for (int index = first; index < last; ++index) {
        uvec2 word = sgCodeWord(index);
        uint op = word.x & 0xffu;
        uint dst = (word.x >> 8u) & 15u;
        vec4 a = sgRead((word.x >> 16u) & 15u);
        vec4 b = sgRead((word.x >> 24u) & 15u);
        vec4 c = sgRead(word.y & 15u);
        uint dIndex = (word.y >> 8u) & 0xffu;
        uint imm = word.y >> 16u;
        vec4 result;
        if (op == SG_OP_INPUT && imm == SG_INPUT_CLONE) {
            // Clone Info: the d field names the channel.
            result = dIndex < SG_CLONE_CHANNELS ? sgInputClone[dIndex] : vec4(0.0);
        } else if (op == SG_OP_INPUT && imm == SG_INPUT_WIREFRAME) {
            // Wireframe: the d field names the channel.
            result = dIndex < SG_WIREFRAME_CHANNELS ? sgInputWireframe[dIndex] : vec4(0.0);
        } else if (op == SG_OP_INPUT && dIndex != 0u) {
            // A Texture Coordinate input at a Bump offset point (the d field's count).
            result = sgCoordinate(imm, dIndex);
        } else if (op < SG_OP_DOT) {
            result = sgExecuteLow(op, imm, a, b, c, sgRead(dIndex & 15u));
        } else {
            result = sgExecuteHigh(op, imm, dIndex, a, b, c);
        }
        sgWrite(dst, result);
    }
}

// Reads the register an output map entry names; `fallback` when the output is not written.
vec4 sgOutput(int reg, vec4 fallback) {
    return reg >= 0 && reg < int(SG_MAX_REGISTERS) ? sgRead(uint(reg)) : fallback;
}

#ifndef SG_HOST_HOOKS
// Field program hooks (field_program.glsl). The fields part follows the instructions in the
// code texture at texel shaderDisplacement.w, after the surface and displacement segments; a Noise
// source's word op+31 is the pool row of its record, whose float 11 is the Evolution. Path sources are compiled as constants while shading. Field words hold float
// bit patterns, so the hooks and the interpreter are highp: the material's default mediump may
// keep only 16 bits.
highp uint fieldWord(highp uint o) {
    highp uint index = uint(materialParams.shaderDisplacement.w) * 2u + o;
    highp uvec2 pair = texelFetch(materialParams_shaderCode, ivec2(int((index / 2u) % 512u), int(index / 1024u)), 0).xy;
    return (index & 1u) == 0u ? pair.x : pair.y;
}

highp float fieldNoise(highp uint base, highp uint op, highp vec3 local) {
    highp uint row = fieldWord(op + 31u);
    return clamp((sgnSample(row, vec4(local, 0.0), sgPool(row + 2u).w, 0u) + 1.0) * 0.5, 0.0, 1.0);
}

highp float fieldPath(highp uint op, highp vec3 local, highp uint knots) {
    return 0.0;
}

#endif

// Defaults for the Field interpreter that follows (and the material text after it).
precision highp float;
precision highp int;
