#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class PixelSortPattern { linear, radial, circular };
enum class PixelSortMetric { luminosity, hue, saturation, detail, brightness, red, green, blue, alpha };
enum class PixelSortDirection { ascending, descending, alternating };
enum class PixelSortOutput { result, sort_values, threshold, intervals };
template<class T> inline constexpr auto pixel_sort_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto pixel_sort_enum_names<PixelSortPattern> =
    std::array<std::string_view, 3>{"linear", "radial", "circular"};
template<> inline constexpr auto pixel_sort_enum_names<PixelSortMetric> =
    std::array<std::string_view, 9>{"luminosity", "hue", "saturation", "detail", "brightness", "red", "green", "blue", "alpha"};
template<> inline constexpr auto pixel_sort_enum_names<PixelSortDirection> =
    std::array<std::string_view, 3>{"ascending", "descending", "alternating"};
template<> inline constexpr auto pixel_sort_enum_names<PixelSortOutput> =
    std::array<std::string_view, 4>{"result", "sort_values", "threshold", "intervals"};
template<class T> constexpr std::string_view pixel_sort_enum_name(T value) {
  const auto i = static_cast<std::size_t>(value);
  return i < pixel_sort_enum_names<T>.size() ? pixel_sort_enum_names<T>[i] : "";
}
template<class T> constexpr std::optional<T> parse_pixel_sort_enum(std::string_view value) {
  for (std::size_t i = 0; i < pixel_sort_enum_names<T>.size(); ++i)
    if (pixel_sort_enum_names<T>[i] == value) return static_cast<T>(i);
  return std::nullopt;
}
// Lengths are owner-local units; centers are fractions of the incoming stage.
// Geometry defines coherent scanlines. Fields affect interval formation, analysis
// and mixing, never the identity of a scanline halfway through a sort.
struct PixelSortSettings final {
#define PIXEL_SORT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "pixel_sort_fields.inc"
#undef PIXEL_SORT_FIELD
  friend bool operator==(const PixelSortSettings&, const PixelSortSettings&) = default;
};
struct PixelSortPatch final {
#define PIXEL_SORT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "pixel_sort_fields.inc"
#undef PIXEL_SORT_FIELD
  friend bool operator==(const PixelSortPatch&, const PixelSortPatch&) = default;
};
inline void apply_pixel_sort_patch(PixelSortSettings& value, const PixelSortPatch& patch) {
#define PIXEL_SORT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "pixel_sort_fields.inc"
#undef PIXEL_SORT_FIELD
}
template<class T> bool valid_pixel_sort_field(T value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !pixel_sort_enum_name(value).empty();
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_pixel_sort(const PixelSortSettings& value) {
#define PIXEL_SORT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid_pixel_sort_field(value.MEMBER, LOW, HIGH)) return false;
#include "pixel_sort_fields.inc"
#undef PIXEL_SORT_FIELD
  return true;
}
} // namespace vecto::core
