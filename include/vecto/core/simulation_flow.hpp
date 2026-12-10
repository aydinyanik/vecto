#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string_view>

namespace vecto::core {

// Flow for grid simulations (Lenia; Reaction Diffusion reuses it): the simulated state
// is carried along a velocity field after each step. The shape fixes the direction
// around the source centre; Flow Angle sets the direction (Directional) or rotates it.
enum class SimulationFlowShape { directional, radial, rotate, swirl, vortex };

inline constexpr std::array<std::string_view, 5> kSimulationFlowShapeNames{
    "directional", "radial", "rotate", "swirl", "vortex"};
inline constexpr std::array<std::string_view, 5> kSimulationFlowShapeLabels{
    "Directional", "Radial", "Rotate", "Swirl", "Vortex"};

[[nodiscard]] constexpr std::string_view simulation_flow_shape_name(SimulationFlowShape value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kSimulationFlowShapeNames.size() ? kSimulationFlowShapeNames[index] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<SimulationFlowShape> parse_simulation_flow_shape(std::string_view text) noexcept {
  for (std::size_t index = 0; index < kSimulationFlowShapeNames.size(); ++index) {
    if (text == kSimulationFlowShapeNames[index]) return static_cast<SimulationFlowShape>(index);
  }
  return std::nullopt;
}

struct SimulationFlowVector final {
  double x{}, y{};
};

// Velocity at `offset` from the flow centre, as a multiple of Flow Strength. `reach` is the
// distance at which Rotate moves at full Strength (the source's half diagonal). Rotate
// turns like a wheel (speed grows with distance); Swirl spirals inward at constant speed;
// Vortex is fastest at the edge of its core (a fifth of `reach`) and slows with distance.
// Radial moves outward (a negative Strength inward). Angle is in radians.
// The GPU flow pass (skia_simulation_flow.cpp) evaluates the same formulas.
[[nodiscard]] inline SimulationFlowVector simulation_flow_velocity(SimulationFlowShape shape, double angle,
    double offset_x, double offset_y, double reach) noexcept {
  const double c = std::cos(angle);
  const double s = std::sin(angle);
  if (shape == SimulationFlowShape::directional) return {c, s};
  const double distance = std::hypot(offset_x, offset_y);
  const double limit = std::max(reach, 1e-9);
  if (distance < 1e-9) return {};
  const double ux = offset_x / distance;
  const double uy = offset_y / distance;
  double x = ux;
  double y = uy;
  double speed = 1;
  if (shape == SimulationFlowShape::rotate) {
    x = -uy;
    y = ux;
    speed = distance / limit;
  } else if (shape == SimulationFlowShape::swirl) {
    // Tangent turned 45 degrees toward the centre: an inward spiral.
    x = (-uy - ux) * 0.70710678118654752;
    y = (ux - uy) * 0.70710678118654752;
  } else if (shape == SimulationFlowShape::vortex) {
    x = -uy;
    y = ux;
    // A Rankine vortex: solid rotation inside the core, falling off as 1 / distance outside.
    const double core = limit * 0.2;
    speed = distance < core ? distance / core : core / distance;
  }
  // Angle rotates the shape's direction.
  return {(x * c - y * s) * speed, (x * s + y * c) * speed};
}

} // namespace vecto::core
