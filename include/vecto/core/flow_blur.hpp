#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
struct FlowBlurSettings final {
  double length{24.0}; // Total curved sampling span, in owner-local units.
  double scale{4.0}; // Structure-tensor integration radius in owner-local units.
  double edge_protection{0.75};
  friend bool operator==(const FlowBlurSettings&, const FlowBlurSettings&) = default;
};
struct FlowBlurPatch final {
  std::optional<double> length, scale, edge_protection;
  friend bool operator==(const FlowBlurPatch&, const FlowBlurPatch&) = default;
};
struct FlowBlurParameter final {
  std::string_view property, label;
  double FlowBlurSettings::* member;
  std::optional<double> FlowBlurPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
};
inline constexpr std::array<FlowBlurParameter, 3> kFlowBlurParameters{{
    {"flow_blur.length", "Length", &FlowBlurSettings::length, &FlowBlurPatch::length, 0, 250, 0, 1, 1},
    {"flow_blur.scale", "Flow Scale", &FlowBlurSettings::scale, &FlowBlurPatch::scale, 0.5, 64, 0.5, 1, 1},
    {"flow_blur.edge_protection", "Edge Protection", &FlowBlurSettings::edge_protection,
        &FlowBlurPatch::edge_protection, 0, 1, 0, 100, 1},
}};
void apply_flow_blur_patch(FlowBlurSettings&, const FlowBlurPatch&);
[[nodiscard]] bool valid_flow_blur(const FlowBlurSettings&) noexcept;
} // namespace vecto::core
