#pragma once
// Physics commands: forces, hinges and constraints, attachments, ropes, fluids, rigid and soft bodies,
// physics worlds, simulation reset and bakes, and the physics mesh display toggle.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/rope.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
enum class FluidMaterial : std::uint8_t;

// Owned by Editor as `physics`; borrows the owning Editor, which outlives it.
class PhysicsCommands final {
 public:
  explicit PhysicsCommands(EditorCore& editor) noexcept : editor_(editor) {}
  PhysicsCommands(const PhysicsCommands&) = delete;
  PhysicsCommands& operator=(const PhysicsCommands&) = delete;
  ActionResult create_force(ForceKind kind, CreationMode mode = CreationMode::selection_aware);
  ActionResult edit_physics_forces(const std::function<void(PhysicsForceIntent&)>&);
  ActionResult edit_force_number(std::string_view,double);
  ActionResult edit_force_property(std::string_view,AnimationValue);
  ActionResult create_hinge(CreationMode mode = CreationMode::selection_aware);
  ActionResult create_constraint(ConstraintKind, CreationMode mode = CreationMode::selection_aware);
  [[nodiscard]] ActionResult prepare_physics_constraint(ConstraintKind, CreationMode,
                                                        PhysicsConstraintIntent&) const;
  ActionResult set_constraint_rest_lengths();
  ActionResult edit_motor_number(std::string_view property, double value, bool document_units = false);
  ActionResult edit_constraint_property(std::string_view property, AnimationValue value);
  ActionResult edit_physics_constraints(const std::function<void(PhysicsConstraintIntent&)>&);
  ActionResult align_hinge_pivots();
  ActionResult assign_attachment_role(std::optional<Uuid> role,std::string new_name = {});
  ActionResult set_attachment_placement(std::optional<Point> bounds);
  ActionResult create_attachment_nulls(const Uuid& role,std::optional<Point> bounds);
  ActionResult connect_clones();
  ActionResult add_ropes();
  ActionResult add_fluids();
  ActionResult add_granular();
  ActionResult remove_fluids();
  ActionResult remove_ropes(std::optional<Uuid> owner = std::nullopt);
  ActionResult edit_ropes(const std::function<void(RopeIntent&)>&);
  ActionResult create_rope_endpoint_pins();
  ActionResult attach_rope(const Uuid& source_tag, AttachmentReference target,
                          RopeAttachmentSide side = RopeAttachmentSide::both, bool each_member = false);
  ActionResult add_rigid_bodies(bool make_static = false);
  ActionResult add_soft_bodies();
  [[nodiscard]] bool physics_mesh_visible() const noexcept;
  void set_physics_mesh_visible(bool value) noexcept;
  ActionResult remove_rigid_bodies();
  ActionResult delete_owner_tags(const Uuid& owner, bool physics);
  ActionResult transfer_owner_tags(const Uuid& source, const Uuid& target,
                                   bool physics, bool copy, bool linked);
  ActionResult edit_rigid_bodies(const std::function<void(RigidBodyIntent&)>& edit);
  ActionResult edit_physics_number(std::string_view property, double value);
  // A Breakable channel (physics.fracture.*) of the selected Rigid Bodies: keys an
  // enabled track (or any channel under Auto Key), otherwise edits linked base settings.
  ActionResult edit_fracture_property(std::string_view property, AnimationValue value);
  ActionResult edit_physics_world(const PhysicsWorldIntent& world);
  // The artboard's Physics settings, or the defaults its first edit creates; none
  // without that artboard. The panel shows and edits these before any exist.
  [[nodiscard]] std::optional<PhysicsWorldIntent> physics_world_or_default(const Uuid& artboard) const;
  // One artboard wall (kPhysicsWalls index) of the active artboard's world: keys an
  // enabled track (or any wall under Auto Key), otherwise edits the base setting.
  ActionResult edit_physics_wall(std::size_t side, bool on);
  [[nodiscard]] std::vector<Uuid> physics_world_targets() const;
  ActionResult edit_physics_multithreading(const std::vector<Uuid>& artboards, bool enabled);
  ActionResult reset_simulation();
  ActionResult commit_physics_bake(struct PhysicsBakeResult&& result);
  ActionResult unbake_physics();
 private:
  friend class Editor;
  friend class EditorCore;
  ActionResult add_fluid_tags(FluidMaterial);
  EditorCore& editor_;
};

}  // namespace vecto::core
