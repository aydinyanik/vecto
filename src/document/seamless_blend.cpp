#include "vecto/core/seamless_blend.hpp"
#include <cmath>

namespace vecto::core {
std::string_view seamless_blend_mode_name(SeamlessBlendMode mode) noexcept {
  const auto index = static_cast<std::size_t>(mode);
  return index < seamless_blend_mode_names.size() ? seamless_blend_mode_names[index] : "";
}
std::optional<SeamlessBlendMode> parse_seamless_blend_mode(std::string_view name) noexcept {
  for (std::size_t i = 0; i < seamless_blend_mode_names.size(); ++i)
    if (seamless_blend_mode_names[i] == name) return static_cast<SeamlessBlendMode>(i);
  return std::nullopt;
}
bool seamless_blend_parameter_applies(const SeamlessBlendSettings& value, std::string_view property) noexcept {
  if (property == "seamless_blend.backdrop_texture") return value.mode == SeamlessBlendMode::mix_textures;
  return true; // Mode and Object Detail.
}
void apply_seamless_blend_patch(SeamlessBlendSettings& value, const SeamlessBlendPatch& patch) {
  if (patch.mode) value.mode = *patch.mode;
  for (const auto& field : kSeamlessBlendParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_seamless_blend(const SeamlessBlendSettings& value) noexcept {
  if (seamless_blend_mode_name(value.mode).empty()) return false;
  for (const auto& field : kSeamlessBlendParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
