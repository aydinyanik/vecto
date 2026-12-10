#pragma once
// API-027 physics (docs/slices/API-027-physics.md): a side-effect free describe of physics worlds, bodies, forces and
// joints; one native PhysicsCommands command per edit over explicit IDs; the plan and commit of a physics bake whose
// preparation runs on a desktop worker. API-041 (docs/slices/API-041-granular-liquid-rope.md) adds the Rope, FLIP
// Fluid and Granular tags to the describe and their tag, setting, pin and attachment commands to the edits.
#include "vecto/core/automation_commands.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
struct PhysicsBakeResult;
inline constexpr std::size_t kPhysicsTargets = 64, kPhysicsDescribed = 256, kPhysicsValues = 32, kPhysicsBakeFrames = 3600;

struct PhysicsWorldView final {
  std::string artboard;
  bool active{}, authored{}, multithreading{};
  double gravity_x{}, gravity_y{}, units_per_meter{};
  std::int32_t start_frame{};
  std::uint32_t tick_rate{}, substeps{};
  std::array<bool, 4> walls{};  // left, top, right, bottom
  Point origin;
};
struct PhysicsBodyView final {
  std::string owner, mode, collision_shape, fracture_pattern;
  bool enabled{}, fixed_rotation{}, allow_sleep{}, bullet{}, breakable{};
  std::vector<std::pair<std::string, double>> numbers;
  std::optional<std::string> settings_link;
  bool baked{}, bake_stale{};
  std::int32_t bake_first{}, bake_last{};
};
struct PhysicsForceTargetView final {
  std::string owner, application;
  double multiplier{};
};
struct PhysicsForceView final {
  std::string id, name, kind;
  bool enabled{}, all_bodies{}, local_direction{};
  std::vector<std::pair<std::string, double>> numbers;
  std::vector<PhysicsForceTargetView> targets;
  std::vector<std::string> exclusions;
  std::size_t fields{};
};
struct PhysicsJointView final {
  std::string id, name, kind;
  bool enabled{};
  std::optional<std::string> a, b, cloner;
  std::vector<std::pair<std::string, AnimationValue>> values;
};
// API-041: a Rope tag (owner-keyed): static settings, World pin sets (`points/<tag>` or `generated/<output>`) and
// Rigid Body attachments.
struct PhysicsRopeAttachmentView final {
  std::string id, source_tag, body;
  std::optional<std::string> location_tag, location_null;
  Point offset;
  bool each_member{}, captured_side{};
  std::size_t members{};
};
struct PhysicsRopeView final {
  std::string id, owner;
  bool enabled{}, self_collision{};
  std::vector<std::pair<std::string, double>> numbers;  // rope.* (kRopeNumbers)
  std::vector<std::string> pins;
  std::vector<PhysicsRopeAttachmentView> attachments;
  std::optional<std::string> settings_link;
};
// API-041: a FLIP Fluid or Granular tag (owner-keyed); its fluid.* settings are API-004 properties of the owner.
struct PhysicsFluidView final {
  std::string id, owner, material, display;
  bool enabled{}, record_data{};
  std::optional<std::string> source;
  std::vector<std::pair<std::string, double>> numbers;  // fluid.* (fluid_numbers.inc)
};
struct PhysicsDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<PhysicsWorldView> worlds;
  std::vector<PhysicsBodyView> bodies;
  std::vector<PhysicsForceView> forces;
  std::vector<PhysicsJointView> joints;
  std::vector<PhysicsRopeView> ropes;
  std::vector<PhysicsFluidView> fluids;
  bool truncated{};
  AutomationState state;
};

enum class PhysicsEditKind {
  add_bodies, add_soft_bodies, remove_bodies, body_values, world, force_values, force_targets, joint_values, reset, unbake,
  // API-041: Rope and FLIP Fluid/Granular tags.
  add_ropes, remove_ropes, rope_values, rope_stroke_thickness, rope_endpoint_pins, rope_pins, rope_attach, rope_detach,
  rope_offset, add_fluids, remove_fluids
};
struct PhysicsEditRequest final {
  PhysicsEditKind kind{PhysicsEditKind::add_bodies};
  std::vector<std::string> targets;  // bodies, forces or joints; force_targets: the new target bodies
  std::string force, artboard;       // force_targets; world (empty = the active artboard)
  bool flag{};                       // add_bodies: static; rope_attach: each member
  std::vector<std::pair<std::string, PropertyValue>> values;
  std::vector<std::string> items;    // rope_pins: pin-set keys; rope_detach: attachment IDs
  std::string material;              // add_fluids: liquid | granular
  std::string source, body, location, side, attachment;  // rope_attach (source/body/location/side); rope_offset
  Point offset;                      // rope_offset: the target-local offset
};
struct PhysicsEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  bool committed{}, history_recorded{};
  std::string label, message;
  std::vector<std::string> owners;  // bake: baked bodies
  AutomationState state;
};

struct PhysicsBakeRequest final {
  std::vector<std::string> targets;
  std::int32_t first{}, last{};
  bool replace{};
};
// The validated input of prepare_physics_bake: the eligible owners and options at `state`.
struct PhysicsBakePlan final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> selection, owners;  // the named targets; the eligible bodies
  std::int32_t first{}, last{};
  bool replace{};
  std::size_t keys{}, replaced_keys{};
  AutomationState state;
};
}  // namespace vecto::core
