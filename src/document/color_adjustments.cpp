#include "vecto/core/color_adjustments.hpp"
#include <cmath>

namespace vecto::core {
void apply_color_replace_patch(ColorReplaceSettings& value,const ColorReplacePatch& patch) {
  if (patch.source_color) value.source_color=*patch.source_color;
  if (patch.target_color) value.target_color=*patch.target_color;
  if (patch.tolerance) value.tolerance=*patch.tolerance;
  if (patch.softness) value.softness=*patch.softness;
  if (patch.preserve_shading) value.preserve_shading=*patch.preserve_shading;
}
void apply_temperature_tint_patch(TemperatureTintSettings& value,const TemperatureTintPatch& patch) {
  if (patch.temperature) value.temperature=*patch.temperature;
  if (patch.tint) value.tint=*patch.tint;
}
bool valid_color_replace(const ColorReplaceSettings& value) noexcept {
  return valid_color(value.source_color) && valid_color(value.target_color) &&
      std::isfinite(value.tolerance) && value.tolerance>=0 && value.tolerance<=1 &&
      std::isfinite(value.softness) && value.softness>=0 && value.softness<=1;
}
bool valid_temperature_tint(const TemperatureTintSettings& value) noexcept {
  return std::isfinite(value.temperature) && std::abs(value.temperature)<=1 &&
      std::isfinite(value.tint) && std::abs(value.tint)<=1;
}
} // namespace vecto::core
