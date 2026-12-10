#include "vecto/core/mosaic.hpp"
#include <cmath>

namespace vecto::core {
std::string_view mosaic_mode_name(MosaicMode mode) noexcept {
  const auto i = static_cast<std::size_t>(mode);
  return i < mosaic_mode_names.size() ? mosaic_mode_names[i] : std::string_view{};
}
std::optional<MosaicMode> parse_mosaic_mode(std::string_view value) noexcept {
  for (std::size_t i = 0; i < mosaic_mode_names.size(); ++i)
    if (mosaic_mode_names[i] == value) return static_cast<MosaicMode>(i);
  return std::nullopt;
}
bool mosaic_parameter_applies(const MosaicSettings& value, std::string_view property) noexcept {
  if (property == "mosaic.irregularity" || property == "mosaic.evolve") return value.mode == MosaicMode::voronoi;
  if (property == "mosaic.chevron_width" || property == "mosaic.chevron_height") return value.mode == MosaicMode::chevron;
  return true;
}
void apply_mosaic_patch(MosaicSettings& value, const MosaicPatch& patch) {
  if (patch.mode) value.mode = *patch.mode;
  if (patch.clamp_edges) value.clamp_edges = *patch.clamp_edges;
  for (const auto& spec : kMosaicParameters)
    if (patch.*spec.patch) value.*spec.member = *(patch.*spec.patch);
}
bool valid_mosaic(const MosaicSettings& value) noexcept {
  if (mosaic_mode_name(value.mode).empty()) return false;
  for (const auto& spec : kMosaicParameters) {
    const auto number = value.*spec.member;
    if (!std::isfinite(number) || number < spec.minimum || number > spec.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
