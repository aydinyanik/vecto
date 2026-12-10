#pragma once
#include "vecto/core/document_primitives.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace vecto::core {

// IK Chain tag settings (docs/features/constraints.md): the two-bone chain from the
// tag's owner (the root Bone) to `end_bone`. References are explicit and
// structural (never sampled): the end bone must be a child Bone of the root, and
// targets must not lie inside the chain. Targets are ordinary transform objects or
// empty Groups. The tag's Strength is the Direct (0) <-> Target (1) blend.
struct IkChainSettings final {
  Uuid end_bone, end_target;
  Uuid bend_target{};  // empty: the captured rest pose chooses the bend side
  double soft_reach{0};    // fraction of the chain length eased before full reach
  double max_stretch{1.5}; // maximum length factor when stretch is enabled
  // Share of the extra length taken by the end bone: -1 root only, 0 even, 1 end only.
  double stretch_distribution{0};
  // With Stretch on and a limited end bone, a target closer than the bend limit
  // allows squashes both bones down to this factor instead of leaving a residual.
  double min_compression{1};
  bool flip_bend{};
  bool stretch{};
  // End-rotation follow (rigging Stage 10d): the end Bone's child Bones (a hand, a foot)
  // turn toward the End Target's rotation plus `end_offset` (degrees) by this share,
  // times Strength; 0 keeps their own rotation.
  double end_follow{0};
  double end_offset{0};
  friend bool operator==(const IkChainSettings&, const IkChainSettings&) = default;
};

// Captured rest pose (structural setup, never animated): Reset Pose target,
// limit reference and straight-chain bend-side fallback.
struct BoneRest final {
  Point position{};
  double rotation{};
  friend bool operator==(const BoneRest&, const BoneRest&) = default;
};

// A Bone is a Group whose local +X axis is the bone. Its shared Transform is the
// Direct (FK) pose; non-bone children are rigid cutout artwork carried by it.
// `length` is the rest length (structural); `stretch` is the posed factor.
struct BoneIntent final {
  double length{100};
  double stretch{1};
  double preserve_area{0};  // transverse response stretch^-a on carried artwork
  // Bounds the transverse response to [1/(1+m), 1+m].
  double max_width_change{1};
  // Mesh overlap order: higher draws in front. Independent on mirrored Bones.
  double in_front{};
  // Shape of the joint at this bone's base (with its parent Bone) for flexibly
  // bound artwork: 0 Smooth, 0.5 Semi-defined, 1 Defined. Bias shifts the bend
  // toward the parent (-1) or this bone (1).
  double joint_sharpness{0.5};
  double joint_bias{0};
  double limit_min{-180}, limit_max{180};  // degrees relative to rest rotation
  bool limit{};
  BoneRest rest{};
  // Setup Mode shows and edits a bound Bone in the pose its artwork was bound in. A pose
  // made without keys waits here, as its offset from that (position, degrees), and
  // returns when Setup Mode ends. Zero outside Setup Mode.
  BoneRest held_pose{};
  friend bool operator==(const BoneIntent&, const BoneIntent&) = default;
};

inline constexpr double kMaximumBoneLength = 1e6;

// Transverse factor for a length factor `lambda`: lambda^-preserve_area, bounded
// by Max Width Change. Applied once, in bone space.
inline double bone_width_response(const BoneIntent& bone, double lambda) noexcept {
  if (!(lambda > 0)) return 1;
  const double limit = 1 + bone.max_width_change;
  return std::clamp(std::pow(lambda, -bone.preserve_area), 1 / limit, limit);
}

struct BoneNumberSpec final {
  std::string_view id, label;
  double BoneIntent::* member;
  double initial, minimum, maximum, step;
};
// IK Chain members after "constraint_tag.<tag>.".
struct IkChainNumberSpec final {
  std::string_view id, label;
  double IkChainSettings::* member;
  double initial, minimum, maximum, step;
  double display{100};          // Attributes shows value * display
  std::string_view suffix{"%"};
};
struct BoneBooleanSpec final {
  std::string_view id, label;
  bool BoneIntent::* member;
};
struct IkChainBooleanSpec final {
  std::string_view id, label;
  bool IkChainSettings::* member;
};

inline constexpr std::string_view kBoneInFront = "bone.in_front";
inline constexpr std::array kBoneNumbers{
  BoneNumberSpec{"bone.stretch", "Stretch", &BoneIntent::stretch, 1, 0.01, 100, 0.01},
  BoneNumberSpec{"bone.preserve_area", "Preserve Area", &BoneIntent::preserve_area, 0, 0, 2, 0.05},
  BoneNumberSpec{"bone.limit.min", "Min Angle", &BoneIntent::limit_min, -180, -360, 360, 1},
  BoneNumberSpec{"bone.limit.max", "Max Angle", &BoneIntent::limit_max, 180, -360, 360, 1},
  BoneNumberSpec{"bone.max_width_change", "Max Width Change", &BoneIntent::max_width_change, 1, 0, 10, 0.05},
  BoneNumberSpec{"bone.joint.sharpness", "Joint Sharpness", &BoneIntent::joint_sharpness, 0.5, 0, 1, 0.01},
  BoneNumberSpec{"bone.joint.bias", "Joint Bias", &BoneIntent::joint_bias, 0, -1, 1, 0.01},
  BoneNumberSpec{kBoneInFront, "In Front", &BoneIntent::in_front, 0, -100, 100, 1},
};
inline constexpr std::array kBoneBooleans{
  BoneBooleanSpec{"bone.limit.enabled", "Limit Rotation", &BoneIntent::limit},
};
inline constexpr std::array kIkChainNumbers{
  IkChainNumberSpec{"ik.soft_reach", "Soft Reach", &IkChainSettings::soft_reach, 0, 0, 1, 0.01},
  IkChainNumberSpec{"ik.max_stretch", "Max Stretch", &IkChainSettings::max_stretch, 1.5, 1, 100, 0.05},
  IkChainNumberSpec{"ik.stretch_distribution", "Stretch Distribution", &IkChainSettings::stretch_distribution, 0, -1, 1, 0.01},
  IkChainNumberSpec{"ik.min_compression", "Min Compression", &IkChainSettings::min_compression, 1, 0.05, 1, 0.01},
  IkChainNumberSpec{"ik.end_follow", "Follow Target Rotation", &IkChainSettings::end_follow, 0, 0, 1, 0.01},
  IkChainNumberSpec{"ik.end_offset", "End Rotation Offset", &IkChainSettings::end_offset, 0, -1e6, 1e6, 1, 1, "°"},
};
inline constexpr std::array kIkChainBooleans{
  IkChainBooleanSpec{"ik.stretch", "Stretch to Reach", &IkChainSettings::stretch},
  IkChainBooleanSpec{"ik.flip_bend", "Flip Bend", &IkChainSettings::flip_bend},
};

inline const BoneNumberSpec* bone_number(std::string_view id) noexcept {
  for (const auto& spec : kBoneNumbers) if (spec.id == id) return &spec;
  return nullptr;
}
inline const BoneBooleanSpec* bone_boolean(std::string_view id) noexcept {
  for (const auto& spec : kBoneBooleans) if (spec.id == id) return &spec;
  return nullptr;
}
inline const IkChainNumberSpec* ik_chain_number(std::string_view id) noexcept {
  for (const auto& spec : kIkChainNumbers) if (spec.id == id) return &spec;
  return nullptr;
}
inline const IkChainBooleanSpec* ik_chain_boolean(std::string_view id) noexcept {
  for (const auto& spec : kIkChainBooleans) if (spec.id == id) return &spec;
  return nullptr;
}
// Rest length: structural setup edited through ordinary property edits, never sampled.
inline constexpr std::string_view kBoneLength = "bone.length";
inline bool bone_property(std::string_view id) noexcept { return bone_number(id) || bone_boolean(id); }

// References may be empty (picked later, or cleared when their object is deleted).
inline bool valid_ik_chain(const IkChainSettings& v) noexcept {
  for (const auto& spec : kIkChainNumbers) {
    const double n = v.*spec.member;
    if (!std::isfinite(n) || n < spec.minimum || n > spec.maximum) return false;
  }
  const auto reference = [](const Uuid& id) { return id.text().empty() || is_uuid_v7(id.text()); };
  return reference(v.end_bone) && reference(v.end_target) && reference(v.bend_target) &&
      (v.end_target.text().empty() || v.end_target != v.bend_target);
}
inline bool valid_bone(const BoneIntent& v) noexcept {
  for (const auto& spec : kBoneNumbers) {
    const double n = v.*spec.member;
    if (!std::isfinite(n) || n < spec.minimum || n > spec.maximum) return false;
  }
  return std::isfinite(v.length) && v.length > 0 && v.length <= kMaximumBoneLength && v.limit_min <= v.limit_max &&
      std::isfinite(v.rest.position.x) && std::isfinite(v.rest.position.y) && std::isfinite(v.rest.rotation) &&
      std::isfinite(v.held_pose.position.x) && std::isfinite(v.held_pose.position.y) &&
      std::isfinite(v.held_pose.rotation);
}
}  // namespace vecto::core
