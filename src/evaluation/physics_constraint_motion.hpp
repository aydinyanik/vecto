#pragma once
// Kinematic bodies that follow constraint tags (docs/features/constraints.md 4.4): the
// nodes a body's world depends on, and the per-tick input the physics worker samples.
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/physics_evaluation.hpp"

#include <span>
#include <string>
#include <vector>

namespace vecto::core {
struct ConstraintMotionClosure final {
  // The body, its ancestors, and every target, IK Bone and Strength Field their tags
  // reach, recursively with their ancestors.
  std::vector<Uuid> nodes;
  bool constrained{};  // a constraint tag or a Bone decides the body's world
  std::string problem;  // why the collider cannot follow, e.g. a node graph writes a transform
  std::string graph_writer;  // the node graph that writes a transform in the closure; empty when none
};
[[nodiscard]] ConstraintMotionClosure constraint_motion_closure(const Document&, const Uuid& body);

// Marks the world's Kinematic bodies that follow constraint tags, moves each one's
// initial pose and collider rigidly to its constrained pose at the start frame (`start`
// is the document sampled there), and builds the world's per-tick sampler input.
// Throws when the snapshot exceeds the physics definition budget.
void append_constraint_motion(const Document& authored, const Document& start, PhysicsDefinition&,
                              std::string& warning);

// The frame constraint pass's view of the simulated bodies of `definitions`: each body
// owner with its published pose (document space), mode, world and constraint problem.
[[nodiscard]] std::vector<ConstraintPhysicsBody> constraint_physics_bodies(
    const Document& sampled, std::span<const PhysicsDefinition> definitions, std::span<const PhysicsPose> poses);
}  // namespace vecto::core
