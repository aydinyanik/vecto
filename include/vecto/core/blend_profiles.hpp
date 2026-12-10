#pragma once
#include "vecto/core/trim_intent.hpp"
#include <array>
#include <memory>

namespace vecto::core {
inline std::vector<SplineProfilePoint> default_blend_profile() {
  return {{make_uuid_v7(), 0.0, 0.0, {}, {1.0 / 3.0, 1.0 / 3.0}},
          {make_uuid_v7(), 1.0, 1.0, {-1.0 / 3.0, -1.0 / 3.0}, {}}};
}
inline bool blend_paint_property(std::string_view property) {
  return property == "blend.color_space" || property == "blend.longest_hue_route" ||
      property == "blend.color_spline" ||
      property.starts_with("profile.blend-fill.point.") ||
      property.starts_with("profile.blend-stroke.point.");
}
// Shared by all samples of a compatible Smooth Blend pair. The GPU samples this
// bounded ramp instead of inverting Bezier curves for every fragment.
struct BlendProgressRamp final {
  std::vector<SplineProfilePoint> profile;
  std::array<float, 256> values{};
};
[[nodiscard]] double blend_profile_progress(const std::vector<SplineProfilePoint>& profile,
                                             double progress) noexcept;
[[nodiscard]] std::shared_ptr<const BlendProgressRamp> prepare_blend_progress_ramp(
    const std::vector<SplineProfilePoint>& profile,
    std::shared_ptr<const BlendProgressRamp> previous = {});
} // namespace vecto::core
