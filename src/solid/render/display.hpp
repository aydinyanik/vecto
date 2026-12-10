#pragma once
// The traced layer handed to the canvas: linear-light, premultiplied RGBA in Vecto's
// working space (linear Rec.709/sRGB primaries, see renderer/skia_working_color.hpp),
// stored as IEEE half floats. No tone mapping or transfer function: the presenter's
// display transform owns that. Coverage alpha is the fraction of camera samples that
// hit a surface; missed camera rays contribute zero colour and zero alpha.
#include "scene.hpp"
#include <cstdint>
#include <cstring>

#if defined(__CUDACC__)
#define SOLID_DISPLAY_FN __device__ inline
#else
#define SOLID_DISPLAY_FN inline
#endif

namespace vecto::solid {
// RGBA half floats; matches VK_FORMAT_R16G16B16A16_SFLOAT and kRGBA_F16_SkColorType.
struct DisplayPixel {
  std::uint16_t r{}, g{}, b{}, a{};
  friend bool operator==(DisplayPixel, DisplayPixel) = default;
};
static_assert(sizeof(DisplayPixel)==8);

// Round-to-nearest-even float -> IEEE binary16, identical on CPU and GPU. Values
// beyond the half range saturate to the largest finite half; NaN becomes zero.
SOLID_DISPLAY_FN std::uint16_t half_bits(float value) {
  std::uint32_t bits;
  std::memcpy(&bits,&value,sizeof(bits));
  const std::uint32_t sign=(bits>>16)&0x8000u;
  const std::uint32_t magnitude=bits&0x7fffffffu;
  if (magnitude>0x7f800000u) return 0;                         // NaN
  if (magnitude>=0x477ff000u) return std::uint16_t(sign|0x7bffu); // >= 65520 rounds past the maximum
  if (magnitude<0x38800000u) {                                  // subnormal half or zero
    if (magnitude<0x33000000u) return std::uint16_t(sign);
    const std::uint32_t mantissa=(magnitude&0x7fffffu)|0x800000u;
    const unsigned shift=126u-(magnitude>>23);
    const std::uint32_t half=mantissa>>shift;
    const std::uint32_t rest=mantissa&((1u<<shift)-1u), middle=1u<<(shift-1u);
    return std::uint16_t(sign|(half+(rest>middle || (rest==middle && (half&1u)))));
  }
  const std::uint32_t rebased=magnitude-0x38000000u;
  const std::uint32_t half=rebased>>13, rest=rebased&0x1fffu;
  return std::uint16_t(sign|(half+(rest>0x1000u || (rest==0x1000u && (half&1u)))));
}
SOLID_DISPLAY_FN float half_float(std::uint16_t bits) {
  const std::uint32_t sign=std::uint32_t(bits&0x8000u)<<16;
  const std::uint32_t exponent=(bits>>10)&0x1fu, mantissa=bits&0x3ffu;
  std::uint32_t result;
  if (!exponent) {
    if (!mantissa) result=sign;
    else {
      float value=float(mantissa)*(1.f/16777216.f);
      return sign ? -value : value;
    }
  } else if (exponent==31) result=sign|0x7f800000u|(mantissa<<13);
  else result=sign|((exponent+112u)<<23)|(mantissa<<13);
  float value;
  std::memcpy(&value,&result,sizeof(value));
  return value;
}
// The film sum of `samples` premultiplied samples in the rendering space.
SOLID_DISPLAY_FN DisplayPixel display_pixel(Pixel sum,unsigned samples,color::RgbMatrix to_rec709) {
  const auto* m=to_rec709.m;
  const float scale=samples ? 1.f/float(samples) : 0.f;
  return {half_bits((m[0]*sum.r+m[1]*sum.g+m[2]*sum.b)*scale),half_bits((m[3]*sum.r+m[4]*sum.g+m[5]*sum.b)*scale),
          half_bits((m[6]*sum.r+m[7]*sum.g+m[8]*sum.b)*scale),half_bits(sum.a*scale)};
}
} // namespace vecto::solid
#undef SOLID_DISPLAY_FN
