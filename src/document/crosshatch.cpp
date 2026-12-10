#include "vecto/core/crosshatch.hpp"
#include <cmath>
namespace vecto::core {
void apply_crosshatch_patch(CrosshatchSettings& value, const CrosshatchPatch& patch) {
  if (patch.ink_color) value.ink_color=*patch.ink_color;
  if (patch.ink_custom) value.ink_custom=*patch.ink_custom;
  if (patch.strokes_only) value.strokes_only=*patch.strokes_only;
  if (patch.tone_source) value.tone_source=*patch.tone_source;
  if (patch.direction_source) value.direction_source=*patch.direction_source;
  if (patch.tone_invert) value.tone_invert=*patch.tone_invert;
  if (patch.direction_invert) value.direction_invert=*patch.direction_invert;
  if (patch.anchoring) value.anchoring=*patch.anchoring;
  if (patch.mode) value.mode=*patch.mode;
  if (patch.texture) value.texture=*patch.texture;
  for (const auto& field : kCrosshatchParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_crosshatch(const CrosshatchSettings& value) noexcept {
  if (crosshatch_name(value.ink_color).empty() || crosshatch_name(value.tone_source).empty() || crosshatch_name(value.direction_source).empty() ||
      crosshatch_name(value.anchoring).empty() || crosshatch_name(value.mode).empty() ||
      crosshatch_name(value.texture).empty()) return false;
  for (const auto& field : kCrosshatchParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
