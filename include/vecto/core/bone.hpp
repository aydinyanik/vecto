#pragma once
#include "vecto/core/animation_value.hpp"
#include "vecto/core/bone_intent.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {
class Document;
struct ConstraintTag;

[[nodiscard]] const BoneIntent* bone_of(const Document&, const Uuid&) noexcept;
[[nodiscard]] BoneIntent* mutable_bone_of(Document&, const Uuid&) noexcept;
// Typed authored bone ("bone.*") values. IK chains are IK Chain constraint tags.
[[nodiscard]] std::optional<AnimationValue> bone_property_value(
    const Document&, const Uuid&, std::string_view) noexcept;
[[nodiscard]] bool set_bone_property(Document&, const Uuid&, std::string_view,
                                     const AnimationValue&, bool sampled = false) noexcept;
// Setup Mode: every bound Bone goes to the pose its artwork was bound in (the first
// Rig Binding's captured frame), and the pose it had beyond that waits in
// BoneIntent::held_pose. Returns whether a Bone changed.
bool hold_bone_poses(Document&);
// The held poses return on top of the (possibly edited) setup. Returns whether a Bone changed.
bool release_bone_poses(Document&);
// Rest length (kBoneLength): editable, not animatable.
[[nodiscard]] std::optional<double> bone_length_value(const Document&, const Uuid&) noexcept;
[[nodiscard]] bool set_bone_length(Document&, const Uuid&, double) noexcept;
inline constexpr std::size_t kMaximumIkChainBones = 64;
// The Bones of a chain from `root` to its descendant Bone `end`, root first: each
// Bone's parent Bone is the previous one (ordinary Groups may sit between them).
// Empty when `end` is not such a descendant or the chain exceeds kMaximumIkChainBones.
[[nodiscard]] std::vector<Uuid> rig_chain_bones(const Document&, const Uuid& root, const Uuid& end);
// The End Rotation Offset (degrees) that keeps the end Bone's first child Bone at its
// current world rotation under a target (IK end-rotation follow); none without one.
[[nodiscard]] std::optional<double> ik_end_offset(const Document&, const Uuid& end_bone, const Uuid& target);
// The Bones a chain tag on `root` poses, root first: rig_chain_bones to `tag.ik.end_bone`,
// or the root alone for a Spring Chain without an end Bone. Empty for other kinds.
[[nodiscard]] std::vector<Uuid> constraint_chain_bones(const Document&, const Uuid& root, const ConstraintTag& tag);
// Orders two Bones as (root, end) when one is a descendant Bone of the other
// (rig_chain_bones), with at least two Bones in the chain.
[[nodiscard]] std::optional<std::pair<Uuid, Uuid>> rig_chain_pair(const Document&, const Uuid&, const Uuid&);
// Structural check of an IK Chain tag owned by `root`: end bone is a descendant Bone
// (rig_chain_bones), targets exist outside the chain subtree, and no other chain
// owns any of its bones (IK and Spring Chains alike). Empty when the chain is solvable; otherwise a user-facing
// reason. `tag` is the checked tag itself (empty while it is not yet added).
[[nodiscard]] std::string rig_chain_problem(const Document&, const Uuid& root, const Uuid& tag, const IkChainSettings&);
// The same check without the competing-ownership scan over every IK Chain tag.
[[nodiscard]] std::string rig_chain_route_problem(const Document&, const Uuid& root, const IkChainSettings&);
}  // namespace vecto::core
