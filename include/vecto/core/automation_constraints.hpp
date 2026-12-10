#pragma once
// API-026 rigs and constraints (docs/slices/API-026-rigs-constraints.md): side-effect free describes of explicit
// owners' constraint tag stacks, Rig Bindings/Bones and Curves' Point Selection tags, and one native
// ConstraintCommands, DrawingLayerCommands (rig) or PointTagCommands command per edit over explicit IDs.
#include "vecto/core/animation_value.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/point_selection_tag.hpp"
#include "vecto/core/rig_binding_intent.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kConstraintTargets = 64, kConstraintAddTargets = 16, kConstraintDescribedTags = 256,
                             kConstraintValueEdits = 64, kPointTagAnchors = 4096;

struct ConstraintTargetView final {
  std::string id;
  std::optional<std::string> object, selection;
  double weight{};
  std::array<double, 5> offset{};  // x, y, rotation, scale_x, scale_y
};
struct ConstraintTagView final {
  std::string id, name, kind, space;
  std::size_t index{};
  bool enabled{};
  double strength{};
  std::array<bool, 5> channels{};  // position_x, position_y, rotation, scale_x, scale_y
  std::vector<ConstraintTargetView> targets;
  bool chain{};
  std::optional<std::string> end_bone, end_target, bend_target;
  std::vector<std::pair<std::string, AnimationValue>> values;  // member -> authored base value
  bool published{}, applied{};
  std::string problem, note;
};
struct ConstraintOwnerView final {
  std::string owner;
  std::vector<ConstraintTagView> tags;
};
struct ConstraintDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<ConstraintOwnerView> owners;
  bool truncated{};
  AutomationState state;
};

enum class ConstraintEditKind {
  add, remove, move, transfer, rename, set_target, add_target, remove_target, target_selection, ik_target, chain_end,
  switch_tags, switch_target, switch_space, set_offsets, reset_offsets, values
};
struct ConstraintValueEdit final {
  std::string tag, member;
  PropertyValue value;
};
struct ConstraintEditRequest final {
  ConstraintEditKind kind{ConstraintEditKind::add};
  std::vector<std::string> ids;      // add: owners; remove, switch_tags, offsets: tags
  std::vector<std::string> objects;  // add: target objects
  std::string constraint_kind, tag, entry, name;
  std::optional<std::string> object;  // retarget, IK target, chain end, selection, transfer destination; empty clears
  std::size_t index{};
  bool flag{};  // transfer: copy; switch_tags: on; ik_target: bend
  std::vector<ConstraintValueEdit> values;
};

// A single receipt for constraint, rig and Point Selection tag edits.
struct RigEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  bool committed{}, history_recorded{};
  std::string label;
  std::vector<std::string> created;
  AutomationState state;
};

struct RigBindingView final {
  std::string id, artwork, method;
  double influence{};
  std::vector<std::pair<std::string, double>> bones;  // Bone, influence
};
struct RigBoneView final {
  std::string id;
  double length{}, stretch{};
  std::vector<std::string> chains;  // IK Chain tags rooted at this Bone
};
struct RigDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<RigBindingView> bindings;
  std::vector<RigBoneView> bones;
  AutomationState state;
};

enum class RigEditKind { add_ik, ik_target, switch_ik, match, bind, rebind, method, reset_weights, bones, influence, mirror_weights };
struct RigEditRequest final {
  RigEditKind kind{RigEditKind::add_ik};
  std::vector<std::string> ids;    // switch_ik, match: IK Chain tags; bind: artwork; rebind, method, reset: bindings
  std::vector<std::string> bones;  // bind, bones
  std::string root, end, tag, binding;
  bool flag{};  // ik_target: bend; switch_ik: to IK; match: FK to IK; bind: hierarchy; mirror_weights: left to right
  std::optional<RigBindingMethod> method;
  std::vector<std::pair<std::string, std::string>> pairs;  // influence: (binding, Bone)
  double value{};
};

struct PointTagView final {
  std::string curve;
  std::vector<PointSelectionTag> tags;
};
struct PointTagDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<PointTagView> curves;
  AutomationState state;
};
enum class PointTagEditKind { create, rename, remove, members };
struct PointTagEditRequest final {
  PointTagEditKind kind{PointTagEditKind::create};
  std::string curve, tag, name;
  std::vector<std::string> anchors;
  PointMembershipAction action{PointMembershipAction::replace};
};
}  // namespace vecto::core
