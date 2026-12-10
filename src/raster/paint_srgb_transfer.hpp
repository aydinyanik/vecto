#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

// sRGB transfer through interpolated tables, for paint kernels that convert
// every covered pixel: pow() would dominate large brushes.
namespace vecto::core::paint_transfer {

inline constexpr int kSteps = 4096;

struct Tables {
  std::array<float, kSteps + 2> encode{}, decode{};

  Tables() {
    for (int i = 0; i <= kSteps + 1; ++i) {
      const double v = std::min(1.0, double(i) / kSteps);
      encode[std::size_t(i)] = float(v <= .0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - .055);
      decode[std::size_t(i)] = float(v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4));
    }
  }
};

inline const Tables& tables() {
  static const Tables table;
  return table;
}

inline float lookup(const std::array<float, kSteps + 2>& table, float v) noexcept {
  const float f = std::clamp(v, 0.F, 1.F) * kSteps;
  const auto i = static_cast<std::size_t>(f);
  return table[i] + (table[i + 1] - table[i]) * (f - float(i));
}

// Linear light to the sRGB encoding and back; inputs clamp to 0..1.
inline float srgb_encode(float v) noexcept { return lookup(tables().encode, v); }
inline float srgb_decode(float v) noexcept { return lookup(tables().decode, v); }

}  // namespace vecto::core::paint_transfer
