#include "vecto/core/curvature_fx.hpp"
#include <cmath>

namespace vecto::core {
void apply_curvature_fx_patch(CurvatureFxSettings& value, const CurvatureFxPatch& patch) {
  if (patch.input) value.input = *patch.input;
  if (patch.source) value.source = *patch.source;
  if (patch.convention) value.convention = *patch.convention;
  if (patch.output) value.output = *patch.output;
  for (const auto& field : kCurvatureFxParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}

bool valid_curvature_fx(const CurvatureFxSettings& value) noexcept {
  if (curvature_fx_enum_name(value.input).empty() || curvature_fx_enum_name(value.output).empty() ||
      normal_map_enum_name(value.source).empty() || normal_map_enum_name(value.convention).empty())
    return false;
  for (const auto& field : kCurvatureFxParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
