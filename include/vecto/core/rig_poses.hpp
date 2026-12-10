#pragma once
// Poses tags (docs/features/painting-and-animation.md section 11, rigging Stage 10c).
// A Poses tag on a rig root keeps a Neutral reference of the poseable values in the
// root's hierarchy and named poses, each storing only the values it changes. Keyable
// weights blend the poses as neutral-relative deltas over the incoming (animated and
// driven) values; the blend runs on the sampled snapshot only (rig_pose_layer).
#include "vecto/core/animation_value.hpp"
#include "vecto/core/document_value_types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;

inline constexpr std::size_t kMaximumRigPoses = 256;
inline constexpr std::size_t kMaximumRigPoseValues = 20000;
// Path points (mouth and brow shapes) join a scope's poseable values while its paths
// hold at most this many anchors: six channels each, so Neutral stays small.
inline constexpr std::size_t kRigPosePathAnchors = 2000;

// One typed value of a poseable property of an object in the tag's hierarchy.
struct RigPoseValue final {
  Uuid owner;
  std::string property;
  AnimationValue value{0.0};
  friend bool operator==(const RigPoseValue&, const RigPoseValue&) = default;
};

struct RigPose final {
  Uuid id;
  std::string name;
  double weight{};  // 0..1, keyable: constraint_tag.<tag>.pose.<pose>.weight
  std::vector<RigPoseValue> values;  // only the values that differ from Neutral
  friend bool operator==(const RigPose&, const RigPose&) = default;
};

struct RigPoseSet final {
  std::vector<RigPoseValue> neutral;
  std::vector<RigPose> poses;  // Step values tie-break in this order
  friend bool operator==(const RigPoseSet&, const RigPoseSet&) = default;
};

// Members after "constraint_tag.<tag>.pose.<pose>.".
inline constexpr std::string_view kRigPoseWeight = "weight";
[[nodiscard]] std::string rig_pose_weight_address(const Uuid& tag, const Uuid& pose);

// How a poseable property blends: added deltas, multiplied ratios (scale and stretch,
// whose neutral-relative change is a factor) or Step selection (Booleans, choices and
// drawing selection never interpolate).
enum class RigPoseBlend : std::uint8_t { add, multiply, step };
[[nodiscard]] RigPoseBlend rig_pose_blend(std::string_view property) noexcept;

// The properties a Poses tag captures on `object`: Transform position, rotation and
// scale, Bone stretch, opacity and visibility, custom properties, a Drawing Layer's
// drawing selection and, with `path_points`, a path's anchor positions and handles.
// Null control values are excluded: they drive poses.
[[nodiscard]] std::vector<std::string> rig_pose_properties(const Document&, const Uuid& object, bool path_points = true);
// The objects a Poses tag on `root` reaches: the root and its descendants, in hierarchy order.
[[nodiscard]] std::vector<Uuid> rig_pose_scope(const Document&, const Uuid& root);
// Every poseable value of the scope as `document` holds it (a sampled snapshot); path
// points only while the scope's paths fit kRigPosePathAnchors.
[[nodiscard]] std::vector<RigPoseValue> rig_pose_values(const Document&, const Uuid& root);
[[nodiscard]] std::size_t rig_pose_path_anchors(const Document&, const Uuid& root);
// Whether two values of one property differ enough to belong to a pose.
[[nodiscard]] bool rig_pose_value_differs(const AnimationValue& a, const AnimationValue& b) noexcept;
// Finite values of the property's type, owners inside the scope, unique addresses.
[[nodiscard]] bool valid_rig_pose_set(const Document&, const Uuid& root, const RigPoseSet&);
// A pose's change of one value from Neutral: a difference for added values, a factor
// for multiplied ones (scale, stretch), the value itself for Step ones. Changes move
// any rig's values, so poses transfer between rigs and sides.
struct RigPoseChange final {
  Uuid owner;
  std::string property;
  AnimationValue change{0.0};
  // A multiplied value without a factor (a sign flip, or a zero Neutral) changes by
  // its difference instead, as the live blend does.
  bool additive{false};
  friend bool operator==(const RigPoseChange&, const RigPoseChange&) = default;
};
[[nodiscard]] std::vector<RigPoseChange> rig_pose_changes(const RigPoseSet&, const RigPose&);
// `base` moved by `amount` of `change` (Step values switch from amount 0.5); `additive`
// is the change's RigPoseChange::additive.
[[nodiscard]] std::optional<AnimationValue> apply_rig_pose_change(std::string_view property, const AnimationValue& base,
                                                                  const AnimationValue& change, double amount,
                                                                  bool additive = false);
// The document as a pose library asset holds it (rigging Stage 11b): the tag keeps only
// `pose`, at full weight and Strength, enabled, without the tag's keys. False when the
// tag or the pose no longer exists.
[[nodiscard]] bool isolate_rig_pose(Document&, const Uuid& tag, const Uuid& pose);
// Deletion cleanup: drops the values of erased objects.
void erase_rig_pose_references(RigPoseSet&, const std::function<bool(const Uuid&)>& erased);

}  // namespace vecto::core
