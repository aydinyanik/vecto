#include "vecto/core/round_corners.hpp"
#include <cmath>

namespace vecto::core {
void apply_round_corners_patch(RoundCornersSettings& value, const RoundCornersPatch& patch) {
  if (patch.keep_thin_parts) value.keep_thin_parts = *patch.keep_thin_parts;
  for (const auto& field : kRoundCornersParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_round_corners(const RoundCornersSettings& value) noexcept {
  for (const auto& field : kRoundCornersParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
