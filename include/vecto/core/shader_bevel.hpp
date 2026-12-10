#pragma once

// The Bevel node's rounded-edge normal (docs/features/shader-graph.md 5.4, SG_OP_BEVEL): Cycles'
// svm_bevel (intern/cycles/kernel/svm/bevel.h), independent of any renderer. A host supplies the
// probe rays (`Probe`) and the random numbers (`Random`); the path tracer traces against the
// shaded object's own triangles (src/solid/render/shader_bevel_probe.hpp). Header-only and
// device-compatible: included by shader_interpreter.hpp, so CUDA compiles it into the kernels.

#include <math.h>
#include <stdint.h>

#if defined(__CUDACC__)
#define SG_BEVEL_INLINE __device__ __forceinline__
#else
#define SG_BEVEL_INLINE inline
#endif

namespace vecto::core::shader::bevel {

// The most hits one probe ray keeps (Cycles LOCAL_MAX_HITS); more are a uniform random subset.
inline constexpr uint32_t kMaxHits = 4u;
inline constexpr uint32_t kMinSamples = 2u;
inline constexpr uint32_t kMaxSamples = 16u;

struct Vec {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

SG_BEVEL_INLINE Vec vec(float x, float y, float z) {
    Vec v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}
SG_BEVEL_INLINE Vec add(Vec a, Vec b) {
    return vec(a.x + b.x, a.y + b.y, a.z + b.z);
}
SG_BEVEL_INLINE Vec sub(Vec a, Vec b) {
    return vec(a.x - b.x, a.y - b.y, a.z - b.z);
}
SG_BEVEL_INLINE Vec scale(Vec a, float s) {
    return vec(a.x * s, a.y * s, a.z * s);
}
SG_BEVEL_INLINE float dot(Vec a, Vec b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
SG_BEVEL_INLINE Vec cross(Vec a, Vec b) {
    return vec(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
SG_BEVEL_INLINE float length(Vec a) {
    return sqrtf(dot(a, a));
}
// Zero for a zero vector (Cycles safe_normalize).
SG_BEVEL_INLINE Vec safe_normalize(Vec a) {
    const float l = length(a);
    return l > 0.0f ? scale(a, 1.0f / l) : vec(0.0f, 0.0f, 0.0f);
}

// Cycles make_orthonormals: a tangent frame around a unit normal.
SG_BEVEL_INLINE void orthonormals(Vec n, Vec& t, Vec& b) {
    if (n.x != n.y || n.x != n.z) {
        t = vec(n.z - n.y, n.x - n.z, n.y - n.x);
    } else {
        t = vec(n.z - n.y, n.x + n.z, -n.y - n.x);
    }
    t = safe_normalize(t);
    b = cross(n, t);
}

// The cubic BSSRDF profile Cycles reuses for Bevel (bssrdf_cubic_eval, sharpness 0), radius Rm.
SG_BEVEL_INLINE float cubic_eval(float radius, float r) {
    if (r >= radius) {
        return 0.0f;
    }
    const float radius5 = radius * radius * radius * radius * radius;
    const float f = radius - r;
    return 10.0f * f * f * f / (radius5 * 3.14159265358979f);
}

// Inverse of the cubic profile's radial CDF (bssrdf_cubic_quintic_root_find), Newton-Raphson.
SG_BEVEL_INLINE float quintic_root(float xi) {
    float x = 0.25f;
    for (int i = 0; i < 10; ++i) {
        const float x2 = x * x;
        const float x3 = x2 * x;
        const float nx = 1.0f - x;
        const float f = 10.0f * x2 - 20.0f * x3 + 15.0f * x2 * x2 - 4.0f * x2 * x3 - xi;
        const float derivative = 20.0f * (x * nx) * (nx * nx);
        if (fabsf(f) < 1e-6f || derivative == 0.0f) {
            break;
        }
        x = x - f / derivative;
        x = x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
    }
    return x;
}

// svm_bevel_cubic_sample: a disk radius and the probe's half height (h^2 + r^2 = Rm^2).
SG_BEVEL_INLINE void cubic_sample(float radius, float xi, float& r, float& h) {
    r = quintic_root(xi) * radius;
    const float squared = radius * radius - r * r;
    h = squared > 0.0f ? sqrtf(squared) : 0.0f;
}

// One surface point a probe ray met on the shaded object, in World: the point, its geometric
// normal (unit) and its shading normal (unit; the geometric one on flat-shaded faces).
struct Hit {
    Vec position;
    Vec geometric;
    Vec normal;
};

// What a probe ray found: up to kMaxHits hits and how many there were in all.
struct Hits {
    Hit hit[kMaxHits];
    uint32_t total = 0;
};

// Cycles' lcg_step_uint, for the random subset of hits a probe keeps.
SG_BEVEL_INLINE uint32_t lcg_step(uint32_t& state) {
    state = 1103515245u * state + 12345u;
    return state;
}

// Adds one hit to `hits` as Cycles' local intersection does past kMaxHits: a uniform random
// subset (reservoir sampling).
SG_BEVEL_INLINE void keep_hit(Hits& hits, const Hit& hit, uint32_t& lcg) {
    const uint32_t index = hits.total++;
    if (index < kMaxHits) {
        hits.hit[index] = hit;
        return;
    }
    const uint32_t slot = lcg_step(lcg) % hits.total;
    if (slot < kMaxHits) {
        hits.hit[slot] = hit;
    }
}

// The rounded-edge normal at World point `p` with geometric normal `ng` and shading normal `n`
// (all unit, World), for a disk of `radius` (World units) and `samples` probe rays. `random(i,
// u, v)` gives sample i's two numbers in [0, 1); `probe(origin, direction, limit, lcg, hits)`
// collects every point of the shaded object along origin + t * direction, 0 <= t <= limit
// (direction is unit). Returns `n` when nothing was found.
template <class Probe, class Random>
SG_BEVEL_INLINE Vec rounded_normal(const Probe& probe, const Random& random, Vec p, Vec ng, Vec n, float radius,
                                   uint32_t samples, uint32_t lcg) {
    if (!(radius > 0.0f) || samples == 0u) {
        return n;
    }
    samples = samples > kMaxSamples ? kMaxSamples : samples;
    Vec sum = vec(0.0f, 0.0f, 0.0f);
    for (uint32_t sample = 0; sample < samples; ++sample) {
        float disk_u = 0.0f;
        float disk_v = 0.0f;
        random(sample, disk_u, disk_v);
        // A random axis of the local frame: the normal half the time, each tangent a quarter.
        Vec disk_n = ng;
        Vec disk_t;
        Vec disk_b;
        orthonormals(disk_n, disk_t, disk_b);
        float pick_n = 0.5f;
        float pick_t = 0.25f;
        float pick_b = 0.25f;
        if (disk_u < 0.5f) {
            disk_u *= 2.0f;
        } else if (disk_u < 0.75f) {
            const Vec swap = disk_n;
            disk_n = disk_t;
            disk_t = swap;
            pick_n = 0.25f;
            pick_t = 0.5f;
            disk_u = (disk_u - 0.5f) * 4.0f;
        } else {
            const Vec swap = disk_n;
            disk_n = disk_b;
            disk_b = swap;
            pick_n = 0.25f;
            pick_b = 0.5f;
            disk_u = (disk_u - 0.75f) * 4.0f;
        }
        const float phi = 6.28318530717959f * disk_u;
        float disk_r = 0.0f;
        float disk_height = 0.0f;
        cubic_sample(radius, disk_v, disk_r, disk_height);
        const Vec disk_p = add(scale(disk_t, disk_r * cosf(phi)), scale(disk_b, disk_r * sinf(phi)));
        // A ray down the picked axis through the disk point, as long as the sphere is deep there.
        const Vec origin = add(add(p, scale(disk_n, disk_height)), disk_p);
        Hits hits;
        probe(origin, scale(disk_n, -1.0f), 2.0f * disk_height, lcg, hits);
        const uint32_t kept = hits.total < kMaxHits ? hits.total : kMaxHits;
        const float disk_pdf = cubic_eval(radius, disk_r);
        if (!(disk_pdf > 0.0f)) {
            continue;
        }
        for (uint32_t k = 0; k < kept; ++k) {
            const Hit& hit = hits.hit[k];
            // Multiple importance sampling of the three axes, power heuristic (pdf_N cancels).
            const float pdf_n = pick_n * fabsf(dot(disk_n, hit.geometric));
            const float pdf_t = pick_t * fabsf(dot(disk_t, hit.geometric));
            const float pdf_b = pick_b * fabsf(dot(disk_b, hit.geometric));
            const float denominator = pdf_n * pdf_n + pdf_t * pdf_t + pdf_b * pdf_b;
            if (!(denominator > 0.0f)) {
                continue;
            }
            float weight = pdf_n / denominator;
            if (hits.total > kMaxHits) {
                weight *= float(hits.total) / float(kMaxHits);
            }
            const float r = length(sub(hit.position, p));
            weight *= cubic_eval(radius, r) / disk_pdf;
            sum = add(sum, scale(hit.normal, weight));
        }
    }
    const Vec result = safe_normalize(sum);
    return dot(result, result) > 0.0f ? result : n;
}

}  // namespace vecto::core::shader::bevel

#undef SG_BEVEL_INLINE
