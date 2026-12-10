#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>

namespace vecto::core {

enum class TransitionMode { directional, doors, shape, radial, pattern, slide, luma, noise };
enum class TransitionShape { circle, rectangle, diamond, star, custom };
enum class TransitionPattern { blinds, comb, checkerboard, mosaic, waterfall };
enum class TransitionOrder { forward, backward, center_out, edges_in, random };
enum class TransitionLuma { linear_gradient, radial_gradient, input, image };

template<class T> inline constexpr auto transition_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto transition_enum_names<TransitionMode> =
    std::array<std::string_view, 8>{"directional", "doors", "shape", "radial", "pattern", "slide", "luma", "noise"};
template<> inline constexpr auto transition_enum_names<TransitionShape> =
    std::array<std::string_view, 5>{"circle", "rectangle", "diamond", "star", "custom"};
template<> inline constexpr auto transition_enum_names<TransitionPattern> =
    std::array<std::string_view, 5>{"blinds", "comb", "checkerboard", "mosaic", "waterfall"};
template<> inline constexpr auto transition_enum_names<TransitionOrder> =
    std::array<std::string_view, 5>{"forward", "backward", "center_out", "edges_in", "random"};
template<> inline constexpr auto transition_enum_names<TransitionLuma> =
    std::array<std::string_view, 4>{"linear_gradient", "radial_gradient", "input", "image"};

template<class T> constexpr std::string_view transition_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < transition_enum_names<T>.size() ? transition_enum_names<T>[index] : "";
}
template<class T> constexpr std::optional<T> parse_transition_enum(std::string_view value) {
  for (std::size_t i = 0; i < transition_enum_names<T>.size(); ++i)
    if (transition_enum_names<T>[i] == value) return static_cast<T>(i);
  return std::nullopt;
}

// Coordinates are fractions of the unpadded incoming image bounds. Center Y
// increases downward, matching the raster; padding never changes this frame.
struct TransitionSettings final {
#define TRANSITION_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "transition_fields.inc"
#undef TRANSITION_FIELD
  friend bool operator==(const TransitionSettings&, const TransitionSettings&) = default;
};
struct TransitionPatch final {
#define TRANSITION_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "transition_fields.inc"
#undef TRANSITION_FIELD
  friend bool operator==(const TransitionPatch&, const TransitionPatch&) = default;
};
inline void apply_transition_patch(TransitionSettings& value, const TransitionPatch& patch) {
#define TRANSITION_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "transition_fields.inc"
#undef TRANSITION_FIELD
}
template<class T> bool valid_transition_field(T value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !transition_enum_name(value).empty();
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_transition(const TransitionSettings& value) {
#define TRANSITION_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (!valid_transition_field(value.MEMBER, LOW, HIGH)) return false;
#include "transition_fields.inc"
#undef TRANSITION_FIELD
  return true;
}
} // namespace vecto::core
