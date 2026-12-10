#pragma once
#include <cstdint>

namespace vecto::renderer {
// Disposable overlay semantics. No property values, text or geometry ownership.
enum class ParameterHandleSymbol : std::uint8_t {
  none, radius, width, height, rounding, count, rotation,
  spacing_x, spacing_y, axes_xy, count_x, count_y, size_xy, light, anchor
};
inline constexpr double kParameterHandleRadius = 11.0;
inline constexpr double kParameterHandleHitRadius = 12.0;
} // namespace vecto::renderer
