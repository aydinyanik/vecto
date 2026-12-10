#pragma once
#include <array>
#include <cstddef>
#include <utility>
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/match_const.hpp"

namespace vecto::core {
enum class ForceKind : std::uint8_t { directional, acceleration, wind, drag, torque, turbulence, attractor, vortex, impulse };
inline constexpr unsigned kForceKindCount=9;
// Continuous forces and one-shot impulse clips share this bounded world capacity.
inline constexpr std::size_t kMaxPhysicsForcesPerWorld=128;
inline constexpr std::string_view kForceKind="physics.force.kind";
enum class ForceApplication : std::uint8_t { center, local_point, selected_anchors };
enum class TurbulenceMode : std::uint8_t { noise, curl };
inline constexpr std::string_view kForceTurbulenceMode="physics.force.turbulence_mode";
inline constexpr std::array<std::string_view,2> kTurbulenceModeNames{"Noise","Curl"};
struct ForceTarget final {
  Uuid owner;
  ForceApplication application{ForceApplication::center};
  std::optional<Uuid> tag{};
  Point point{}; // authored owner-local document units
  double multiplier{1};
  friend bool operator==(const ForceTarget&, const ForceTarget&) = default;
};
struct PhysicsForceIntent final : VectoObjectIntent {
  PhysicsForceIntent() : VectoObjectIntent("Directional Force") {noise.speed=1;}
  ForceKind kind{ForceKind::directional};
  TurbulenceMode turbulence_mode{TurbulenceMode::noise};
  bool all_bodies{}, local_direction{};
  double magnitude{10}; // N, m/s^2, N m, or linear N s, according to kind
  Point direction{1,0};
  Point velocity{1,0}; // medium velocity, m/s
  double direction_z{},velocity_z{}; // spatial particle consumers; ordinary rigid bodies retain XY semantics
  double drag_rate{1}, acceleration_cap{100};
  double core_radius{.1}, range{5}; // artboard-space meters, independent of force scale
  double radial_acceleration{}; // vortex: positive inward, negative outward, m/s^2
  double event_frame{}; // impulse: round up to a fixed tick; at most one event per replay
  double angular_impulse{1}; // rigid bodies: N m s, positive clockwise in artboard Y-down
  ScalarNoiseSettings noise;
  std::vector<ForceTarget> targets;
  std::vector<Uuid> exclusions;
  std::vector<FieldAssignment> fields;
  friend bool operator==(const PhysicsForceIntent&, const PhysicsForceIntent&) = default;
};
[[nodiscard]] std::string_view force_kind_name(ForceKind) noexcept;
[[nodiscard]] bool valid_force(const PhysicsForceIntent&) noexcept;
inline constexpr std::array<std::string_view,16> kForceProperties{
  "physics.force.magnitude","physics.force.direction_x","physics.force.direction_y",
  "physics.force.velocity_x","physics.force.velocity_y","physics.force.drag_rate",
  "physics.force.acceleration_cap","physics.force.evolution_rate","physics.force.w",
  "physics.force.core_radius","physics.force.range","physics.force.radial_acceleration",
  "physics.force.event_frame","physics.force.angular_impulse",
  "physics.force.direction_z","physics.force.velocity_z"};
// The number named kForceProperties[index].
template <class F> [[nodiscard]] match_const_t<F, double>* force_number_at(F& f,std::size_t index) noexcept {
  match_const_t<F, double>* numbers[]{&f.magnitude,&f.direction.x,&f.direction.y,&f.velocity.x,&f.velocity.y,
    &f.drag_rate,&f.acceleration_cap,&f.noise.speed,&f.noise.w,
    &f.core_radius,&f.range,&f.radial_acceleration,&f.event_frame,&f.angular_impulse,&f.direction_z,&f.velocity_z};
  static_assert(std::size(numbers)==kForceProperties.size());
  return numbers[index];
}
[[nodiscard]] double* force_number(PhysicsForceIntent&,std::string_view) noexcept;
[[nodiscard]] const double* force_number(const PhysicsForceIntent&,std::string_view) noexcept;
[[nodiscard]] constexpr std::pair<double,double> force_magnitude_range(ForceKind kind) noexcept {
  return kind==ForceKind::acceleration||kind==ForceKind::turbulence||
    kind==ForceKind::attractor||kind==ForceKind::vortex?std::pair{-1000.,1000.}:std::pair{-1e6,1e6};
}
// Only the magnitude's range depends on the kind; every kind's lies within the
// directional range.
[[nodiscard]] constexpr std::pair<double,double> force_range(ForceKind kind,std::string_view p) noexcept {
  if(p==kForceProperties[0])return force_magnitude_range(kind);
  if(p==kForceProperties[1]||p==kForceProperties[2]||p==kForceProperties[14])return {-1,1};
  if(p==kForceProperties[3]||p==kForceProperties[4]||p==kForceProperties[15])return {-100,100};
  if(p==kForceProperties[5])return {0,100};
  if(p==kForceProperties[6])return {0,1000};
  if(p==kForceProperties[7])return {-30,30};
  if(p==kForceProperties[8])return {-1e6,1e6};
  if(p==kForceProperties[9]||p==kForceProperties[10])return {.01,1000};
  if(p==kForceProperties[11])return {-1000,1000};
  if(p==kForceProperties[12])return {-1e9,1e9};
  if(p==kForceProperties[13])return {-1e6,1e6};
  return {0,0};
}
} // namespace vecto::core
