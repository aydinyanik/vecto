#include "vecto/application/native_asset.hpp"
#include "vecto/core/automation_libraries.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_poses.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <unordered_map>

// API-019: the document side of the asset library — the plan and commit of Save Selection to Library for
// explicit roots and Insert Native Asset through create()'s context. The desktop reads and writes the library
// on its worker (docs/slices/API-019-libraries.md).
namespace vecto::core {
namespace {
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }
}  // namespace

LibrarySavePlan AutomationCommands::plan_library_save(const AutomationState& expected, const LibrarySaveRequest& request) const {
  LibrarySavePlan plan;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    plan.refusal = std::move(refusal);
    plan.state = state();
    return plan;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = editor_.session_.document;
  if (!request.pose_tag.empty()) {
    // API-042 Save Pose to Library: the tag's owner with only that pose (the Poses controls' save).
    const ConstraintTag* tag = nullptr;
    for (const auto& stack : document.object_constraints.all())
      for (const auto& entry : stack.tags)
        if (entry.id.text() == request.pose_tag) tag = &entry;
    const auto pose = tag ? std::ranges::find_if(tag->poses.poses, [&](const RigPose& p) { return p.id.text() == request.pose; })
                          : std::vector<RigPose>::const_iterator{};
    if (!tag || tag->kind != ObjectConstraintKind::poses) plan.refused.push_back({request.pose_tag, {}, tag ? "wrong_kind" : "not_found"});
    else if (pose == tag->poses.poses.end()) plan.refused.push_back({request.pose, {}, "not_found"});
    if (!plan.refused.empty()) return finish(refuse("refused_targets", "Name a Poses tag and one of its poses"));
    plan.roots = {*document.object_constraints.owner_of_tag(tag->id)};
    plan.snapshot = editor_.document_for_save();
    if (!isolate_rig_pose(plan.snapshot, tag->id, pose->id))
      return finish(refuse("operation_failed", "The pose could not be prepared for the library"));
    return finish();
  }
  if (request.targets.empty() || request.targets.size() > kLibraryRoots) return finish(refuse("limit_exceeded", "Name 1 to 64 targets"));
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<Uuid> ids;
  const ArtboardIntent* board = nullptr;
  for (const auto& name : request.targets) {
    const auto found = nodes.find(name);
    if (found == nodes.end()) { plan.refused.push_back({name, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { plan.refused.push_back({name, {}, "duplicate"}); continue; }
    const auto* owner = document.owning_artboard(found->second);
    if (!owner || (board && board->id != owner->id)) { plan.refused.push_back({name, {}, "not_applicable"}); continue; }
    board = owner;
    ids.push_back(found->second);
  }
  if (!plan.refused.empty()) return finish(refuse("refused_targets", "Save roots must exist on one artboard; nothing changed"));
  plan.roots = document.hierarchy_roots(ids);
  if (plan.roots.empty()) return finish(refuse("not_applicable", "The targets have no hierarchy roots"));
  application::NativeAssetInfo info;
  info.source_roots = plan.roots;
  for (const auto& input : request.inputs) {
    LibraryPlannedInput planned{make_uuid_v7(), input.name, {}, input.referenced, input.required, input.collection, input.accepted_kinds};
    for (const auto& name : input.defaults) {
      const auto found = nodes.find(name);
      if (found == nodes.end()) plan.refused.push_back({name, {}, "not_found"});
      else planned.defaults.push_back(found->second);
    }
    info.inputs.push_back({planned.id, planned.name,
        planned.referenced ? application::SetupInputBinding::referenced : application::SetupInputBinding::owned,
        planned.required, planned.collection, planned.defaults, planned.accepted_kinds});
    plan.inputs.push_back(std::move(planned));
  }
  if (!plan.refused.empty()) return finish(refuse("refused_targets", "Input defaults must exist; nothing changed"));
  try { application::validate_setup_inputs(document, info); }
  catch (const std::invalid_argument& error) { return finish(refuse("invalid_request", error.what())); }
  plan.snapshot = editor_.document_for_save();
  return finish();
}

LibraryReceipt AutomationCommands::save_library_asset(const AutomationState& expected,
                                                      std::shared_ptr<const AssetLibraryEdit> edit) {
  LibraryReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto history = editor_.session_.history_revision;
  const auto result = editor_.publish_native_asset(editor_.session_.document.id(), std::move(edit));
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  receipt.committed = true;
  receipt.history_recorded = editor_.session_.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

HierarchyReceipt AutomationCommands::place_library_asset(const AutomationState& expected, const CreateRequest& context,
                                                         const application::NativeAsset& asset, const std::string& name) {
  if (context.mode == CreationMode::selection_aware) {
    HierarchyReceipt receipt;
    receipt.refusal = refuse("invalid_request", "Asset insertion takes normal, child, parent or sibling");
    receipt.state = state();
    return receipt;
  }
  return create_in_context(expected, context, false, [&](CreationMode mode) {
    return editor_.import_native_asset(asset, name, mode);
  });
}

HierarchyReceipt AutomationCommands::apply_library_preset(const AutomationState& expected, const application::NativeAsset& asset,
                                                          const std::string& name,
                                                          const std::vector<LibraryInputAssignment>& assignments) {
  HierarchyReceipt receipt;
  const auto& document = editor_.session_.document;
  std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  std::vector<application::SetupInputAssignment> resolved;
  for (const auto& assignment : assignments) {
    const auto input = std::ranges::find_if(asset.info.inputs, [&](const auto& entry) { return entry.id.text() == assignment.input; });
    if (input == asset.info.inputs.end()) { receipt.refused.push_back({assignment.input, {}, "not_found"}); continue; }
    application::SetupInputAssignment value{input->id, {}};
    for (const auto& object : assignment.objects) {
      const auto found = nodes.find(object);
      if (found == nodes.end()) receipt.refused.push_back({object, {}, "not_found"});
      else value.objects.push_back(found->second);
    }
    resolved.push_back(std::move(value));
  }
  if (!receipt.refused.empty()) {
    receipt.refusal = refuse("refused_targets", "Inputs and their objects must exist; nothing changed");
    receipt.state = state();
    return receipt;
  }
  return create_in_context(expected, {}, false, [&](CreationMode) { return editor_.apply_setup_preset(asset, name, resolved); });
}
}  // namespace vecto::core
