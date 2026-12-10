#include "vecto/core/automation_bones.hpp"
#include "automation_command_scope.hpp"
#include "automation_rig_session.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/object_constraint.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

// API-042 (docs/slices/API-042-bones-setup-poses.md): Poses tags through the Poses controls' ConstraintCommands, and a
// pose library asset applied like the Assets panel's Apply Pose (Mirrored). The Poses tag itself is added with API-026's
// constraint add (kind "poses"); pose weights are its keyable `constraint_tag.<tag>.pose.<pose>.weight` members.
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

const ConstraintTag* poses_tag(const Document& document, std::string_view id) {
  for (const auto& stack : document.object_constraints.all())
    for (const auto& tag : stack.tags)
      if (tag.id.text() == id) return &tag;
  return nullptr;
}
std::vector<Uuid> pose_ids(const Document& document, const Uuid& tag) {
  std::vector<Uuid> ids;
  if (const auto* found = document.object_constraints.tag(tag))
    for (const auto& pose : found->poses.poses) ids.push_back(pose.id);
  return ids;
}
std::vector<Uuid> node_ids(const Document& document) {
  const auto order = document.visible_order();
  return {order.begin(), order.end()};
}
}  // namespace

PoseDescribeResult AutomationCommands::describe_poses(std::span<const std::string> targets) const {
  PoseDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (targets.empty() || targets.size() > kBoneTargets) { result.refusal = refuse("limit_exceeded", "Describe 1 to 64 targets"); return result; }
  const auto& document = editor_.session_.document;
  std::unordered_map<std::string_view, Uuid> nodes;
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> tags;
  const auto add = [&](const ConstraintTag& tag) {
    if (tag.kind == ObjectConstraintKind::poses && std::ranges::find(tags, tag.id) == tags.end()) tags.push_back(tag.id);
  };
  for (const auto& target : targets) {
    if (const auto found = nodes.find(target); found != nodes.end()) {
      if (const auto* stack = document.object_constraints.find(found->second))
        for (const auto& tag : stack->tags) add(tag);
    } else if (const auto* tag = poses_tag(document, target); tag && tag->kind == ObjectConstraintKind::poses) {
      add(*tag);
    } else {
      result.refused.push_back({target, {}, tag ? "wrong_kind" : "not_found"});
    }
  }
  if (!result.refused.empty()) { result.refusal = refuse("refused_targets", "Name objects or Poses tags"); return result; }
  for (const auto& id : tags) {
    const auto& tag = *document.object_constraints.tag(id);
    auto& view = result.tags.emplace_back();
    view.id = id.text();
    view.owner = document.object_constraints.owner_of_tag(id)->text();
    view.name = tag.name;
    view.neutral_count = tag.poses.neutral.size();
    for (const auto& pose : tag.poses.poses) {
      auto& entry = view.poses.emplace_back();
      entry.id = pose.id.text();
      entry.name = pose.name;
      entry.weight = pose.weight;
      entry.value_count = pose.values.size();
      entry.values.assign(pose.values.begin(),
                          pose.values.begin() + static_cast<std::ptrdiff_t>(std::min(pose.values.size(), kPoseDescribedValues)));
    }
  }
  return result;
}

RigEditReceipt AutomationCommands::edit_poses(const AutomationState& expected, const PoseEditRequest& request) {
  auto& session = editor_.session_;
  auto& rig = editor_.drawing_layers;
  RigEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (!request.flags.setup && rig.rig_setup_mode())
    return finish(refuse("setup_mode_on", "The desktop is in Setup Mode: pass setup=true, or leave Setup Mode there"));
  if (session.transaction) return finish(refuse("busy", "Finish the active edit first"));
  using Kind = PoseEditKind;
  const auto kind = request.kind;
  const auto& document = session.document;
  const auto* tag = poses_tag(document, request.tag);
  if (!tag) receipt.refused.push_back({request.tag, {}, "not_found"});
  else if (tag->kind != ObjectConstraintKind::poses) receipt.refused.push_back({request.tag, {}, "wrong_kind"});
  const bool needs_pose = kind != Kind::capture && kind != Kind::reset_neutral && kind != Kind::set_neutral;
  std::optional<Uuid> pose;
  if (tag && needs_pose) {
    const auto found = std::ranges::find_if(tag->poses.poses, [&](const RigPose& p) { return p.id.text() == request.pose; });
    if (found == tag->poses.poses.end()) receipt.refused.push_back({request.pose, {}, "not_found"});
    else pose = found->id;
  }
  if (!receipt.refused.empty()) return finish(refuse("refused_targets", "Name a Poses tag and one of its poses"));
  if (kind == Kind::apply && !(std::isfinite(request.amount) && request.amount >= 0 && request.amount <= 1))
    return finish(refuse("out_of_range", "Apply amount is 0 to 1"));
  if (kind == Kind::rename && request.name.empty()) return finish(refuse("invalid_request", "Name the pose"));

  const auto id = tag->id;
  const auto poses_before = pose_ids(document, id);
  const auto nodes_before = node_ids(document);
  AutomationRigSession rig_session(rig, request.flags);
  AutomationCommandScope scope(editor_);
  auto& constraints = editor_.constraints;
  ActionResult result = request.flags.setup ? rig_session.enter_setup() : ActionResult{true, {}};
  if (result.ok) switch (kind) {
    case Kind::capture: result = constraints.capture_pose(id, request.name); break;
    case Kind::update: result = constraints.update_pose(id, *pose); break;
    case Kind::apply: result = constraints.apply_pose(id, *pose, request.amount); break;
    case Kind::reset_neutral: result = constraints.reset_to_neutral(id); break;
    case Kind::set_neutral: result = constraints.set_neutral(id); break;
    case Kind::duplicate: result = constraints.duplicate_pose(id, *pose); break;
    case Kind::mirror: result = constraints.mirror_pose(id, *pose); break;
    case Kind::add_slider: result = constraints.add_pose_slider(id, *pose); break;
    case Kind::rename: result = constraints.rename_pose(id, *pose, request.name); break;
    case Kind::remove: result = constraints.remove_pose(id, *pose); break;
    case Kind::move: result = constraints.move_pose(id, *pose, request.index); break;
  }
  if (result.ok) result = rig_session.restore_setup();
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) {
    (void)rig_session.restore_setup();
    return finish(refuse("operation_failed", result.message));
  }
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  for (const auto& created : pose_ids(session.document, id))
    if (std::ranges::find(poses_before, created) == poses_before.end()) receipt.created.emplace_back(created.text());
  const std::unordered_set<Uuid> old(nodes_before.begin(), nodes_before.end());
  for (const auto& node : session.document.visible_order())
    if (!old.contains(node)) receipt.created.emplace_back(node.text());
  return finish();
}

RigEditReceipt AutomationCommands::apply_pose_asset(const AutomationState& expected, std::span<const std::string> targets,
                                                    const Document& source, bool mirrored, double amount,
                                                    const BoneSessionFlags& flags) {
  auto& session = editor_.session_;
  auto& rig = editor_.drawing_layers;
  RigEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (!flags.setup && rig.rig_setup_mode())
    return finish(refuse("setup_mode_on", "The desktop is in Setup Mode: pass setup=true, or leave Setup Mode there"));
  if (targets.empty() || targets.size() > kBoneTargets) return finish(refuse("limit_exceeded", "Name 1 to 64 targets"));
  if (!(std::isfinite(amount) && amount >= 0 && amount <= 1)) return finish(refuse("out_of_range", "Amount is 0 to 1"));
  std::unordered_map<std::string_view, Uuid> nodes;
  for (const auto& id : session.document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  for (const auto& target : targets) {
    const auto found = nodes.find(target);
    if (found == nodes.end()) receipt.refused.push_back({target, {}, "not_found"});
    else if (std::ranges::find(ids, found->second) != ids.end()) receipt.refused.push_back({target, {}, "duplicate"});
    else ids.push_back(found->second);
  }
  if (!receipt.refused.empty()) return finish(refuse("refused_targets", "One or more IDs do not exist; nothing changed"));
  AutomationRigSession rig_session(rig, flags);
  AutomationCommandScope scope(editor_);
  ActionResult result = flags.setup ? rig_session.enter_setup() : ActionResult{true, {}};
  if (result.ok) {
    scope.context(ids);
    result = rig.apply_library_pose(source, mirrored, amount);
  }
  if (result.ok) result = rig_session.restore_setup();
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) {
    (void)rig_session.restore_setup();
    return finish(refuse("operation_failed", result.message));
  }
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  return finish();
}
}  // namespace vecto::core
