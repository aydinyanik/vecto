#pragma once
#include "vecto/core/physics_constraint.hpp"
#include <array>

namespace vecto::core {
inline constexpr std::array<std::string_view,8> kConstraintNumbers{
  "physics.target.x","physics.target.y","physics.target.cap","physics.target.frequency","physics.target.damping",
  "physics.break.force","physics.break.torque","physics.break.hold"};
inline constexpr std::array<std::string_view,2> kConstraintFlags{
  "physics.break.force_enabled","physics.break.torque_enabled"};
inline constexpr std::string_view kConstraintDriveField="physics.constraint.drive_strength";
inline constexpr std::string_view kConstraintBreakField="physics.constraint.break_strength";
[[nodiscard]] inline std::string constraint_field_property(const Uuid& field,bool blend=false) {
  return "physics.constraint.field."+field.text()+(blend?".blend":".strength");
}
template<class C> auto constraint_field(C& c, std::string_view property) noexcept -> decltype(c.fields.data()) {
  constexpr std::string_view prefix = "physics.constraint.field.";
  if (!property.starts_with(prefix)) return nullptr;
  property.remove_prefix(prefix.size());
  for (auto& assignment : c.fields) {
    const std::string_view id = assignment.field_id.text();
    if (!property.starts_with(id)) continue;
    const auto member = property.substr(id.size());
    if (member == ".strength" || member == ".blend") return &assignment;
  }
  return nullptr;
}
template<class C> auto constraint_number(C& c,std::string_view p) noexcept -> decltype(&c.target.cap) {
  if(p==kConstraintNumbers[5])return &c.breakage.force;
  if(p==kConstraintNumbers[6])return &c.breakage.torque;
  if(p==kConstraintNumbers[7])return &c.breakage.hold;
  if(c.settings.kind!=ConstraintKind::target_spring)return nullptr;
  return p==kConstraintNumbers[0]?&c.target.position.x:p==kConstraintNumbers[1]?&c.target.position.y:
    p==kConstraintNumbers[2]?&c.target.cap:p==kConstraintNumbers[3]?&c.target.frequency:
    p==kConstraintNumbers[4]?&c.target.damping:nullptr;
}
template<class C> auto constraint_flag(C& c,std::string_view p) noexcept -> decltype(&c.breakage.force_enabled) {
  return p==kConstraintFlags[0]?&c.breakage.force_enabled:p==kConstraintFlags[1]?&c.breakage.torque_enabled:nullptr;
}
[[nodiscard]] constexpr std::pair<double,double> constraint_range(std::string_view p) noexcept {
  if(p==kConstraintNumbers[0]||p==kConstraintNumbers[1])return {-1e6,1e6};
  if(p==kConstraintNumbers[2])return {0,1e6};
  if(p==kConstraintNumbers[3])return {.1,30};
  if(p==kConstraintNumbers[4])return {0,2};
  if(p==kConstraintNumbers[7])return {0,10};
  return {.001,1e6};
}
// Evaluated, fixed-tick diagnostics. Broken joints remain authored and resettable.
struct PhysicsConstraintState final {
  Uuid id;
  double force{},torque{},overload_seconds{},force_threshold{},torque_threshold{},drive_strength{1};
  std::int64_t break_tick{-1};
};
} // namespace vecto::core
