#pragma once

// The volume noise families of the Procedural Noise node for the shader program interpreters
// (docs/features/shader-graph.md 7.2): the C++/CUDA twin of the sgn* functions in
// src/renderer/gltf/shader_program.glsl. Both follow the particle kernels'
// turbulence.glsl / noise_families.glsl, which follow the CPU-authoritative
// sample_scalar_noise_volume (scalar_noise_evaluator.cpp); vecto.shader_graph.core compares
// this header with that function. Header-only and device-compatible.
//
// A noise record is a run of pool floats from `o` (the compiler writes it,
// shader_graph_compiler.cpp):
//   o+0  frequency, offset x, offset y, contrast
//   o+4  family, octaves, roughness, use W
//   o+8  seed low 16 bits, seed high 16 bits, remap knot count, 0
//   o+12 shape a, b, c, d (Rotation and Scale X/Y: x' = a x + c y, y' = b x + d y)
//   o+16 the 28 family settings of particles_3d_fields.cpp noise_family_settings
//   o+44 remap knots, six floats each: position, value, in x, in y, out x, out y

#if !defined(SG_INLINE)
#if defined(__CUDACC__)
#define SG_INLINE __device__ __forceinline__
#else
#define SG_INLINE inline
#endif
#endif

#include <math.h>
#include <stdint.h>
#include <string.h>

namespace vecto::core::shader::noise_volume {

inline constexpr uint32_t kSettings = 16u;
inline constexpr uint32_t kKnots = 44u;
inline constexpr uint32_t kRecordFloats = 44u;

struct Pool {
    const float* data = nullptr;
    uint32_t count = 0;

    SG_INLINE float f(uint32_t i) const {
        return i < count ? data[i] : 0.0f;
    }
};

struct V3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct I3 {
    int x = 0;
    int y = 0;
    int z = 0;
};

SG_INLINE V3 v3(float x, float y, float z) {
    V3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

SG_INLINE I3 i3(int x, int y, int z) {
    I3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

SG_INLINE V3 to_v3(I3 p) {
    return v3(float(p.x), float(p.y), float(p.z));
}

SG_INLINE V3 add(V3 a, V3 b) {
    return v3(a.x + b.x, a.y + b.y, a.z + b.z);
}

SG_INLINE V3 sub(V3 a, V3 b) {
    return v3(a.x - b.x, a.y - b.y, a.z - b.z);
}

SG_INLINE V3 scale(V3 a, float s) {
    return v3(a.x * s, a.y * s, a.z * s);
}

SG_INLINE float dot(V3 a, V3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

SG_INLINE float length(V3 a) {
    return sqrtf(dot(a, a));
}

SG_INLINE I3 add(I3 a, I3 b) {
    return i3(a.x + b.x, a.y + b.y, a.z + b.z);
}

SG_INLINE float clampf(float v, float low, float high) {
    return fminf(fmaxf(v, low), high);
}

SG_INLINE float fract(float v) {
    return v - floorf(v);
}

SG_INLINE float fade(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

SG_INLINE float round_even(float v) {
    return rintf(v);
}

SG_INLINE float radians(float degrees) {
    return degrees * 0.017453292519943295f;
}

// floor(v) as a cell index, clamped first so a far reach never overflows the conversion.
SG_INLINE int cell_of(float v) {
    return int(clampf(floorf(v), -2147483520.0f, 2147483520.0f));
}

SG_INLINE I3 floor3(V3 p) {
    return i3(cell_of(p.x), cell_of(p.y), cell_of(p.z));
}

SG_INLINE int imax(int a, int b) {
    return a > b ? a : b;
}

SG_INLINE int imin(int a, int b) {
    return a < b ? a : b;
}

SG_INLINE int iabs(int a) {
    return a < 0 ? -a : a;
}

SG_INLINE bool within_one(I3 q, I3 center) {
    return iabs(q.x - center.x) <= 1 && iabs(q.y - center.y) <= 1 && iabs(q.z - center.z) <= 1;
}

SG_INLINE uint32_t int_bits(float v) {
#if defined(__CUDACC__)
    return __float_as_uint(v);
#else
    uint32_t bits = 0;
    memcpy(&bits, &v, sizeof(bits));
    return bits;
#endif
}

SG_INLINE uint32_t mixbits(uint32_t n) {
    n ^= n >> 16u;
    n *= 0x7feb352du;
    n ^= n >> 15u;
    n *= 0x846ca68bu;
    return n ^ (n >> 16u);
}

SG_INLINE uint32_t nh(I3 p, uint32_t seed) {
    return mixbits(uint32_t(p.x) * 0x1f123bb5u ^ uint32_t(p.y) * 0x5f356495u ^ seed ^ uint32_t(p.z) * 0x9e3779b9u);
}

SG_INLINE float unit_noise(I3 p, uint32_t seed, uint32_t salt) {
    return (float(nh(p, seed ^ salt)) + 0.5f) / 4294967296.0f;
}

SG_INLINE V3 feature_noise(I3 p, uint32_t seed) {
    return v3(float(p.x) + unit_noise(p, seed, 0x51ed270bu), float(p.y) + unit_noise(p, seed, 0x1b873593u),
              float(p.z) + unit_noise(p, seed, 0x68bc21ebu));
}

SG_INLINE V3 gradient_noise(I3 p, uint32_t seed) {
    switch (nh(p, seed) % 12u) {
        case 0u: return v3(1, 1, 0);
        case 1u: return v3(-1, 1, 0);
        case 2u: return v3(1, -1, 0);
        case 3u: return v3(-1, -1, 0);
        case 4u: return v3(1, 0, 1);
        case 5u: return v3(-1, 0, 1);
        case 6u: return v3(1, 0, -1);
        case 7u: return v3(-1, 0, -1);
        case 8u: return v3(0, 1, 1);
        case 9u: return v3(0, -1, 1);
        case 10u: return v3(0, 1, -1);
        default: return v3(0, -1, -1);
    }
}

// Smooth fBm (value) and Perlin lattice noise on the skewed volume lattice.
SG_INLINE float lattice_noise(V3 p, uint32_t seed, bool perlin) {
    const float xy = p.x + p.y;
    const float offset = xy * -0.21132486540518711775f;
    const float wz = p.z * 0.57735026918962576451f;
    p = v3(p.x + offset + wz, p.y + offset + wz, -xy * 0.57735026918962576451f + wz);
    const I3 cell = floor3(p);
    const V3 f = v3(fract(p.x), fract(p.y), fract(p.z));
    const V3 u = v3(fade(f.x), fade(f.y), fade(f.z));
    float result = 0.0f;
    for (int k = 0; k < 2; ++k) {
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < 2; ++i) {
                const I3 corner = add(cell, i3(i, j, k));
                const uint32_t hash = nh(corner, seed);
                float value = (float(hash) + 0.5f) / 4294967296.0f * 2.0f - 1.0f;
                if (perlin) {
                    value = dot(gradient_noise(corner, seed), v3(f.x - float(i), f.y - float(j), f.z - float(k))) / 1.5f;
                }
                result += value * (i != 0 ? u.x : 1.0f - u.x) * (j != 0 ? u.y : 1.0f - u.y) * (k != 0 ? u.z : 1.0f - u.z);
            }
        }
    }
    return clampf(result, -1.0f, 1.0f);
}

SG_INLINE float simplex_corner(I3 cell, I3 delta, V3 f, float offset, uint32_t seed) {
    const V3 d = v3(f.x - float(delta.x) + offset, f.y - float(delta.y) + offset, f.z - float(delta.z) + offset);
    const float t = 0.6f - dot(d, d);
    return t > 0.0f ? t * t * t * t * dot(gradient_noise(add(cell, delta), seed), d) : 0.0f;
}

SG_INLINE float simplex_noise(V3 p, uint32_t seed) {
    const float skew = (p.x + p.y + p.z) / 3.0f;
    const I3 cell = floor3(v3(p.x + skew, p.y + skew, p.z + skew));
    const float unskew = float(cell.x + cell.y + cell.z) / 6.0f;
    const V3 f = v3(p.x - float(cell.x) + unskew, p.y - float(cell.y) + unskew, p.z - float(cell.z) + unskew);
    I3 a;
    I3 b;
    if (f.x >= f.y) {
        if (f.y >= f.z) {
            a = i3(1, 0, 0);
            b = i3(1, 1, 0);
        } else if (f.x >= f.z) {
            a = i3(1, 0, 0);
            b = i3(1, 0, 1);
        } else {
            a = i3(0, 0, 1);
            b = i3(1, 0, 1);
        }
    } else {
        if (f.y < f.z) {
            a = i3(0, 0, 1);
            b = i3(0, 1, 1);
        } else if (f.x < f.z) {
            a = i3(0, 1, 0);
            b = i3(0, 1, 1);
        } else {
            a = i3(0, 1, 0);
            b = i3(1, 1, 0);
        }
    }
    const float total = simplex_corner(cell, i3(0, 0, 0), f, 0.0f, seed) +
                        simplex_corner(cell, a, f, 1.0f / 6.0f, seed) +
                        simplex_corner(cell, b, f, 1.0f / 3.0f, seed) +
                        simplex_corner(cell, i3(1, 1, 1), f, 0.5f, seed);
    return clampf(32.0f * total, -1.0f, 1.0f);
}

// Cellular distance: 0 Euclidean, 1 Manhattan, 2 Chebyshev, else Minkowski with `exponent`.
SG_INLINE float metric_noise(V3 d, float metric, float exponent) {
    const V3 a = v3(fabsf(d.x), fabsf(d.y), fabsf(d.z));
    if (metric == 0.0f) {
        return length(d);
    }
    if (metric == 1.0f) {
        return a.x + a.y + a.z;
    }
    if (metric == 2.0f) {
        return fmaxf(a.x, fmaxf(a.y, a.z));
    }
    return powf(powf(a.x, exponent) + powf(a.y, exponent) + powf(a.z, exponent), 1.0f / exponent);
}

SG_INLINE float signed_noise_distance(float d, float bound) {
    return 2.0f * clampf(d / bound, 0.0f, 1.0f) - 1.0f;
}

SG_INLINE void noise_span(V3 p, float reach, I3 cell, int radius, I3& low, I3& high) {
    low = i3(imax(cell_of(p.x - reach), cell.x - radius), imax(cell_of(p.y - reach), cell.y - radius),
             imax(cell_of(p.z - reach), cell.z - radius));
    high = i3(imin(cell_of(p.x + reach), cell.x + radius), imin(cell_of(p.y + reach), cell.y + radius),
              imin(cell_of(p.z + reach), cell.z + radius));
}

SG_INLINE float cellular_noise(const Pool& pool, V3 p, uint32_t seed, uint32_t settings) {
    const float output = pool.f(settings);
    const float metric = pool.f(settings + 1u);
    const float exponent = pool.f(settings + 2u);
    const float smoothness = pool.f(settings + 3u);
    const I3 cell = floor3(p);
    I3 winner = i3(0, 0, 0);
    V3 feature = v3(0, 0, 0);
    float first = 1e30f;
    float second = 1e30f;
    I3 low = i3(cell.x - 1, cell.y - 1, cell.z - 1);
    I3 high = i3(cell.x + 1, cell.y + 1, cell.z + 1);
    const int radius = 3;
    // Inner neighbors first, then the exact bounded outer shell, preserving the CPU tie order.
    for (int pass = 0; pass < 2; ++pass) {
        for (int k = low.z; k <= high.z; ++k) {
            for (int j = low.y; j <= high.y; ++j) {
                for (int i = low.x; i <= high.x; ++i) {
                    const I3 q = i3(i, j, k);
                    if (pass == 1 && within_one(q, cell)) {
                        continue;
                    }
                    const V3 f = feature_noise(q, seed);
                    const float d = metric_noise(sub(f, p), metric, exponent);
                    if (d < first) {
                        second = first;
                        first = d;
                        winner = q;
                        feature = f;
                    } else if (d < second) {
                        second = d;
                    }
                }
            }
        }
        noise_span(p, second, cell, radius, low, high);
    }
    const float bound = metric == 0.0f ? sqrtf(3.0f) : metric == 1.0f ? 3.0f : metric == 2.0f ? 1.0f
                                                                                             : powf(3.0f, 1.0f / exponent);
    const float second_bound = 2.0f * bound;
    if (output == 0.0f) {
        return signed_noise_distance(first, bound);
    }
    if (output == 1.0f) {
        return signed_noise_distance(second, second_bound);
    }
    if (output == 2.0f) {
        return signed_noise_distance(second - first, second_bound);
    }
    if (output == 4.0f) {
        return 2.0f * unit_noise(winner, seed, 0x7f4a7c15u) - 1.0f;
    }
    if (output == 3.0f) {
        const float s = smoothness * bound;
        const float delta = fmaxf(s - (second - first), 0.0f);
        return signed_noise_distance(fmaxf(0.0f, first - (s > 0.0f ? delta * delta / (4.0f * s) : 0.0f)), bound);
    }
    const bool edge = output == 5.0f;
    const I3 center = edge ? cell : winner;
    const V3 a = sub(feature, p);
    float result = 1e30f;
    low = i3(center.x - 1, center.y - 1, center.z - 1);
    high = i3(center.x + 1, center.y + 1, center.z + 1);
    for (int pass = 0; pass < 2; ++pass) {
        for (int k = low.z; k <= high.z; ++k) {
            for (int j = low.y; j <= high.y; ++j) {
                for (int i = low.x; i <= high.x; ++i) {
                    const I3 q = i3(i, j, k);
                    const bool is_winner = q.x == winner.x && q.y == winner.y && q.z == winner.z;
                    if (is_winner || (pass == 1 && within_one(q, center))) {
                        continue;
                    }
                    const V3 f = feature_noise(q, seed);
                    if (edge) {
                        const V3 b = sub(f, p);
                        const float separation = length(sub(b, a));
                        if (separation > 1e-12f) {
                            result = fminf(result, (dot(b, b) - dot(a, a)) / (2.0f * separation));
                        }
                    } else {
                        result = fminf(result, metric_noise(sub(f, feature), metric, exponent));
                    }
                }
            }
        }
        if (edge && result <= 0.0f) {
            break;
        }
        noise_span(edge ? p : feature, edge ? length(a) + 2.0f * result : result, center, edge ? 6 : radius, low, high);
    }
    if (edge) {
        return signed_noise_distance(fmaxf(0.0f, result), bound * 1.5f);
    }
    return signed_noise_distance(result * 0.5f, bound);
}

SG_INLINE float box_cell_noise(I3 cell, uint32_t seed, float w) {
    const float a = 2.0f * unit_noise(cell, seed, 0u) - 1.0f;
    const float b = 2.0f * unit_noise(i3(cell.x, cell.y, cell.z + 1), seed, 0u) - 1.0f;
    const float value = a + (b - a) * w;
    const float major = fmaxf(w, 1.0f - w);
    const float minor = fminf(w, 1.0f - w);
    if (fabsf(value) <= major - minor) {
        return value / major;
    }
    const float tail = 1.0f - fabsf(value);
    const float sign = value > 0.0f ? 1.0f : value < 0.0f ? -1.0f : 0.0f;
    return sign * (1.0f - tail * tail / (4.0f * major * minor));
}

// White (9), Box (10), Sparse (11) and Ripple (12).
SG_INLINE float extended_noise(const Pool& pool, V3 p, uint32_t seed, uint32_t settings, int family) {
    const I3 cell = floor3(p);
    if (family == 9) {
        // Canonicalize signed zero exactly as the CPU's float-bit coordinate hash.
        const I3 bits = i3(int(int_bits(p.x == 0.0f ? 0.0f : p.x)), int(int_bits(p.y == 0.0f ? 0.0f : p.y)),
                           int(int_bits(p.z == 0.0f ? 0.0f : p.z)));
        return 2.0f * unit_noise(bits, seed, 0u) - 1.0f;
    }
    const float box_softness = pool.f(settings + 4u);
    const float spot_density = pool.f(settings + 5u);
    const float spot_radius = pool.f(settings + 6u);
    const float spot_softness = pool.f(settings + 7u);
    const float ripple_spacing = pool.f(settings + 8u);
    const float ripple_damping = pool.f(settings + 9u);
    const float ripple_phase = pool.f(settings + 10u);
    if (family == 10) {
        const float w = fract(p.z);
        if (box_softness == 0.0f) {
            return box_cell_noise(cell, seed, w);
        }
        const float qx = p.x - 0.5f;
        const float qy = p.y - 0.5f;
        const float tx = clampf((fract(qx) - 0.5f) / box_softness + 0.5f, 0.0f, 1.0f);
        const float ty = clampf((fract(qy) - 0.5f) / box_softness + 0.5f, 0.0f, 1.0f);
        const float ux = fade(tx);
        const float uy = fade(ty);
        const int bx = cell_of(qx);
        const int by = cell_of(qy);
        float value = 0.0f;
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < 2; ++i) {
                value += box_cell_noise(i3(bx + i, by + j, cell.z), seed, w) * (i != 0 ? ux : 1.0f - ux) *
                         (j != 0 ? uy : 1.0f - uy);
            }
        }
        return value;
    }
    const bool spots = family == 11;
    const int radius = spots ? 1 : 2;
    float value = 0.0f;
    float weight_sum = 0.0f;
    for (int k = cell.z - radius; k <= cell.z + radius; ++k) {
        for (int j = cell.y - radius; j <= cell.y + radius; ++j) {
            for (int i = cell.x - radius; i <= cell.x + radius; ++i) {
                const I3 q = i3(i, j, k);
                const V3 d = sub(p, feature_noise(q, seed));
                if (spots) {
                    if (unit_noise(q, seed, 0x967a889bu) >= spot_density) {
                        continue;
                    }
                    const float distance = length(d) / spot_radius;
                    const float edge = spot_softness > 0.0f ? fade(clampf((1.0f - distance) / spot_softness, 0.0f, 1.0f))
                                                            : (distance < 1.0f ? 1.0f : 0.0f);
                    value = fmaxf(value, edge);
                    continue;
                }
                const float distance = length(d);
                if (distance >= 2.0f) {
                    continue;
                }
                const float weight = expf(-ripple_damping * distance) * fade(1.0f - distance / 2.0f);
                const float phase =
                    6.283185307179586f * (distance / ripple_spacing - (ripple_phase - round_even(ripple_phase)));
                value += weight * cosf(phase);
                weight_sum += weight;
            }
        }
    }
    if (spots) {
        return 2.0f * value - 1.0f;
    }
    return weight_sum > 1e-12f ? value / weight_sum : 0.0f;
}

// Gabor (phasor false) and Phasor (true). Phasor weighting: Copyright (c) 2025 Rune Skovbo
// Johansen, MPL-2.0, https://mozilla.org/MPL/2.0/ (Phacelle, https://www.shadertoy.com/view/t3KczR).
SG_INLINE float kernel_noise(const Pool& pool, V3 p, uint32_t seed, uint32_t settings, bool phasor) {
    const float bandwidth = pool.f(settings + 12u);
    const float frequency = pool.f(settings + 13u);
    const float anisotropy = pool.f(settings + 14u);
    const float angle = radians(pool.f(settings + 15u));
    const float normalization = pool.f(settings + 16u);
    const float phasor_phase = pool.f(settings + 17u);
    const float c = cosf(angle);
    const float s = sinf(angle);
    const float reach = 3.0f * bandwidth;
    const float a2 = anisotropy * anisotropy;
    const V3 extent = v3(reach * sqrtf(c * c + s * s / a2), reach * sqrtf(s * s + c * c / a2), reach);
    const I3 cell = floor3(p);
    const int radius = int(ceilf(fminf(reach, 1.0e6f))) + 1;
    const I3 low = i3(imax(cell_of(p.x - extent.x), cell.x - radius), imax(cell_of(p.y - extent.y), cell.y - radius),
                      imax(cell_of(p.z - extent.z), cell.z - radius));
    const I3 high = i3(imin(cell_of(p.x + extent.x), cell.x + radius), imin(cell_of(p.y + extent.y), cell.y + radius),
                       imin(cell_of(p.z + extent.z), cell.z + radius));
    float real = 0.0f;
    float imag = 0.0f;
    float weights = 0.0f;
    for (int k = low.z; k <= high.z; ++k) {
        for (int j = low.y; j <= high.y; ++j) {
            for (int i = low.x; i <= high.x; ++i) {
                const I3 q = i3(i, j, k);
                const V3 d = sub(p, feature_noise(q, seed));
                const float along = c * d.x + s * d.y;
                const float across = -s * d.x + c * d.y;
                const float squared = (along * along + across * across * a2 + d.z * d.z) / (bandwidth * bandwidth);
                if (squared >= 9.0f) {
                    continue;
                }
                const float shift = phasor ? phasor_phase - round_even(phasor_phase) : 0.0f;
                const float phase = 6.283185307179586f * (frequency * along + unit_noise(q, seed, 0x967a889bu) + shift);
                if (phasor) {
                    const float w = fmaxf(0.0f, expf(-0.5f * squared) - expf(-4.5f));
                    real += w * cosf(phase);
                    imag += w * sinf(phase);
                    weights += w;
                } else {
                    const float r = sqrtf(squared);
                    real += expf(-3.141592653589793f * squared) * (r <= 2.5f ? 1.0f : fade((3.0f - r) / 0.5f)) * cosf(phase);
                }
            }
        }
    }
    if (phasor) {
        const float denominator = fmaxf((1.0f - normalization) * weights, sqrtf(real * real + imag * imag));
        return denominator > 1e-12f ? real / denominator : 0.0f;
    }
    const float norm = 3.0f * sqrtf(bandwidth * bandwidth * bandwidth / (4.0f * sqrtf(2.0f) * anisotropy));
    return clampf(real / norm, -1.0f, 1.0f);
}

// Textured families: CPU scalar_noise_textured.inc, adapted from @Peace and @lumiey noise
// collection, Copyright (c) 2026, MIT (https://opensource.org/licenses/MIT).
SG_INLINE V3 evolution_basis(V3 p) {
    const float xy = p.x + p.y;
    return v3(p.x + xy * -0.21132486540518711775f + p.z * 0.57735026918962576451f,
              p.y + xy * -0.21132486540518711775f + p.z * 0.57735026918962576451f,
              -xy * 0.57735026918962576451f + p.z * 0.57735026918962576451f);
}

SG_INLINE void evolution_origin(V3 p, float& x, float& y) {
    const float shift = (p.x + p.y) * -0.21132486540518711775f - p.z * 0.57735026918962576451f;
    x = p.x + shift;
    y = p.y + shift;
}

// Value, then the slope's evolution origin (x, y).
SG_INLINE V3 gradient_sample(V3 p, uint32_t seed) {
    const V3 q = evolution_basis(p);
    const V3 f = v3(fract(q.x), fract(q.y), fract(q.z));
    const V3 u = v3(fade(f.x), fade(f.y), fade(f.z));
    const V3 du = v3(30.0f * f.x * f.x * (f.x - 1.0f) * (f.x - 1.0f), 30.0f * f.y * f.y * (f.y - 1.0f) * (f.y - 1.0f),
                     30.0f * f.z * f.z * (f.z - 1.0f) * (f.z - 1.0f));
    const I3 cell = floor3(q);
    float value = 0.0f;
    V3 d = v3(0, 0, 0);
    for (int k = 0; k < 2; ++k) {
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < 2; ++i) {
                const V3 g = gradient_noise(add(cell, i3(i, j, k)), seed);
                const float n = dot(g, v3(f.x - float(i), f.y - float(j), f.z - float(k))) / 1.5f;
                const V3 w = v3(i != 0 ? u.x : 1.0f - u.x, j != 0 ? u.y : 1.0f - u.y, k != 0 ? u.z : 1.0f - u.z);
                const V3 s = v3(i != 0 ? du.x : -du.x, j != 0 ? du.y : -du.y, k != 0 ? du.z : -du.z);
                const float weight = w.x * w.y * w.z;
                value += n * weight;
                d = add(d, add(scale(g, weight / 1.5f), v3(n * s.x * w.y * w.z, n * w.x * s.y * w.z, n * w.x * w.y * s.z)));
            }
        }
    }
    float x = 0.0f;
    float y = 0.0f;
    evolution_origin(d, x, y);
    return v3(value, x, y);
}

SG_INLINE float scratch_cell(const Pool& pool, float lx, float ly, I3 cell, uint32_t salt, uint32_t seed, float width,
                             uint32_t settings) {
    const float waviness = pool.f(settings + 19u);
    const float density = pool.f(settings + 20u);
    if (unit_noise(cell, seed, salt ^ 0xa511e9b3u) >= density) {
        return 0.0f;
    }
    const float angle = 6.283185307179586f * unit_noise(cell, seed, salt ^ 0x63d83595u);
    const float c = cosf(angle);
    const float s = sinf(angle);
    const float shift = 2.0f * unit_noise(cell, seed, salt ^ 0x8cb92ba7u) - 1.0f;
    const float phase = 6.283185307179586f * unit_noise(cell, seed, salt ^ 0x3c6ef372u);
    const float x = lx * c - ly * s + shift;
    const float y = ly * c + lx * s + shift;
    const float t = clampf(fabsf(x - cosf(phase + y * 1.57f) * waviness) / width, 0.0f, 1.0f);
    return (1.0f - t * t * (3.0f - 2.0f * t)) * clampf(y * 0.5f + 0.5f, 0.0f, 1.0f);
}

SG_INLINE float wave_octave(const Pool& pool, V3 p, uint32_t seed, uint32_t settings) {
    const V3 q = evolution_basis(p);
    const V3 f = v3(fract(q.x), fract(q.y), fract(q.z));
    const V3 u = v3(fade(f.x), fade(f.y), fade(f.z));
    const I3 cell = floor3(q);
    const float wave_frequency = pool.f(settings + 22u);
    const float frequency_variation = pool.f(settings + 23u);
    const float wave_angle = pool.f(settings + 24u);
    const float angle_variation = pool.f(settings + 25u);
    float phase = pool.f(settings + 26u);
    phase -= round_even(phase);
    const float base = radians(wave_angle - 360.0f * round_even(wave_angle / 360.0f));
    float sum = 0.0f;
    float squares = 0.0f;
    for (int k = 0; k < 2; ++k) {
        for (int j = 0; j < 2; ++j) {
            for (int i = 0; i < 2; ++i) {
                const I3 corner = add(cell, i3(i, j, k));
                float ox = 0.0f;
                float oy = 0.0f;
                evolution_origin(to_v3(corner), ox, oy);
                const float angle =
                    base + (2.0f * unit_noise(corner, seed, 0x5bd1e995u) - 1.0f) * 3.141592653589793f * angle_variation;
                const float frequency = wave_frequency * (1.0f - frequency_variation * unit_noise(corner, seed, 0x27d4eb2fu));
                const float along = (p.x - ox) * cosf(angle) + (p.y - oy) * sinf(angle);
                const float weight = (i != 0 ? u.x : 1.0f - u.x) * (j != 0 ? u.y : 1.0f - u.y) * (k != 0 ? u.z : 1.0f - u.z);
                sum += weight * sinf(6.283185307179586f * (frequency * along + unit_noise(corner, seed, 0x165667b1u) + phase));
                squares += weight * weight;
            }
        }
    }
    return sum / sqrtf(squares);
}

// Scratches (13), Paper (14), Stone (15) and Wave (16).
SG_INLINE float textured_noise(const Pool& pool, V3 p, uint32_t seed, uint32_t settings, int family, int octaves,
                               float roughness) {
    // The CPU cutoff is 1073741823/1024; its first excluded f32 value is 1048576.
    if (fmaxf(fabsf(p.x), fmaxf(fabsf(p.y), fabsf(p.z))) >= 1048576.0f) {
        return 0.0f;
    }
    float amplitude = 1.0f;
    float factor = 1.0f;
    float total = 0.0f;
    float weight = 0.0f;
    float slope_x = 0.0f;
    float slope_y = 0.0f;
    for (int octave = 0; octave < octaves; ++octave) {
        if (family == 13) {
            float qx = p.x * factor;
            float qy = p.y * factor;
            float width = 2.0f * pool.f(settings + 18u);
            for (int layer = 0; layer < 8; ++layer) {
                const uint32_t salt = 0x2c1b3c6du * uint32_t(layer + 1) ^ 0x297a2d39u * uint32_t(octave + 1);
                const float lx = fract(qx) * 2.0f - 1.0f;
                const float ly = fract(qy) * 2.0f - 1.0f;
                const int cx = cell_of(qx);
                const int cy = cell_of(qy);
                const float t = p.z * factor + 0.6180339887498949f * float(layer) + 0.3819660112501051f * float(octave);
                float blend = sinf(1.5707963267948966f * fract(t));
                blend *= blend;
                const int tz = cell_of(t);
                float value = scratch_cell(pool, lx, ly, i3(cx, cy, tz), salt, seed, width, settings);
                value = fmaxf(blend * value, (1.0f - blend) * scratch_cell(pool, lx, ly, i3(cx, cy, tz - 1), salt, seed, width, settings));
                total = fmaxf(total, amplitude * value);
                const float nx = qx + 0.7f * qy - 12.31f;
                const float ny = -0.7f * qx + qy - 12.31f;
                qx = nx;
                qy = ny;
                width *= sqrtf(1.49f);
            }
        } else if (family == 14) {
            const V3 g = gradient_sample(scale(p, factor), seed);
            slope_x += amplitude * clampf(g.y * 0.5f + 0.5f, 0.0f, 1.0f);
            slope_y += amplitude * clampf(g.z * 0.5f + 0.5f, 0.0f, 1.0f);
        } else if (family == 15) {
            const V3 g = gradient_sample(scale(p, factor), seed);
            slope_x += amplitude * g.y;
            slope_y += amplitude * g.z;
        } else {
            total += amplitude * wave_octave(pool, scale(p, factor), seed, settings);
        }
        weight += amplitude;
        amplitude *= family == 14 ? 0.6f + 0.4f * roughness : roughness;
        factor *= 2.0f;
    }
    if (family == 13) {
        return 2.0f * total - 1.0f;
    }
    if (family == 14) {
        return sqrtf(2.0f) * sqrtf(slope_x * slope_x + slope_y * slope_y) / weight - 1.0f;
    }
    if (family == 15) {
        const float distortion = pool.f(settings + 21u);
        p.x += slope_x * distortion;
        p.y += slope_y * distortion;
        total = 0.0f;
        amplitude = 1.0f;
        factor = 1.0f;
        for (int octave = 0; octave < octaves; ++octave) {
            total += amplitude * gradient_sample(scale(p, factor), seed).x;
            amplitude *= roughness;
            factor *= 2.0f;
        }
    }
    return clampf(total / weight, -1.0f, 1.0f);
}

// The family signal before Contrast and Remap.
SG_INLINE float raw_signal(const Pool& pool, uint32_t o, V3 p, uint32_t seed, float w) {
    const float frequency = pool.f(o);
    const int family = int(pool.f(o + 4u));
    const int octaves = int(pool.f(o + 5u));
    const float roughness = pool.f(o + 6u);
    const bool use_w = pool.f(o + 7u) != 0.0f;
    const uint32_t settings = o + kSettings;
    V3 base = v3(p.x * frequency - pool.f(o + 1u), p.y * frequency - pool.f(o + 2u), p.z * frequency);
    base.z += use_w ? w : 0.0f;
    if (family == 7) {
        return cellular_noise(pool, base, seed, settings);
    }
    if (family >= 13) {
        return textured_noise(pool, base, seed, settings, family, octaves, roughness);
    }
    if (family >= 9) {
        return extended_noise(pool, base, seed, settings, family);
    }
    float amplitude = 1.0f;
    float factor = 1.0f;
    float total = 0.0f;
    float weight = 0.0f;
    for (int octave = 0; octave < octaves; ++octave) {
        const V3 q = scale(base, factor);
        float v = family == 3 || family == 8 ? kernel_noise(pool, q, seed, settings, family == 8)
                : family == 2              ? simplex_noise(q, seed)
                                           : lattice_noise(q, seed, family == 1);
        if (family == 4) {
            v = fabsf(v);
        }
        if (family == 5) {
            v = 1.0f - fabsf(v);
        }
        total += v * amplitude;
        weight += amplitude;
        amplitude *= roughness;
        factor *= 2.0f;
    }
    float value = weight > 0.0f ? total / weight : 0.0f;
    if (family == 4 || family == 5) {
        value = 2.0f * value - 1.0f;
    }
    return value;
}

// The bracketed cubic inversion of evaluate_spline_profile over `count` six-float knots.
SG_INLINE float spline_profile(const Pool& pool, uint32_t first, uint32_t count, float position) {
    const uint32_t last = first + (count - 1u) * 6u;
    float x = clampf(position, 0.0f, 1.0f);
    if (x <= pool.f(first)) {
        return pool.f(first + 1u);
    }
    if (x >= pool.f(last)) {
        return pool.f(last + 1u);
    }
    uint32_t end = first + 6u;
    while (end < last && pool.f(end) < x) {
        end += 6u;
    }
    const uint32_t start = end - 6u;
    const float span = pool.f(end) - pool.f(start);
    x = (x - pool.f(start)) / span;
    float t = x;
    const float out_x = pool.f(start + 4u);
    const float in_x = pool.f(end + 2u);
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
    const float a = pool.f(start + 1u);
    const float d = pool.f(end + 1u);
    return u * u * u * a + 3.0f * u * u * t * (a + pool.f(start + 5u)) + 3.0f * u * t * t * (d + pool.f(end + 3u)) +
           t * t * t * d;
}

// One Procedural Noise sample in -1..1 at noise-domain point `p` (object units), with
// Evolution `w` and the record's seed offset by `axis` (Vector2D/Vector3D outputs).
SG_INLINE float sample(const Pool& pool, uint32_t o, V3 p, float w, uint32_t axis) {
    const float a = pool.f(o + 12u);
    const float b = pool.f(o + 13u);
    const float c = pool.f(o + 14u);
    const float d = pool.f(o + 15u);
    const V3 q = v3(a * p.x + c * p.y, b * p.x + d * p.y, p.z);
    const uint32_t seed = (uint32_t(pool.f(o + 8u)) | uint32_t(pool.f(o + 9u)) << 16u) + axis * 0x9e3779b9u;
    const float value = clampf(raw_signal(pool, o, q, seed, w) * pool.f(o + 3u), -1.0f, 1.0f);
    const uint32_t count = uint32_t(pool.f(o + 10u));
    if (count == 0u) {
        return value;
    }
    return clampf(spline_profile(pool, o + kKnots, count, (value + 1.0f) * 0.5f), -1.0f, 1.0f);
}

}  // namespace vecto::core::shader::noise_volume
