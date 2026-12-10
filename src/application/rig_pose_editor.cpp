// Poses tag commands (ConstraintCommands; vecto/core/rig_poses.hpp, Stage 10c).
#include "vecto/core/constraint_commands.hpp"

#include "rig_pose_capture.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/property_link.hpp"
#include "vecto/core/rig_mirror.hpp"
#include "vecto/core/rig_poses.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vecto::core {
namespace {

std::string key_of(const RigPoseValue& value) { return value.owner.text() + '\n' + value.property; }

std::unordered_map<std::string, std::size_t> index_of(const std::vector<RigPoseValue>& values) {
  std::unordered_map<std::string, std::size_t> result;
  for (std::size_t i = 0; i < values.size(); ++i) result.emplace(key_of(values[i]), i);
  return result;
}

const ConstraintTag* poses_tag(const Document& document, const Uuid& id) {
  const auto* tag = document.object_constraints.tag(id);
  return tag && tag->kind == ObjectConstraintKind::poses ? tag : nullptr;
}

std::string unique_pose_name(const RigPoseSet& poses, std::string name, const Uuid& except = {}) {
  const auto taken = [&](const std::string& candidate) {
    return std::ranges::any_of(poses.poses, [&](const RigPose& pose) { return pose.id != except && pose.name == candidate; });
  };
  if (name.empty()) {
    for (std::size_t n = poses.poses.size() + 1;; ++n)
      if (!taken("Pose " + std::to_string(n))) return "Pose " + std::to_string(n);
  }
  if (!taken(name)) return name;
  for (std::size_t n = 2;; ++n)
    if (!taken(name + " " + std::to_string(n))) return name + " " + std::to_string(n);
}

// The pose's share of the blend as rig_pose_layer computes it: weight, normalized above
// a total of one, times Strength. Reads the displayed (keyed and driven) weights.
double effective_weight(const ConstraintTag& tag, const Uuid& pose) {
  double total = 0, own = 0;
  for (const auto& entry : tag.poses.poses) {
    const double weight = std::clamp(entry.weight, 0.0, 1.0);
    total += weight;
    if (entry.id == pose) own = weight;
  }
  if (!tag.enabled || total <= 0) return 0;
  return own * (total > 1 ? 1 / total : 1) * std::clamp(tag.strength, 0.0, 1.0);
}

std::optional<PropertyValue> property_value(std::string_view property, const AnimationValue& value) {
  if (const auto* number = std::get_if<double>(&value)) return *number;
  if (const auto* flag = std::get_if<bool>(&value)) return *flag;
  if (const auto* text = std::get_if<std::string>(&value)) return *text;
  if (const auto* color = std::get_if<Color>(&value)) return *color;
  if (const auto* integer = std::get_if<std::int64_t>(&value); integer && property == kNodeVisibility)
    return static_cast<Visibility>(*integer);
  return std::nullopt;
}

// `value` moved by `amount` of the pose's change from Neutral.
std::optional<AnimationValue> offset_value(std::string_view property, const AnimationValue& value,
                                           const AnimationValue& neutral, const AnimationValue& pose, double amount) {
  const auto blend = rig_pose_blend(property);
  if (blend == RigPoseBlend::step || std::holds_alternative<bool>(value) || std::holds_alternative<std::string>(value))
    return amount >= 0.5 ? std::optional{pose} : std::nullopt;
  if (const auto* d = std::get_if<double>(&value)) {
    const double n = std::get<double>(neutral), p = std::get<double>(pose);
    if (blend == RigPoseBlend::multiply && std::abs(n) > 1e-12 && p / n > 0) return *d * std::pow(p / n, amount);
    return *d + amount * (p - n);
  }
  if (const auto* d = std::get_if<std::int64_t>(&value))
    return static_cast<std::int64_t>(std::llround(double(*d) + amount * double(std::get<std::int64_t>(pose) - std::get<std::int64_t>(neutral))));
  if (const auto* d = std::get_if<Color>(&value)) {
    const auto& n = std::get<Color>(neutral);
    const auto& p = std::get<Color>(pose);
    auto result = *d;
    result.red += amount * (p.red - n.red);
    result.green += amount * (p.green - n.green);
    result.blue += amount * (p.blue - n.blue);
    result.alpha = std::clamp(result.alpha + amount * (p.alpha - n.alpha), 0.0, 1.0);
    return result;
  }
  return std::nullopt;
}

// The pose value that, at `share`, adds the rig's offset (`value` from Neutral) to `pose`.
std::optional<AnimationValue> folded_value(std::string_view property, const AnimationValue& value,
                                           const AnimationValue& neutral, const AnimationValue& pose, double share) {
  if (rig_pose_blend(property) == RigPoseBlend::step || std::holds_alternative<bool>(value) ||
      std::holds_alternative<std::string>(value))
    return value;
  if (const auto* d = std::get_if<double>(&value)) {
    const double n = std::get<double>(neutral), p = std::get<double>(pose);
    if (rig_pose_blend(property) == RigPoseBlend::multiply && std::abs(n) > 1e-12 && *d / n > 0 && p / n > 0)
      return p * std::pow(*d / n, 1 / share);
    return p + (*d - n) / share;
  }
  // Integers and colors fold as offsets of `pose` by the rig's change over `share`.
  return offset_value(property, pose, neutral, value, 1 / share);
}

}  // namespace

std::vector<RigPoseValue> keyed_pose_values(const EditorCore& editor, const Uuid& root) {
  auto keyed = editor.session_.document;
  apply_animation_samples(keyed, sample_animation_frame(editor.session_.document, editor.timeline_.current_frame),
                          keyed.mutation_revision() + 1, {});
  return rig_pose_values(keyed, root);
}

ActionResult write_rig_values(EditorCore& editor, const std::vector<RigPoseValue>& writes) {
  // One Attributes-style edit per object: keys where tracks are active or Auto Key is on.
  std::vector<Uuid> owners;
  for (const auto& write : writes)
    if (std::ranges::find(owners, write.owner) == owners.end()) owners.push_back(write.owner);
  for (const auto& object : owners) {
    std::vector<PropertyEdit> edits;
    for (const auto& write : writes)
      if (write.owner == object)
        if (auto value = property_value(write.property, write.value)) edits.push_back({write.property, std::move(*value)});
    if (edits.empty()) continue;
    if (const auto result = editor.apply_edits(edits, {object}); !result.ok)
      return {false, std::string(editor.session_.document.name_of(object)) + ": " + result.message};
  }
  return {true, {}};
}

ActionResult ConstraintCommands::commit_poses(const Uuid& id, RigPoseSet poses, const std::vector<RigPoseValue>& writes,
                                              std::string label) {
  if (editor_.session_.transaction) return {false, "Finish the active edit first"};
  const auto owner = editor_.session_.document.object_constraints.owner_of_tag(id);
  if (!owner) return {false, "The Poses tag no longer exists"};
  auto tags = editor_.session_.document.object_constraints.find(*owner)->tags;
  std::ranges::find(tags, id, &ConstraintTag::id)->poses = std::move(poses);
  auto candidate = editor_.session_.document;
  if (!candidate.object_constraints.set(*owner, std::move(tags)))
    return {false, "The rig is locked or the poses no longer match it"};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (auto result = write_rig_values(editor_, writes); !result.ok) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  }
  editor_.push_history(std::move(label), before);
  return {true, {}};
}

ActionResult ConstraintCommands::capture_pose(const Uuid& id, std::string name) {
  const auto& document = editor_.session_.document;
  const auto* tag = poses_tag(document, id);
  const auto owner = document.object_constraints.owner_of_tag(id);
  if (!tag || !owner) return {false, "Select a Poses tag"};
  auto poses = tag->poses;
  const auto neutral = index_of(poses.neutral);
  RigPose pose;
  pose.id = make_uuid_v7();
  std::vector<RigPoseValue> writes;
  for (auto& value : keyed_pose_values(editor_, *owner)) {
    const auto found = neutral.find(key_of(value));
    if (found == neutral.end()) {
      poses.neutral.push_back(std::move(value));  // new to the rig: part of Neutral
      continue;
    }
    if (!rig_pose_value_differs(value.value, poses.neutral[found->second].value)) continue;
    writes.push_back(poses.neutral[found->second]);
    pose.values.push_back(std::move(value));
  }
  if (pose.values.empty()) return {false, "Nothing differs from Neutral: pose the rig first, then Capture Pose"};
  if (poses.neutral.size() > kMaximumRigPoseValues)
    return {false, "This hierarchy has too many poseable values: put the Poses tag on a smaller part, such as the face"};
  if (poses.poses.size() >= kMaximumRigPoses) return {false, "A Poses tag holds at most 256 poses"};
  pose.name = unique_pose_name(poses, std::move(name));
  poses.poses.push_back(std::move(pose));
  return commit_poses(id, std::move(poses), writes, "Capture Pose");
}

ActionResult ConstraintCommands::update_pose(const Uuid& id, const Uuid& pose_id) {
  const auto& document = editor_.session_.document;
  const auto* tag = poses_tag(document, id);
  const auto owner = document.object_constraints.owner_of_tag(id);
  if (!tag || !owner) return {false, "Select a Poses tag"};
  const auto at = std::ranges::find(tag->poses.poses, pose_id, &RigPose::id);
  if (at == tag->poses.poses.end()) return {false, "The pose no longer exists"};
  // Weights as the blend uses them: keyed values, replaced where Link Property drives them.
  const auto* shown = poses_tag(editor_.session.displayed_document(), id);
  auto driven = shown ? *shown : *tag;
  for (const auto& write : editor_.node_graphs.graph_evaluation().writes)
    if (write.owner == *owner)
      for (auto& entry : driven.poses.poses)
        if (const auto* value = std::get_if<double>(&write.value); value && write.property == rig_pose_weight_address(id, entry.id))
          entry.weight = *value;
  const double share = effective_weight(driven, pose_id);
  if (share <= 1e-6) return {false, "Raise this pose's weight above 0% to update it from the rig"};
  auto poses = tag->poses;
  auto& pose = poses.poses[std::size_t(at - tag->poses.poses.begin())];
  const auto neutral = index_of(poses.neutral);
  auto stored = index_of(pose.values);
  std::vector<RigPoseValue> writes;
  for (auto& value : keyed_pose_values(editor_, *owner)) {
    const auto found = neutral.find(key_of(value));
    if (found == neutral.end()) {
      poses.neutral.push_back(std::move(value));
      continue;
    }
    const auto& n = poses.neutral[found->second];
    if (!rig_pose_value_differs(value.value, n.value)) continue;
    const auto existing = stored.find(key_of(value));
    const auto& current = existing == stored.end() ? n.value : pose.values[existing->second].value;
    auto folded = folded_value(value.property, value.value, n.value, current, share);
    if (!folded) continue;
    writes.push_back(n);
    if (existing != stored.end()) {
      pose.values[existing->second].value = std::move(*folded);
    } else {
      stored.emplace(key_of(value), pose.values.size());
      pose.values.push_back({value.owner, value.property, std::move(*folded)});
    }
  }
  if (writes.empty()) return {false, "Nothing differs from Neutral: adjust the rig on top of the pose, then Update"};
  // Values the update brought back to Neutral no longer belong to the pose.
  std::erase_if(pose.values, [&](const RigPoseValue& value) {
    return !rig_pose_value_differs(value.value, poses.neutral[neutral.at(key_of(value))].value);
  });
  return commit_poses(id, std::move(poses), writes, "Update Pose");
}

ActionResult ConstraintCommands::apply_pose(const Uuid& id, const Uuid& pose_id, double amount) {
  const auto& document = editor_.session_.document;
  const auto* tag = poses_tag(document, id);
  const auto owner = document.object_constraints.owner_of_tag(id);
  if (!tag || !owner) return {false, "Select a Poses tag"};
  const auto pose = std::ranges::find(tag->poses.poses, pose_id, &RigPose::id);
  if (pose == tag->poses.poses.end()) return {false, "The pose no longer exists"};
  const auto neutral = index_of(tag->poses.neutral);
  const auto current = keyed_pose_values(editor_, *owner);
  const auto now = index_of(current);
  std::vector<RigPoseValue> writes;
  for (const auto& value : pose->values) {
    const auto rig = now.find(key_of(value));
    const auto n = neutral.find(key_of(value));
    if (rig == now.end() || n == neutral.end()) continue;
    if (auto moved = offset_value(value.property, current[rig->second].value, tag->poses.neutral[n->second].value,
                                  value.value, amount))
      if (rig_pose_value_differs(*moved, current[rig->second].value))
        writes.push_back({value.owner, value.property, std::move(*moved)});
  }
  if (writes.empty()) return {false, "The rig already shows this pose"};
  return commit_poses(id, tag->poses, writes, "Apply Pose");
}

ActionResult ConstraintCommands::reset_to_neutral(const Uuid& id) {
  const auto& document = editor_.session_.document;
  const auto* tag = poses_tag(document, id);
  const auto owner = document.object_constraints.owner_of_tag(id);
  if (!tag || !owner) return {false, "Select a Poses tag"};
  const auto neutral = index_of(tag->poses.neutral);
  std::vector<RigPoseValue> writes;
  for (const auto& value : keyed_pose_values(editor_, *owner))
    if (const auto found = neutral.find(key_of(value));
        found != neutral.end() && rig_pose_value_differs(value.value, tag->poses.neutral[found->second].value))
      writes.push_back(tag->poses.neutral[found->second]);
  if (writes.empty()) return {false, "The rig is already at Neutral"};
  return commit_poses(id, tag->poses, writes, "Go to Neutral");
}

ActionResult ConstraintCommands::set_neutral(const Uuid& id) {
  const auto& document = editor_.session_.document;
  const auto* tag = poses_tag(document, id);
  const auto owner = document.object_constraints.owner_of_tag(id);
  if (!tag || !owner) return {false, "Select a Poses tag"};
  auto poses = tag->poses;
  poses.neutral = keyed_pose_values(editor_, *owner);
  const auto neutral = index_of(poses.neutral);
  for (auto& pose : poses.poses)
    std::erase_if(pose.values, [&](const RigPoseValue& value) { return !neutral.contains(key_of(value)); });
  return commit_poses(id, std::move(poses), {}, "Set Neutral");
}

ActionResult ConstraintCommands::duplicate_pose(const Uuid& id, const Uuid& pose_id) {
  const auto* tag = poses_tag(editor_.session_.document, id);
  if (!tag) return {false, "Select a Poses tag"};
  const auto at = std::ranges::find(tag->poses.poses, pose_id, &RigPose::id);
  if (at == tag->poses.poses.end()) return {false, "The pose no longer exists"};
  if (tag->poses.poses.size() >= kMaximumRigPoses) return {false, "A Poses tag holds at most 256 poses"};
  auto poses = tag->poses;
  auto copy = *at;
  copy.id = make_uuid_v7();
  copy.weight = 0;
  copy.name = unique_pose_name(poses, at->name + " Copy");
  poses.poses.insert(poses.poses.begin() + (at - tag->poses.poses.begin()) + 1, std::move(copy));
  return commit_poses(id, std::move(poses), {}, "Duplicate Pose");
}

ActionResult ConstraintCommands::mirror_pose(const Uuid& id, const Uuid& pose_id) {
  const auto& document = editor_.session_.document;
  const auto* tag = poses_tag(document, id);
  const auto owner = document.object_constraints.owner_of_tag(id);
  if (!tag || !owner) return {false, "Select a Poses tag"};
  const auto at = std::ranges::find(tag->poses.poses, pose_id, &RigPose::id);
  if (at == tag->poses.poses.end()) return {false, "The pose no longer exists"};
  if (tag->poses.poses.size() >= kMaximumRigPoses) return {false, "A Poses tag holds at most 256 poses"};
  const auto changes = mirror_rig_pose_changes(editor_.session.displayed_document(), rig_pose_scope(document, *owner),
                                               rig_pose_changes(tag->poses, *at));
  auto poses = tag->poses;
  const auto neutral = index_of(poses.neutral);
  RigPose mirrored{make_uuid_v7(), {}, 0, {}};
  for (const auto& change : changes) {
    const auto found = neutral.find(key_of({change.owner, change.property, {}}));
    if (found == neutral.end()) continue;
    const auto& base = poses.neutral[found->second];
    if (auto value = apply_rig_pose_change(change.property, base.value, change.change, 1, change.additive);
        value && rig_pose_value_differs(*value, base.value) &&
        std::ranges::none_of(mirrored.values, [&](const RigPoseValue& v) { return key_of(v) == key_of(base); }))
      mirrored.values.push_back({change.owner, change.property, std::move(*value)});
  }
  if (mirrored.values.empty()) return {false, "The mirrored pose changes nothing"};
  const auto name = mirrored_side_name(at->name);
  mirrored.name = unique_pose_name(poses, name == at->name ? at->name + " Mirrored" : name);
  poses.poses.insert(poses.poses.begin() + (at - tag->poses.poses.begin()) + 1, std::move(mirrored));
  return commit_poses(id, std::move(poses), {}, "Mirror Pose");
}

ActionResult ConstraintCommands::add_pose_slider(const Uuid& id, const Uuid& pose_id) {
  if (editor_.session_.transaction) return {false, "Finish the active edit first"};
  const auto& document = editor_.session_.document;
  const auto* tag = poses_tag(document, id);
  const auto owner = document.object_constraints.owner_of_tag(id);
  if (!tag || !owner) return {false, "Select a Poses tag"};
  const auto pose = std::ranges::find(tag->poses.poses, pose_id, &RigPose::id);
  if (pose == tag->poses.poses.end()) return {false, "The pose no longer exists"};
  const auto* board = document.owning_artboard(*owner);
  const auto parent = document.parent_of(*owner);
  const bool group = parent && document.find_group(*parent);
  const auto* siblings = document.children_of(group ? *parent : board->id);
  const auto at = siblings ? std::size_t(std::ranges::find(*siblings, *owner) - siblings->begin()) + 1 : 0;
  // Beside the owner, one row per existing slider of this tag.
  std::size_t row = 0;
  for (const auto& graph : document.object_of(*owner)->node_graphs)
    if (graph.preset == kPropertyLinkPreset) ++row;
  TransformIntent transform;
  const auto* own = document.transform_of(*owner);
  transform.position = {(own ? own->position.x : 0) + 160, (own ? own->position.y : 0) + 40 * double(row)};
  auto candidate = document;
  const auto slider = candidate.create_group({board->id, group ? parent : std::nullopt, at}, transform, pose->name);
  if (slider.text().empty()) return {false, "The slider could not be created here"};
  auto value = *candidate.find_group(slider);
  value.null_display.shape = NullShape::slider;
  value.null_display.size = 24;
  value.null_display.aspect = 4;
  if (!candidate.replace_group(slider, std::move(value)) ||
      !link_property_to_control(candidate, *owner, rig_pose_weight_address(id, pose_id), slider))
    return {false, "The pose's weight cannot be driven here"};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection = {{slider}, slider, slider};
  editor_.evaluate();
  editor_.push_history("Add Pose Slider", before);
  return {true, {}};
}

ActionResult ConstraintCommands::rename_pose(const Uuid& id, const Uuid& pose_id, std::string name) {
  const auto* tag = poses_tag(editor_.session_.document, id);
  if (!tag) return {false, "Select a Poses tag"};
  if (name.empty() || name.size() > 256) return {false, "Name the pose (up to 256 characters)"};
  auto poses = tag->poses;
  const auto at = std::ranges::find(poses.poses, pose_id, &RigPose::id);
  if (at == poses.poses.end()) return {false, "The pose no longer exists"};
  if (std::ranges::any_of(poses.poses, [&](const RigPose& other) { return other.id != pose_id && other.name == name; }))
    return {false, "Another pose of this tag is named " + name};
  if (at->name == name) return {true, {}};
  at->name = std::move(name);
  return commit_poses(id, std::move(poses), {}, "Rename Pose");
}

ActionResult ConstraintCommands::remove_pose(const Uuid& id, const Uuid& pose_id) {
  const auto* tag = poses_tag(editor_.session_.document, id);
  if (!tag) return {false, "Select a Poses tag"};
  auto poses = tag->poses;
  if (std::erase_if(poses.poses, [&](const RigPose& pose) { return pose.id == pose_id; }) == 0)
    return {false, "The pose no longer exists"};
  return commit_poses(id, std::move(poses), {}, "Delete Pose");
}

ActionResult ConstraintCommands::move_pose(const Uuid& id, const Uuid& pose_id, std::size_t index) {
  const auto* tag = poses_tag(editor_.session_.document, id);
  if (!tag) return {false, "Select a Poses tag"};
  auto poses = tag->poses;
  const auto at = std::ranges::find(poses.poses, pose_id, &RigPose::id);
  if (at == poses.poses.end()) return {false, "The pose no longer exists"};
  auto pose = std::move(*at);
  poses.poses.erase(at);
  poses.poses.insert(poses.poses.begin() + std::ptrdiff_t(std::min(index, poses.poses.size())), std::move(pose));
  if (poses == tag->poses) return {true, {}};
  return commit_poses(id, std::move(poses), {}, "Move Pose");
}

}  // namespace vecto::core
