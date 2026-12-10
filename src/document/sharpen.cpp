#include "vecto/core/sharpen.hpp"
#include <cmath>

namespace vecto::core {
namespace {
template <class Enum, std::size_t N>
std::string_view enum_name(Enum value, const std::array<std::string_view, N>& names) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < names.size() ? names[index] : "";
}
template <class Enum, std::size_t N>
std::optional<Enum> parse_enum(std::string_view name, const std::array<std::string_view, N>& names) noexcept {
  for (std::size_t i = 0; i < names.size(); ++i)
    if (names[i] == name) return static_cast<Enum>(i);
  return std::nullopt;
}
} // namespace
std::string_view sharpen_mode_name(SharpenMode mode) noexcept { return enum_name(mode, sharpen_mode_names); }
std::optional<SharpenMode> parse_sharpen_mode(std::string_view name) noexcept {
  return parse_enum<SharpenMode>(name, sharpen_mode_names);
}
std::string_view sharpen_remove_name(SharpenRemove remove) noexcept { return enum_name(remove, sharpen_remove_names); }
std::optional<SharpenRemove> parse_sharpen_remove(std::string_view name) noexcept {
  return parse_enum<SharpenRemove>(name, sharpen_remove_names);
}
bool sharpen_parameter_applies(const SharpenSettings& value, std::string_view property) noexcept {
  // Smart Sharpen and Richardson-Lucy share the blur model and refinement rows.
  const bool smart = value.mode != SharpenMode::unsharp_mask;
  if (property == "sharpen.threshold") return !smart;
  if (property == "sharpen.iterations") return value.mode == SharpenMode::richardson_lucy;
  if (property == "sharpen.angle") return smart && value.remove == SharpenRemove::motion;
  if (property == "sharpen.remove" || property == "sharpen.reduce_noise" || property == "sharpen.halo" ||
      property == "sharpen.shadow_fade" || property == "sharpen.highlight_fade" || property == "sharpen.tonal_width")
    return smart;
  return true; // Mode, Amount, Radius and Luminance Only.
}
void apply_sharpen_patch(SharpenSettings& value, const SharpenPatch& patch) {
  if (patch.mode) value.mode = *patch.mode;
  if (patch.remove) value.remove = *patch.remove;
  if (patch.luminance_only) value.luminance_only = *patch.luminance_only;
  for (const auto& field : kSharpenParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_sharpen(const SharpenSettings& value) noexcept {
  if (sharpen_mode_name(value.mode).empty() || sharpen_remove_name(value.remove).empty()) return false;
  for (const auto& field : kSharpenParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
