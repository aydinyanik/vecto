#pragma once
#include "vecto/core/effector_field_intent.hpp"

namespace vecto::core {
enum class ConstraintKind : std::uint8_t { hinge, distance, spring, tether, slider, weld, suspension, target_spring };
struct TargetSpringSettings final {
  Point position; // owning artboard document coordinates, independent of hierarchy
  double cap{100},frequency{2},damping{.7}; // N, Hz, ratio
  friend bool operator==(const TargetSpringSettings&,const TargetSpringSettings&)=default;
};
struct ConstraintBreakSettings final {
  bool force_enabled{},torque_enabled{};
  double force{100},torque{10},hold{.05}; // N, N m, sustained seconds
  friend bool operator==(const ConstraintBreakSettings&,const ConstraintBreakSettings&)=default;
};
enum class MotorMode : std::uint8_t { off, speed, target };
struct MotorSettings final {
  MotorMode mode{MotorMode::off};
  double speed{},target{},cap{10},gain{5},damping{1},speed_cap{90};
  // Angular: degrees, degrees/s, N m; Slider: meters, meters/s, N.
  friend bool operator==(const MotorSettings&,const MotorSettings&)=default;
};
struct ConstraintSettings final {
  ConstraintKind kind{ConstraintKind::hinge};
  double rest_length{1}, maximum_length{1}; // meters
  Point axis{1,0}; // direction in A's initial rigid frame; World uses artboard axes
  double lower_translation{-1}, upper_translation{1}; // meters from authored pose
  double frequency{2}, damping{.7}, angular_frequency{2}, angular_damping{.7};
  bool compliant{}; // weld only; otherwise rigid
  friend bool operator==(const ConstraintSettings&,const ConstraintSettings&)=default;
};
[[nodiscard]] std::string_view constraint_name(ConstraintKind) noexcept;
[[nodiscard]] bool valid_constraint_settings(const ConstraintSettings&) noexcept;
enum class AttachmentReduction : std::uint8_t { single, centroid };
struct AttachmentReference final {
  // No owner denotes World in the constraint's owning artboard.
  std::optional<Uuid> owner;
  std::optional<Uuid> tag;
  AttachmentReduction reduction{AttachmentReduction::centroid};
  Point offset;
  bool external{}; // duplication retained a reference outside the copied assembly
  bool use_object_pivot{true}; // false preserves legacy source-local-zero attachments
  std::optional<Uuid> location; // child attachment null, independent of tag membership
  friend bool operator==(const AttachmentReference&, const AttachmentReference&) = default;
};
struct PhysicsConstraintIntent final : VectoObjectIntent {
  PhysicsConstraintIntent() : VectoObjectIntent("Hinge") {}
  std::uint32_t version{1};
  ConstraintSettings settings;
  MotorSettings motor;
  TargetSpringSettings target;
  ConstraintBreakSettings breakage;
  std::vector<FieldAssignment> fields;
  AttachmentReference a, b;
  std::optional<Uuid> cloner, outgoing_role, incoming_role;
  bool pin_first{},pin_last{};
  bool limits_enabled{}, collide_connected{};
  double lower_angle{-90}, upper_angle{90};
  friend bool operator==(const PhysicsConstraintIntent&, const PhysicsConstraintIntent&) = default;
};
[[nodiscard]] bool valid_constraint(const PhysicsConstraintIntent&) noexcept;
} // namespace vecto::core
