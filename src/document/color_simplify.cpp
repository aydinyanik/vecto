#include "vecto/core/color_simplify.hpp"
#include <cmath>

namespace vecto::core {
namespace {
template<class T, std::size_t N>
std::string_view name(T value, const std::array<std::string_view, N>& names) {
  const auto i = static_cast<std::size_t>(value);
  return i < N ? names[i] : std::string_view{};
}
template<class T, std::size_t N>
std::optional<T> parse(std::string_view value, const std::array<std::string_view, N>& names) {
  for (std::size_t i = 0; i < N; ++i) if (names[i] == value) return static_cast<T>(i);
  return std::nullopt;
}
}
std::string_view color_simplify_mode_name(ColorSimplifyMode value) noexcept { return name(value, color_simplify_mode_names); }
std::string_view color_simplify_output_name(ColorSimplifyOutput value) noexcept { return name(value, color_simplify_output_names); }
std::optional<ColorSimplifyMode> parse_color_simplify_mode(std::string_view value) noexcept {
  return parse<ColorSimplifyMode>(value, color_simplify_mode_names);
}
std::optional<ColorSimplifyOutput> parse_color_simplify_output(std::string_view value) noexcept {
  return parse<ColorSimplifyOutput>(value, color_simplify_output_names);
}
bool color_simplify_parameter_applies(const ColorSimplifySettings& value, std::string_view property) noexcept {
  if (property == "color_simplify.merge_tolerance" || property == "color_simplify.minimum_region_size")
    return value.mode == ColorSimplifyMode::regions || value.output != ColorSimplifyOutput::filled;
  if (property == "color_simplify.outline_width" || property == "color_simplify.outline_color")
    return value.output != ColorSimplifyOutput::filled;
  return true;
}
void apply_color_simplify_patch(ColorSimplifySettings& value, const ColorSimplifyPatch& patch) {
  if (patch.mode) value.mode = *patch.mode;
  if (patch.output) value.output = *patch.output;
  if (patch.outline_color) value.outline_color = *patch.outline_color;
  for (const auto& field : kColorSimplifyParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_color_simplify(const ColorSimplifySettings& value) noexcept {
  if (color_simplify_mode_name(value.mode).empty() || color_simplify_output_name(value.output).empty()) return false;
  for (const auto& field : kColorSimplifyParameters) {
    const auto v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
