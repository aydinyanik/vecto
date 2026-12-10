#pragma once
#include "vecto/core/physics_constraint.hpp"
#include <algorithm>
#include <array>
#include <utility>

namespace vecto::core {
inline constexpr std::array<std::string_view,6> kMotorProperties{
    "physics.motor.speed", "physics.motor.target", "physics.motor.cap",
    "physics.motor.gain", "physics.motor.damping", "physics.motor.speed_cap"};
[[nodiscard]] inline bool supports_motor(ConstraintKind kind) noexcept {
  return kind==ConstraintKind::hinge||kind==ConstraintKind::slider||kind==ConstraintKind::suspension;
}
template<class Motor> auto motor_number(Motor& m,std::string_view property) noexcept -> decltype(&m.speed) {
  return property==kMotorProperties[0]?&m.speed:property==kMotorProperties[1]?&m.target:
      property==kMotorProperties[2]?&m.cap:property==kMotorProperties[3]?&m.gain:
      property==kMotorProperties[4]?&m.damping:property==kMotorProperties[5]?&m.speed_cap:nullptr;
}
// Bounds of the motor channel at `channel` in kMotorProperties.
[[nodiscard]] constexpr std::pair<double,double> motor_range(ConstraintKind kind,std::size_t channel) noexcept {
  const bool linear=kind==ConstraintKind::slider;
  const double speed=linear?100:3600,target=linear?1000:36000;
  switch(channel) {
    case 0: return {-speed,speed};
    case 1: return {-target,target};
    case 2: return {0,1e6};
    case 3: return {0,100};
    case 4: return {0,10};
    default: return {0,speed};
  }
}
[[nodiscard]] inline std::pair<double,double> motor_range(ConstraintKind kind,std::string_view p) noexcept {
  return motor_range(kind,static_cast<std::size_t>(std::ranges::find(kMotorProperties,p)-kMotorProperties.begin()));
}
// Disposable fixed-tick telemetry in UI-handed metric/degrees units, never intent.
struct PhysicsMotorState final {
  Uuid id;
  double position{},velocity{},command{},load{},cap{};
  bool enabled{},saturated{},stalled{};
};
} // namespace vecto::core
