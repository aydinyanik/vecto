#pragma once
#include <bit>
#include <cmath>
#include <cstdint>

// Four-lane float vectors for the Paint Layer CPU kernels: SSE2 on x86-64 (the
// build's baseline), NEON on ARM64, scalar elsewhere. Every lane multiplies and
// adds separately, in the order the scalar code does, so results match it.
// min, max and clamp follow std::min, std::max and std::clamp exactly (which
// operand wins a tie), not the instructions' own conventions.
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define VECTO_PAINT_SSE2 1
#elif defined(_M_ARM64) && !defined(__clang__)
#include <arm64_neon.h>
#define VECTO_PAINT_NEON 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define VECTO_PAINT_NEON 1
#endif

namespace vecto::core::paint_simd {

struct Float4 final {
#if defined(VECTO_PAINT_SSE2)
  __m128 v;
#elif defined(VECTO_PAINT_NEON)
  float32x4_t v;
#else
  float v[4];
#endif
};

// A lane mask from a comparison.
struct Mask4 final {
#if defined(VECTO_PAINT_SSE2)
  __m128 v;
#elif defined(VECTO_PAINT_NEON)
  uint32x4_t v;
#else
  bool v[4];
#endif
};

inline Float4 splat(float value) noexcept {
#if defined(VECTO_PAINT_SSE2)
  return {_mm_set1_ps(value)};
#elif defined(VECTO_PAINT_NEON)
  return {vdupq_n_f32(value)};
#else
  return {{value, value, value, value}};
#endif
}

inline Float4 load(const float* p) noexcept {
#if defined(VECTO_PAINT_SSE2)
  return {_mm_loadu_ps(p)};
#elif defined(VECTO_PAINT_NEON)
  return {vld1q_f32(p)};
#else
  return {{p[0], p[1], p[2], p[3]}};
#endif
}

// Lanes from scalars, built in registers: four scalar stores then a vector load
// would stall on store forwarding.
inline Float4 set(float a, float b, float c, float d) noexcept {
#if defined(VECTO_PAINT_SSE2)
  return {_mm_setr_ps(a, b, c, d)};
#elif defined(VECTO_PAINT_NEON)
  const float values[4] = {a, b, c, d};
  return {vld1q_f32(values)};
#else
  return {{a, b, c, d}};
#endif
}

// Four 16-bit channels widened to floats.
inline Float4 load_u16(const std::uint16_t* p) noexcept {
#if defined(VECTO_PAINT_SSE2)
  const __m128i raw = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p));
  return {_mm_cvtepi32_ps(_mm_unpacklo_epi16(raw, _mm_setzero_si128()))};
#elif defined(VECTO_PAINT_NEON)
  return {vcvtq_f32_u32(vmovl_u16(vld1_u16(p)))};
#else
  return {{float(p[0]), float(p[1]), float(p[2]), float(p[3])}};
#endif
}

inline void store(float* out, Float4 a) noexcept {
#if defined(VECTO_PAINT_SSE2)
  _mm_storeu_ps(out, a.v);
#elif defined(VECTO_PAINT_NEON)
  vst1q_f32(out, a.v);
#else
  for (int i = 0; i < 4; ++i) out[i] = a.v[i];
#endif
}

#if defined(VECTO_PAINT_SSE2)
#define VECTO_PAINT_LANES(sse, neon, scalar) return {sse(a.v, b.v)}
#elif defined(VECTO_PAINT_NEON)
#define VECTO_PAINT_LANES(sse, neon, scalar) return {neon(a.v, b.v)}
#else
#define VECTO_PAINT_LANES(sse, neon, scalar) \
  Float4 r; for (int i = 0; i < 4; ++i) r.v[i] = a.v[i] scalar b.v[i]; return r
#endif
inline Float4 operator+(Float4 a, Float4 b) noexcept { VECTO_PAINT_LANES(_mm_add_ps, vaddq_f32, +); }
inline Float4 operator-(Float4 a, Float4 b) noexcept { VECTO_PAINT_LANES(_mm_sub_ps, vsubq_f32, -); }
inline Float4 operator*(Float4 a, Float4 b) noexcept { VECTO_PAINT_LANES(_mm_mul_ps, vmulq_f32, *); }
inline Float4 operator/(Float4 a, Float4 b) noexcept { VECTO_PAINT_LANES(_mm_div_ps, vdivq_f32, /); }
#undef VECTO_PAINT_LANES

inline Float4 operator-(Float4 a) noexcept {
#if defined(VECTO_PAINT_SSE2)
  return {_mm_xor_ps(a.v, _mm_set1_ps(-0.F))};
#elif defined(VECTO_PAINT_NEON)
  return {vnegq_f32(a.v)};
#else
  return {{-a.v[0], -a.v[1], -a.v[2], -a.v[3]}};
#endif
}

inline Float4 sqrt(Float4 a) noexcept {
#if defined(VECTO_PAINT_SSE2)
  return {_mm_sqrt_ps(a.v)};
#elif defined(VECTO_PAINT_NEON)
  return {vsqrtq_f32(a.v)};
#else
  Float4 r;
  for (int i = 0; i < 4; ++i) r.v[i] = std::sqrt(a.v[i]);
  return r;
#endif
}

#if defined(VECTO_PAINT_SSE2)
#define VECTO_PAINT_COMPARE(sse, neon, scalar) return {sse(a.v, b.v)}
#elif defined(VECTO_PAINT_NEON)
#define VECTO_PAINT_COMPARE(sse, neon, scalar) return {neon(a.v, b.v)}
#else
#define VECTO_PAINT_COMPARE(sse, neon, scalar) \
  Mask4 r; for (int i = 0; i < 4; ++i) r.v[i] = a.v[i] scalar b.v[i]; return r
#endif
inline Mask4 operator<(Float4 a, Float4 b) noexcept { VECTO_PAINT_COMPARE(_mm_cmplt_ps, vcltq_f32, <); }
inline Mask4 operator<=(Float4 a, Float4 b) noexcept { VECTO_PAINT_COMPARE(_mm_cmple_ps, vcleq_f32, <=); }
inline Mask4 operator>(Float4 a, Float4 b) noexcept { VECTO_PAINT_COMPARE(_mm_cmpgt_ps, vcgtq_f32, >); }
inline Mask4 operator>=(Float4 a, Float4 b) noexcept { VECTO_PAINT_COMPARE(_mm_cmpge_ps, vcgeq_f32, >=); }
#undef VECTO_PAINT_COMPARE

inline Mask4 operator&(Mask4 a, Mask4 b) noexcept {
#if defined(VECTO_PAINT_SSE2)
  return {_mm_and_ps(a.v, b.v)};
#elif defined(VECTO_PAINT_NEON)
  return {vandq_u32(a.v, b.v)};
#else
  return {{a.v[0] && b.v[0], a.v[1] && b.v[1], a.v[2] && b.v[2], a.v[3] && b.v[3]}};
#endif
}

inline Mask4 operator~(Mask4 a) noexcept {
#if defined(VECTO_PAINT_SSE2)
  return {_mm_xor_ps(a.v, _mm_castsi128_ps(_mm_set1_epi32(-1)))};
#elif defined(VECTO_PAINT_NEON)
  return {vmvnq_u32(a.v)};
#else
  return {{!a.v[0], !a.v[1], !a.v[2], !a.v[3]}};
#endif
}

inline bool any(Mask4 a) noexcept {
#if defined(VECTO_PAINT_SSE2)
  return _mm_movemask_ps(a.v) != 0;
#elif defined(VECTO_PAINT_NEON)
  return vmaxvq_u32(a.v) != 0;
#else
  return a.v[0] || a.v[1] || a.v[2] || a.v[3];
#endif
}

// mask ? a : b, per lane.
inline Float4 select(Mask4 mask, Float4 a, Float4 b) noexcept {
#if defined(VECTO_PAINT_SSE2)
  return {_mm_or_ps(_mm_and_ps(mask.v, a.v), _mm_andnot_ps(mask.v, b.v))};
#elif defined(VECTO_PAINT_NEON)
  return {vbslq_f32(mask.v, a.v, b.v)};
#else
  Float4 r;
  for (int i = 0; i < 4; ++i) r.v[i] = mask.v[i] ? a.v[i] : b.v[i];
  return r;
#endif
}

// std::floor for |a| < 2^31, the range of the pixel and texel coordinates it
// serves; other lanes hold an unspecified value.
inline Float4 floor_small(Float4 a) noexcept {
#if defined(VECTO_PAINT_SSE2)
  const __m128 truncated = _mm_cvtepi32_ps(_mm_cvttps_epi32(a.v));
  return {_mm_sub_ps(truncated, _mm_and_ps(_mm_cmpgt_ps(truncated, a.v), _mm_set1_ps(1.F)))};
#elif defined(VECTO_PAINT_NEON)
  return {vrndmq_f32(a.v)};
#else
  Float4 r;
  for (int i = 0; i < 4; ++i) r.v[i] = std::floor(a.v[i]);
  return r;
#endif
}

inline Float4 min(Float4 a, Float4 b) noexcept { return select(b < a, b, a); }
inline Float4 max(Float4 a, Float4 b) noexcept { return select(a < b, b, a); }
inline Float4 clamp(Float4 v, Float4 low, Float4 high) noexcept {
  return select(v < low, low, select(high < v, high, v));
}

// How many leading values of p[0..count) are at least `threshold`.
inline std::int64_t count_at_least(const float* p, std::int64_t count, float threshold) noexcept {
  std::int64_t i = 0;
#if defined(VECTO_PAINT_SSE2)
  const __m128 limit = _mm_set1_ps(threshold);
  for (; i + 4 <= count; i += 4) {
    const int below = ~_mm_movemask_ps(_mm_cmpge_ps(_mm_loadu_ps(p + i), limit)) & 0xF;
    if (below) return i + std::countr_zero(unsigned(below));
  }
#elif defined(VECTO_PAINT_NEON)
  const float32x4_t limit = vdupq_n_f32(threshold);
  for (; i + 4 <= count; i += 4)
    if (vminvq_u32(vcgeq_f32(vld1q_f32(p + i), limit)) == 0) break;
#endif
  while (i < count && p[i] >= threshold) ++i;
  return i;
}

}  // namespace vecto::core::paint_simd
