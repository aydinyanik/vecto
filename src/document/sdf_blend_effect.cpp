#include "vecto/core/sdf_blend_effect.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
std::string_view sdf_blend_mode_name(SdfBlendMode mode) noexcept {
  const auto index = static_cast<std::size_t>(mode);
  return index < sdf_blend_mode_names.size() ? sdf_blend_mode_names[index] : "";
}
std::optional<SdfBlendMode> parse_sdf_blend_mode(std::string_view name) noexcept {
  for (std::size_t i = 0; i < sdf_blend_mode_names.size(); ++i)
    if (sdf_blend_mode_names[i] == name) return static_cast<SdfBlendMode>(i);
  return std::nullopt;
}
std::string_view sdf_blend_overlap_name(SdfBlendOverlap overlap) noexcept {
  const auto index = static_cast<std::size_t>(overlap);
  return index < sdf_blend_overlap_names.size() ? sdf_blend_overlap_names[index] : "";
}
std::optional<SdfBlendOverlap> parse_sdf_blend_overlap(std::string_view name) noexcept {
  for (std::size_t i = 0; i < sdf_blend_overlap_names.size(); ++i)
    if (sdf_blend_overlap_names[i] == name) return static_cast<SdfBlendOverlap>(i);
  return std::nullopt;
}
std::string_view sdf_blend_color_space_name(SdfBlendColorSpace space) noexcept {
  const auto index = static_cast<std::size_t>(space);
  return index < sdf_blend_color_space_names.size() ? sdf_blend_color_space_names[index] : "";
}
std::optional<SdfBlendColorSpace> parse_sdf_blend_color_space(std::string_view name) noexcept {
  for (std::size_t i = 0; i < sdf_blend_color_space_names.size(); ++i)
    if (sdf_blend_color_space_names[i] == name) return static_cast<SdfBlendColorSpace>(i);
  return std::nullopt;
}
void apply_sdf_blend_patch(SdfBlendSettings& value, const SdfBlendPatch& patch) {
  if (patch.mode) value.mode = *patch.mode;
  if (patch.color_space) value.color_space = *patch.color_space;
  if (patch.overlap) value.overlap = *patch.overlap;
  for (const auto& field : kSdfBlendParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_sdf_blend(const SdfBlendSettings& value) noexcept {
  if (sdf_blend_mode_name(value.mode).empty() || sdf_blend_color_space_name(value.color_space).empty() ||
      sdf_blend_overlap_name(value.overlap).empty()) return false;
  for (const auto& field : kSdfBlendParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
double sdf_blend_support(double distance, double strength) noexcept {
  // The compact smooth minimum lowers the nearer distance by at most smoothing / 4.
  return std::max(0.0, distance) * std::clamp(strength, 0.0, 1.0) * 0.25;
}
} // namespace vecto::core
