#pragma once

// Brick Texture for the shader program interpreters (docs/features/shader-graph.md 5.5,
// SG_OP_BRICK): Cycles' svm_brick, including its integer brick noise for the per-brick tint.
// The C++/CUDA twin of sgBrick in src/renderer/gltf/shader_program.glsl; keep both in step.
// Header-only and device-compatible.
//
// Departures from Cycles, only for values Blender's own ranges never produce: Brick Width and
// Row Height below 1e-6 read as 1e-6, frequencies below 1 read as 1, and brick and row
// numbers are limited to +-1e9 before the integer conversion (Cycles' conversion is undefined
// there).

#if !defined(SG_INLINE)
#if defined(__CUDACC__)
#define SG_INLINE __device__ __forceinline__
#else
#define SG_INLINE inline
#endif
#endif

#include <math.h>
#include <stdint.h>

namespace vecto::core::shader::brick {

// Cycles' brick_noise: fast integer noise, 0..1.
SG_INLINE float noise(uint32_t n) {
    n = (n + 1013u) & 0x7fffffffu;
    n = (n >> 13u) ^ n;
    const uint32_t nn = (n * (n * n * 60493u + 19990303u) + 1376312589u) & 0x7fffffffu;
    return 0.5f * (float(nn) / 1073741824.0f);
}

SG_INLINE int floor_to_int(float v) {
    const float f = floorf(v);
    return int(f < -1.0e9f ? -1.0e9f : (f > 1.0e9f ? 1.0e9f : f));
}

struct Result {
    float tint = 0.0f;
    float mortar = 0.0f;
};

// p: the scaled coordinate (Vector x Scale). Returns the brick's tint (0..1, before mixing
// Color1 toward Color2) and the mortar weight (1 in the mortar).
SG_INLINE Result sample(float px, float py, float mortar_size, float mortar_smooth, float bias,
                        float brick_width, float row_height, float offset_amount,
                        float offset_frequency_value, float squash_amount,
                        float squash_frequency_value) {
    brick_width = fmaxf(brick_width, 1.0e-6f);
    row_height = fmaxf(row_height, 1.0e-6f);
    const int offset_frequency = floor_to_int(fmaxf(offset_frequency_value, 1.0f));
    const int squash_frequency = floor_to_int(fmaxf(squash_frequency_value, 1.0f));

    const int rownum = floor_to_int(py / row_height);
    const int row = rownum < 0 ? -rownum : rownum;
    // Cycles: rownum % frequency is nonzero, whatever the sign of rownum.
    brick_width *= (row % squash_frequency) != 0 ? 1.0f : squash_amount;
    brick_width = fmaxf(brick_width, 1.0e-6f);
    const float offset = (row % offset_frequency) != 0 ? 0.0f : brick_width * offset_amount;

    const int bricknum = floor_to_int((px + offset) / brick_width);
    const float x = (px + offset) - brick_width * float(bricknum);
    const float y = py - row_height * float(rownum);

    const uint32_t seed = (uint32_t(rownum) << 16u) + (uint32_t(bricknum) & 0xffffu);
    float tint = noise(seed) + bias;
    tint = tint < 0.0f ? 0.0f : (tint > 1.0f ? 1.0f : tint);

    float min_dist = fminf(fminf(x, y), fminf(brick_width - x, row_height - y));
    float mortar = 0.0f;
    if (min_dist >= mortar_size) {
        mortar = 0.0f;
    } else if (mortar_smooth == 0.0f) {
        mortar = 1.0f;
    } else {
        min_dist = 1.0f - min_dist / mortar_size;
        if (min_dist < mortar_smooth) {
            const float t = min_dist / mortar_smooth;
            const float tt = t * t;
            mortar = 3.0f * tt - 2.0f * tt * t;
        } else {
            mortar = 1.0f;
        }
    }
    Result result;
    result.tint = tint;
    result.mortar = mortar;
    return result;
}

}  // namespace vecto::core::shader::brick
