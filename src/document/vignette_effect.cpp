#include "vecto/core/vignette_effect.hpp"
#include <cmath>
namespace vecto::core {
std::string_view vignette_source_name(VignetteSource value) noexcept {
  const auto i = static_cast<std::size_t>(value); return i < vignette_source_names.size() ? vignette_source_names[i] : "";
}
std::string_view vignette_direction_name(VignetteDirection value) noexcept {
  const auto i = static_cast<std::size_t>(value); return i < vignette_direction_names.size() ? vignette_direction_names[i] : "";
}
std::optional<VignetteSource> parse_vignette_source(std::string_view value) noexcept {
  for (std::size_t i = 0; i < vignette_source_names.size(); ++i) if (vignette_source_names[i] == value) return VignetteSource(i);
  return std::nullopt;
}
std::optional<VignetteDirection> parse_vignette_direction(std::string_view value) noexcept {
  for (std::size_t i = 0; i < vignette_direction_names.size(); ++i) if (vignette_direction_names[i] == value) return VignetteDirection(i);
  return std::nullopt;
}
void apply_vignette_patch(VignetteSettings& s, const VignettePatch& p) {
  if (p.source) s.source = *p.source;
  if (p.direction) s.direction = *p.direction;
  if (p.invert) s.invert = *p.invert;
  if (p.color) s.color = *p.color;
  for (const auto& f : kVignetteParameters) if (const auto& v = p.*f.patch) s.*f.member = *v;
}
bool valid_vignette(const VignetteSettings& s) noexcept {
  if (vignette_source_name(s.source).empty() || vignette_direction_name(s.direction).empty()) return false;
  for (const auto& f : kVignetteParameters) if (!std::isfinite(s.*f.member) || s.*f.member < f.minimum || s.*f.member > f.maximum) return false;
  return valid_color(s.color);
}
} // namespace vecto::core
