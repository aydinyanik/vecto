#pragma once
// Bone rotation limits, stretch frames and IK chain solves for the constraint
// pass (docs/features/constraints.md 4.1). Limits and manual stretch frames read
// only their own Bone, so they form the incoming pose before any tag runs; IK
// Chain and Spring Chain tags then pose their Bones in the pass's dependency order.
#include "constraint_frame.hpp"
#include "vecto/core/bone_intent.hpp"
#include "vecto/core/rig_pose.hpp"

#include <span>
#include <unordered_set>

namespace vecto::core {
struct GroupIntent;

class RigPoseSolver final {
 public:
  explicit RigPoseSolver(ConstraintFrame& frame);
  // Bones an IK Chain solves; their limits apply inside the solve. Call before apply_bones.
  void add_chain(const std::vector<Uuid>& bones);
  // Limits of the other Bones, then every Bone's manual stretch frame.
  void apply_bones();
  // Solves the chain from `root` at blend `strength` (0..1] into `chain`, whose
  // tag, root, end and bones are set. Leaves a problem and the Direct pose when
  // unsolvable. Two Bones solve in closed form; longer chains bend evenly.
  void solve_chain(const Uuid& root, const IkChainSettings&, double strength, RigChainResult& chain);
  // A disabled or zero-Strength chain: the Direct pose, nothing solved or diagnosed.
  void direct_chain(RigChainResult& chain) const;
  // An enabled chain at zero Strength: the Direct pose within its Bones' limits, the
  // incoming pose any positive Strength blends from.
  void limited_chain(RigChainResult& chain);
  // A Spring Chain's history result (constraint_secondary_motion.hpp) on `chain`, whose
  // tag, root, end and Bones are set: each segment (a Bone's pivot to the next one's,
  // the end Bone along its axis) turns to its incoming angle plus `orientation` *
  // `strength` * its turn, and each Bone takes its blended length factor. An empty or
  // mismatched result, or Strength 0, keeps the Direct pose.
  void offset_chain(std::span<const double> rotations, std::span<const double> stretches, double orientation,
                    double strength, RigChainResult& chain);

 private:
  void stretch_children(const GroupIntent& group, double lambda);
  void stretch_within(const std::vector<Uuid>& children, AffineTransform space, AffineTransform frame, int depth);
  void limit_bone(const GroupIntent& group);
  std::optional<AffineTransform> between(const Uuid& root, const Uuid& end) const;
  void solve_pair(const IkChainSettings&, double strength, RigChainResult& chain);
  void solve_even_bend(const IkChainSettings&, double strength, RigChainResult& chain);
  void follow_end(const IkChainSettings&, double strength, RigChainResult& chain);

  ConstraintFrame& frame_;
  Document& doc_;
  std::unordered_set<Uuid> chain_bones_;
  std::unordered_set<Uuid> bone_ancestors_;  // Groups with a Bone somewhere below
};
}  // namespace vecto::core
