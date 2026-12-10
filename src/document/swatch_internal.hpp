#pragma once

// Internal SWATCH-001/002 helpers shared by the swatch query and gradient sources.

#include "vecto/core/document.hpp"

#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core {

// Color at `frame`: whole-color track, then OKLCH/alpha channel tracks. NaN: `base`.
[[nodiscard]] std::optional<Color> sampled_color_property(
    const Document&, const Uuid& owner, std::string_view property, Color base, double frame);
// 2..256 finite stops in [0, 1] with valid colors and unique v7 ids.
[[nodiscard]] bool valid_swatch_stops(const std::vector<GradientStop>&) noexcept;
void append_gradient_link_samples(const Document&, double frame, std::vector<AnimationSample>&,
                                  const std::function<bool(const Uuid&)>& include_owner);

}  // namespace vecto::core
