#include "vecto/core/st_map.hpp"
#include <cmath>
namespace vecto::core {
std::string_view st_map_channel_name(StMapChannel value) noexcept {
  const auto i = static_cast<std::size_t>(value);
  return i < st_map_channel_names.size() ? st_map_channel_names[i] : "";
}
std::optional<StMapChannel> parse_st_map_channel(std::string_view value) noexcept {
  for (std::size_t i = 0; i < st_map_channel_names.size(); ++i)
    if (value == st_map_channel_names[i]) return static_cast<StMapChannel>(i);
  return {};
}
void apply_st_map_patch(StMapSettings& value, const StMapPatch& patch) {
  for (const auto& field : kStMapParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
  if (patch.u_channel) value.u_channel = *patch.u_channel;
  if (patch.v_channel) value.v_channel = *patch.v_channel;
  if (patch.edge) value.edge = *patch.edge;
  if (patch.flip_v) value.flip_v = *patch.flip_v;
}
bool valid_st_map(const StMapSettings& value) noexcept {
  if (st_map_channel_name(value.u_channel).empty() || st_map_channel_name(value.v_channel).empty() ||
      raster_transform_edge_name(value.edge).empty()) return false;
  for (const auto& field : kStMapParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
