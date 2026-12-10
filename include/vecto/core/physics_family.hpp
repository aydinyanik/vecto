#pragma once
// Physics family: rigid bodies, physics worlds and bakes, forces, constraints, ropes and fluids.

#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <stop_token>
#include <vector>

namespace vecto::core {

class Document;
struct AnimationTrack;
struct FluidIntent;
struct HierarchyTarget;
struct PhysicsBakeIntent;
struct PhysicsConstraintIntent;
struct PhysicsForceIntent;
struct PhysicsWorldIntent;
struct RigidBodyIntent;
struct RopeIntent;

// Document's physics family, reached as `document.physics`. It holds only a
// reference to its Document (see detail::DocumentFamilies).
class PhysicsFamily final {
public:
  explicit PhysicsFamily(Document& document) noexcept : document_(document) {}
  PhysicsFamily(const PhysicsFamily&) = delete;
  PhysicsFamily& operator=(const PhysicsFamily&) = delete;
  [[nodiscard]] const std::vector<RigidBodyIntent>& rigid_bodies() const noexcept;
  [[nodiscard]] const std::vector<PhysicsWorldIntent>& physics_worlds() const noexcept;
  [[nodiscard]] const RigidBodyIntent* rigid_body(const Uuid& owner) const noexcept;
  [[nodiscard]] const PhysicsWorldIntent* physics_world(const Uuid& artboard) const noexcept;
  [[nodiscard]] bool set_rigid_body(RigidBodyIntent body);
  [[nodiscard]] bool remove_rigid_body(const Uuid& owner);
  [[nodiscard]] bool set_physics_world(PhysicsWorldIntent world);
  // Copies `source`'s world settings and their keyed tracks onto artboard `target`.
  [[nodiscard]] bool duplicate_physics_world(const Uuid& source, const Uuid& target);
  // Installs complete replacement transform tracks and disables their body tags atomically.
  [[nodiscard]] bool install_physics_bake(std::vector<AnimationTrack> tracks,
      std::int32_t first, std::int32_t last, std::stop_token stop,
      std::vector<PhysicsBakeIntent> clone_bakes);
  [[nodiscard]] const PhysicsBakeIntent* physics_bake(const Uuid& owner) const noexcept;
  [[nodiscard]] const std::vector<PhysicsBakeIntent>& physics_bakes() const noexcept;
  [[nodiscard]] bool unbake_physics(const std::vector<Uuid>& owners);
  [[nodiscard]] Document physics_source_document() const;
  [[nodiscard]] const std::vector<PhysicsForceIntent>& physics_forces() const noexcept;
  [[nodiscard]] const PhysicsForceIntent* find_physics_force(const Uuid&) const noexcept;
  [[nodiscard]] Uuid create_physics_force(const HierarchyTarget&,PhysicsForceIntent);
  [[nodiscard]] bool replace_physics_force(PhysicsForceIntent);
  [[nodiscard]] const std::vector<PhysicsConstraintIntent>& physics_constraints() const noexcept;
  [[nodiscard]] const PhysicsConstraintIntent* find_physics_constraint(const Uuid&) const noexcept;
  [[nodiscard]] Uuid create_physics_constraint(const HierarchyTarget&, PhysicsConstraintIntent);
  [[nodiscard]] bool replace_physics_constraint(PhysicsConstraintIntent);
  [[nodiscard]] bool valid_constraint_worlds() const noexcept;
  [[nodiscard]] const std::vector<RopeIntent>& ropes() const noexcept;
  [[nodiscard]] const RopeIntent* rope(const Uuid&) const noexcept;
  [[nodiscard]] bool set_rope(RopeIntent);
  [[nodiscard]] bool remove_rope(const Uuid&);
  [[nodiscard]] const std::vector<FluidIntent>& fluids() const noexcept;
  [[nodiscard]] const FluidIntent* fluid(const Uuid&) const noexcept;
  [[nodiscard]] bool set_fluid(FluidIntent);
  [[nodiscard]] bool remove_fluid(const Uuid&);
  // Objects that can own a FLIP Fluid or Granular tag: point sources, Groups,
  // filled shapes (curves and primitives) and particle systems.
  [[nodiscard]] bool fluid_owner_kind(const Uuid&) const noexcept;
  // A filled curve or primitive whose fill region seeds exact release shards.
  [[nodiscard]] bool fluid_shape_source(const Uuid&) const noexcept;

  void clone_physics_bake(const Uuid& source, const Uuid& target);
private:
  friend class Document;
  // Family code reaches its Document through doc(): const methods see a const Document, so reads never
  // detach shared copy-on-write stores.
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  [[nodiscard]] bool release_hinge_owners(const std::vector<Uuid>& erased);
  bool restore_physics_bakes(const std::vector<Uuid>& owners, bool respect_locks);
  Document& document_;
};

}  // namespace vecto::core
