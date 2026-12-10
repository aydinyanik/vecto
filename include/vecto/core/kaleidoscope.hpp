#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class KaleidoscopePattern {
  radial, square_grid, diamond_grid, triangle_grid, hexagon_grid,
  pinwheel, curved_radial, starburst, spiral, concentric
};
enum class KaleidoscopeMirroring { mirror, repeat };
enum class KaleidoscopeEdge { mirror, repeat, clamp, transparent };
template<class T> inline constexpr auto kaleidoscope_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto kaleidoscope_enum_names<KaleidoscopePattern> =
    std::array<std::string_view, 10>{"radial", "square_grid", "diamond_grid", "triangle_grid",
        "hexagon_grid", "pinwheel", "curved_radial", "starburst", "spiral", "concentric"};
template<> inline constexpr auto kaleidoscope_enum_names<KaleidoscopeMirroring> =
    std::array<std::string_view, 2>{"mirror", "repeat"};
template<> inline constexpr auto kaleidoscope_enum_names<KaleidoscopeEdge> =
    std::array<std::string_view, 4>{"mirror", "repeat", "clamp", "transparent"};
inline constexpr std::array<std::string_view, 10> kaleidoscope_pattern_labels{
    "Radial", "Square Grid", "Diamond Grid", "Triangle Grid", "Hexagon Grid",
    "Pinwheel", "Curved Radial", "Starburst", "Spiral", "Concentric"};
constexpr bool kaleidoscope_uses_axes(KaleidoscopePattern pattern) {
  return pattern == KaleidoscopePattern::radial || pattern >= KaleidoscopePattern::curved_radial;
}
constexpr bool kaleidoscope_uses_size(KaleidoscopePattern pattern) {
  return pattern != KaleidoscopePattern::radial && pattern != KaleidoscopePattern::starburst;
}
template<class T> constexpr std::string_view kaleidoscope_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < kaleidoscope_enum_names<T>.size() ? kaleidoscope_enum_names<T>[index] : "";
}
template<class T> constexpr std::optional<T> parse_kaleidoscope_enum(std::string_view value) {
  for (std::size_t i = 0; i < kaleidoscope_enum_names<T>.size(); ++i)
    if (kaleidoscope_enum_names<T>[i] == value) return static_cast<T>(i);
  return std::nullopt;
}
// Center offsets are relative to the unpadded incoming image's center. Source
// translation/rotation/zoom transform the sampled artwork independently of it.
struct KaleidoscopeSettings final {
#define KALEIDOSCOPE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "kaleidoscope_fields.inc"
#undef KALEIDOSCOPE_FIELD
  friend bool operator==(const KaleidoscopeSettings&, const KaleidoscopeSettings&) = default;
};
struct KaleidoscopePatch final {
#define KALEIDOSCOPE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "kaleidoscope_fields.inc"
#undef KALEIDOSCOPE_FIELD
  friend bool operator==(const KaleidoscopePatch&, const KaleidoscopePatch&) = default;
};
inline void apply_kaleidoscope_patch(KaleidoscopeSettings& value, const KaleidoscopePatch& patch) {
#define KALEIDOSCOPE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "kaleidoscope_fields.inc"
#undef KALEIDOSCOPE_FIELD
}
template<class T> bool valid_kaleidoscope_field(T value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !kaleidoscope_enum_name(value).empty();
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_kaleidoscope(const KaleidoscopeSettings& value) {
#define KALEIDOSCOPE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid_kaleidoscope_field(value.MEMBER, LOW, HIGH)) return false;
#include "kaleidoscope_fields.inc"
#undef KALEIDOSCOPE_FIELD
  return true;
}
} // namespace vecto::core
