#pragma once

// Flakes for the shader program interpreters (docs/features/shader-graph.md 5.4,
// SG_OP_FLAKES): metallic car-paint flakes as the cells of a jittered 3D Voronoi lattice.
// The C++/CUDA twin of sgFlakes in src/renderer/gltf/shader_program_flakes.glsl; keep both in
// step. Header-only and device-compatible.
//
// Each lattice cell holds one platelet, present with a probability chosen so that the
// covered share of the surface equals Coverage whatever the layer count. A present platelet
// tilts the surface normal by its own random direction, uniform over the cone of half-angle
// Spread around the normal. Up to three layers sit at different cell sizes and offsets; a
// layer shows where the layers in front of it leave the surface open. Neighbouring
// platelets blend over a thin soft edge (5 % of a cell), so Mask and the tilt never step.
//
// The result is in the surface's tangent frame (x and y of the unit tilted normal; z follows
// as sqrt(1 - x^2 - y^2)), so the compiler turns it into World with the shading frame and the
// platelets stay attached to the surface as the object moves.
//
// Prefiltering (the Filament viewport only): with `prefilter`, platelets smaller than the
// shading footprint fade toward their statistical mean (no tilt, Mask = Coverage), and the
// soft edge widens to the footprint, so the viewport does not shimmer. The path tracer runs
// without it: it resolves every platelet and converges by sampling (glints), as final
// quality should.

#if !defined(SG_INLINE)
#if defined(__CUDACC__)
#define SG_INLINE __device__ __forceinline__
#else
#define SG_INLINE inline
#endif
#endif

#include <math.h>
#include <stdint.h>

namespace vecto::core::shader::flakes {

constexpr int kMaximumLayers = 3;
// Cell jitter (share of a cell): below 1, so the nearest two feature points are always among
// the 27 neighbouring cells.
constexpr float kJitter = 0.9f;
// Soft edge between platelets, in cells.
constexpr float kEdge = 0.05f;

struct Result {
    float tilt_x = 0.0f;
    float tilt_y = 0.0f;
    float mask = 0.0f;
    float random = 0.0f;
};

// PCG output permutation (Jarzynski and Olano 2020): exact integers on every backend.
SG_INLINE uint32_t hash(uint32_t v) {
    const uint32_t state = v * 747796405u + 2891336453u;
    const uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

SG_INLINE float unit(uint32_t h) {
    return float(h >> 8u) * (1.0f / 16777216.0f);
}

// A cell's identity in layer `seed`.
SG_INLINE uint32_t cell_hash(int x, int y, int z, uint32_t seed) {
    return hash(uint32_t(x) ^ hash(uint32_t(y) ^ hash(uint32_t(z) ^ seed)));
}

// Independent unit values of one cell: stream 0 is presence, 1 and 2 the tilt, 3 Random.
SG_INLINE float stream(uint32_t cell, uint32_t index) {
    return unit(hash(cell + (index + 1u) * 0x9e3779b9u));
}

SG_INLINE float smooth_edge(float edge, float distance) {
    float t = distance / edge;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

// The unit tilted normal of a platelet in the tangent frame (z along the surface normal),
// uniform over the spherical cap of half-angle `spread` (radians).
SG_INLINE void tilt(uint32_t cell, float cos_spread, float& x, float& y, float& z) {
    const float cos_theta = 1.0f - stream(cell, 1u) * (1.0f - cos_spread);
    const float sin_theta = sqrtf(fmaxf(0.0f, 1.0f - cos_theta * cos_theta));
    const float phi = 6.28318530718f * stream(cell, 2u);
    x = sin_theta * cosf(phi);
    y = sin_theta * sinf(phi);
    z = cos_theta;
}

// Platelets at point (px, py, pz) (the Vector input) with shading footprint `footprint` (the
// same units). size: cell size (> 0); coverage 0..1; spread: degrees, 0..90; layers 1..3.
SG_INLINE Result sample(float px, float py, float pz, float footprint, float size, float coverage, float spread,
                        float layers_value, float seed_value, bool prefilter) {
    Result result;
    const float c = coverage < 0.0f ? 0.0f : (coverage > 1.0f ? 1.0f : coverage);
    const float s = spread < 0.0f ? 0.0f : (spread > 90.0f ? 90.0f : spread);
    const float cos_spread = cosf(s * 0.0174532925199f);
    float rounded = floorf(layers_value + 0.5f);
    rounded = rounded < 1.0f ? 1.0f : (rounded > float(kMaximumLayers) ? float(kMaximumLayers) : rounded);
    const int layers = int(rounded);
    const float seed_clamped = seed_value < 0.0f ? 0.0f : (seed_value > 4.0e9f ? 4.0e9f : seed_value);
    const uint32_t seed = uint32_t(floorf(seed_clamped + 0.5f));
    // Per-layer presence, so the layers together cover `coverage` of the surface.
    const float presence = c >= 1.0f ? 1.0f : 1.0f - powf(1.0f - c, 1.0f / float(layers));
    // Front to back: `open` is the share no layer in front covers.
    float open = 1.0f;
    float sum_x = 0.0f;
    float sum_y = 0.0f;
    float sum_z = 0.0f;
    float best = -1.0f;
    float cell_size = size > 1.0e-6f ? size : 1.0e-6f;
    for (int layer = 0; layer < layers; ++layer) {
        const uint32_t layer_seed = hash(seed ^ (uint32_t(layer + 1) * 0x68bc21ebu));
        const float offset = 0.37f * float(layer);
        const float qx = px / cell_size + offset;
        const float qy = py / cell_size + offset * 1.618f;
        const float qz = pz / cell_size + offset * 2.414f;
        const float bx = floorf(qx);
        const float by = floorf(qy);
        const float bz = floorf(qz);
        const float fx = qx - bx;
        const float fy = qy - by;
        const float fz = qz - bz;
        const int ix = int(bx);
        const int iy = int(by);
        const int iz = int(bz);
        // The nearest two feature points, relative to the point.
        float d1 = 1.0e30f;
        float d2 = 1.0e30f;
        float r1x = 0.0f, r1y = 0.0f, r1z = 0.0f;
        float r2x = 0.0f, r2y = 0.0f, r2z = 0.0f;
        uint32_t h1 = 0u;
        uint32_t h2 = 0u;
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const uint32_t h = cell_hash(ix + dx, iy + dy, iz + dz, layer_seed);
                    const uint32_t j = hash(h);
                    const float jx = (float(j & 1023u) + 0.5f) * (1.0f / 1024.0f);
                    const float jy = (float((j >> 10u) & 1023u) + 0.5f) * (1.0f / 1024.0f);
                    const float jz = (float((j >> 20u) & 1023u) + 0.5f) * (1.0f / 1024.0f);
                    const float rx = float(dx) + 0.5f + (jx - 0.5f) * kJitter - fx;
                    const float ry = float(dy) + 0.5f + (jy - 0.5f) * kJitter - fy;
                    const float rz = float(dz) + 0.5f + (jz - 0.5f) * kJitter - fz;
                    const float d = rx * rx + ry * ry + rz * rz;
                    if (d < d1) {
                        d2 = d1;
                        r2x = r1x;
                        r2y = r1y;
                        r2z = r1z;
                        h2 = h1;
                        d1 = d;
                        r1x = rx;
                        r1y = ry;
                        r1z = rz;
                        h1 = h;
                    } else if (d < d2) {
                        d2 = d;
                        r2x = rx;
                        r2y = ry;
                        r2z = rz;
                        h2 = h;
                    }
                }
            }
        }
        // Distance (cells) from the point to the border with the second cell.
        const float ux = r2x - r1x;
        const float uy = r2y - r1y;
        const float uz = r2z - r1z;
        const float u = sqrtf(ux * ux + uy * uy + uz * uz);
        const float border = u > 0.0f ? ((r1x + r2x) * ux + (r1y + r2y) * uy + (r1z + r2z) * uz) * 0.5f / u : 0.0f;
        const float relative = footprint > 0.0f ? footprint / cell_size : 0.0f;
        const float edge = prefilter && relative * 0.75f > kEdge ? relative * 0.75f : kEdge;
        const float inside = 0.5f + 0.5f * smooth_edge(edge, border);
        const float w1 = stream(h1, 0u) < presence ? inside : 0.0f;
        const float w2 = stream(h2, 0u) < presence ? 1.0f - inside : 0.0f;
        float x1 = 0.0f, y1 = 0.0f, z1 = 1.0f;
        float x2 = 0.0f, y2 = 0.0f, z2 = 1.0f;
        tilt(h1, cos_spread, x1, y1, z1);
        tilt(h2, cos_spread, x2, y2, z2);
        float mask = w1 + w2;
        float vx = w1 * x1 + w2 * x2;
        float vy = w1 * y1 + w2 * y2;
        float vz = w1 * z1 + w2 * z2;
        if (prefilter) {
            // Many platelets in the footprint: their mean is no tilt at the presence rate.
            const float fade = smooth_edge(1.0f, (relative - 0.3f) / 0.7f);
            mask += (presence - mask) * fade;
            vx -= vx * fade;
            vy -= vy * fade;
            vz += (presence - vz) * fade;
        }
        const float front = open * (w1 >= w2 ? w1 : w2);
        if (front > best) {
            best = front;
            result.random = stream(w1 >= w2 ? h1 : h2, 3u);
        }
        sum_x += open * vx;
        sum_y += open * vy;
        sum_z += open * vz;
        open *= 1.0f - mask;
    }
    sum_z += open;
    const float length = sqrtf(sum_x * sum_x + sum_y * sum_y + sum_z * sum_z);
    if (length > 0.0f) {
        result.tilt_x = sum_x / length;
        result.tilt_y = sum_y / length;
    }
    result.mask = 1.0f - open;
    return result;
}

}  // namespace vecto::core::shader::flakes
