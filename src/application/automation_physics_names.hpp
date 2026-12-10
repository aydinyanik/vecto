#pragma once
// API-027 (docs/slices/API-027-physics.md): automation tokens of physics enums, in enum order, and the names of the
// static joint settings shared by the physics describe and edits.
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace vecto::core::physics_names {
inline constexpr std::array<std::string_view, 3> kModes{"dynamic", "static", "kinematic"};
inline constexpr std::array<std::string_view, 3> kShapes{"filled_region", "convex_hull", "soft_body"};
inline constexpr std::array<std::string_view, 9> kForces{"directional", "acceleration", "wind", "drag", "torque",
                                                         "turbulence", "attractor", "vortex", "impulse"};
inline constexpr std::array<std::string_view, 8> kJoints{"hinge", "distance", "spring", "tether", "slider", "weld",
                                                         "suspension", "target_spring"};
inline constexpr std::array<std::string_view, 3> kMotorModes{"off", "speed", "target"};
inline constexpr std::array<std::string_view, 3> kApplications{"center", "local_point", "selected_anchors"};
inline constexpr std::array<std::string_view, 4> kBodyFlags{"physics.enabled", "physics.fixed_rotation",
                                                            "physics.allow_sleep", "physics.bullet"};
inline constexpr std::array<std::string_view, 2> kForceFlags{"physics.force.all_bodies", "physics.force.local_direction"};
// Static joint settings: Booleans, degrees, the motor mode token and ConstraintSettings numbers.
inline constexpr std::array<std::string_view, 2> kJointFlags{"joint.limits_enabled", "joint.collide_connected"};
inline constexpr std::array<std::string_view, 2> kJointAngles{"joint.lower_angle", "joint.upper_angle"};
inline constexpr std::string_view kJointMotorMode = "joint.motor_mode";
inline constexpr std::array<std::string_view, 4> kJointSettings{"joint.rest_length", "joint.maximum_length",
                                                                "joint.frequency", "joint.damping"};

template <std::size_t N>
[[nodiscard]] constexpr std::optional<std::size_t> index_of(const std::array<std::string_view, N>& names,
                                                            std::string_view name) noexcept {
  for (std::size_t i = 0; i < N; ++i)
    if (names[i] == name) return i;
  return std::nullopt;
}
}  // namespace vecto::core::physics_names
