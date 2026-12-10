#include "vecto/core/recursive_repeat.hpp"

#include <cmath>
#include <type_traits>

namespace vecto::core {
namespace {
template<class T> constexpr auto labels = recursive_enum_names<T>;
template<> constexpr auto labels<RecursiveRepeatMode> =
    std::array<std::string_view, 6>{"Droste", "Two-Pole", "Circle Portals", "Branching", "Hyperbolic", "Continuous Droste"};
template<> constexpr auto labels<RecursiveTiling> =
    std::array<std::string_view, 5>{"Heptagons {7,3}", "Octagons {8,3}", "Pentagons {5,4}", "Squares {4,5}", "Triangles {3,7}"};
template<> constexpr auto labels<RecursivePortal> =
    std::array<std::string_view, 4>{"Circle", "Rectangle", "Rounded Rectangle", "Polygon"};
template<> constexpr auto labels<RecursiveOrder> = std::array<std::string_view, 2>{"Outer to Inner", "Inner to Outer"};
template<> constexpr auto labels<RecursiveSpiralDirection> = std::array<std::string_view, 2>{"Clockwise", "Counterclockwise"};
#define VECTO_RECURSIVE_DESCRIPTOR(TYPE, MEMBER, DEFAULT, LOW, HIGH, SCALE, LABEL, SECTION, FIELD, NEUTRAL) \
  RecursiveProperty{"recursive_repeat." #MEMBER, LABEL, LOW, HIGH, static_cast<double>(DEFAULT), SCALE, NEUTRAL, \
      RecursiveSection::SECTION, RecursiveFieldSampling::FIELD, std::is_integral_v<TYPE> || std::is_enum_v<TYPE>, labels<TYPE>, \
      [](const RecursiveRepeatSettings& s) { return static_cast<double>(s.MEMBER); }, \
      [](RecursiveRepeatSettings& s, double v) { s.MEMBER = static_cast<TYPE>(v); }, \
      [](RecursiveRepeatPatch& p, double v) { p.MEMBER = static_cast<TYPE>(v); }},
constexpr std::array properties{VECTO_RECURSIVE_PROPERTIES(VECTO_RECURSIVE_DESCRIPTOR)};
#undef VECTO_RECURSIVE_DESCRIPTOR
}
std::span<const RecursiveProperty> recursive_properties() noexcept { return properties; }
bool valid_recursive_repeat(const RecursiveRepeatSettings& s) noexcept {
  for (const auto& p : properties) {
    const double value = p.read(s);
    if (!std::isfinite(value) || value < p.minimum || value > p.maximum) return false;
  }
  return true;
}
void apply_recursive_repeat_patch(RecursiveRepeatSettings& s, const RecursiveRepeatPatch& p) {
#define VECTO_RECURSIVE_APPLY(TYPE, MEMBER, ...) if (p.MEMBER) s.MEMBER = *p.MEMBER;
  VECTO_RECURSIVE_PROPERTIES(VECTO_RECURSIVE_APPLY)
#undef VECTO_RECURSIVE_APPLY
}
bool recursive_property_visible(const RecursiveProperty& p, const RecursiveRepeatSettings& s) noexcept {
  if (s.mode == RecursiveRepeatMode::continuous_droste)
    return p.id == "recursive_repeat.mode" || p.id == "recursive_repeat.center_x" ||
        p.id == "recursive_repeat.center_y" || p.id == "recursive_repeat.inner_radius" ||
        p.id == "recursive_repeat.outer_radius" || p.id == "recursive_repeat.travel" ||
        p.id == "recursive_repeat.progress" || p.id == "recursive_repeat.brightness" ||
        p.id == "recursive_repeat.turn" || p.id == "recursive_repeat.spiral_twist" ||
        p.id == "recursive_repeat.drift_x" || p.id == "recursive_repeat.drift_y" ||
        p.id == "recursive_repeat.join_softness" || p.id == "recursive_repeat.order" ||
        p.id == "recursive_repeat.spiral_direction";
  if (p.id == "recursive_repeat.spiral_direction") return false;
  if (p.id == "recursive_repeat.inner_radius" || p.id == "recursive_repeat.outer_radius") return false;
  if (p.id == "recursive_repeat.center_x" || p.id == "recursive_repeat.center_y") return s.mode != RecursiveRepeatMode::two_pole;
  if (p.id.starts_with("recursive_repeat.pole_")) return s.mode == RecursiveRepeatMode::two_pole;
  if (p.id == "recursive_repeat.portal_count" || p.id == "recursive_repeat.portal_spread") return s.mode == RecursiveRepeatMode::circle_portals;
  if (p.id.starts_with("recursive_repeat.branch_") || p.id == "recursive_repeat.root_scale") return s.mode == RecursiveRepeatMode::branching;
  if (p.id == "recursive_repeat.tiling") return s.mode == RecursiveRepeatMode::hyperbolic;
  if (s.mode == RecursiveRepeatMode::hyperbolic && (p.id == "recursive_repeat.scale" || p.id.starts_with("recursive_repeat.drift_"))) return false;
  if (p.id == "recursive_repeat.portal_aspect") return s.mode != RecursiveRepeatMode::circle_portals && s.mode != RecursiveRepeatMode::branching;
  if (p.id == "recursive_repeat.portal_shape" || p.id == "recursive_repeat.portal_roundness" || p.id == "recursive_repeat.portal_sides")
    if (s.mode != RecursiveRepeatMode::droste && s.mode != RecursiveRepeatMode::two_pole) return false;
  if (p.id == "recursive_repeat.portal_roundness") return s.portal_shape == RecursivePortal::rounded_rectangle;
  if (p.id == "recursive_repeat.portal_sides") return s.portal_shape == RecursivePortal::polygon;
  return true;
}
RecursiveFieldSampling recursive_field_sampling(const RecursiveProperty& p, const RecursiveRepeatSettings& s) noexcept {
  if (!recursive_property_visible(p,s)) return RecursiveFieldSampling::none;
  if (s.mode == RecursiveRepeatMode::continuous_droste)
    return p.integral ? RecursiveFieldSampling::none : RecursiveFieldSampling::spatial;
  return p.field;
}
} // namespace vecto::core
