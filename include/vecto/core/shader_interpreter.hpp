#pragma once

// The shader program interpreter for the path tracer (CUDA and Embree), the compiler's
// constant folding and the CPU reference (docs/features/shader-graph.md 7.1). Header-only,
// device-compatible, no standard library containers. src/renderer/gltf/shader_program.glsl
// holds the GLSL twin; the parity tests (vecto.shader_graph.core / .parity) hold them
// together.

#include "vecto/core/shader_program_opcodes.hpp"

#if defined(__CUDACC__)
#define SG_INLINE __device__ __forceinline__
#define SG_NO_UNROLL _Pragma("unroll 1")
#else
#define SG_INLINE inline
#define SG_NO_UNROLL
#endif

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "vecto/core/shader_bevel.hpp"
#include "vecto/core/shader_brick.hpp"
#include "vecto/core/shader_camera.hpp"
#include "vecto/core/shader_field_program.hpp"
#include "vecto/core/shader_flakes.hpp"
#include "vecto/core/shader_noise_volume.hpp"

namespace vecto::core::shader {

struct ShaderValue {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

// The program as the renderer stores it: the word block of core::ShaderProgram and the
// frame's pool rows (four floats each).
struct ShaderProgramView {
    const uint32_t* words = nullptr;
    uint32_t word_count = 0;
    const float* pool = nullptr;
    uint32_t pool_rows = 0;
};

// Built-in inputs of one shading point (5.2, 5.3). Only those named by the segment's inputs
// mask are read.
struct ShaderInputs {
    ShaderValue position_world;
    ShaderValue position_object;
    ShaderValue normal;
    ShaderValue uv0;
    ShaderValue uv1;
    ShaderValue view_direction;
    ShaderValue object_random;
    ShaderValue object_position;
    // Object-space shading normal (unit) and World tangent (unit, bitangent sign in w).
    ShaderValue normal_object;
    ShaderValue tangent;
    // Bump offsets (SG_INPUT_BUMP_*): one shading footprint along surface directions X and Y,
    // as World and Object position deltas and UV deltas (UV0 in xy, UV1 in zw). Zero: no relief.
    ShaderValue bump_dx_world;
    ShaderValue bump_dy_world;
    ShaderValue bump_dx_object;
    ShaderValue bump_dy_object;
    ShaderValue bump_dx_uv;
    ShaderValue bump_dy_uv;
    // The ray that reached the point (SG_INPUT_RAY_*): a camera ray at depth 0 unless the
    // renderer says otherwise.
    ShaderValue ray_type{float(SG_RAY_CAMERA), float(SG_RAY_CAMERA), float(SG_RAY_CAMERA), float(SG_RAY_CAMERA)};
    ShaderValue ray_depth;
    ShaderValue ray_length;
    // The shaded particle (SG-005): Particle Info inputs and the Random and Particle Property
    // Field sources read it. Set only where a flat particle is shaded (the CPU reference);
    // programs compiled for surfaces never read particle inputs.
    const field::FieldParticle* particle = nullptr;
    // Texture Coordinate (SG_INPUT_GENERATED / CAMERA / WINDOW): Generated at the point and its
    // change per Object-space unit (zero on an axis without extent), and the rendering camera
    // (null: Camera and Window read zero). Camera and Window derive from position_world.
    ShaderValue generated;
    ShaderValue generated_scale;
    const ShaderCamera* camera = nullptr;
    // Clone Info (SG_INPUT_CLONE): SG_CLONE_CHANNELS rows of four values, channel by channel
    // (solid::Material::program_clone). Null reads the defaults of an object outside a Cloner.
    const float* clone = nullptr;
    // Wireframe (SG_INPUT_WIREFRAME): one row per SG_WIREFRAME_* channel. Zero (w 0): no edges.
    ShaderValue wireframe[SG_WIREFRAME_CHANNELS];
};

// Surface Output values. The caller fills the defaults; a segment overwrites the outputs its
// output map names.
struct ShaderOutputs {
    ShaderValue value[SG_OUTPUT_COUNT];
    bool written[SG_OUTPUT_COUNT] = {};
};

namespace detail {

SG_INLINE ShaderValue make(float x, float y, float z, float w) {
    ShaderValue v;
    v.x = x;
    v.y = y;
    v.z = z;
    v.w = w;
    return v;
}

SG_INLINE ShaderValue splat(float s) {
    return make(s, s, s, s);
}

SG_INLINE float component(const ShaderValue& v, uint32_t index) {
    switch (index & 3u) {
        case 0u: return v.x;
        case 1u: return v.y;
        case 2u: return v.z;
        default: return v.w;
    }
}

SG_INLINE float clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

SG_INLINE float finite_or_zero(float v) {
    // NaN fails every comparison; infinity is larger than any finite float.
    return (v == v && v <= 3.0e38f && v >= -3.0e38f) ? v : 0.0f;
}

SG_INLINE float safe_divide(float a, float b) {
    return b == 0.0f ? 0.0f : finite_or_zero(a / b);
}

SG_INLINE float safe_power(float a, float b) {
    if (a < 0.0f && floorf(b) != b) {
        return 0.0f;
    }
    if (a == 0.0f && b <= 0.0f) {
        return 0.0f;
    }
    return finite_or_zero(powf(a, b));
}

SG_INLINE float safe_modulo(float a, float b) {
    return b == 0.0f ? 0.0f : a - b * floorf(a / b);
}

SG_INLINE float round_half_away(float v) {
    return v < 0.0f ? -floorf(-v + 0.5f) : floorf(v + 0.5f);
}

SG_INLINE float sign_of(float v) {
    return v > 0.0f ? 1.0f : (v < 0.0f ? -1.0f : 0.0f);
}

SG_INLINE float smooth(float edge0, float edge1, float v) {
    const float t = clamp01(safe_divide(v - edge0, edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

SG_INLINE float compare(float a, float b, uint32_t mode) {
    bool result = false;
    switch (mode) {
        case SG_COMPARE_LESS: result = a < b; break;
        case SG_COMPARE_LESS_EQUAL: result = a <= b; break;
        case SG_COMPARE_GREATER: result = a > b; break;
        case SG_COMPARE_GREATER_EQUAL: result = a >= b; break;
        case SG_COMPARE_EQUAL: result = a == b; break;
        case SG_COMPARE_NOT_EQUAL: result = a != b; break;
        default: result = false; break;
    }
    return result ? 1.0f : 0.0f;
}

SG_INLINE float blend_channel(float a, float b, uint32_t mode) {
    switch (mode) {
        case SG_BLEND_MIX: return b;
        case SG_BLEND_ADD: return a + b;
        case SG_BLEND_MULTIPLY: return a * b;
        case SG_BLEND_SCREEN: return 1.0f - (1.0f - a) * (1.0f - b);
        case SG_BLEND_OVERLAY:
            return a < 0.5f ? 2.0f * a * b : 1.0f - 2.0f * (1.0f - a) * (1.0f - b);
        case SG_BLEND_DARKEN: return a < b ? a : b;
        case SG_BLEND_LIGHTEN: return a > b ? a : b;
        case SG_BLEND_DIFFERENCE: return fabsf(a - b);
        case SG_BLEND_SUBTRACT: return a - b;
        default: return b;
    }
}

SG_INLINE ShaderValue rgb_to_hsv(const ShaderValue& c) {
    const float high = fmaxf(c.x, fmaxf(c.y, c.z));
    const float low = fminf(c.x, fminf(c.y, c.z));
    const float delta = high - low;
    float hue = 0.0f;
    if (delta > 0.0f) {
        if (high == c.x) {
            hue = safe_modulo((c.y - c.z) / delta, 6.0f);
        } else if (high == c.y) {
            hue = (c.z - c.x) / delta + 2.0f;
        } else {
            hue = (c.x - c.y) / delta + 4.0f;
        }
        hue /= 6.0f;
    }
    const float saturation = high > 0.0f ? delta / high : 0.0f;
    return make(hue, saturation, high, c.w);
}

SG_INLINE ShaderValue hsv_to_rgb(const ShaderValue& c) {
    const float hue = safe_modulo(c.x, 1.0f) * 6.0f;
    const float saturation = clamp01(c.y);
    const float value = c.z;
    const float chroma = value * saturation;
    const float second = chroma * (1.0f - fabsf(safe_modulo(hue, 2.0f) - 1.0f));
    const float base = value - chroma;
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    if (hue < 1.0f) {
        r = chroma;
        g = second;
    } else if (hue < 2.0f) {
        r = second;
        g = chroma;
    } else if (hue < 3.0f) {
        g = chroma;
        b = second;
    } else if (hue < 4.0f) {
        g = second;
        b = chroma;
    } else if (hue < 5.0f) {
        r = second;
        b = chroma;
    } else {
        r = chroma;
        b = second;
    }
    return make(r + base, g + base, b + base, c.w);
}

SG_INLINE ShaderValue pool_row(const ShaderProgramView& program, uint32_t row) {
    if (row >= program.pool_rows) {
        return splat(0.0f);
    }
    const float* p = program.pool + row * 4u;
    return make(p[0], p[1], p[2], p[3]);
}

// Gradient Ramp (6.4): two rows per stop, in offset order: (offset, interpolation, midpoint
// exponent, -) and (r, g, b, alpha) in the working space. A stop's interpolation and midpoint
// shape the section that ends at it, as core::gradient_stop_blend does. Interpolation:
// 0 linear, 1 smooth, 2 ease in, 3 ease out, 4 sharp.
SG_INLINE float ramp_blend(const ShaderValue& to, float amount) {
    if (to.y == 4.0f) {
        return 0.0f;
    }
    const float u = to.z == 1.0f ? amount : powf(amount, to.z);
    if (to.y == 1.0f) {
        return u * u * (3.0f - 2.0f * u);
    }
    if (to.y == 2.0f) {
        return u * u;
    }
    if (to.y == 3.0f) {
        return 1.0f - (1.0f - u) * (1.0f - u);
    }
    return u;
}

SG_INLINE ShaderValue ramp(const ShaderProgramView& program, float t, uint32_t first, uint32_t count) {
    if (count == 0u) {
        return splat(0.0f);
    }
    ShaderValue head = pool_row(program, first);
    if (!(t > head.x)) {
        return pool_row(program, first + 1u);
    }
    for (uint32_t stop = 1u; stop < count; ++stop) {
        const ShaderValue next = pool_row(program, first + stop * 2u);
        if (t < next.x) {
            const ShaderValue low = pool_row(program, first + (stop - 1u) * 2u + 1u);
            const ShaderValue high = pool_row(program, first + stop * 2u + 1u);
            const float u = ramp_blend(next, clamp01(safe_divide(t - head.x, next.x - head.x)));
            return make(low.x + (high.x - low.x) * u, low.y + (high.y - low.y) * u,
                        low.z + (high.z - low.z) * u, low.w + (high.w - low.w) * u);
        }
        head = next;
    }
    return pool_row(program, first + (count - 1u) * 2u + 1u);
}

// Curve (6.4): the spline-knot form of turbulence.glsl splineProfile, two rows per knot:
// (x, y, in x, in y) and (out x, out y, -, -).
SG_INLINE float curve(const ShaderProgramView& program, float position, uint32_t first, uint32_t count) {
    if (count == 0u) {
        return position;
    }
    const float x = clamp01(position);
    const ShaderValue head = pool_row(program, first);
    const ShaderValue tail = pool_row(program, first + (count - 1u) * 2u);
    if (x <= head.x) {
        return head.y;
    }
    if (x >= tail.x) {
        return tail.y;
    }
    uint32_t end = 1u;
    while (end < count - 1u && pool_row(program, first + end * 2u).x < x) {
        ++end;
    }
    const ShaderValue start = pool_row(program, first + (end - 1u) * 2u);
    const ShaderValue start_out = pool_row(program, first + (end - 1u) * 2u + 1u);
    const ShaderValue stop = pool_row(program, first + end * 2u);
    const float span = stop.x - start.x;
    if (span <= 0.0f) {
        return stop.y;
    }
    const float local = (x - start.x) / span;
    float t = local;
    const float out_x = start_out.x;
    const float in_x = stop.z;
    if (out_x != span / 3.0f || in_x != -span / 3.0f) {
        const float c = 3.0f * out_x / span;
        const float b = 3.0f * (1.0f + in_x / span) - 2.0f * c;
        const float a = 1.0f - b - c;
        float low = 0.0f;
        float high = 1.0f;
        for (int iteration = 0; iteration < 40; ++iteration) {
            const float error = ((a * t + b) * t + c) * t - local;
            if (error == 0.0f) {
                break;
            }
            if (error < 0.0f) {
                low = t;
            } else {
                high = t;
            }
            const float derivative = (3.0f * a * t + 2.0f * b) * t + c;
            float next = (low + high) * 0.5f;
            if (iteration < 8 && derivative > 0.0f) {
                const float candidate = t - error / derivative;
                if (candidate > low && candidate < high) {
                    next = candidate;
                }
            }
            const bool converged = fabsf(next - t) <= 1e-12f;
            t = next;
            if (converged) {
                break;
            }
        }
    }
    const float u = 1.0f - t;
    const float a = start.y;
    const float d = stop.y;
    return u * u * u * a + 3.0f * u * u * t * (a + start_out.y) + 3.0f * u * t * t * (d + stop.w) +
           t * t * t * d;
}

// SG_OP_BEVEL's result (Cycles svm_node_bevel): the wired Normal keeps its own detail and takes
// the bevel's turn of the shading normal, normalize(normal + (bevelled - shading)). Without a
// usable sum, the Normal input normalized.
SG_INLINE ShaderValue bevel_combine(const ShaderValue& normal, const ShaderValue& bevelled,
                                    const ShaderValue& shading) {
    const float x = normal.x + (bevelled.x - shading.x);
    const float y = normal.y + (bevelled.y - shading.y);
    const float z = normal.z + (bevelled.z - shading.z);
    const float length = sqrtf(x * x + y * y + z * z);
    if (length > 0.0f) {
        return make(x / length, y / length, z / length, 0.0f);
    }
    const float own = sqrtf(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
    return own > 0.0f ? make(normal.x / own, normal.y / own, normal.z / own, 0.0f) : splat(0.0f);
}

SG_INLINE uint32_t float_bits(float v) {
#if defined(__CUDACC__)
    return __float_as_uint(v);
#else
    uint32_t bits = 0;
    memcpy(&bits, &v, sizeof(bits));
    return bits;
#endif
}

SG_INLINE uint32_t hash_word(uint32_t v) {
    // PCG output permutation (Jarzynski and Olano 2020), exact on every backend.
    uint32_t state = v * 747796405u + 2891336453u;
    uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

SG_INLINE float hash01(const ShaderValue& v) {
    uint32_t h = hash_word(float_bits(v.x));
    h = hash_word(h ^ float_bits(v.y));
    h = hash_word(h ^ float_bits(v.z));
    h = hash_word(h ^ float_bits(v.w));
    return float(h >> 8u) * (1.0f / 16777216.0f);
}

// Gradient noise on the integer lattice, value in -1..1; the shader graph's own volume noise
// (7.2: one implementation per language, checked by the parity corpus).
SG_INLINE float lattice_gradient(int x, int y, int z, float fx, float fy, float fz) {
    const uint32_t h = hash_word(uint32_t(x) * 73856093u ^ hash_word(uint32_t(y) * 19349663u ^ hash_word(uint32_t(z) * 83492791u)));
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
        default: return -fy - fz;
    }
}

SG_INLINE float fade(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

SG_INLINE float lerp1(float a, float b, float t) {
    return a + (b - a) * t;
}

SG_INLINE float gradient_noise(float px, float py, float pz) {
    const float fx0 = floorf(px);
    const float fy0 = floorf(py);
    const float fz0 = floorf(pz);
    const int x = int(fx0);
    const int y = int(fy0);
    const int z = int(fz0);
    const float fx = px - fx0;
    const float fy = py - fy0;
    const float fz = pz - fz0;
    const float u = fade(fx);
    const float v = fade(fy);
    const float w = fade(fz);
    const float n000 = lattice_gradient(x, y, z, fx, fy, fz);
    const float n100 = lattice_gradient(x + 1, y, z, fx - 1.0f, fy, fz);
    const float n010 = lattice_gradient(x, y + 1, z, fx, fy - 1.0f, fz);
    const float n110 = lattice_gradient(x + 1, y + 1, z, fx - 1.0f, fy - 1.0f, fz);
    const float n001 = lattice_gradient(x, y, z + 1, fx, fy, fz - 1.0f);
    const float n101 = lattice_gradient(x + 1, y, z + 1, fx - 1.0f, fy, fz - 1.0f);
    const float n011 = lattice_gradient(x, y + 1, z + 1, fx, fy - 1.0f, fz - 1.0f);
    const float n111 = lattice_gradient(x + 1, y + 1, z + 1, fx - 1.0f, fy - 1.0f, fz - 1.0f);
    return lerp1(lerp1(lerp1(n000, n100, u), lerp1(n010, n110, u), v),
                 lerp1(lerp1(n001, n101, u), lerp1(n011, n111, u), v), w);
}

// Noise record (two pool rows): (scale, octaves, roughness, lacunarity), (offset x, y, z,
// seed). The result is fractal gradient noise remapped to 0..1. The evolution input b.x
// (Time or any number) moves the sample through the fourth axis folded into z.
SG_INLINE float noise(const ShaderProgramView& program, const ShaderValue& p, float evolution, uint32_t row) {
    const ShaderValue shape = pool_row(program, row);
    const ShaderValue offset = pool_row(program, row + 1u);
    const float scale = shape.x;
    const int octaves = int(fminf(fmaxf(shape.y, 1.0f), 8.0f));
    const float roughness = shape.z;
    const float lacunarity = shape.w;
    float x = p.x * scale + offset.x + offset.w * 17.13f;
    float y = p.y * scale + offset.y + offset.w * 3.71f;
    float z = p.z * scale + offset.z + evolution * 0.618f;
    float amplitude = 1.0f;
    float total = 0.0f;
    float weight = 0.0f;
    for (int octave = 0; octave < octaves; ++octave) {
        total += gradient_noise(x, y, z) * amplitude;
        weight += amplitude;
        amplitude *= roughness;
        x *= lacunarity;
        y *= lacunarity;
        z *= lacunarity;
    }
    return clamp01(0.5f + 0.5f * safe_divide(total, weight));
}

// Texture Coordinate's derived inputs at the shading point (offset 0) or at a Bump node's
// offset point X (1) or Y (2), which moves the point by the Bump offsets first.
SG_INLINE ShaderValue coordinate_input(const ShaderInputs& inputs, uint32_t input, uint32_t offset) {
    if (input == SG_INPUT_GENERATED) {
        const ShaderValue& g = inputs.generated;
        if (offset == 0u) {
            return g;
        }
        const ShaderValue& d = offset == 1u ? inputs.bump_dx_object : inputs.bump_dy_object;
        const ShaderValue& s = inputs.generated_scale;
        return make(g.x + d.x * s.x, g.y + d.y * s.y, g.z + d.z * s.z, 0.0f);
    }
    const ShaderCamera* camera = inputs.camera;
    if (!camera || camera->mode == 0.0f) {
        return splat(0.0f);
    }
    ShaderValue p = inputs.position_world;
    if (offset != 0u) {
        const ShaderValue& d = offset == 1u ? inputs.bump_dx_world : inputs.bump_dy_world;
        p = make(p.x + d.x, p.y + d.y, p.z + d.z, 0.0f);
    }
    const float* m = camera->camera_from_world;
    const ShaderValue view = make(m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3],
                                  m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7],
                                  m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11], 0.0f);
    if (input == SG_INPUT_CAMERA) {
        return view;
    }
    const float* k = camera->projection;
    if (camera->mode == 2.0f) {
        return make(k[0] * view.x + k[2], k[1] * view.y + k[3], 0.0f, 0.0f);
    }
    return make(k[0] * safe_divide(view.x, view.z) + k[2], k[1] * safe_divide(view.y, view.z) + k[3], 0.0f, 0.0f);
}

// Clone Info's channel `channel` (SG_CLONE_*); the defaults without a Cloner member.
SG_INLINE ShaderValue clone_input(const ShaderInputs& inputs, uint32_t channel) {
    if (channel >= SG_CLONE_CHANNELS) {
        return splat(0.0f);
    }
    if (inputs.clone) {
        const float* row = inputs.clone + channel * 4u;
        return make(row[0], row[1], row[2], row[3]);
    }
    switch (channel) {
        case SG_CLONE_COLOR: return splat(1.0f);
        case SG_CLONE_SHIFT: return make(0.0f, 0.0f, 0.0f, 1.0f);
        case SG_CLONE_IDENTITY: return make(0.0f, 1.0f, 0.0f, 0.0f);
        case SG_CLONE_SCALE: return make(1.0f, 1.0f, 1.0f, 0.0f);
        default: return splat(0.0f);
    }
}

SG_INLINE ShaderValue input_value(const ShaderInputs& inputs, uint32_t input, uint32_t offset = 0u) {
    switch (input) {
        case SG_INPUT_CLONE: return clone_input(inputs, offset);
        case SG_INPUT_WIREFRAME: return offset < SG_WIREFRAME_CHANNELS ? inputs.wireframe[offset] : splat(0.0f);
        case SG_INPUT_POSITION_WORLD: return inputs.position_world;
        case SG_INPUT_POSITION_OBJECT: return inputs.position_object;
        case SG_INPUT_NORMAL: return inputs.normal;
        case SG_INPUT_UV0: return inputs.uv0;
        case SG_INPUT_UV1: return inputs.uv1;
        case SG_INPUT_VIEW_DIRECTION: return inputs.view_direction;
        case SG_INPUT_OBJECT_RANDOM: return inputs.object_random;
        case SG_INPUT_OBJECT_POSITION: return inputs.object_position;
        case SG_INPUT_NORMAL_OBJECT: return inputs.normal_object;
        case SG_INPUT_TANGENT: return inputs.tangent;
        case SG_INPUT_BUMP_DX_WORLD: return inputs.bump_dx_world;
        case SG_INPUT_BUMP_DY_WORLD: return inputs.bump_dy_world;
        case SG_INPUT_BUMP_DX_OBJECT: return inputs.bump_dx_object;
        case SG_INPUT_BUMP_DY_OBJECT: return inputs.bump_dy_object;
        case SG_INPUT_BUMP_DX_UV: return inputs.bump_dx_uv;
        case SG_INPUT_BUMP_DY_UV: return inputs.bump_dy_uv;
        case SG_INPUT_RAY_TYPE: return inputs.ray_type;
        case SG_INPUT_RAY_DEPTH: return inputs.ray_depth;
        case SG_INPUT_RAY_LENGTH: return inputs.ray_length;
        case SG_INPUT_PARTICLE_AGE: return splat(inputs.particle ? inputs.particle->age : 0.0f);
        case SG_INPUT_PARTICLE_LIFE: return splat(inputs.particle ? inputs.particle->lifetime : 0.0f);
        case SG_INPUT_PARTICLE_VELOCITY:
            return inputs.particle ? make(inputs.particle->velocity[0], inputs.particle->velocity[1],
                                          inputs.particle->velocity[2], 0.0f)
                                   : splat(0.0f);
        case SG_INPUT_PARTICLE_POSITION:
            return inputs.particle ? make(inputs.particle->position[0], inputs.particle->position[1],
                                          inputs.particle->position[2], 0.0f)
                                   : splat(0.0f);
        case SG_INPUT_PARTICLE_ID: return splat(inputs.particle ? float(inputs.particle->low) : 0.0f);
        case SG_INPUT_PARTICLE_RANDOM:
            return splat(inputs.particle ? field::identity_unit(inputs.particle->low, SG_PARTICLE_RANDOM_SALT,
                                                                inputs.particle->high)
                                         : 0.0f);
        case SG_INPUT_FACING: {
            const ShaderValue& n = inputs.normal;
            const ShaderValue& v = inputs.view_direction;
            return splat(fabsf(n.x * v.x + n.y * v.y + n.z * v.z));
        }
        case SG_INPUT_GENERATED:
        case SG_INPUT_CAMERA:
        case SG_INPUT_WINDOW: return coordinate_input(inputs, input, offset);
        default: return splat(0.0f);
    }
}

SG_INLINE ShaderValue execute(const ShaderProgramView& program, uint32_t op, uint32_t imm,
                                 uint32_t count, const ShaderValue& a, const ShaderValue& b,
                                 const ShaderValue& c, const ShaderValue& d,
                                 const ShaderInputs& inputs) {
    switch (op) {
        case SG_OP_LOAD: return pool_row(program, imm);
        case SG_OP_MOVE: return a;
        case SG_OP_SWIZZLE:
            return make(component(a, imm), component(a, imm >> 2u), component(a, imm >> 4u),
                        component(a, imm >> 6u));
        case SG_OP_COMBINE: return make(a.x, b.x, c.x, d.x);
        case SG_OP_INPUT: return input_value(inputs, imm, count);
        case SG_OP_ADD: return make(a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w);
        case SG_OP_SUBTRACT: return make(a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w);
        case SG_OP_MULTIPLY: return make(a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w);
        case SG_OP_DIVIDE:
            return make(safe_divide(a.x, b.x), safe_divide(a.y, b.y), safe_divide(a.z, b.z),
                        safe_divide(a.w, b.w));
        case SG_OP_MULTIPLY_ADD:
            return make(a.x * b.x + c.x, a.y * b.y + c.y, a.z * b.z + c.z, a.w * b.w + c.w);
        case SG_OP_NEGATE: return make(-a.x, -a.y, -a.z, -a.w);
        case SG_OP_ABS: return make(fabsf(a.x), fabsf(a.y), fabsf(a.z), fabsf(a.w));
        case SG_OP_MIN: return make(fminf(a.x, b.x), fminf(a.y, b.y), fminf(a.z, b.z), fminf(a.w, b.w));
        case SG_OP_MAX: return make(fmaxf(a.x, b.x), fmaxf(a.y, b.y), fmaxf(a.z, b.z), fmaxf(a.w, b.w));
        case SG_OP_FLOOR: return make(floorf(a.x), floorf(a.y), floorf(a.z), floorf(a.w));
        case SG_OP_CEIL: return make(ceilf(a.x), ceilf(a.y), ceilf(a.z), ceilf(a.w));
        case SG_OP_ROUND:
            return make(round_half_away(a.x), round_half_away(a.y), round_half_away(a.z),
                        round_half_away(a.w));
        case SG_OP_FRACT:
            return make(a.x - floorf(a.x), a.y - floorf(a.y), a.z - floorf(a.z), a.w - floorf(a.w));
        case SG_OP_MODULO:
            return make(safe_modulo(a.x, b.x), safe_modulo(a.y, b.y), safe_modulo(a.z, b.z),
                        safe_modulo(a.w, b.w));
        case SG_OP_POWER:
            return make(safe_power(a.x, b.x), safe_power(a.y, b.y), safe_power(a.z, b.z),
                        safe_power(a.w, b.w));
        case SG_OP_SQRT:
            return make(sqrtf(fmaxf(a.x, 0.0f)), sqrtf(fmaxf(a.y, 0.0f)), sqrtf(fmaxf(a.z, 0.0f)),
                        sqrtf(fmaxf(a.w, 0.0f)));
        case SG_OP_EXP:
            return make(finite_or_zero(expf(a.x)), finite_or_zero(expf(a.y)),
                        finite_or_zero(expf(a.z)), finite_or_zero(expf(a.w)));
        case SG_OP_LOG:
            return make(a.x > 0.0f ? logf(a.x) : 0.0f, a.y > 0.0f ? logf(a.y) : 0.0f,
                        a.z > 0.0f ? logf(a.z) : 0.0f, a.w > 0.0f ? logf(a.w) : 0.0f);
        case SG_OP_SINE: return make(sinf(a.x), sinf(a.y), sinf(a.z), sinf(a.w));
        case SG_OP_COSINE: return make(cosf(a.x), cosf(a.y), cosf(a.z), cosf(a.w));
        case SG_OP_TANGENT:
            return make(finite_or_zero(tanf(a.x)), finite_or_zero(tanf(a.y)),
                        finite_or_zero(tanf(a.z)), finite_or_zero(tanf(a.w)));
        case SG_OP_ARCTANGENT2:
            return make(atan2f(a.x, b.x), atan2f(a.y, b.y), atan2f(a.z, b.z), atan2f(a.w, b.w));
        case SG_OP_SIGN: return make(sign_of(a.x), sign_of(a.y), sign_of(a.z), sign_of(a.w));
        case SG_OP_STEP:
            return make(b.x < a.x ? 0.0f : 1.0f, b.y < a.y ? 0.0f : 1.0f, b.z < a.z ? 0.0f : 1.0f,
                        b.w < a.w ? 0.0f : 1.0f);
        case SG_OP_SMOOTHSTEP:
            return make(smooth(a.x, b.x, c.x), smooth(a.y, b.y, c.y), smooth(a.z, b.z, c.z),
                        smooth(a.w, b.w, c.w));
        case SG_OP_CLAMP:
            return make(fminf(fmaxf(a.x, b.x), c.x), fminf(fmaxf(a.y, b.y), c.y),
                        fminf(fmaxf(a.z, b.z), c.z), fminf(fmaxf(a.w, b.w), c.w));
        case SG_OP_LERP:
            return make(a.x + (b.x - a.x) * c.x, a.y + (b.y - a.y) * c.x, a.z + (b.z - a.z) * c.x,
                        a.w + (b.w - a.w) * c.x);
        case SG_OP_COMPARE: return splat(compare(a.x, b.x, imm));
        case SG_OP_SELECT: return c.x >= 0.5f ? b : a;
        case SG_OP_DOT: return splat(a.x * b.x + a.y * b.y + a.z * b.z);
        case SG_OP_CROSS:
            return make(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f);
        case SG_OP_LENGTH: return splat(sqrtf(a.x * a.x + a.y * a.y + a.z * a.z));
        case SG_OP_NORMALIZE: {
            const float length = sqrtf(a.x * a.x + a.y * a.y + a.z * a.z);
            return length > 0.0f ? make(a.x / length, a.y / length, a.z / length, 0.0f) : splat(0.0f);
        }
        case SG_OP_DISTANCE: {
            const float dx = a.x - b.x;
            const float dy = a.y - b.y;
            const float dz = a.z - b.z;
            return splat(sqrtf(dx * dx + dy * dy + dz * dz));
        }
        case SG_OP_REFLECT: {
            const float k = 2.0f * (a.x * b.x + a.y * b.y + a.z * b.z);
            return make(a.x - k * b.x, a.y - k * b.y, a.z - k * b.z, 0.0f);
        }
        case SG_OP_LUMINANCE: return splat(0.2126f * a.x + 0.7152f * a.y + 0.0722f * a.z);
        case SG_OP_RGB_TO_HSV: return rgb_to_hsv(a);
        case SG_OP_HSV_TO_RGB: return hsv_to_rgb(a);
        case SG_OP_BLEND: {
            const float f = c.x;
            return make(a.x + (blend_channel(a.x, b.x, imm) - a.x) * f,
                        a.y + (blend_channel(a.y, b.y, imm) - a.y) * f,
                        a.z + (blend_channel(a.z, b.z, imm) - a.z) * f, a.w);
        }
        case SG_OP_RAMP: return ramp(program, a.x, imm, count);
        case SG_OP_CURVE: return splat(curve(program, a.x, imm, count));
        case SG_OP_NOISE: return splat(noise(program, a, b.x, imm));
        case SG_OP_HASH: return splat(hash01(a));
        // Without probe rays (constant folding): the Normal input, normalized (bevel_combine).
        case SG_OP_BEVEL: return bevel_combine(a, c, c);
        // The path tracer resolves every platelet (no prefilter); see shader_flakes.hpp.
        case SG_OP_FLAKES: {
            const ShaderValue settings = pool_row(program, imm);
            const auto platelets = flakes::sample(a.x, a.y, a.z, a.w, b.x, b.y, b.z, settings.x, settings.y, false);
            return make(platelets.tilt_x, platelets.tilt_y, platelets.mask, platelets.random);
        }
        case SG_OP_BRICK: {
            const auto bricks = brick::sample(a.x, a.y, b.x, b.y, b.z, b.w, c.x, c.y, a.w, c.z, c.w);
            return make(bricks.tint, bricks.mortar, 0.0f, 0.0f);
        }
        case SG_OP_SCALAR_NOISE: {
            noise_volume::Pool pool;
            pool.data = program.pool;
            pool.count = program.pool ? program.pool_rows * 4u : 0u;
            return splat(noise_volume::sample(pool, imm * 4u, noise_volume::v3(a.x, a.y, a.z), b.x, count));
        }
        default: return splat(0.0f);
    }
}

}  // namespace detail

SG_INLINE uint32_t shader_segment_word(const ShaderProgramView& program, uint32_t segment, uint32_t field) {
    const uint32_t index = SG_HEADER_WORDS + segment * SG_SEGMENT_WORDS + field;
    return index < program.word_count ? program.words[index] : 0u;
}

SG_INLINE bool shader_program_valid(const ShaderProgramView& program) {
    return program.words != nullptr && program.word_count >= SG_HEADER_WORDS + SG_SEGMENT_COUNT * SG_SEGMENT_WORDS &&
           program.words[0] == SG_PROGRAM_MAGIC && program.words[1] == SG_PROGRAM_VERSION;
}

// The texture sampler of a caller without textures (constant folding, tests): every slot reads
// opaque white, the neutral value of a missing source.
struct NoShaderTextures {
    SG_INLINE ShaderValue operator()(uint32_t slot, uint32_t footprint, const ShaderValue& coordinate,
                                     float footprint_scale) const {
        (void)slot;
        (void)footprint;
        (void)coordinate;
        (void)footprint_scale;
        return detail::splat(1.0f);
    }
};

// Runs one segment (6.1). Every index is checked against the block, so a malformed program
// reads nothing outside itself; an unknown opcode writes zero. `sample(slot, footprint class,
// coordinate, footprint scale)` reads a texture slot; slots past the header's count read white.
template <class Sampler = NoShaderTextures>
SG_INLINE void run_shader_segment(const ShaderProgramView& program, uint32_t segment,
                                     const ShaderInputs& inputs, ShaderOutputs& outputs,
                                     const Sampler& sample = Sampler{}) {
    if (!shader_program_valid(program) || segment >= SG_SEGMENT_COUNT) {
        return;
    }
    const uint32_t first = shader_segment_word(program, segment, 0u);
    const uint32_t count = shader_segment_word(program, segment, 1u);
    if (count > SG_MAX_INSTRUCTIONS || first + count * SG_INSTRUCTION_WORDS > program.word_count) {
        return;
    }
    ShaderValue registers[SG_MAX_REGISTERS];
    SG_NO_UNROLL
    for (uint32_t index = 0; index < count; ++index) {
        const uint32_t word0 = program.words[first + index * 2u];
        const uint32_t word1 = program.words[first + index * 2u + 1u];
        const uint32_t op = word0 & 0xffu;
        const uint32_t dst = (word0 >> 8u) & (SG_MAX_REGISTERS - 1u);
        const ShaderValue a = registers[(word0 >> 16u) & (SG_MAX_REGISTERS - 1u)];
        const ShaderValue b = registers[(word0 >> 24u) & (SG_MAX_REGISTERS - 1u)];
        const ShaderValue c = registers[word1 & (SG_MAX_REGISTERS - 1u)];
        const uint32_t d_index = (word1 >> 8u) & 0xffu;
        const ShaderValue d = registers[d_index & (SG_MAX_REGISTERS - 1u)];
        if (op == SG_OP_TEXTURE) {
            const uint32_t imm = word1 >> 16u;
            const uint32_t slot = imm & 15u;
            registers[dst] = slot < program.words[8] ? sample(slot, (imm >> 4u) & 3u, a, b.x) : detail::splat(1.0f);
        } else if (op == SG_OP_BEVEL) {
            // The rounded-edge normal from the host's probe rays, `sample.bevel(shading normal,
            // radius, samples)`, when the host traces them (shader_bevel.hpp); else the shading normal.
            ShaderValue bevelled = c;
            if constexpr (requires { sample.bevel(c, b.x, 0u); }) {
                bevelled = sample.bevel(c, b.x, word1 >> 16u);
            }
            registers[dst] = detail::bevel_combine(a, bevelled, c);
        } else if (op == SG_OP_FIELD) {
            // The fields part follows every instruction; a malformed start reads nothing.
            const uint32_t start = program.words[9];
            field::FieldView fields;
            if (start <= program.word_count) {
                fields.words = program.words + start;
                fields.count = program.word_count - start;
            }
            fields.pool = program.pool;
            fields.pool_floats = program.pool ? program.pool_rows * 4u : 0u;
            fields.particle = inputs.particle;
            registers[dst] = detail::splat(field::stack(fields, word1 >> 16u, a.x, a.y, a.z));
        } else {
            registers[dst] = detail::execute(program, op, word1 >> 16u, d_index, a, b, c, d, inputs);
        }
    }
    for (uint32_t output = 0; output < SG_OUTPUT_COUNT; ++output) {
        const uint32_t reg = shader_segment_word(program, segment, 4u + output);
        if (reg < SG_MAX_REGISTERS) {
            outputs.value[output] = registers[reg];
            outputs.written[output] = true;
        }
    }
}

}  // namespace vecto::core::shader
