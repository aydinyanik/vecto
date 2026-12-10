#include "vecto/core/ink_lines.hpp"
#include <algorithm>
#include <cmath>
namespace vecto::core {
void apply_ink_lines_patch(InkLinesSettings& value, const InkLinesPatch& patch) {
  for (const auto& field : kInkLinesParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
  if (patch.color_source) value.color_source = *patch.color_source;
  if (patch.color) value.color = *patch.color;
  if (patch.lines_only) value.lines_only = *patch.lines_only;
}
bool valid_ink_lines(const InkLinesSettings& value) noexcept {
  for (const auto& field : kInkLinesParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return !ink_lines_color_name(value.color_source).empty() && valid_color(value.color);
}
int ink_lines_temporal_reach(double stability_support, bool interactive) noexcept {
  if (!(stability_support > 0)) return 0;
  if (interactive) return 1;
  return std::clamp(static_cast<int>(std::ceil(kInkLinesTemporalReach * std::min(stability_support, 1.0) - 1e-9)),
      1, kInkLinesTemporalReach);
}
double ink_lines_reach(const InkLinesSettings& value, double width) noexcept {
  // Half the widest stroke, grown on its shadow side, plus antialiasing.
  return 0.5 * width * std::max(1.0, value.silhouette) * (1 + value.shadow_weight) + 1;
}
} // namespace vecto::core
