#include "vecto/core/fx_baker.hpp"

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
std::string_view fx_baker_format_name(FxBakerFormat value) noexcept { return enum_name(value, fx_baker_format_names); }
std::optional<FxBakerFormat> parse_fx_baker_format(std::string_view value) noexcept {
  return parse_enum<FxBakerFormat>(value, fx_baker_format_names);
}
std::string_view fx_baker_range_name(FxBakerRange value) noexcept { return enum_name(value, fx_baker_range_names); }
std::optional<FxBakerRange> parse_fx_baker_range(std::string_view value) noexcept {
  return parse_enum<FxBakerRange>(value, fx_baker_range_names);
}
void apply_fx_baker_patch(FxBakerSettings& value, const FxBakerPatch& patch) {
  if (patch.format) value.format = *patch.format;
  if (patch.range) value.range = *patch.range;
  if (patch.auto_rebake) value.auto_rebake = *patch.auto_rebake;
}
bool valid_fx_baker(const FxBakerSettings& value) noexcept {
  return !fx_baker_format_name(value.format).empty() && !fx_baker_range_name(value.range).empty();
}
} // namespace vecto::core
