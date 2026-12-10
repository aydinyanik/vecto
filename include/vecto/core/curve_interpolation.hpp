#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

// How a curve passes through its anchors (docs/features/deformers.md, Interpolate).
// Keep leaves the curve's own Bézier handles. The curve modes rebuild every handle
// from the anchors alone, spaced by the distance between anchors: Smooth is a
// centripetal Catmull-Rom spline, Natural Cubic the C2 spline with straight ends,
// Monotone Cubic never overshoots an anchor along either axis, and Akima stays
// calm across sudden changes. B-Spline approximates the anchors as control points,
// and Step joins them with a horizontal then a vertical edge.
enum class CurveInterpolation : std::uint8_t {
  keep,
  linear,
  smooth,
  natural_cubic,
  monotone,
  akima,
  b_spline,
  step
};
inline constexpr std::array<std::string_view, 8> kCurveInterpolationNames{
    "keep", "linear", "smooth", "natural-cubic", "monotone", "akima", "b-spline", "step"};
inline constexpr std::array<std::string_view, 8> kCurveInterpolationLabels{
    "Bézier (Keep)", "Linear", "Smooth", "Natural Cubic", "Monotone Cubic", "Akima", "B-Spline", "Step"};

[[nodiscard]] constexpr std::string_view curve_interpolation_name(CurveInterpolation mode) noexcept {
  const auto index = static_cast<std::size_t>(mode);
  return index < kCurveInterpolationNames.size() ? kCurveInterpolationNames[index] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<CurveInterpolation> parse_curve_interpolation(std::string_view name) noexcept {
  for (std::size_t index = 0; index < kCurveInterpolationNames.size(); ++index)
    if (name == kCurveInterpolationNames[index]) return static_cast<CurveInterpolation>(index);
  return std::nullopt;
}

// Interpolation settings. Tension (0-100 %) tightens Smooth toward straight
// edges; Strength (0-100 %) blends from the source curve to the rebuilt one.
struct CurveInterpolationIntent final {
  CurveInterpolation mode{CurveInterpolation::keep};
  double tension{};
  double strength{100.0};
  friend bool operator==(const CurveInterpolationIntent&, const CurveInterpolationIntent&) = default;
};

[[nodiscard]] inline bool valid_curve_interpolation(const CurveInterpolationIntent& value) noexcept {
  return !curve_interpolation_name(value.mode).empty() && std::isfinite(value.tension) &&
      value.tension >= 0.0 && value.tension <= 100.0 && std::isfinite(value.strength) &&
      value.strength >= 0.0 && value.strength <= 100.0;
}

}  // namespace vecto::core
