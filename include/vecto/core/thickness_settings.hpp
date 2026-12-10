#pragma once
// Local thickness of the Thickness Fill: the exact diameter of the largest
// inscribed disk containing each point (no sampling grid).
#include <algorithm>
#include <cmath>

namespace vecto::core {

struct ThicknessSettings final {
  double min_thickness{0.0};
  double max_thickness{100.0};
  friend bool operator==(const ThicknessSettings&, const ThicknessSettings&) = default;
};

[[nodiscard]] inline bool valid_thickness_settings(const ThicknessSettings& value) noexcept {
#define VECTO_THICKNESS_NUMBER(S, M, LABEL, LOW, HIGH) \
  if (!std::isfinite(value.M) || value.M < LOW || value.M > HIGH) return false;
#include "vecto/core/thickness_properties.inc"
#undef VECTO_THICKNESS_NUMBER
  return true;
}

// Ramp position of a thickness: Min -> 0, Max -> 1, unclamped so the Fill's
// Repeat/Reflect extend can band it; an empty range is a step.
[[nodiscard]] inline double thickness_coordinate(const ThicknessSettings& value, double thickness) noexcept {
  const double span = value.max_thickness - value.min_thickness;
  if (!(std::abs(span) > 0)) return thickness >= value.min_thickness ? 1.0 : 0.0;
  return (thickness - value.min_thickness) / span;
}
// When every thickness past the larger end maps to one clamped value (Pad),
// inscribed disks may be capped at half that end: min(thickness, cap) is then exact and
// the medial build skips everything larger.
[[nodiscard]] inline double thickness_radius_limit(const ThicknessSettings& value) noexcept {
  return std::max({value.min_thickness, value.max_thickness, 1e-9}) * 0.5 * (1 + 1e-6);
}

}  // namespace vecto::core
