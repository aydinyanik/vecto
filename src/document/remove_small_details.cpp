#include "vecto/core/remove_small_details.hpp"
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
std::string_view remove_small_details_mode_name(RemoveSmallDetailsMode value) noexcept { return name(value, remove_small_details_mode_names); }
std::optional<RemoveSmallDetailsMode> parse_remove_small_details_mode(std::string_view value) noexcept {
  return parse<RemoveSmallDetailsMode>(value, remove_small_details_mode_names);
}
std::string_view remove_small_details_target_name(RemoveSmallDetailsTarget value) noexcept { return name(value, remove_small_details_target_names); }
std::optional<RemoveSmallDetailsTarget> parse_remove_small_details_target(std::string_view value) noexcept {
  return parse<RemoveSmallDetailsTarget>(value, remove_small_details_target_names);
}
std::string_view remove_small_details_selection_name(RemoveSmallDetailsSelection value) noexcept { return name(value, remove_small_details_selection_names); }
std::optional<RemoveSmallDetailsSelection> parse_remove_small_details_selection(std::string_view value) noexcept {
  return parse<RemoveSmallDetailsSelection>(value, remove_small_details_selection_names);
}
bool remove_small_details_parameter_applies(const RemoveSmallDetailsSettings& value, std::string_view property) noexcept {
  if (property == "remove_small_details.threshold" || property == "remove_small_details.target")
    return value.mode == RemoveSmallDetailsMode::mask;
  if (property == "remove_small_details.target_color")
    return value.mode == RemoveSmallDetailsMode::color && value.selection == RemoveSmallDetailsSelection::picked;
  if (property == "remove_small_details.color_tolerance" || property == "remove_small_details.selection")
    return value.mode == RemoveSmallDetailsMode::color;
  return true;
}
void apply_remove_small_details_patch(RemoveSmallDetailsSettings& value, const RemoveSmallDetailsPatch& patch) {
  if (patch.mode) value.mode = *patch.mode;
  if (patch.target) value.target = *patch.target;
  if (patch.selection) value.selection = *patch.selection;
  if (patch.target_color) value.target_color = *patch.target_color;
  for (const auto& field : kRemoveSmallDetailsParameters)
    if (const auto& change = patch.*field.patch) value.*field.member = *change;
}
bool valid_remove_small_details(const RemoveSmallDetailsSettings& value) noexcept {
  if (remove_small_details_mode_name(value.mode).empty() || remove_small_details_target_name(value.target).empty() ||
      remove_small_details_selection_name(value.selection).empty()) return false;
  for (const auto& field : kRemoveSmallDetailsParameters) {
    const auto v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
