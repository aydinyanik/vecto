#include "vecto/core/ambient_occlusion_fx.hpp"
#include <cmath>

namespace vecto::core {
void apply_ambient_occlusion_patch(AmbientOcclusionSettings& value, const AmbientOcclusionPatch& patch) {
  if (patch.source) value.source = *patch.source;
  if (patch.directions) value.directions = *patch.directions;
  for (const auto& field : kAmbientOcclusionParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}

bool valid_ambient_occlusion_fx(const AmbientOcclusionSettings& value) noexcept {
  if (normal_map_enum_name(value.source).empty()) return false;
  if (value.directions < kAmbientOcclusionMinDirections || value.directions > kAmbientOcclusionMaxDirections)
    return false;
  for (const auto& field : kAmbientOcclusionParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
