#pragma once

#include "vecto/core/color.hpp"

namespace vecto::core {

// Color exposure is a relative operation on authored Color, never a property or
// display transform. Call with the gesture's original color on every preview.
[[nodiscard]] inline std::optional<Color> exposed_color(Color start, double stops) noexcept {
  if (!valid_color(start) || !std::isfinite(stops)) return std::nullopt;
  // Neutral restores existing intent exactly, including incoming out-of-range
  // colors. Range validation applies to newly computed exposure results.
  if (stops == 0.0) return start;
  auto linear = color_in_space(start, ColorSpace::linear_srgb);
  const double scale = std::exp2(stops);
  if (!valid_color(linear) || !std::isfinite(scale)) return std::nullopt;
  linear.red *= scale; linear.green *= scale; linear.blue *= scale;
  constexpr double maximum = 65504.0; // Largest finite RGBA F16 working value.
  if (!valid_color(linear) || std::max({std::abs(linear.red), std::abs(linear.green),
                                      std::abs(linear.blue)}) > maximum)
    return std::nullopt;
  auto result = color_in_space(linear, start.space);
  return valid_color(result) ? std::optional{result} : std::nullopt;
}

} // namespace vecto::core
