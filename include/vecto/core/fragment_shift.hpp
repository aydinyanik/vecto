#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class FragmentShiftMode { shuffle, flow, scatter, cluster, collapse };
inline constexpr std::array<std::string_view, 5> fragment_shift_mode_names{
    "shuffle", "flow", "scatter", "cluster", "collapse"};
inline constexpr std::array<std::string_view, 5> fragment_shift_mode_labels{
    "Shuffle", "Flow", "Scatter", "Cluster", "Collapse"};
inline constexpr std::string_view fragment_shift_mode_name(FragmentShiftMode mode) {
  const auto i = static_cast<std::size_t>(mode);
  return i < fragment_shift_mode_names.size() ? fragment_shift_mode_names[i] : "";
}
inline constexpr std::optional<FragmentShiftMode> parse_fragment_shift_mode(std::string_view name) {
  for (std::size_t i = 0; i < fragment_shift_mode_names.size(); ++i)
    if (fragment_shift_mode_names[i] == name) return FragmentShiftMode(i);
  return std::nullopt;
}
// Spatial lengths are fractions of the incoming owner's shorter raster extent.
// Evolution is an explicit continuous phase, never wall-clock or frame randomness.
struct FragmentShiftSettings final {
#define FRAGMENT_SHIFT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "fragment_shift_fields.inc"
#undef FRAGMENT_SHIFT_FIELD
  friend bool operator==(const FragmentShiftSettings&, const FragmentShiftSettings&) = default;
};
struct FragmentShiftPatch final {
#define FRAGMENT_SHIFT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "fragment_shift_fields.inc"
#undef FRAGMENT_SHIFT_FIELD
  friend bool operator==(const FragmentShiftPatch&, const FragmentShiftPatch&) = default;
};
inline void apply_fragment_shift_patch(FragmentShiftSettings& value, const FragmentShiftPatch& patch) {
#define FRAGMENT_SHIFT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "fragment_shift_fields.inc"
#undef FRAGMENT_SHIFT_FIELD
}
template<class T> bool valid_fragment_shift_field(T value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !fragment_shift_mode_name(value).empty();
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_fragment_shift(const FragmentShiftSettings& value) {
#define FRAGMENT_SHIFT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid_fragment_shift_field(value.MEMBER, LOW, HIGH)) return false;
#include "fragment_shift_fields.inc"
#undef FRAGMENT_SHIFT_FIELD
  return true;
}
} // namespace vecto::core
