#pragma once
// The object constraint pass (docs/features/constraints.md section 4): poses every
// Bone (limits and stretch frames), then solves every constraint tag of a sampled
// frame, IK Chains included, in one dependency order, and writes the results as
// evaluation-only frame mappings, outermost in each node's input space.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/rig_pose.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
class Document;
struct EvalContext;
enum class RigidBodyMode : std::uint8_t;

struct ConstraintTargetState final {
  Uuid target;  // the target entry
  Point pivot{};  // the target object's pivot, artboard space
  bool valid{};
  // Shown under the target's selector, e.g. a simulated target followed one physics step behind.
  std::string note;
  // Aim, Path Follow and Attach: the owner's world position and rotation this target
  // gives before its offsets, so Set Offset can hold the pose.
  bool framed{};
  Point frame_position{};
  double frame_rotation{};  // degrees
  double frame_angle{};     // Path Follow and Attach: the curve tangent, degrees
  AffineTransform frame_stretch{};  // Attach on bound artwork: the stretch in the frame's axes
};

struct ConstraintTagState final {
  Uuid owner, tag;
  // Empty when the tag applied; otherwise why it returned its incoming pose.
  std::string problem;
  std::string note;  // informational, e.g. what a Kinematic body's collider does not follow
  bool applied{};
  double strength{};  // effective Strength after Fields
  AffineTransform incoming{};  // the owner's world matrix before this tag
  AffineTransform solved{};    // the owner's world matrix after this tag
  Point pivot{};  // the owner's pivot after this tag, artboard space
  std::vector<ConstraintTargetState> targets;  // every kind with targets
};

struct ObjectConstraintResult final {
  std::vector<ConstraintTagState> tags;
  std::vector<RigChainResult> chains;  // IK Chain and posed Spring Chain tags, in solve order
  // Final frame mappings of every mapped node (identity omitted), for change detection.
  std::vector<std::pair<Uuid, AffineTransform>> mapped;
  // Every Bone's total length factor (Document::rig_stretch).
  std::vector<std::pair<Uuid, double>> stretched;
  // Landmark tags' depth offsets (Document::rig_depth).
  std::vector<std::pair<Uuid, double>> depths;
};

// A tag solved at a fixed Strength regardless of Enabled and Fields (Match previews).
struct ConstraintStrengthOverride final {
  Uuid tag;
  double strength{};
};

// A rigid body owner as the physics world sees it (docs/features/constraints.md 4.4).
struct ConstraintPhysicsBody final {
  Uuid owner;
  RigidBodyMode mode{};
  // The simulated world matrix this frame (document space): the body holds it whatever
  // its ancestors' constraints do. Empty when the body's pose is evaluated here.
  std::optional<AffineTransform> pose;
  Uuid world;            // the physics world's artboard
  double tick_rate{60};  // the world's fixed steps per second
  // Why constraints cannot drive this Kinematic body's collider; its tags then report it.
  std::string problem;
};

// A Spring or Delay tag's world-space change of its incoming pose this frame, from the
// secondary-motion history (constraint_secondary_motion.hpp): position difference,
// rotation difference (degrees) and scale ratio. A Spring Chain's is per Bone, root
// first: the turn of its segment (degrees, in the chain's simulation space) and its
// length factor; empty until the chain has a pose.
struct ConstraintSecondaryOffset final {
  Uuid tag;
  Point position{};
  double rotation{};
  Point scale{1, 1};
  std::vector<double> chain_rotations, chain_stretches;
};

struct ConstraintPassOptions final {
  std::span<const ConstraintStrengthOverride> overrides{};
  std::span<const ConstraintPhysicsBody> bodies{};
  // Solve only these owners and what they depend on; empty solves every owner.
  std::span<const Uuid> owners{};
  // Spring, Delay and Spring Chain results; a tag without one passes its incoming pose
  // through (the history sampler itself, previews and the physics worker).
  std::span<const ConstraintSecondaryOffset> secondary{};
  // Final-quality evaluation (export): Track tags wait for the footage's timing analysis
  // (duplicate-frame cadence) exactly like the footage draw does.
  bool final_quality{};
  // A background run's cancellation: a Track tag's wait for the footage timing ends when it is requested.
  std::stop_token stop{};
};

[[nodiscard]] bool has_object_constraints(const Document&) noexcept;
// Replaces the frame's evaluation-only mappings and Bone length factors; `fields`
// samples Strength Fields. Appends nodes whose mapping or length factor changed
// since `previous` to `changed` (a re-synced snapshot does not invalidate held poses).
// Simulated bodies in `options.bodies` keep their pose: Kinematic owners publish their
// tags without applying them (the simulation already follows them), Dynamic and Static
// owners' tags are inactive with a diagnostic.
// Cost: O(bones + tags * depth); two-Bone chains are closed-form, longer chains a
// bounded 1-D search (a few hundred probes of O(chain bones)).
[[nodiscard]] ObjectConstraintResult solve_object_constraints(Document& sampled, const EvalContext& fields,
                                                              const ObjectConstraintResult& previous,
                                                              std::vector<Uuid>& changed,
                                                              const ConstraintPassOptions& options = {});
[[nodiscard]] const ConstraintTagState* constraint_tag_state(std::span<const ConstraintTagState>, const Uuid& tag) noexcept;
[[nodiscard]] inline const ConstraintTagState* constraint_tag_state(const ObjectConstraintResult& result, const Uuid& tag) noexcept {
  return constraint_tag_state(std::span{result.tags}, tag);
}
[[nodiscard]] const RigChainResult* rig_chain_state(std::span<const RigChainResult>, const Uuid& tag) noexcept;
// Adds `delta` inside a node's evaluation-only mapping (local = mapping ∘ delta ∘ own):
// the Poses layer keeps a posed object drawn, picked and handled where it is while the
// snapshot's channels return to the rig's own values.
void fold_rig_mapping(Document&, const Uuid& node, const AffineTransform& delta);
}  // namespace vecto::core
