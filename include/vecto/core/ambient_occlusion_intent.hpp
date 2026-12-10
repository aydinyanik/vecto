#pragma once
#include <cmath>

namespace vecto::core {
// Artistic receiving-surface pass, separate from physical material and transport.
// Radius is a document distance, independent of the receiver's transform scale.
struct AmbientOcclusionIntent final {
  double strength{};   // 0 = physical output; 1 = full cosine-weighted occlusion.
  double radius{100};  // Linear distance falloff in document units.
  friend bool operator==(const AmbientOcclusionIntent&, const AmbientOcclusionIntent&) = default;
};
[[nodiscard]] inline bool valid_ambient_occlusion(const AmbientOcclusionIntent& value) noexcept {
  return std::isfinite(value.strength) && value.strength >= 0 && value.strength <= 1 &&
      std::isfinite(value.radius) && value.radius >= 0 && value.radius <= 1000000;
}
}  // namespace vecto::core
