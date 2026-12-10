#pragma once
// API-042 Bones, Setup Mode and poses (docs/slices/API-042-bones-setup-poses.md): side-effect free describes of the
// Bones under explicit targets and of Poses tags, and one desktop command per edit (Objects › Rig › Bone and its
// gestures, the Bone quick bar, Objects › Rig, the Poses tag controls and the pose library). Setup Mode, Mirror Bones,
// Mirror Posing and the Mirror Bones settings are the desktop's session state, not document state: each edit names
// them explicitly and the desktop's own state is restored afterwards.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_constraints.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/rig_poses.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kBoneTargets = 64, kBoneTips = 64, kBoneDescribed = 512, kBoneValueEdits = 64,
                             kPoseDescribedValues = 64;

// The desktop's rig session state an edit runs in (restored afterwards). Drawing, extruding and joint moves always run
// in Setup Mode, as the desktop's gestures do.
struct BoneSessionFlags final {
  bool setup{}, mirror_bones{}, mirror_posing{};
  std::optional<RigMirrorSettings> mirror_settings;  // empty: the desktop's current settings
};

enum class BoneSpace : std::uint8_t { world, artboard };

struct BoneView final {
  std::string id, name, parent, artboard;  // parent: empty at the artboard's top level
  bool parent_bone{}, joined{};           // the parent is a Bone; the base lies on its tip
  double length{}, stretch{}, rotation{}, rest_rotation{};
  Point position{}, rest_position{};  // local (parent space): the authored FK pose and the captured rest
  Point base{}, tip{}, shown_base{}, shown_tip{};  // authored and displayed (posed) placement in the asked space
  std::string partner;                // live-symmetry partner, empty without one
  std::vector<std::string> chains;    // IK Chain tags rooted at this Bone
};
struct BoneDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  BoneSessionFlags session;  // the desktop's current state (mirror_settings always set)
  BoneSpace space{BoneSpace::world};
  std::vector<BoneView> bones;
  bool truncated{};
  AutomationState state;
};

enum class BoneEditKind : std::uint8_t {
  draw, extrude, move_joint, set, divide, dissolve, reverse, mirror, mirror_rig, make_symmetric, break_symmetry,
  capture_rest, reset_pose, preset, behavior
};
struct BoneValueEdit final {
  std::string bone, property;
  PropertyValue value;
};
struct BoneEditRequest final {
  BoneEditKind kind{BoneEditKind::draw};
  BoneSessionFlags flags;
  CreateRequest context;            // draw, preset: API-006 insertion mode and references
  std::vector<std::string> ids;     // Bones or rig objects
  std::string bone;                 // extrude: the parent Bone; move_joint: the joint's Bone
  std::optional<Point> base;        // draw
  std::vector<Point> tips;          // draw, extrude: one Bone per tip, each continuing from the previous one
  Point point{};                    // move_joint
  BoneSpace space{BoneSpace::world};
  bool flag{};  // extrude: at the base; move_joint: the tip; mirror: hierarchy; mirror_rig: in place
  RigPreset preset{RigPreset::smooth_limb};
  RigBehavior behavior{RigBehavior::stretch};
  std::vector<BoneValueEdit> values;  // set
};

struct PoseView final {
  std::string id, name;
  double weight{};
  std::size_t value_count{};
  std::vector<RigPoseValue> values;  // the first kPoseDescribedValues
};
struct PosesTagView final {
  std::string id, owner, name;
  std::size_t neutral_count{};
  std::vector<PoseView> poses;
};
struct PoseDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<PosesTagView> tags;
  AutomationState state;
};
enum class PoseEditKind : std::uint8_t {
  capture, update, apply, reset_neutral, set_neutral, duplicate, mirror, add_slider, rename, remove, move
};
struct PoseEditRequest final {
  PoseEditKind kind{PoseEditKind::capture};
  BoneSessionFlags flags;
  std::string tag, pose, name;
  double amount{1};
  std::size_t index{};
};
}  // namespace vecto::core
