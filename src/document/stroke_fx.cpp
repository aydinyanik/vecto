#include "vecto/core/stroke_fx.hpp"
#include <cmath>

namespace vecto::core {
void apply_stroke_fx_patch(StrokeFxSettings& value, const StrokeFxPatch& patch) {
  for (const auto& field : kStrokeFxParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
  if (patch.position) value.position = *patch.position;
  if (patch.fill) value.fill = *patch.fill;
  if (patch.color) value.color = *patch.color;
  if (patch.gradient_style) value.gradient_style = *patch.gradient_style;
  if (patch.gradient_reverse) value.gradient_reverse = *patch.gradient_reverse;
}

bool valid_stroke_fx(const StrokeFxSettings& value) noexcept {
  for (const auto& field : kStrokeFxParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return !stroke_fx_enum_name(value.position).empty() && !stroke_fx_enum_name(value.fill).empty() &&
      !stroke_fx_enum_name(value.gradient_style).empty();
}
} // namespace vecto::core
