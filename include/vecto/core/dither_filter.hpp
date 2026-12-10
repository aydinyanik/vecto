#pragma once
#include "vecto/core/color.hpp"
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class DitherMethod { bayer, atkinson, floyd_steinberg, blue_noise, random_noise, custom_pattern };
enum class DitherColorMode { levels, palette, monochrome };
enum class DitherMatrix { two, four, eight };
enum class DitherSpace { layer, screen };
enum class DitherAnimation { stable, evolving };
enum class DitherPattern { checker, diagonal, crosshatch, dots, lines, clustered };
template<class T> inline constexpr auto dither_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto dither_enum_names<DitherMethod> =
    std::array<std::string_view, 6>{"bayer", "atkinson", "floyd_steinberg", "blue_noise", "random_noise", "custom_pattern"};
template<> inline constexpr auto dither_enum_names<DitherColorMode> =
    std::array<std::string_view, 3>{"levels", "palette", "monochrome"};
template<> inline constexpr auto dither_enum_names<DitherMatrix> = std::array<std::string_view, 3>{"2x2", "4x4", "8x8"};
template<> inline constexpr auto dither_enum_names<DitherSpace> = std::array<std::string_view, 2>{"layer", "screen"};
template<> inline constexpr auto dither_enum_names<DitherAnimation> = std::array<std::string_view, 2>{"stable", "evolving"};
template<> inline constexpr auto dither_enum_names<DitherPattern> =
    std::array<std::string_view, 6>{"checker", "diagonal", "crosshatch", "dots", "lines", "clustered"};
template<class T> constexpr std::string_view dither_enum_name(T value) {
  const auto i = static_cast<std::size_t>(value);
  return i < dither_enum_names<T>.size() ? dither_enum_names<T>[i] : "";
}
template<class T> constexpr std::optional<T> parse_dither_enum(std::string_view name) {
  for (std::size_t i = 0; i < dither_enum_names<T>.size(); ++i)
    if (name == dither_enum_names<T>[i]) return static_cast<T>(i);
  return std::nullopt;
}
struct DitherSettings final {
#define DITHER_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "dither_fields.inc"
#undef DITHER_FIELD
  friend bool operator==(const DitherSettings&, const DitherSettings&) = default;
};
struct DitherPatch final {
#define DITHER_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "dither_fields.inc"
#undef DITHER_FIELD
  friend bool operator==(const DitherPatch&, const DitherPatch&) = default;
};
struct PaletteSettings final {
  // Stable slots: changing count hides colors without deleting their animation.
#define PALETTE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "palette_fields.inc"
#undef PALETTE_FIELD
  friend bool operator==(const PaletteSettings&, const PaletteSettings&) = default;
};
struct PalettePatch final {
#define PALETTE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "palette_fields.inc"
#undef PALETTE_FIELD
  friend bool operator==(const PalettePatch&, const PalettePatch&) = default;
};
inline void apply_dither_patch(DitherSettings& value, const DitherPatch& patch) {
#define DITHER_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "dither_fields.inc"
#undef DITHER_FIELD
}
inline void apply_palette_patch(PaletteSettings& value, const PalettePatch& patch) {
#define PALETTE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "palette_fields.inc"
#undef PALETTE_FIELD
}
inline DitherPatch dither_patch(const DitherSettings& value) {
  DitherPatch patch;
#define DITHER_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) patch.MEMBER = value.MEMBER;
#include "dither_fields.inc"
#undef DITHER_FIELD
  return patch;
}
template<class T> bool valid_dither_field(const T& value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !dither_enum_name(value).empty();
  else if constexpr (std::is_same_v<T, Color>) return valid_color(value);
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_dither(const DitherSettings& value) {
#define DITHER_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid_dither_field(value.MEMBER, LOW, HIGH)) return false;
#include "dither_fields.inc"
#undef DITHER_FIELD
  return true;
}
inline bool valid_palette(const PaletteSettings& value) {
#define PALETTE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid_dither_field(value.MEMBER, LOW, HIGH)) return false;
#include "palette_fields.inc"
#undef PALETTE_FIELD
  return true;
}
inline constexpr int palette_capacity = 256;
inline std::array<Color, palette_capacity> palette_colors(const PaletteSettings& p) {
  return {
#define PALETTE_COLOR(INDEX, DEFAULT) p.color##INDEX,
#include "palette_color_fields.inc"
#undef PALETTE_COLOR
  };
}
inline bool evolving_dither(const DitherSettings& d) {
  return (d.method == DitherMethod::blue_noise || d.method == DitherMethod::random_noise) &&
      d.animation == DitherAnimation::evolving;
}
} // namespace vecto::core
