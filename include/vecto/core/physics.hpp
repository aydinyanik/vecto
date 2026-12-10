#pragma once

#include "vecto/core/document_primitives.hpp"
#include "vecto/core/physics_fracture.hpp"
#include <array>
#include <cstdint>
#include <string_view>

namespace vecto::core {

enum class RigidBodyMode : std::uint8_t { dynamic, static_body, kinematic };
enum class CollisionShapeMode : std::uint8_t { filled_region, convex_hull, soft_body };

// Subordinate components; solver handles and evaluated poses never live here.
struct RigidBodyIntent final {
  Uuid id;
  Uuid owner;
  RigidBodyMode mode{RigidBodyMode::dynamic};
  bool enabled{true};
  double density{1.0}, friction{0.3}, restitution{};
  double linear_damping{}, angular_damping{}, gravity_scale{1.0};
  double velocity_x{}, velocity_y{}, angular_velocity{};
  bool fixed_rotation{}, allow_sleep{true}, bullet{};
  CollisionShapeMode collision_shape{CollisionShapeMode::filled_region};
  double collision_tolerance{0.25}; // artboard document units, independent of zoom
  double soft_stretch{15}, soft_area{20}, soft_damping{1};
  double soft_resolution{32}; // rest topology; edits restart the simulation
  double collision_category{1},collision_mask{65535}; // 16-bit particle collision filters, integral Step values
  FractureSettings fracture{}; // Breakable: shatters at impact time, never prefractured
  std::optional<Uuid> settings_link; // shared authored settings; never shared solver state
  friend bool operator==(const RigidBodyIntent&, const RigidBodyIntent&) = default;
};

struct PhysicsWorldIntent final {
  Uuid id;
  Uuid artboard;
  double gravity_x{}, gravity_y{9.81}, units_per_meter{100.0};
  std::int32_t start_frame{};
  std::uint32_t tick_rate{60}, substeps{4};
  bool multithreading{true};
  // Artboard-edge walls every solver collides with, in kPhysicsWalls order.
  std::array<bool, 4> walls{false, false, false, true};
  // Origin is fixed in artboard local space when settings are created.
  Point origin;
  friend bool operator==(const PhysicsWorldIntent&, const PhysicsWorldIntent&) = default;
};
// Keyable Step Booleans of PhysicsWorldIntent::walls: left, top, right, bottom.
inline constexpr std::array<std::string_view, 4> kPhysicsWalls{
    "physics.world.wall_left", "physics.world.wall_top", "physics.world.wall_right", "physics.world.wall_bottom"};

struct PhysicsNumber final {
  std::string_view id, label, units;
  double minimum, maximum, initial, normal, fine, coarse;
  double RigidBodyIntent::*member;
};
inline constexpr std::array<PhysicsNumber, 16> kPhysicsNumbers{{
  {"physics.density", "Density", "kg/m²", .001, 10000, 1, .1, .01, 1, &RigidBodyIntent::density},
  {"physics.friction", "Friction", "coefficient", 0, 10, .3, .05, .005, .5, &RigidBodyIntent::friction},
  {"physics.restitution", "Restitution", "coefficient", 0, 1, 0, .05, .005, .1, &RigidBodyIntent::restitution},
  {"physics.linear_damping", "Linear damping", "1/s", 0, 100, 0, .1, .01, 1, &RigidBodyIntent::linear_damping},
  {"physics.angular_damping", "Angular damping", "1/s", 0, 100, 0, .1, .01, 1, &RigidBodyIntent::angular_damping},
  {"physics.gravity_scale", "Gravity scale", "×", -10, 10, 1, .1, .01, 1, &RigidBodyIntent::gravity_scale},
  {"physics.velocity_x", "Initial velocity X", "m/s", -100, 100, 0, .1, .01, 1, &RigidBodyIntent::velocity_x},
  {"physics.velocity_y", "Initial velocity Y", "m/s", -100, 100, 0, .1, .01, 1, &RigidBodyIntent::velocity_y},
  {"physics.angular_velocity", "Initial angular velocity", "°/s", -3600, 3600, 0, 1, .1, 10, &RigidBodyIntent::angular_velocity},
  {"physics.collision_tolerance", "Collision tolerance", "document units", .01, 100, .25, .05, .005, .5, &RigidBodyIntent::collision_tolerance},
  {"physics.soft.stretch", "Stretch stiffness", "Hz", .1, 30, 15, .1, .01, 1, &RigidBodyIntent::soft_stretch},
  {"physics.soft.area", "Area stiffness", "Hz", 1, 30, 20, .1, .01, 1, &RigidBodyIntent::soft_area},
  {"physics.soft.damping", "Material damping", "ratio", 0, 2, 1, .05, .005, .5, &RigidBodyIntent::soft_damping},
  {"physics.soft.resolution", "Mesh resolution", "samples", 8, 128, 32, 1, 1, 8, &RigidBodyIntent::soft_resolution},
  {"physics.collision_category", "Collision category", "bits", 0, 65535, 1, 1, 1, 16, &RigidBodyIntent::collision_category},
  {"physics.collision_mask", "Collision mask", "bits", 0, 65535, 65535, 1, 1, 16, &RigidBodyIntent::collision_mask}
}};
[[nodiscard]] inline const PhysicsNumber* soft_body_number(std::string_view property) noexcept {
  for (std::size_t i = 10; i < 14; ++i)
    if (kPhysicsNumbers[i].member != &RigidBodyIntent::soft_resolution && kPhysicsNumbers[i].id == property) return &kPhysicsNumbers[i];
  return nullptr;
}
[[nodiscard]] bool valid_physics(const RigidBodyIntent&) noexcept;
[[nodiscard]] bool valid_physics(const PhysicsWorldIntent&) noexcept;

} // namespace vecto::core
