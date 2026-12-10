#include "vecto/core/flood_fill_fx.hpp"
#include <cmath>

namespace vecto::core {
bool flood_fill_field_target(std::string_view property) noexcept {
  return property == "flood_fill.threshold" || property == "flood_fill.angle" ||
         property == "flood_fill.angle_variation";
}

bool flood_fill_parameter_applies(const FloodFillSettings& value, std::string_view property) noexcept {
  if (property == "flood_fill.source" || property == "flood_fill.threshold")
    return value.islands == FloodFillIslands::mask;
  if (property == "flood_fill.color_tolerance") return value.islands == FloodFillIslands::color;
  if (property == "flood_fill.angle" || property == "flood_fill.angle_variation")
    return value.output == FloodFillOutput::gradient;
  return true;
}

void apply_flood_fill_patch(FloodFillSettings& value, const FloodFillPatch& patch) {
  if (patch.islands) value.islands = *patch.islands;
  if (patch.source) value.source = *patch.source;
  if (patch.output) value.output = *patch.output;
  if (patch.seed) value.seed = *patch.seed;
  for (const auto& field : kFloodFillParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}

bool valid_flood_fill(const FloodFillSettings& value) noexcept {
  if (flood_fill_enum_name(value.islands).empty() || flood_fill_enum_name(value.output).empty() ||
      normal_map_enum_name(value.source).empty())
    return false;
  if (value.seed < 0 || value.seed > kFloodFillMaxSeed) return false;
  for (const auto& field : kFloodFillParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
