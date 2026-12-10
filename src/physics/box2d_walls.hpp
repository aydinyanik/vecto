#pragma once
#include "vecto/core/physics_evaluation.hpp"
#include <box2d/box2d.h>
#include <array>

namespace vecto::core {
// The artboard walls that are on at `frame`, in kPhysicsWalls order. Every solver
// reads these: Box2D bodies collide with Box2dWalls, liquid and granular domains
// close the same sides of their artboard-sized grid.
[[nodiscard]] std::array<bool,4> physics_walls(const PhysicsDefinition&, double frame);

// One static box just outside each artboard edge, in the world that rigid, soft,
// rope and particle bodies share. A wall that is off is disabled, not destroyed,
// so animated walls keep their native identity.
class Box2dWalls final {
 public:
  void create(b2WorldId, const PhysicsDefinition&);
  // Disabling a wall wakes the bodies resting on it.
  void update(const PhysicsDefinition&, double frame);
  // The shapes' user data: a default Static body's material.
  [[nodiscard]] bool owns(const CollisionBody* source) const noexcept { return source == &source_; }
  // Native bodies the walls add to the world, which body counts leave out.
  [[nodiscard]] int count() const noexcept { return B2_IS_NULL(bodies_[0]) ? 0 : int(bodies_.size()); }
 private:
  CollisionBody source_;
  std::array<b2BodyId,4> bodies_{};
  std::array<bool,4> on_{};
};
} // namespace vecto::core
