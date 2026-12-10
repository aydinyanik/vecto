#pragma once
#include "vecto/core/blend_color_space.hpp"
#include "vecto/core/material.hpp"
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class GradientMapSource {
  luminosity, value, lightness, hue, saturation_hsv, saturation_hsl, red, green, blue, alpha, position
};
inline constexpr std::array<std::string_view, 11> kGradientMapSourceNames{
    "luminosity", "value", "lightness", "hue", "saturation_hsv", "saturation_hsl",
    "red", "green", "blue", "alpha", "position"};
inline constexpr std::array<std::string_view, 11> kGradientMapSourceLabels{
    "Luminosity", "Value (HSV)", "Lightness (HSL)", "Hue", "Saturation (HSV)",
    "Saturation (HSL)", "Red", "Green", "Blue", "Alpha", "Position"};
inline std::vector<GradientStop> default_gradient_map_stops() {
  return {{make_uuid_v7(), 0, {0, 0, 0, 255}}, {make_uuid_v7(), 1, {255, 255, 255, 255}}};
}
template<class T> constexpr std::string_view gradient_map_enum_name(T value) {
  if constexpr (std::is_same_v<T, BlendColorSpace>) return blend_color_space_name(value);
  else {
    const auto i = static_cast<std::size_t>(value);
    return i < kGradientMapSourceNames.size() ? kGradientMapSourceNames[i] : "";
  }
}
template<class T> constexpr std::optional<T> parse_gradient_map_enum(std::string_view text) {
  if constexpr (std::is_same_v<T, BlendColorSpace>) return parse_blend_color_space(text);
  else {
    for (std::size_t i = 0; i < kGradientMapSourceNames.size(); ++i)
      if (kGradientMapSourceNames[i] == text) return static_cast<T>(i);
    return {};
  }
}
// Lookup coordinates are bounded to [0,1]. Luminosity is linear Rec.709 luma;
// HSL/HSV use bounded encoded sRGB. The shared FX ramp retains stable stop IDs.
struct GradientMapSettings final {
#define GRADIENT_MAP_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "gradient_map_fields.inc"
#undef GRADIENT_MAP_FIELD
  friend bool operator==(const GradientMapSettings&, const GradientMapSettings&) = default;
};
struct GradientMapPatch final {
#define GRADIENT_MAP_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "gradient_map_fields.inc"
#undef GRADIENT_MAP_FIELD
  friend bool operator==(const GradientMapPatch&, const GradientMapPatch&) = default;
};
inline void apply_gradient_map_patch(GradientMapSettings& value, const GradientMapPatch& patch) {
#define GRADIENT_MAP_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "gradient_map_fields.inc"
#undef GRADIENT_MAP_FIELD
}
inline bool valid_gradient_map(const GradientMapSettings& value) {
  return !gradient_map_enum_name(value.source).empty() && !blend_color_space_name(value.color_space).empty() &&
      std::isfinite(value.strength) && value.strength >= 0 && value.strength <= 1;
}
} // namespace vecto::core
