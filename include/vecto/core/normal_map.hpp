#pragma once
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class NormalMapSource { luma, alpha, red, green, blue, hue, saturation, lightness, value };
enum class NormalMapConvention { opengl, directx };
template<class T> inline constexpr auto normal_map_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto normal_map_enum_names<NormalMapSource> =
    std::array<std::string_view, 9>{"luma", "alpha", "red", "green", "blue", "hue", "saturation", "lightness", "value"};
template<> inline constexpr auto normal_map_enum_names<NormalMapConvention> =
    std::array<std::string_view, 2>{"opengl", "directx"};
// The Source Channel menu, shared by the texture-map FX that read height.
inline constexpr std::array<std::string_view, 9> kNormalMapSourceLabels{
    "Luma", "Alpha", "Red", "Green", "Blue", "Hue", "Saturation", "Lightness", "Value"};
template<class T> constexpr std::string_view normal_map_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < normal_map_enum_names<T>.size() ? normal_map_enum_names<T>[index] : "";
}
template<class T> constexpr std::optional<T> parse_normal_map_enum(std::string_view text) {
  for (std::size_t i = 0; i < normal_map_enum_names<T>.size(); ++i)
    if (normal_map_enum_names<T>[i] == text) return static_cast<T>(i);
  return {};
}
struct NormalMapSettings final {
#define NORMAL_MAP_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "normal_map_fields.inc"
#undef NORMAL_MAP_FIELD
  friend bool operator==(const NormalMapSettings&, const NormalMapSettings&) = default;
};
struct NormalMapPatch final {
#define NORMAL_MAP_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "normal_map_fields.inc"
#undef NORMAL_MAP_FIELD
  friend bool operator==(const NormalMapPatch&, const NormalMapPatch&) = default;
};
inline void apply_normal_map_patch(NormalMapSettings& value, const NormalMapPatch& patch) {
#define NORMAL_MAP_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "normal_map_fields.inc"
#undef NORMAL_MAP_FIELD
}
inline bool valid_normal_map(const NormalMapSettings& value) {
  const auto valid = [](auto field, double low, double high) {
    if constexpr (std::is_enum_v<decltype(field)>) return !normal_map_enum_name(field).empty();
    else return std::isfinite(double(field)) && double(field) >= low && double(field) <= high;
  };
#define NORMAL_MAP_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid(value.MEMBER, LOW, HIGH)) return false;
#include "normal_map_fields.inc"
#undef NORMAL_MAP_FIELD
  return true;
}
} // namespace vecto::core
