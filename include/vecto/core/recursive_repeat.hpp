#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace vecto::core {
enum class RecursiveRepeatMode : std::uint8_t { droste, two_pole, circle_portals, branching, hyperbolic, continuous_droste };
enum class RecursiveTiling : std::uint8_t { heptagons, octagons, pentagons, squares, triangles };
enum class RecursivePortal : std::uint8_t { circle, rectangle, rounded_rectangle, polygon };
enum class RecursiveOrder : std::uint8_t { outer_to_inner, inner_to_outer };
enum class RecursiveSpiralDirection : std::uint8_t { clockwise, counterclockwise };
enum class RecursiveSection : std::uint8_t { repetition, portal, transition };
enum class RecursiveFieldSampling : std::uint8_t { none, spatial, repeat };

template<class T> inline constexpr auto recursive_enum_names = std::array<std::string_view, 0>{};
template<> inline constexpr auto recursive_enum_names<RecursiveRepeatMode> =
    std::array<std::string_view, 6>{"droste", "two_pole", "circle_portals", "branching", "hyperbolic", "continuous_droste"};
template<> inline constexpr auto recursive_enum_names<RecursiveTiling> =
    std::array<std::string_view, 5>{"heptagons", "octagons", "pentagons", "squares", "triangles"};
template<> inline constexpr auto recursive_enum_names<RecursivePortal> =
    std::array<std::string_view, 4>{"circle", "rectangle", "rounded_rectangle", "polygon"};
template<> inline constexpr auto recursive_enum_names<RecursiveOrder> =
    std::array<std::string_view, 2>{"outer_to_inner", "inner_to_outer"};
template<> inline constexpr auto recursive_enum_names<RecursiveSpiralDirection> =
    std::array<std::string_view, 2>{"clockwise", "counterclockwise"};
template<class T> constexpr std::string_view recursive_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < recursive_enum_names<T>.size() ? recursive_enum_names<T>[index] : "";
}
template<class T> constexpr std::optional<T> parse_recursive_enum(std::string_view value) {
  for (std::size_t i = 0; i < recursive_enum_names<T>.size(); ++i)
    if (recursive_enum_names<T>[i] == value) return static_cast<T>(i);
  return {};
}

// Positions and drift are FX-owner local. Portal Size uses the input's shorter
// half-extent; aspect stretches X. Whole-copy Fields use stable source anchors,
// never coordinates transformed by recursion, travel, or the Field itself.
// Continuous Droste overrides visible numeric targets to spatial sampling at
// original input positions (see recursive_field_sampling).
// TYPE, MEMBER, DEFAULT, LOW, HIGH, DISPLAY SCALE, LABEL, SECTION, FIELD, NEUTRAL
#define VECTO_RECURSIVE_PROPERTIES(V) \
  V(RecursiveRepeatMode, mode, RecursiveRepeatMode::continuous_droste, 0, 5, 1, "Mode", repetition, none, 0) \
  V(RecursiveSpiralDirection, spiral_direction, RecursiveSpiralDirection::clockwise, 0, 1, 1, "Direction", repetition, none, 0) \
  V(double, center_x, 0., -1000000., 1000000., 1, "Center X", repetition, none, 0) \
  V(double, center_y, 0., -1000000., 1000000., 1, "Center Y", repetition, none, 0) \
  V(double, pole_a_x, -40., -1000000., 1000000., 1, "Pole A X", repetition, none, 0) \
  V(double, pole_a_y, 0., -1000000., 1000000., 1, "Pole A Y", repetition, none, 0) \
  V(double, pole_b_x, 40., -1000000., 1000000., 1, "Pole B X", repetition, none, 0) \
  V(double, pole_b_y, 0., -1000000., 1000000., 1, "Pole B Y", repetition, none, 0) \
  V(std::uint32_t, portal_count, 3, 2, 12, 1, "Portal Count", repetition, none, 2) \
  V(double, portal_spread, .65, .05, 2., 100, "Portal Spacing", repetition, none, 0) \
  V(std::uint32_t, branch_count, 3, 2, 8, 1, "Branch Count", repetition, none, 2) \
  V(double, branch_spread, 90., 5., 300., 1, "Branch Spread", repetition, none, 0) \
  V(double, branch_reach, 1., 0., 3., 100, "Branch Reach", repetition, none, 0) \
  V(double, root_scale, .4, .05, 1., 100, "Root Size", repetition, none, 1) \
  V(RecursiveTiling, tiling, RecursiveTiling::heptagons, 0, 4, 1, "Tiling", repetition, none, 0) \
  V(std::uint32_t, levels, 8, 1, 32, 1, "Levels", repetition, none, 1) \
  V(double, scale, .55, .05, .95, 100, "Scale per Level", repetition, repeat, .95) \
  V(double, turn, 0., -3600., 3600., 1, "Turn per Level", repetition, repeat, 0) \
  V(double, spiral_twist, 0., -3600., 3600., 1, "Spiral Twist", repetition, spatial, 0) \
  V(double, drift_x, 0., -1000000., 1000000., 1, "Drift X", repetition, repeat, 0) \
  V(double, drift_y, 0., -1000000., 1000000., 1, "Drift Y", repetition, repeat, 0) \
  V(double, travel, 0., -12., 12., 1, "Travel", repetition, none, 0) \
  V(double, brightness, 0., -2., 2., 1, "Brightness per Level", repetition, repeat, 0) \
  V(double, inner_radius, .25, .001, 2., 100, "Inner Radius", portal, none, 0) \
  V(double, outer_radius, .9, .001, 2., 100, "Outer Radius", portal, none, 0) \
  V(RecursivePortal, portal_shape, RecursivePortal::circle, 0, 3, 1, "Portal Shape", portal, none, 0) \
  V(double, portal_size, .55, 0., 2., 100, "Portal Size", portal, spatial, 0) \
  V(double, portal_aspect, 1., .1, 10., 100, "Aspect", portal, none, 1) \
  V(double, portal_roundness, .2, 0., 1., 100, "Roundness", portal, none, 0) \
  V(std::uint32_t, portal_sides, 6, 3, 32, 1, "Sides", portal, none, 3) \
  V(double, join_softness, .02, 0., 1., 100, "Join Softness", portal, none, 0) \
  V(double, progress, 1., 0., 1., 100, "Progress", transition, spatial, 0) \
  V(double, unwind, 1., 0., 1., 100, "Unwind Amount", transition, none, 0) \
  V(double, level_stagger, 0., 0., .95, 100, "Level Stagger", transition, none, 0) \
  V(RecursiveOrder, order, RecursiveOrder::outer_to_inner, 0, 1, 1, "Order", transition, none, 0) \
  V(double, closure_softness, 1., 0., 1., 100, "Closure Softness", transition, none, 0)

struct RecursiveRepeatSettings final {
#define VECTO_RECURSIVE_DECLARE(TYPE, MEMBER, DEFAULT, ...) TYPE MEMBER{DEFAULT};
  VECTO_RECURSIVE_PROPERTIES(VECTO_RECURSIVE_DECLARE)
#undef VECTO_RECURSIVE_DECLARE
  friend bool operator==(const RecursiveRepeatSettings&, const RecursiveRepeatSettings&) = default;
};
struct RecursiveRepeatPatch final {
#define VECTO_RECURSIVE_DECLARE(TYPE, MEMBER, ...) std::optional<TYPE> MEMBER;
  VECTO_RECURSIVE_PROPERTIES(VECTO_RECURSIVE_DECLARE)
#undef VECTO_RECURSIVE_DECLARE
  friend bool operator==(const RecursiveRepeatPatch&, const RecursiveRepeatPatch&) = default;
};
struct RecursiveProperty final {
  std::string_view id, label;
  double minimum, maximum, default_value, display_scale, neutral;
  RecursiveSection section;
  RecursiveFieldSampling field;
  bool integral;
  std::span<const std::string_view> choices;
  double (*read)(const RecursiveRepeatSettings&);
  void (*write)(RecursiveRepeatSettings&, double);
  void (*patch)(RecursiveRepeatPatch&, double);
};
[[nodiscard]] std::span<const RecursiveProperty> recursive_properties() noexcept;
[[nodiscard]] bool recursive_property_visible(const RecursiveProperty&, const RecursiveRepeatSettings&) noexcept;
[[nodiscard]] RecursiveFieldSampling recursive_field_sampling(const RecursiveProperty&, const RecursiveRepeatSettings&) noexcept;
[[nodiscard]] bool valid_recursive_repeat(const RecursiveRepeatSettings&) noexcept;
void apply_recursive_repeat_patch(RecursiveRepeatSettings&, const RecursiveRepeatPatch&);
} // namespace vecto::core
