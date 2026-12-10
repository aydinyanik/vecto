#include "vecto/core/distance_fx.hpp"
#include <cmath>

namespace vecto::core {
void apply_distance_patch(DistanceSettings& value, const DistancePatch& patch) {
  if (patch.source) value.source = *patch.source;
  if (patch.side) value.side = *patch.side;
  if (patch.bands) value.bands = *patch.bands;
  for (const auto& field : kDistanceParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}

bool valid_distance(const DistanceSettings& value) noexcept {
  if (normal_map_enum_name(value.source).empty() || distance_fx_enum_name(value.side).empty()) return false;
  if (value.bands < 0 || value.bands > kDistanceMaxBands) return false;
  for (const auto& field : kDistanceParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}

std::vector<SplineProfilePoint> default_distance_falloff() {
  return {{make_uuid_v7(), 0., 0., {}, {1. / 3., 1. / 3.}},
          {make_uuid_v7(), 1., 1., {-1. / 3., -1. / 3.}, {}}};
}

std::string distance_falloff_field(const Uuid& point, std::string_view field) {
  return "distance.falloff.point." + point.text() + "." + std::string(field);
}
} // namespace vecto::core
