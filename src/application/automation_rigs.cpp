#include "vecto/core/automation_constraints.hpp"
#include "automation_command_scope.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/point_tag_commands.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

// API-026 (docs/slices/API-026-rigs-constraints.md): Rig Bindings, Bones and IK chains, and Curves' Point Selection
// tags, through the desktop's Objects › Rig and Point Selection tag commands. Commands that act on the selection get
// the explicit IDs as their context; the caller's selection is restored, also in the recorded step.
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
using Ids = std::unordered_map<std::string_view, Uuid>;
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

Ids node_index(const Document& document) {
  Ids nodes;  // untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}
std::vector<Uuid> resolve(const Ids& index, std::span<const std::string> names, std::vector<PropertyTargetRefusal>& refused) {
  std::vector<Uuid> ids;
  for (const auto& name : names) {
    const auto found = index.find(name);
    if (found == index.end()) refused.push_back({name, {}, "not_found"});
    else if (std::ranges::find(ids, found->second) != ids.end()) refused.push_back({name, {}, "duplicate"});
    else ids.push_back(found->second);
  }
  return ids;
}
const BendIntent* binding_of(const Document& document, const Uuid& id) {
  const auto* bend = document.find_bend(id);
  return bend && bend->kind == DeformerKind::rig_binding ? bend : nullptr;
}
// Rig Bindings directly under `id` (the desktop's rule for bound artwork).
std::vector<Uuid> bindings_under(const Document& document, const Uuid& id) {
  std::vector<Uuid> result;
  if (const auto* children = document.children_of(id))
    for (const auto& child : *children)
      if (binding_of(document, child)) result.push_back(child);
  return result;
}
}  // namespace

RigDescribeResult AutomationCommands::describe_rigs(std::span<const std::string> targets) const {
  RigDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (targets.empty() || targets.size() > kConstraintTargets) { result.refusal = refuse("limit_exceeded", "Describe 1 to 64 targets"); return result; }
  const auto& document = editor_.session_.document;
  const auto ids = resolve(node_index(document), targets, result.refused);
  if (!result.refused.empty()) { result.refusal = refuse("refused_targets", "One or more IDs do not exist"); return result; }
  const auto add_binding = [&](const Uuid& id) {
    if (std::ranges::any_of(result.bindings, [&](const RigBindingView& b) { return b.id == id.text(); })) return;
    const auto& rig = binding_of(document, id)->rig_binding;
    auto& view = result.bindings.emplace_back();
    view.id = id.text();
    if (const auto parent = document.parent_of(id)) view.artwork = parent->text();
    view.method = rig_binding_method_name(rig.method);
    view.influence = rig.influence;
    for (const auto& bone : rig.route) view.bones.emplace_back(std::string(bone.bone.text()), bone.influence);
  };
  for (const auto& id : ids) {
    if (binding_of(document, id)) add_binding(id);
    for (const auto& binding : bindings_under(document, id)) add_binding(binding);
    if (const auto* bone = bone_of(document, id)) {
      auto& view = result.bones.emplace_back();
      view.id = id.text();
      view.length = bone->length;
      view.stretch = bone->stretch;
      if (const auto* stack = document.object_constraints.find(id))
        for (const auto& tag : stack->tags)
          if (tag.kind == ObjectConstraintKind::ik_chain) view.chains.emplace_back(tag.id.text());
    }
  }
  return result;
}

RigEditReceipt AutomationCommands::edit_rigs(const AutomationState& expected, const RigEditRequest& request) {
  auto& session = editor_.session_;
  RigEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  using Kind = RigEditKind;
  const auto kind = request.kind;
  const auto& document = session.document;
  const auto nodes = node_index(document);
  auto& refused = receipt.refused;
  const auto per = [&](const Uuid& id, const char* code) { refused.push_back({std::string(id.text()), {}, code}); };
  if (request.ids.size() > kConstraintTargets || request.bones.size() > kConstraintTargets ||
      request.pairs.size() > kConstraintTargets)
    return finish(refuse("limit_exceeded", "Name at most 64 IDs, Bones or pairs"));
  const auto one = [&](const std::string& name) -> std::optional<Uuid> {
    const auto found = nodes.find(name);
    if (found == nodes.end()) { refused.push_back({name, {}, "not_found"}); return std::nullopt; }
    return found->second;
  };
  const auto bones_of = [&](std::span<const std::string> names) {
    auto bones = resolve(nodes, names, refused);
    for (const auto& id : bones) if (!bone_of(document, id)) per(id, "not_bone");
    return bones;
  };
  const auto bindings_of = [&](std::span<const std::string> names) {
    auto bindings = resolve(nodes, names, refused);
    for (const auto& id : bindings) if (!binding_of(document, id)) per(id, "not_binding");
    return bindings;
  };
  // IK Chain tags by ID (tags are components, not nodes) and their owners.
  std::vector<Uuid> chains, owners;
  const auto chains_of = [&](std::span<const std::string> names) {
    for (const auto& name : names) {
      bool found{};
      for (const auto& stack : document.object_constraints.all())
        for (const auto& tag : stack.tags)
          if (tag.id.text() == name) {
            found = true;
            if (tag.kind != ObjectConstraintKind::ik_chain) per(tag.id, "wrong_kind");
            else if (std::ranges::find(chains, tag.id) == chains.end()) {
              chains.push_back(tag.id);
              if (std::ranges::find(owners, stack.owner) == owners.end()) owners.push_back(stack.owner);
            }
          }
      if (!found) refused.push_back({name, {}, "not_found"});
    }
  };

  std::optional<Uuid> root, end, binding;
  std::vector<Uuid> ids, bones;
  std::vector<std::pair<Uuid, Uuid>> pairs;
  switch (kind) {
    case Kind::add_ik:
      root = one(request.root);
      end = one(request.end);
      if (root && !bone_of(document, *root)) per(*root, "not_bone");
      if (end && !bone_of(document, *end)) per(*end, "not_bone");
      break;
    case Kind::ik_target: case Kind::switch_ik: case Kind::match:
      if (kind == Kind::ik_target) chains_of(std::span{&request.tag, 1});
      else if (request.ids.empty()) return finish(refuse("limit_exceeded", "Name 1 to 64 IK Chain tags"));
      else chains_of(request.ids);
      break;
    case Kind::bind:
      if (request.ids.empty() || request.bones.empty()) return finish(refuse("limit_exceeded", "Name the artwork and its Bones"));
      ids = resolve(nodes, request.ids, refused);
      for (const auto& id : ids) if (bone_of(document, id)) per(id, "not_eligible");
      bones = bones_of(request.bones);
      break;
    case Kind::rebind: case Kind::method: case Kind::reset_weights: case Kind::mirror_weights:
      if (request.ids.empty()) return finish(refuse("limit_exceeded", "Name 1 to 64 Rig Bindings"));
      if (kind == Kind::method && !request.method) return finish(refuse("invalid_request", "Name the binding method"));
      ids = bindings_of(request.ids);
      break;
    case Kind::bones:
      if (request.bones.empty()) return finish(refuse("limit_exceeded", "Name 1 to 64 Bones"));
      if ((binding = one(request.binding)) && !binding_of(document, *binding)) per(*binding, "not_binding");
      bones = bones_of(request.bones);
      break;
    case Kind::influence:
      if (request.pairs.empty()) return finish(refuse("limit_exceeded", "Name 1 to 64 binding/Bone pairs"));
      if (!std::isfinite(request.value) || request.value < 0 || request.value > 1)
        return finish(refuse("out_of_range", "Bone Influence is 0 to 1"));
      for (const auto& [b, bone] : request.pairs) {
        const auto first = one(b), second = one(bone);
        if (!first || !second) continue;
        const auto* rig = binding_of(document, *first);
        if (!rig) per(*first, "not_binding");
        else if (std::ranges::none_of(rig->rig_binding.route, [&](const RigBindingBone& r) { return r.bone == *second; }))
          per(*second, "not_bone");
        else pairs.emplace_back(*first, *second);
      }
      break;
  }
  if (!refused.empty()) return finish(refuse("refused_targets", "One or more IDs cannot be used; nothing changed"));

  AutomationCommandScope scope(editor_);
  auto& rig = editor_.drawing_layers;
  ActionResult result{true, {}};
  const auto stack_tags = [&](const Uuid& id) {
    std::vector<Uuid> result_tags;
    if (const auto* stack = session.document.object_constraints.find(id))
      for (const auto& tag : stack->tags) result_tags.push_back(tag.id);
    return result_tags;
  };
  switch (kind) {
    case Kind::add_ik: {
      const auto before = stack_tags(*root);
      result = rig.add_rig_chain(*root, *end);
      if (result.ok)
        for (const auto& id : stack_tags(*root))
          if (std::ranges::find(before, id) == before.end()) {
            receipt.created.emplace_back(id.text());
            receipt.created.emplace_back(session.document.object_constraints.tag(id)->ik.end_target.text());
          }
      break;
    }
    case Kind::ik_target:
      result = rig.create_ik_target(chains.front(), request.flag);
      if (result.ok) {
        const auto& ik = session.document.object_constraints.tag(chains.front())->ik;
        receipt.created.emplace_back((request.flag ? ik.bend_target : ik.end_target).text());
      }
      break;
    case Kind::switch_ik: scope.context(owners, chains); result = rig.switch_rig_chain(request.flag); break;
    case Kind::match:
      scope.context(owners, chains);
      result = request.flag ? rig.match_direct_to_target() : rig.match_target_to_direct();
      break;
    case Kind::bind: {
      auto selection = ids;
      selection.insert(selection.end(), bones.begin(), bones.end());
      scope.context(selection);
      result = rig.bind_to_bones(request.method, request.flag);
      if (result.ok)
        for (const auto& art : ids)
          for (const auto& created : bindings_under(session.document, art)) receipt.created.emplace_back(created.text());
      break;
    }
    case Kind::rebind: scope.context(ids); result = rig.rebind_rig(); break;
    case Kind::method: scope.context(ids); result = rig.set_rig_binding_method(*request.method); break;
    case Kind::reset_weights: scope.context(ids); result = rig.reset_rig_weights(); break;
    case Kind::mirror_weights: scope.context(ids); result = rig.mirror_rig_weights(request.flag); break;
    case Kind::bones: result = rig.set_rig_binding_bones(*binding, bones); break;
    case Kind::influence: result = rig.set_rig_bone_influence(pairs, request.value); break;
  }
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) { receipt.created.clear(); return finish(refuse("operation_failed", result.message)); }
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  return finish();
}

PointTagDescribeResult AutomationCommands::describe_point_tags(std::span<const std::string> curves) const {
  PointTagDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (curves.empty() || curves.size() > kConstraintTargets) { result.refusal = refuse("limit_exceeded", "Describe 1 to 64 Curves"); return result; }
  const auto& document = editor_.session_.document;
  const auto ids = resolve(node_index(document), curves, result.refused);
  for (const auto& id : ids) if (!document.find_path(id)) result.refused.push_back({std::string(id.text()), {}, "not_curve"});
  if (!result.refused.empty()) { result.refusal = refuse("refused_targets", "One or more IDs are not authored Curves"); return result; }
  for (const auto& id : ids) result.curves.push_back({std::string(id.text()), document.find_path(id)->point_selection_tags});
  return result;
}

RigEditReceipt AutomationCommands::edit_point_tags(const AutomationState& expected, const PointTagEditRequest& request) {
  auto& session = editor_.session_;
  RigEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  using Kind = PointTagEditKind;
  const auto& document = session.document;
  auto& refused = receipt.refused;
  if (request.anchors.size() > kPointTagAnchors) return finish(refuse("limit_exceeded", "Name at most 4096 anchors"));
  if ((request.kind == Kind::create || request.kind == Kind::rename) &&
      (request.name.empty() || request.name.size() > 256 || request.name.find_first_not_of(" \t\r\n") == std::string::npos))
    return finish(refuse("invalid_request", "A tag name has 1 to 256 bytes of text"));
  const auto nodes = node_index(document);
  const auto found = nodes.find(request.curve);
  if (found == nodes.end()) {
    refused.push_back({request.curve, {}, "not_found"});
    return finish(refuse("refused_targets", "The Curve does not exist; nothing changed"));
  }
  const auto curve = found->second;
  const auto* path = document.find_path(curve);
  if (!path) {
    refused.push_back({request.curve, {}, "not_curve"});
    return finish(refuse("refused_targets", "Point Selection tags belong to authored Curves; nothing changed"));
  }
  // Anchors by ID with their contours.
  std::vector<PathComponentRef> refs;
  std::vector<Uuid> anchors;
  for (const auto& name : request.anchors) {
    bool known{};
    for (const auto& contour : path->contours)
      for (const auto& anchor : contour.anchors)
        if (anchor.id.text() == name && !known) {
          known = true;
          refs.push_back({curve, contour.id, anchor.id, PathComponent::anchor});
          anchors.push_back(anchor.id);
        }
    if (!known) refused.push_back({name, {}, "not_found"});
  }
  std::optional<PointSelectionTagRef> tag;
  if (request.kind != Kind::create) {
    for (const auto& value : path->point_selection_tags)
      if (value.id.text() == request.tag) tag = PointSelectionTagRef{curve, value.id};
    if (!tag) refused.push_back({request.tag, {}, "not_found"});
  }
  if (!refused.empty()) return finish(refuse("refused_targets", "One or more IDs cannot be used; nothing changed"));

  AutomationCommandScope scope(editor_);
  auto& points = editor_.point_tags;
  scope.curve_context(curve, tag, request.kind == Kind::create ? refs : std::vector<PathComponentRef>{});
  ActionResult result{true, {}};
  switch (request.kind) {
    case Kind::create:
      result = points.create_point_selection_tag(request.name);
      if (result.ok && session.selected_point_tag) receipt.created.emplace_back(session.selected_point_tag->tag.text());
      break;
    case Kind::rename: result = points.rename_point_selection_tag(request.name); break;
    case Kind::remove: result = points.delete_point_selection_tag(); break;
    case Kind::members: result = points.edit_point_tag_members(request.action, anchors); break;
  }
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) { receipt.created.clear(); return finish(refuse("operation_failed", result.message)); }
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  return finish();
}

}  // namespace vecto::core
