#include "vecto/core/refine_matte.hpp"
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
std::string_view refine_matte_hints_name(RefineMatteHints value) noexcept { return enum_name(value, refine_matte_hints_names); }
std::optional<RefineMatteHints> parse_refine_matte_hints(std::string_view name) noexcept {
  return parse_enum<RefineMatteHints>(name, refine_matte_hints_names);
}
std::string_view refine_matte_view_name(RefineMatteView value) noexcept { return enum_name(value, refine_matte_view_names); }
std::optional<RefineMatteView> parse_refine_matte_view(std::string_view name) noexcept {
  return parse_enum<RefineMatteView>(name, refine_matte_view_names);
}
void apply_refine_matte_patch(RefineMatteSettings& value, const RefineMattePatch& patch) {
  if (patch.keep_luminance) value.keep_luminance = *patch.keep_luminance;
  if (patch.remove_luminance) value.remove_luminance = *patch.remove_luminance;
  if (patch.invert_keep) value.invert_keep = *patch.invert_keep;
  if (patch.invert_remove) value.invert_remove = *patch.invert_remove;
  if (patch.hints) value.hints = *patch.hints;
  if (patch.view) value.view = *patch.view;
  for (const auto& field : kRefineMatteParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_refine_matte(const RefineMatteSettings& value) noexcept {
  if (refine_matte_hints_name(value.hints).empty() || refine_matte_view_name(value.view).empty()) return false;
  for (const auto& field : kRefineMatteParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
