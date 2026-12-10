#include "vecto/core/swirl_bounds.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
Rect swirl_effect_bounds(Rect input, const EvaluatedEffect& effect, AffineTransform matrix) noexcept {
  const auto& s = effect.swirl;
  const bool spatial = std::ranges::any_of(effect.parameter_maps, [](const auto& map) {
    return map.property == "swirl.strength" && map.support_maximum > 0;
  });
  if (s.strength == 0 && !spatial) return input;
  const auto to_owner = inverse(matrix);
  if (!to_owner) return input;
  const Rect source = effect.swirl_source_bounds.empty() ? transformed_bounds(input, *to_owner) : effect.swirl_source_bounds;
  const Point center{source.x + source.width / 2 + s.center_x, source.y + source.height / 2 + s.center_y};
  const double distance = s.distance;
  const double nearest = std::hypot(center.x - std::clamp(center.x, source.x, source.x + source.width),
      center.y - std::clamp(center.y, source.y, source.y + source.height));
  if (nearest >= distance) return input;
  const double furthest = std::hypot(std::max(std::abs(source.x - center.x), std::abs(source.x + source.width - center.x)),
      std::max(std::abs(source.y - center.y), std::abs(source.y + source.height - center.y)));
  // Rotation preserves radius, even for spatial Strength fields. Everything
  // outside Distance is unchanged; only this bounded disk can add coverage.
  const double radius = std::min(distance, furthest);
  return united(input, transformed_bounds({center.x - radius, center.y - radius, 2 * radius, 2 * radius}, matrix));
}
} // namespace vecto::core
