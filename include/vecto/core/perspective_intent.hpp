#pragma once

#include "vecto/core/animation_value.hpp"
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {

// Roles and face identities are structural. Projection, placement and dimensions
// are authored parameters; derived matrices never belong to a document.
enum class PerspectiveRole : unsigned char { grid, plane, assembly };
enum class PerspectiveMode : unsigned char { one_point, two_point, three_point };
enum class PerspectiveOrientation : unsigned char { xy, zy, xz };
enum class PerspectiveFace : unsigned char { none, front, left, right, bottom, top };

struct PerspectiveIntent final {
  PerspectiveRole role{PerspectiveRole::grid};
  PerspectiveMode mode{PerspectiveMode::two_point};
  PerspectiveOrientation orientation{PerspectiveOrientation::xy};
  PerspectiveFace face{PerspectiveFace::none};
  double origin_x{}, origin_y{240.0};
  double vanishing_x{-600.0}, vanishing_z{600.0}, horizon{-120.0};
  double vanishing_y_x{}, vanishing_y_y{-1200.0};
  double unit_scale{1.0};
  double position_x{}, position_y{}, position_z{};
  double width{240.0}, height{120.0}, depth{80.0};
  bool facing{};
  friend bool operator==(const PerspectiveIntent&, const PerspectiveIntent&) = default;
};

struct PerspectiveNumber final {
  std::string_view property, label;
  double PerspectiveIntent::* member;
  double low, high, step;
  unsigned roles;
};

// One table owns inspector ranges, validation, animation and serialization.
inline constexpr std::array kPerspectiveNumbers{
    PerspectiveNumber{"perspective.origin.x", "Origin X", &PerspectiveIntent::origin_x, -100000, 100000, 1, 1},
    PerspectiveNumber{"perspective.origin.y", "Origin Y", &PerspectiveIntent::origin_y, -100000, 100000, 1, 1},
    PerspectiveNumber{"perspective.vanishing.x", "X Vanishing Point", &PerspectiveIntent::vanishing_x, -100000, 100000, 1, 1},
    PerspectiveNumber{"perspective.vanishing.z", "Z Vanishing Point", &PerspectiveIntent::vanishing_z, -100000, 100000, 1, 1},
    PerspectiveNumber{"perspective.horizon", "Horizon", &PerspectiveIntent::horizon, -100000, 100000, 1, 1},
    PerspectiveNumber{"perspective.vanishing.y.x", "Vertical VP X", &PerspectiveIntent::vanishing_y_x, -100000, 100000, 1, 1},
    PerspectiveNumber{"perspective.vanishing.y.y", "Vertical VP Y", &PerspectiveIntent::vanishing_y_y, -100000, 100000, 1, 1},
    PerspectiveNumber{"perspective.unit_scale", "Unit Scale", &PerspectiveIntent::unit_scale, 0.001, 1000, 0.01, 1},
    PerspectiveNumber{"perspective.position.x", "Position X", &PerspectiveIntent::position_x, -100000, 100000, 1, 6},
    PerspectiveNumber{"perspective.position.y", "Position Y", &PerspectiveIntent::position_y, -100000, 100000, 1, 6},
    PerspectiveNumber{"perspective.position.z", "Position Z", &PerspectiveIntent::position_z, -100000, 100000, 1, 6},
    PerspectiveNumber{"perspective.width", "Width", &PerspectiveIntent::width, 0.001, 100000, 1, 4},
    PerspectiveNumber{"perspective.height", "Height", &PerspectiveIntent::height, 0.001, 100000, 1, 4},
    PerspectiveNumber{"perspective.depth", "Depth", &PerspectiveIntent::depth, 0.001, 100000, 1, 4}};

inline bool perspective_number_eligible(const PerspectiveIntent& value,
                                        const PerspectiveNumber& spec) noexcept {
  if (value.role == PerspectiveRole::plane && value.face != PerspectiveFace::none) return false;
  return (spec.roles & (1U << static_cast<unsigned>(value.role))) != 0;
}
inline const PerspectiveNumber* perspective_number(std::string_view property) noexcept {
  for (const auto& spec : kPerspectiveNumbers) if (spec.property == property) return &spec;
  return nullptr;
}
inline std::string_view perspective_mode_name(PerspectiveMode mode) noexcept {
  switch (mode) {
    case PerspectiveMode::one_point: return "one-point";
    case PerspectiveMode::two_point: return "two-point";
    case PerspectiveMode::three_point: return "three-point";
  }
  return {};
}
inline std::string_view perspective_orientation_name(PerspectiveOrientation orientation) noexcept {
  switch (orientation) {
    case PerspectiveOrientation::xy: return "XY";
    case PerspectiveOrientation::zy: return "ZY";
    case PerspectiveOrientation::xz: return "XZ";
  }
  return {};
}
inline std::optional<AnimationValue> perspective_base(
    const PerspectiveIntent& value, std::string_view property) {
  if (const auto* spec = perspective_number(property); spec && perspective_number_eligible(value, *spec))
    return value.*spec->member;
  if (value.role == PerspectiveRole::grid && property == "perspective.mode")
    return std::string(perspective_mode_name(value.mode));
  if (value.role == PerspectiveRole::plane && value.face == PerspectiveFace::none) {
    if (property == "perspective.orientation") return std::string(perspective_orientation_name(value.orientation));
    if (property == "perspective.facing") return value.facing;
  }
  return std::nullopt;
}
inline bool set_perspective_value(PerspectiveIntent& value, std::string_view property,
                                  const AnimationValue& sample) {
  if (!perspective_base(value, property)) return false;
  if (const auto* spec = perspective_number(property)) {
    const auto* number = std::get_if<double>(&sample);
    if (!number || !std::isfinite(*number) || *number < spec->low || *number > spec->high) return false;
    value.*spec->member = *number;
    return true;
  }
  if (property == "perspective.facing") {
    const auto* flag = std::get_if<bool>(&sample);
    if (!flag) return false;
    value.facing = *flag;
    return true;
  }
  const auto* text = std::get_if<std::string>(&sample);
  if (!text) return false;
  if (property == "perspective.mode") {
    for (const auto mode : {PerspectiveMode::one_point, PerspectiveMode::two_point, PerspectiveMode::three_point})
      if (*text == perspective_mode_name(mode)) { value.mode = mode; return true; }
  }
  if (property == "perspective.orientation") {
    for (const auto orientation : {PerspectiveOrientation::xy, PerspectiveOrientation::zy, PerspectiveOrientation::xz})
      if (*text == perspective_orientation_name(orientation)) { value.orientation = orientation; return true; }
  }
  return false;
}
inline bool valid_perspective(const PerspectiveIntent& value) noexcept {
  if (value.role > PerspectiveRole::assembly || value.face > PerspectiveFace::top ||
      perspective_mode_name(value.mode).empty() || perspective_orientation_name(value.orientation).empty() ||
      (value.face != PerspectiveFace::none && value.role != PerspectiveRole::plane)) return false;
  for (const auto& spec : kPerspectiveNumbers) {
    const auto number = value.*spec.member;
    if (!std::isfinite(number) || number < spec.low || number > spec.high) return false;
  }
  return true;
}

} // namespace vecto::core
