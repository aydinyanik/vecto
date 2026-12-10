#include "vecto/core/auto_gain.hpp"
#include <cmath>
#include <type_traits>

namespace vecto::core {
std::string_view auto_gain_mode_name(AutoGainMode value) noexcept {
  switch (value) {
    case AutoGainMode::luminosity: return "luminosity";
    case AutoGainMode::saturation: return "saturation";
  }
  return {};
}
std::optional<AutoGainMode> parse_auto_gain_mode(std::string_view value) noexcept {
  if (value == "luminosity") return AutoGainMode::luminosity;
  if (value == "saturation") return AutoGainMode::saturation;
  return {};
}
void apply_auto_gain_patch(AutoGainSettings& value, const AutoGainPatch& patch) {
#define AUTO_GAIN_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "vecto/core/auto_gain_fields.inc"
#undef AUTO_GAIN_FIELD
}
bool valid_auto_gain(const AutoGainSettings& value) noexcept {
  const auto valid = [](const auto& field, double low, double high) {
    using T = std::remove_cvref_t<decltype(field)>;
    if constexpr (std::is_enum_v<T>) return !auto_gain_mode_name(field).empty();
    else return std::isfinite(double(field)) && double(field) >= low && double(field) <= high;
  };
#define AUTO_GAIN_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid(value.MEMBER, LOW, HIGH)) return false;
#include "vecto/core/auto_gain_fields.inc"
#undef AUTO_GAIN_FIELD
  return true;
}
std::string auto_gain_remap_field(const Uuid& point, std::string_view field) {
  return "auto_gain.remap.point." + point.text() + "." + std::string(field);
}
} // namespace vecto::core
