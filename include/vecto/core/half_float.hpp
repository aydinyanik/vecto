#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>

namespace vecto::core {
// The binary16 quiet NaN a defective decoded pixel stores in every channel.
inline constexpr std::uint16_t kHalfNaN = 0x7e00U;
// IEEE 754 binary16 conversion. Non-finite floats become zero; magnitudes above
// the largest finite half clamp to it, so stored pixels stay finite.
[[nodiscard]] inline float half_to_float(std::uint16_t value) noexcept {
  const std::uint32_t sign = std::uint32_t(value & 0x8000U) << 16;
  std::uint32_t exponent = (value >> 10) & 0x1fU, mantissa = value & 0x3ffU;
  std::uint32_t bits{};
  if (exponent == 0) {
    if (mantissa == 0) bits = sign;
    else {
      exponent = 127 - 15 + 1;
      while ((mantissa & 0x400U) == 0) { mantissa <<= 1; --exponent; }
      bits = sign | (exponent << 23) | ((mantissa & 0x3ffU) << 13);
    }
  } else if (exponent == 31) bits = sign | 0x7f800000U | (mantissa << 13);
  else bits = sign | ((exponent + 127 - 15) << 23) | (mantissa << 13);
  return std::bit_cast<float>(bits);
}

[[nodiscard]] inline std::uint16_t float_to_half(float value) noexcept {
  if (!std::isfinite(value)) value = 0.F;
  const std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
  const std::uint16_t sign = static_cast<std::uint16_t>((bits >> 16) & 0x8000U);
  const int exponent = int((bits >> 23) & 0xffU) - 127 + 15;
  std::uint32_t mantissa = bits & 0x7fffffU;
  if (exponent >= 31) return static_cast<std::uint16_t>(sign | 0x7bffU);  // clamp to max finite
  if (exponent <= 0) {
    if (exponent < -10) return sign;
    mantissa |= 0x800000U;
    const int shift = 14 - exponent;
    std::uint32_t half = mantissa >> shift;
    if ((mantissa >> (shift - 1)) & 1U) ++half;
    return static_cast<std::uint16_t>(sign | half);
  }
  std::uint32_t half = (std::uint32_t(exponent) << 10) | (mantissa >> 13);
  if (mantissa & 0x1000U) ++half;  // round half up; carry into exponent is valid
  return static_cast<std::uint16_t>(sign | std::min<std::uint32_t>(half, 0x7bffU));
}

// 16-bit unorm channels to halves and back (clamped to 0..1, NaN to 0), by
// table: GPU wet mixing converts every pixel it uploads or reads back.
[[nodiscard]] inline std::uint16_t unorm16_to_half(std::uint16_t value) noexcept {
  static const auto table = [] {
    std::array<std::uint16_t, 65536> out{};
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = float_to_half(float(i) / 65535.F);
    return out;
  }();
  return table[value];
}
[[nodiscard]] inline std::uint16_t half_to_unorm16(std::uint16_t value) noexcept {
  static const auto table = [] {
    std::array<std::uint16_t, 65536> out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
      const float v = half_to_float(static_cast<std::uint16_t>(i));
      out[i] = v > 0.F ? static_cast<std::uint16_t>(std::min(v, 1.F) * 65535.F + .5F) : 0;
    }
    return out;
  }();
  return table[value];
}
}  // namespace vecto::core
