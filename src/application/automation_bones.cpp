#include "vecto/core/automation_bones.hpp"
#include "automation_command_scope.hpp"
#include "automation_rig_session.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

// API-042 (docs/slices/API-042-bones-setup-poses.md): Bones through Objects › Rig › Bone (the drag and the Alt-drag
// from a joint), Setup Mode joint moves, the Bone quick bar and the Objects › Rig commands. Commands that act on the
// selection get the explicit IDs as their context; the caller's selection is restored, also in the recorded step;
// several native steps merge into one.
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
// Every node in hierarchy order (artboards in order), for created-node receipts.
std::vector<Uuid> all_nodes(const Document& document) {
  std::vector<Uuid> nodes;
  const auto walk = [&](auto&& self, const Uuid& id) -> void {
    nodes.push_back(id);
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  for (const auto& board : document.artboards())
    for (const auto& id : board.children) walk(walk, id);
  return nodes;
}
std::vector<std::string> created_since(const std::vector<Uuid>& before, const Document& document) {
  const std::unordered_set<Uuid> old(before.begin(), before.end());
  std::vector<std::string> created;
  for (const auto& id : all_nodes(document))
    if (!old.contains(id)) created.emplace_back(id.text());
  return created;
}
std::optional<AffineTransform> board_space(const Document& document, const Uuid& id) {
  const auto* board = document.owning_artboard(id);
  return board ? std::optional{affine_from(board->transform)} : std::nullopt;
}
bool joined(const Document& document, const Uuid& id) {
  const auto parent = document.parent_of(id);
  const auto* parent_bone = parent ? bone_of(document, *parent) : nullptr;
  const auto* transform = document.transform_of(id);
  return parent_bone && transform &&
         std::hypot(transform->position.x - parent_bone->length, transform->position.y) <
             1e-6 * std::max(1.0, parent_bone->length);
}
}  // namespace

BoneDescribeResult AutomationCommands::describe_bones(std::span<const std::string> targets, bool artboard_space) const {
  BoneDescribeResult result;
  result.state = state();
  auto& rig = editor_.drawing_layers;
  result.session = {rig.rig_setup_mode(), rig.rig_mirror_bones(), rig.rig_mirror_posing(), rig.rig_mirror_settings()};
  result.space = artboard_space ? BoneSpace::artboard : BoneSpace::world;
  if (!editor_.session_.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (targets.empty() || targets.size() > kBoneTargets) { result.refusal = refuse("limit_exceeded", "Describe 1 to 64 targets"); return result; }
  const auto& document = editor_.session_.document;
  const auto& shown = editor_.session.displayed_document();
  const auto ids = resolve(node_index(document), targets, result.refused);
  if (!result.refused.empty()) { result.refusal = refuse("refused_targets", "One or more IDs do not exist"); return result; }
  // The Bones of each target and below it, in hierarchy order.
  std::vector<Uuid> bones;
  std::unordered_set<Uuid> seen;
  const auto walk = [&](auto&& self, const Uuid& id) -> void {
    if (bone_of(document, id) && seen.insert(id).second) bones.push_back(id);
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children) self(self, child);
  };
  for (const auto& id : ids) walk(walk, id);
  for (const auto& id : bones) {
    if (result.bones.size() == kBoneDescribed) { result.truncated = true; break; }
    const auto* group = document.find_group(id);
    const auto& bone = *group->bone;
    auto& view = result.bones.emplace_back();
    view.id = id.text();
    view.name = group->name;
    const auto parent = document.parent_of(id);
    if (parent) view.parent = parent->text();
    view.parent_bone = parent && bone_of(document, *parent);
    view.joined = joined(document, id);
    if (const auto* board = document.owning_artboard(id)) view.artboard = board->id.text();
    view.length = bone.length;
    view.stretch = bone.stretch;
    view.position = group->transform.position;
    view.rotation = group->transform.rotation;
    view.rest_position = bone.rest.position;
    view.rest_rotation = bone.rest.rotation;
    const auto space = artboard_space ? board_space(document, id) : std::nullopt;
    const auto back = space ? inverse(*space) : std::nullopt;
    const auto in_space = [&](Point world) { return back ? transform_point(*back, world) : world; };
    const double reach = bone.length * bone.stretch;
    if (const auto world = document.world_matrix(id)) {
      view.base = in_space(transform_point(*world, {}));
      view.tip = in_space(transform_point(*world, {reach, 0}));
    }
    const auto* posed = bone_of(shown, id);
    if (const auto world = shown.world_matrix(id)) {
      view.shown_base = in_space(transform_point(*world, {}));
      view.shown_tip = in_space(transform_point(*world, {posed ? posed->length * posed->stretch : reach, 0}));
    }
    if (const auto partner = document.rig_symmetry.partner_of(id)) view.partner = partner->text();
    if (const auto* stack = document.object_constraints.find(id))
      for (const auto& tag : stack->tags)
        if (tag.kind == ObjectConstraintKind::ik_chain) view.chains.emplace_back(tag.id.text());
  }
  return result;
}

RigEditReceipt AutomationCommands::edit_bones(const AutomationState& expected, const BoneEditRequest& request) {
  auto& session = editor_.session_;
  auto& rig = editor_.drawing_layers;
  RigEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  using Kind = BoneEditKind;
  const auto kind = request.kind;
  const auto& document = session.document;
  const auto nodes = node_index(document);
  auto& refused = receipt.refused;
  const auto per = [&](const Uuid& id, const char* code) { refused.push_back({std::string(id.text()), {}, code}); };
  // Drawing, extruding and joint moves are Setup Mode gestures on the desktop.
  const bool setup = request.flags.setup || kind == Kind::draw || kind == Kind::extrude || kind == Kind::move_joint;
  if (!setup && rig.rig_setup_mode())
    return finish(refuse("setup_mode_on", "The desktop is in Setup Mode: pass setup=true, or leave Setup Mode there"));
  if (request.ids.size() > kBoneTargets || request.tips.size() > kBoneTips || request.values.size() > kBoneValueEdits)
    return finish(refuse("limit_exceeded", "Name at most 64 IDs, tips or values"));
  if (session.transaction) return finish(refuse("busy", "Finish the active edit first"));
  const auto bones_of = [&](std::span<const std::string> names) {
    auto bones = resolve(nodes, names, refused);
    for (const auto& id : bones) if (!bone_of(document, id)) per(id, "not_bone");
    return bones;
  };
  const auto finite = [](Point p) { return std::isfinite(p.x) && std::isfinite(p.y); };
  for (const auto& tip : request.tips)
    if (!finite(tip)) return finish(refuse("invalid_request", "Points are finite numbers"));
  if ((request.base && !finite(*request.base)) || !finite(request.point))
    return finish(refuse("invalid_request", "Points are finite numbers"));

  std::vector<Uuid> ids;
  std::optional<Uuid> bone;
  std::vector<std::pair<Uuid, PropertyEdit>> values;
  switch (kind) {
    case Kind::draw: {
      const auto mode = request.context.mode;
      if (mode == CreationMode::parent && (!request.tips.empty() || request.base))
        return finish(refuse("invalid_request", "A Bone wrapping its references (mode parent) takes no base or tips"));
      if (mode != CreationMode::parent && mode != CreationMode::selection_aware && request.tips.empty())
        return finish(refuse("invalid_request", "Name 1 to 64 tips"));
      break;
    }
    case Kind::preset: break;
    case Kind::extrude: case Kind::move_joint: {
      const auto found = nodes.find(request.bone);
      if (found == nodes.end()) refused.push_back({request.bone, {}, "not_found"});
      else if (!bone_of(document, found->second)) per(found->second, "not_bone");
      else bone = found->second;
      if (kind == Kind::extrude && request.tips.empty()) return finish(refuse("invalid_request", "Name 1 to 64 tips"));
      if (bone && kind == Kind::move_joint && std::ranges::none_of(rig.rig_joints(), [&](const RigJoint& joint) {
            return joint == RigJoint{*bone, request.flag};
          }))
        per(*bone, "not_eligible");  // a base joined on its parent's tip moves with that tip
      break;
    }
    case Kind::set:
      if (request.values.empty()) return finish(refuse("invalid_request", "Name 1 to 64 values"));
      for (const auto& edit : request.values) {
        const auto found = nodes.find(edit.bone);
        if (found == nodes.end()) { refused.push_back({edit.bone, {}, "not_found"}); continue; }
        if (!bone_of(document, found->second)) { per(found->second, "not_bone"); continue; }
        values.emplace_back(found->second, PropertyEdit{edit.property, edit.value});
      }
      break;
    case Kind::divide: case Kind::dissolve: case Kind::reverse: case Kind::mirror: case Kind::capture_rest:
    case Kind::reset_pose:
      if (request.ids.empty()) return finish(refuse("invalid_request", "Name 1 to 64 Bones"));
      ids = bones_of(request.ids);
      break;
    case Kind::mirror_rig: case Kind::make_symmetric: case Kind::break_symmetry: case Kind::behavior:
      if (request.ids.empty()) return finish(refuse("invalid_request", "Name 1 to 64 objects"));
      ids = resolve(nodes, request.ids, refused);
      break;
  }
  if (!refused.empty()) return finish(refuse("refused_targets", "One or more IDs cannot be used; nothing changed"));

  const auto before = all_nodes(document);
  AutomationRigSession rig_session(rig, request.flags);
  // A world (or artboard) point of the Bone `id`'s artboard.
  const auto world_point = [&](const Uuid& id, Point point) -> std::optional<Point> {
    if (request.space == BoneSpace::world) return point;
    const auto space = board_space(session.document, id);
    return space ? std::optional{transform_point(*space, point)} : std::nullopt;
  };
  // Grows Bones from the open drawing gesture's Bone through each tip, Alt-drag by Alt-drag (one step each).
  const auto grow = [&](Uuid id, std::span<const Point> tips, bool first_open) -> ActionResult {
    for (std::size_t i = 0; i < tips.size(); ++i) {
      if (i > 0 || !first_open) {
        if (auto opened = rig.begin_bone_extrude(id, i == 0 && request.flag); !opened.ok) return opened;
        id = *session.selection.primary;
      }
      const auto tip = world_point(id, tips[i]);
      const auto world = session.document.world_matrix(id);
      if (!tip || !world) { (void)editor_.session.cancel_transaction(); return {false, "The Bone's space is singular"}; }
      const auto base = transform_point(*world, {});
      if (!(std::hypot(tip->x - base.x, tip->y - base.y) >= 1)) {
        (void)editor_.session.cancel_transaction();
        return {false, "Each tip lies at least 1 unit from its Bone's base"};
      }
      if (auto updated = rig.update_bone_extrude(*tip); !updated.ok) { (void)editor_.session.cancel_transaction(); return updated; }
      if (auto committed = editor_.session.commit_transaction(); !committed.ok) return committed;
    }
    return {true, {}};
  };

  if (kind == Kind::draw || kind == Kind::preset) {
    // A chain's steps merge under one name; a single Bone, a wrap and a preset keep the native label.
    const auto label = kind == Kind::draw && request.tips.size() > 1 ? std::string("Draw Bones") : std::string{};
    auto created = create_in_context(expected, request.context, false, [&](CreationMode mode) -> ActionResult {
      // With nothing or only Bones selected a Bone is drawn on its own (the menu's rule); parent and
      // selection-aware creation around artwork wrap it (the menu's Bone without a drag).
      const auto& selected = session.selection.ordered;
      if (kind == Kind::draw && mode == CreationMode::selection_aware &&
          std::ranges::all_of(selected, [&](const Uuid& id) { return bone_of(session.document, id) != nullptr; }))
        mode = CreationMode::normal;
      const bool wrap = mode == CreationMode::parent || mode == CreationMode::selection_aware;
      if (kind == Kind::draw && (wrap != request.tips.empty() || (wrap && request.base)))
        return {false, wrap ? "A Bone wrapping its references takes no base or tips" : "Name 1 to 64 tips"};
      AutomationCommandScope scope(editor_);
      ActionResult result{true, {}};
      if (kind == Kind::preset) {
        result = rig.create_rig_preset(request.preset, mode);
      } else {
        result = rig_session.enter_setup();
        if (result.ok && wrap) {
          result = rig.create_bone(mode);
        } else if (result.ok) {
          // The base lies on the artboard the Bone lands on: the references', else the active one.
          const auto& reference = selected.empty() ? session.active_artboard_id : selected.front();
          const auto* board = selected.empty() ? session.document.find_artboard(reference)
                                               : session.document.owning_artboard(reference);
          const auto base = request.base.value_or(Point{});
          const auto world = request.space == BoneSpace::world || !board
              ? base : transform_point(affine_from(board->transform), base);
          result = rig.begin_bone_draw(mode, world);
          if (result.ok) {
            const auto id = *session.selection.primary;
            const auto parent = session.document.parent_of(id);
            const bool on_bone = parent && bone_of(session.document, *parent);
            if (on_bone == request.base.has_value()) {
              (void)editor_.session.cancel_transaction();
              result = {false, on_bone ? "A child Bone starts at its parent Bone's tip: omit base (extrude with "
                                         "at_base branches from its base)"
                                       : "Name the Bone's base"};
            } else {
              result = grow(id, request.tips, true);
            }
          }
        }
      }
      if (result.ok) result = rig_session.restore_setup();
      const auto outcome = scope.finish(result.ok, label, true);
      if (!result.ok) (void)rig_session.restore_setup();
      return result.ok && !outcome.recorded ? ActionResult{false, "The command made no change"} : result;
    });
    receipt.refused = std::move(created.refused);
    if (created.refusal) return finish(std::move(created.refusal));
    receipt.committed = created.committed;
    receipt.history_recorded = created.history_recorded;
    receipt.label = created.label;
    receipt.created = created_since(before, session.document);
    return finish();
  }

  AutomationCommandScope scope(editor_);
  ActionResult result = setup ? rig_session.enter_setup() : ActionResult{true, {}};
  std::string label;
  if (result.ok) switch (kind) {
    case Kind::extrude: result = grow(*bone, request.tips, false); label = request.tips.size() > 1 ? "Add Child Bones" : ""; break;
    case Kind::move_joint: {
      const auto point = world_point(*bone, request.point);
      if (!point) { result = {false, "The Bone's artboard space is singular"}; break; }
      // The Bone as the selection context, so the gesture's own selection records no separate step.
      scope.context({*bone});
      result = rig.begin_rig_joint_move({*bone, request.flag});
      if (result.ok) result = rig.update_rig_joint_move(*point);
      if (result.ok) result = editor_.session.commit_transaction();
      else if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
      break;
    }
    case Kind::set: {
      // The inspector's command per Bone, merged into one step.
      for (const auto& [id, edit] : values) {
        result = editor_.properties.set_target_properties({edit}, {id}, "Edit Bones");
        if (!result.ok) break;
      }
      label = "Edit Bones";
      break;
    }
    case Kind::divide: scope.context(ids); result = rig.divide_selected_bones(); break;
    case Kind::dissolve: scope.context(ids); result = rig.dissolve_selected_bones(); break;
    case Kind::reverse: scope.context(ids); result = rig.reverse_selected_bone_chain(); break;
    case Kind::mirror: scope.context(ids); result = rig.mirror_selected_bones(request.flag); break;
    case Kind::mirror_rig:
      scope.context(ids);
      result = rig.mirror_rig(request.flag ? RigMirrorAxis::selection : RigMirrorAxis::parent);
      break;
    case Kind::make_symmetric: scope.context(ids); result = rig.make_symmetric(); break;
    case Kind::break_symmetry: scope.context(ids); result = rig.break_symmetry(); break;
    case Kind::capture_rest: scope.context(ids); result = rig.capture_bone_rest(); break;
    case Kind::reset_pose: scope.context(ids); result = rig.reset_bone_pose(); break;
    case Kind::behavior: scope.context(ids); result = rig.apply_rig_behavior(request.behavior); break;
    case Kind::draw: case Kind::preset: break;
  }
  // Leaving Setup Mode belongs to the edit's step (its binding recapture); a failed recapture undoes the edit.
  if (result.ok) result = rig_session.restore_setup();
  const auto outcome = scope.finish(result.ok, label);
  if (!result.ok) {
    (void)rig_session.restore_setup();
    return finish(refuse("operation_failed", result.message));
  }
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  receipt.created = created_since(before, session.document);
  return finish();
}
}  // namespace vecto::core
