#include "vecto/core/deflicker.hpp"
#include <algorithm>
#include <cmath>
namespace vecto::core {
void apply_deflicker_patch(DeflickerSettings& value, const DeflickerPatch& patch) {
  for (const auto& field : kDeflickerParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
  if (patch.motion) value.motion = *patch.motion;
}
bool valid_deflicker(const DeflickerSettings& value) noexcept {
  for (const auto& field : kDeflickerParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return !deflicker_motion_name(value.motion).empty();
}
int deflicker_window_frames(double window_support) noexcept {
  if (!std::isfinite(window_support)) return 1;
  return std::clamp(static_cast<int>(std::ceil(window_support - 1e-9)), 1, kDeflickerMaxWindow);
}
} // namespace vecto::core
