#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class SliceMode { grid, voronoi, custom };
enum class SliceEdge { mirror, repeat, clamp, transparent, free_pieces };
template<class T> inline constexpr auto slice_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto slice_enum_names<SliceMode> =
    std::array<std::string_view, 3>{"grid", "voronoi", "custom"};
template<> inline constexpr auto slice_enum_names<SliceEdge> =
    std::array<std::string_view, 5>{"mirror", "repeat", "clamp", "transparent", "free_pieces"};
template<class T> constexpr std::string_view slice_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < slice_enum_names<T>.size() ? slice_enum_names<T>[index] : "";
}
template<class T> constexpr std::optional<T> parse_slice_enum(std::string_view value) {
  for (std::size_t i = 0; i < slice_enum_names<T>.size(); ++i)
    if (slice_enum_names<T>[i] == value) return static_cast<T>(i);
  return std::nullopt;
}
// Position is in FX-owner local units. Scale/Saturation/Value are factors;
// Hue/Rotation are degrees. Random factors are symmetric fractional amplitudes.
struct SliceSettings final {
#define SLICE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "slice_fields.inc"
#undef SLICE_FIELD
  friend bool operator==(const SliceSettings&, const SliceSettings&) = default;
};
struct SlicePatch final {
#define SLICE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "slice_fields.inc"
#undef SLICE_FIELD
  friend bool operator==(const SlicePatch&, const SlicePatch&) = default;
};
struct SliceFieldChannel final {
  std::string_view property,label;
  double SliceSettings::* member;
  double minimum,maximum,neutral;
};
inline constexpr std::array slice_field_channels{
  SliceFieldChannel{"slice.position_x","Position X",&SliceSettings::position_x,-1.e6,1.e6,0},
  SliceFieldChannel{"slice.position_y","Position Y",&SliceSettings::position_y,-1.e6,1.e6,0},
  SliceFieldChannel{"slice.scale_x","Scale X / Uniform",&SliceSettings::scale_x,.001,100,1},
  SliceFieldChannel{"slice.scale_y","Scale Y",&SliceSettings::scale_y,.001,100,1},
  SliceFieldChannel{"slice.rotation","Rotation",&SliceSettings::rotation,-3600,3600,0},
  SliceFieldChannel{"slice.opacity","Slice Opacity",&SliceSettings::opacity,0,1,1},
  SliceFieldChannel{"slice.hue","Hue",&SliceSettings::hue,-180,180,0},
  SliceFieldChannel{"slice.saturation","Saturation",&SliceSettings::saturation,0,10,1},
  SliceFieldChannel{"slice.value","Value",&SliceSettings::value,0,10,1}
};
inline void apply_slice_patch(SliceSettings& value, const SlicePatch& patch) {
#define SLICE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "slice_fields.inc"
#undef SLICE_FIELD
}
template<class T> bool valid_slice_field(T value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !slice_enum_name(value).empty();
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_slice(const SliceSettings& value) {
#define SLICE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid_slice_field(value.MEMBER, LOW, HIGH)) return false;
#include "slice_fields.inc"
#undef SLICE_FIELD
  return true;
}
// Fixed integer mixing: independent channel salts, no time or implementation-
// dependent standard-library random distributions in region identity/variation.
inline std::uint32_t slice_hash(std::uint32_t id, std::uint32_t seed, std::uint32_t channel) {
  auto x = id ^ (seed * 0x9e3779b9u) ^ (channel * 0x85ebca6bu);
  x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; return x ^ (x >> 16);
}
inline double slice_random(std::uint32_t id, std::uint32_t seed, std::uint32_t channel) {
  return (double(slice_hash(id, seed, channel)) + .5) / 4294967296.0;
}
} // namespace vecto::core
