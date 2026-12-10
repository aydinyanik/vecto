#pragma once

// The Field program interpreter for shading (docs/features/shader-graph.md 6.6): one Field
// stack in the words of src/evaluation/particles_3d_fields.cpp, read at a World point. The C++
// and CUDA twin of src/renderer/linux/particles_3d_kernels/field_program.glsl; keep them in
// step. vecto.shader_graph.core compares it with the CPU FieldLayerProgram.
//
// Shading programs differ from particle programs only in their sources: the compiler writes
// Random, Particle Property and Path sources as constants (a surface has no particle identity;
// Path is not read while shading yet), and a Noise source's word op+31 names the pool row of a
// shader_noise_volume.hpp record whose float 11 holds the Evolution. Header-only,
// device-compatible, no standard library containers.

#include "vecto/core/shader_noise_volume.hpp"

#include <math.h>
#include <stdint.h>
#include <string.h>

#if !defined(SG_NO_UNROLL)
#if defined(__CUDACC__)
#define SG_NO_UNROLL _Pragma("unroll 1")
#else
#define SG_NO_UNROLL
#endif
#endif

namespace vecto::core::shader::field {

// The particle a program compiled for particles is read for (SG-005): the state the particle
// Field pass hands field_program.glsl. Velocity in World document pixels per second, ages in
// seconds, the two identity words.
struct FieldParticle {
    float position[3] = {0.0f, 0.0f, 0.0f};  // The particle's centre in World (Particle Info Position).
    float velocity[3] = {0.0f, 0.0f, 0.0f};
    float age = 0.0f;
    float lifetime = 0.0f;
    uint32_t low = 0u;
    uint32_t high = 0u;
};

// The fields part of a program and the pool its Noise sources read. Without `particle`, Random
// and Particle Property sources read 0 (a surface has no particle identity).
struct FieldView {
    const uint32_t* words = nullptr;
    uint32_t count = 0;
    const float* pool = nullptr;
    uint32_t pool_floats = 0;
    const FieldParticle* particle = nullptr;

    SG_INLINE uint32_t word(uint32_t o) const {
        return o < count ? words[o] : 0u;
    }
    SG_INLINE float number(uint32_t o) const {
        const uint32_t bits = word(o);
        float value = 0.0f;
        memcpy(&value, &bits, sizeof(value));
        return value;
    }
};

inline constexpr uint32_t kDepth = 8u;

SG_INLINE float clampf(float v, float low, float high) {
    return v < low ? low : v > high ? high : v;
}

SG_INLINE bool usable(float v) {
    return !isnan(v) && !isinf(v);
}

// Same bracketed cubic inversion as evaluate_spline_profile (field_program.glsl fieldProfile).
SG_INLINE float profile(const FieldView& f, uint32_t first, uint32_t count, float position) {
    const uint32_t last = first + (count - 1u) * 6u;
    float x = clampf(position, 0.0f, 1.0f);
    if (x <= f.number(first)) {
        return f.number(first + 1u);
    }
    if (x >= f.number(last)) {
        return f.number(last + 1u);
    }
    uint32_t end = first + 6u;
    while (end < last && f.number(end) < x) {
        end += 6u;
    }
    const uint32_t start = end - 6u;
    const float span = f.number(end) - f.number(start);
    x = (x - f.number(start)) / span;
    float t = x;
    const float out_x = f.number(start + 4u);
    const float in_x = f.number(end + 2u);
    if (out_x != span / 3.0f || in_x != -span / 3.0f) {
        const float c = 3.0f * out_x / span;
        const float b = 3.0f * (1.0f + in_x / span) - 2.0f * c;
        const float a = 1.0f - b - c;
        float low = 0.0f;
        float high = 1.0f;
        for (int iteration = 0; iteration < 40; ++iteration) {
            const float error = ((a * t + b) * t + c) * t - x;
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
    const float a = f.number(start + 1u);
    const float d = f.number(end + 1u);
    return u * u * u * a + 3.0f * u * u * t * (a + f.number(start + 5u)) +
           3.0f * u * t * t * (d + f.number(end + 3u)) + t * t * t * d;
}

// The CPU FieldLayerProgram::operation; a non-finite result keeps the current value.
SG_INLINE float operation(float c, float o, uint32_t mode) {
    float r = c;
    switch (mode) {
        case 0u: r = c + o; break;
        case 1u: r = c - o; break;
        case 2u: r = c * o; break;
        case 3u:
            if (fabsf(o) > 1e-12f) {
                r = c / o;
            }
            break;
        case 4u: r = c < o ? c : o; break;
        case 5u: r = c > o ? c : o; break;
        case 6u: r = fabsf(c - o); break;
        case 7u: r = c + o - 2.0f * c * o; break;
        case 8u: r = o; break;
        case 9u: r = (c + o) * 0.5f; break;
        case 10u:
            if (c >= 0.0f || o - floorf(o) == 0.0f) {
                r = powf(c, o);
            }
            break;
        default: break;
    }
    return usable(r) ? r : c;
}

SG_INLINE float row_dot(const FieldView& f, uint32_t o, float x, float y, float z) {
    return f.number(o) * x + f.number(o + 1u) * y + f.number(o + 2u) * z + f.number(o + 3u);
}

SG_INLINE uint32_t mixbits(uint32_t n) {
    n ^= n >> 16u;
    n *= 0x7feb352du;
    n ^= n >> 15u;
    n *= 0x846ca68bu;
    return n ^ (n >> 16u);
}

SG_INLINE float identity_unit(uint32_t low, uint32_t salt, uint32_t high) {
    return float(mixbits(mixbits(low ^ salt) ^ high) >> 8u) * (1.0f / 16777216.0f);
}

// A Particle Property source (field_program.glsl fieldProperty) for the view's particle.
SG_INLINE float property(const FieldView& f, uint32_t op, float x, float y, float z) {
    const FieldParticle& p = *f.particle;
    const uint32_t read = f.word(op + 13u);
    const uint32_t component = f.word(op + 14u);
    float value = 0.0f;
    if (read == 0u) {
        value = p.age;
    } else if (read == 1u) {
        value = p.lifetime > 0.0f ? p.age / p.lifetime : 0.0f;
    } else if (read == 2u) {
        value = p.lifetime;
    } else if (read == 3u) {
        value = p.lifetime - p.age > 0.0f ? p.lifetime - p.age : 0.0f;
    } else if (read == 6u) {
        value = identity_unit(p.low, 0x6c656966u, p.high);
    } else {
        float v[3];
        if (read == 4u) {
            v[0] = x + f.number(op + 28u);
            v[1] = y + f.number(op + 29u);
            v[2] = z + f.number(op + 30u);
        } else {
            const float units = f.number(op + 18u);
            for (uint32_t i = 0u; i < 3u; ++i) {
                v[i] = units != 0.0f ? p.velocity[i] / units : 0.0f;
            }
        }
        value = component < 3u ? v[component] : sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    }
    const float a = f.number(op + 16u);
    const float b = f.number(op + 17u);
    if (a == b) {
        return value >= b ? 1.0f : 0.0f;
    }
    return clampf((value - a) / (b - a), 0.0f, 1.0f);
}

// One source op at World point (x, y, z).
SG_INLINE float source(const FieldView& f, uint32_t op, float x, float y, float z) {
    const uint32_t kind = f.word(op + 10u);
    float raw = 0.0f;
    if (kind == 7u) {
        raw = f.number(op + 13u);
    } else if (kind == 5u && f.particle) {
        raw = identity_unit(f.particle->low, f.word(op + 13u), f.particle->high);
    } else if (kind == 6u && f.particle) {
        raw = property(f, op, x, y, z);
    } else if (kind <= 4u) {
        const float lx = row_dot(f, op + 16u, x, y, z);
        const float ly = row_dot(f, op + 20u, x, y, z);
        const float lz = row_dot(f, op + 24u, x, y, z);
        if (kind == 4u) {
            noise_volume::Pool pool;
            pool.data = f.pool;
            pool.count = f.pool ? f.pool_floats : 0u;
            const uint32_t record = f.word(op + 31u) * 4u;
            const float sample =
                noise_volume::sample(pool, record, noise_volume::v3(lx, ly, lz), pool.f(record + 11u), 0u);
            raw = clampf((sample + 1.0f) * 0.5f, 0.0f, 1.0f);
        } else {
            const float sx = f.number(op + 28u);
            const float sy = f.number(op + 29u);
            const float sz = f.number(op + 30u);
            const float nx = lx / sx;
            const float ny = ly / sy;
            const float nz = lz / sz;
            if (kind == 0u) {
                raw = 0.5f - nx;
            } else if (kind == 1u) {
                raw = 1.0f - sqrtf(lx * lx + ly * ly + lz * lz) / ((sx > sy ? sx : sy) * 0.5f);
            } else if (kind == 2u) {
                raw = 1.0f - 2.0f * sqrtf(nx * nx + ny * ny + nz * nz);
            } else {
                const float ax = fabsf(nx);
                const float ay = fabsf(ny);
                const float az = fabsf(nz);
                raw = 1.0f - 2.0f * (ax > ay ? (ax > az ? ax : az) : (ay > az ? ay : az));
            }
            raw = clampf(raw, 0.0f, 1.0f);
        }
    }
    // Random (5) and Particle Property (6) read 0 on a surface; Path (8) always.
    const float input = f.word(op + 11u) != 0u ? 1.0f - raw : raw;
    const uint32_t knots = f.word(op + 12u);
    return clampf(knots != 0u ? profile(f, op + 32u, knots, input) : input, 0.0f, 1.0f);
}

// The stack at `base` from 1 (an influence): the value times the clamped mask, as the CPU
// FieldLayerProgram reads a target. Every op advance is bounded by the fields part.
SG_INLINE float stack(const FieldView& f, uint32_t base, float x, float y, float z) {
    float value[kDepth];
    float mask[kDepth];
    bool has_value[kDepth];
    bool has_mask[kDepth];
    uint32_t depth = 0u;
    value[0] = 1.0f;
    mask[0] = 1.0f;
    has_value[0] = false;
    has_mask[0] = false;
    uint32_t op = base + 1u;
    const uint32_t count = f.word(base);
    SG_NO_UNROLL
    for (uint32_t n = 0u; n < count && op < f.count; ++n) {
        const uint32_t stride = f.word(op);
        if (stride == 0u) {
            break;
        }
        const uint32_t code = f.word(op + 1u);
        const uint32_t blend = f.word(op + 3u);
        const bool values = f.word(op + 2u) != 0u;
        if (code == 1u) {
            if (depth + 1u >= kDepth) {
                break;
            }
            ++depth;
            value[depth] = values ? value[depth - 1u] : 0.0f;
            mask[depth] = 1.0f;
            has_value[depth] = false;
            has_mask[depth] = false;
            op += stride;
            continue;
        }
        const float strength = f.number(op + 4u);
        const float low = f.number(op + 5u);
        const float high = f.number(op + 6u);
        if (code == 2u) {
            if (depth == 0u) {
                break;
            }
            const float child_value = value[depth];
            const float child_mask = clampf(mask[depth], 0.0f, 1.0f);
            const bool child_has_value = has_value[depth];
            const bool child_has_mask = has_mask[depth];
            const float raw_mask = mask[depth];
            --depth;
            op += stride;
            if (values && !child_has_value) {
                continue;
            }
            if (!values && !child_has_mask && !child_has_value) {
                continue;
            }
            const float c = values ? value[depth] : mask[depth];
            const float next = values ? c + child_mask * (child_value - c)
                                      : operation(c, child_has_value ? child_value * child_mask : raw_mask, blend);
            const float mixed = c + strength * (next - c);
            if (usable(mixed)) {
                if (values) {
                    value[depth] = mixed;
                } else {
                    mask[depth] = mixed;
                }
            }
            if (values) {
                has_value[depth] = true;
            } else {
                has_mask[depth] = true;
            }
            continue;
        }
        const float c = values ? value[depth] : mask[depth];
        float next = c;
        if (code == 0u) {
            const float sampled = source(f, op, x, y, z);
            next = operation(c, values ? low + (high - low) * sampled : sampled, blend);
        } else if (code == 3u) {
            next = operation(c, high, blend);
        } else if (code == 4u) {
            next = profile(f, op + 10u, f.word(op + 9u), c);
        } else if (code == 5u) {
            const float a = f.number(op + 7u);
            const float extent = f.number(op + 8u) - a;
            if (fabsf(extent) > 1e-12f) {
                next = low + (c - a) / extent * (high - low);
            }
        } else if (code == 6u) {
            next = clampf(c, low < high ? low : high, low > high ? low : high);
        } else if (code == 7u) {
            next = 1.0f - c;
        }
        const float mixed = c + strength * (next - c);
        if (usable(mixed)) {
            if (values) {
                value[depth] = mixed;
            } else {
                mask[depth] = mixed;
            }
        }
        if (values) {
            has_value[depth] = true;
        } else {
            has_mask[depth] = true;
        }
        op += stride;
    }
    return value[0] * clampf(mask[0], 0.0f, 1.0f);
}

}  // namespace vecto::core::shader::field
