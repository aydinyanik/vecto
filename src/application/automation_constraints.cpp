#include "vecto/core/surface_material.hpp"
#include "vecto/core/automation_constraints.hpp"
#include "automation_command_scope.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/published_frame.hpp"

#include <algorithm>
#include <unordered_map>

// API-026 (docs/slices/API-026-rigs-constraints.md): constraint tag stacks of explicit owners and the desktop's
// ConstraintCommands over explicit tag, target-entry and object IDs. Add Constraint acts on the selection: the owners
// become its context, its target assignments merge into its step, and the caller's selection is restored.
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
Ids tag_index(const Document& document) {
  Ids tags;
  for (const auto& stack : document.object_constraints.all())
    for (const auto& tag : stack.tags) tags.emplace(tag.id.text(), tag.id);
  return tags;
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
bool locked(const Document& document, const Uuid& id) {
  return document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::transform);
}
bool inside(const Document& document, const Uuid& id, const Uuid& ancestor) {
  for (auto parent = document.parent_of(id); parent; parent = document.parent_of(*parent))
    if (*parent == ancestor) return true;
  return false;
}
// The native store's target rule (ObjectConstraintFamily::set), checked before any step is recorded.
const char* target_problem(const Document& document, const Uuid& owner, const Uuid& object) {
  if (object == owner || inside(document, object, owner)) return "cycle";
  if (!valid_constraint_owner(document, object)) return "not_eligible";
  if (document.owning_artboard(object) != document.owning_artboard(owner)) return "wrong_artboard";
  return nullptr;
}
constexpr std::array kAddable{ObjectConstraintKind::transform, ObjectConstraintKind::parent, ObjectConstraintKind::aim,
                              ObjectConstraintKind::limit, ObjectConstraintKind::distance, ObjectConstraintKind::path_follow,
                              ObjectConstraintKind::attach, ObjectConstraintKind::spring, ObjectConstraintKind::delay,
                              ObjectConstraintKind::spring_chain, ObjectConstraintKind::poses};  // poses: API-042
}  // namespace

ConstraintDescribeResult AutomationCommands::describe_constraints(std::span<const std::string> owners) const {
  ConstraintDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (owners.empty() || owners.size() > kConstraintTargets) { result.refusal = refuse("limit_exceeded", "Describe 1 to 64 owners"); return result; }
  const auto& document = editor_.session_.document;
  const auto ids = resolve(node_index(document), owners, result.refused);
  if (!result.refused.empty()) { result.refusal = refuse("refused_targets", "One or more IDs do not exist"); return result; }
  const auto& published = editor_.frame.constraint_tags();
  std::size_t count{};
  for (const auto& owner : ids) {
    auto& view = result.owners.emplace_back();
    view.owner = owner.text();
    const auto* stack = document.object_constraints.find(owner);
    if (!stack) continue;
    for (std::size_t index = 0; index < stack->tags.size(); ++index) {
      if (count++ == kConstraintDescribedTags) { result.truncated = true; break; }
      const auto& tag = stack->tags[index];
      auto& t = view.tags.emplace_back();
      t.id = tag.id.text();
      t.name = tag.name;
      t.kind = object_constraint_kind_name(tag.kind);
      t.space = object_constraint_space_name(tag.space);
      t.index = index;
      t.enabled = tag.enabled;
      t.strength = tag.strength;
      const auto& c = tag.channels;
      t.channels = {c.position_x, c.position_y, c.rotation, c.scale_x, c.scale_y};
      for (const auto& target : tag.targets) {
        auto& entry = t.targets.emplace_back();
        entry.id = target.id.text();
        if (!target.object.empty()) entry.object = std::string(target.object.text());
        if (!target.selection.empty()) entry.selection = std::string(target.selection.text());
        entry.weight = target.weight;
        entry.offset = {target.offset_position.x, target.offset_position.y, target.offset_rotation,
                        target.offset_scale.x, target.offset_scale.y};
      }
      t.chain = constraint_kind_is_chain(tag.kind);
      if (t.chain) {
        const auto text = [](const Uuid& id) { return id.empty() ? std::optional<std::string>{} : std::string(id.text()); };
        t.end_bone = text(tag.ik.end_bone);
        if (tag.kind == ObjectConstraintKind::ik_chain) { t.end_target = text(tag.ik.end_target); t.bend_target = text(tag.ik.bend_target); }
      }
      const auto prefix = constraint_tag_address(tag.id, {});
      for (const auto& address : constraint_tag_addresses(tag))
        if (auto value = animation_base_value(document, owner, address))
          t.values.emplace_back(address.substr(prefix.size()), std::move(*value));
      if (const auto* state = constraint_tag_state(published, tag.id)) {
        t.published = true;
        t.applied = state->applied;
        t.problem = state->problem;
        t.note = state->note;
      }
    }
    if (result.truncated) break;
  }
  return result;
}

RigEditReceipt AutomationCommands::edit_constraints(const AutomationState& expected, const ConstraintEditRequest& request) {
  auto& session = editor_.session_;
  RigEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  using Kind = ConstraintEditKind;
  const auto kind = request.kind;
  const auto& document = session.document;
  const auto nodes = node_index(document);
  auto tags = tag_index(document);
  if (kind == Kind::remove || kind == Kind::rename)
    for (const auto& material : document.surface_materials.all().tags) tags.emplace(material.id.text(), material.id);
  auto& refused = receipt.refused;
  const auto per = [&](const Uuid& id, const char* code) { refused.push_back({std::string(id.text()), {}, code}); };
  if (request.ids.size() > kConstraintTargets || request.objects.size() > kConstraintAddTargets ||
      request.values.size() > kConstraintValueEdits)
    return finish(refuse("limit_exceeded", "Name at most 64 owners or tags, 16 targets and 64 values"));

  // The tag a single-tag edit names, its owner and record.
  Uuid tag_id;
  const ConstraintTag* tag{};
  Uuid owner;
  const bool single = kind != Kind::add && kind != Kind::remove && kind != Kind::switch_tags &&
                      kind != Kind::set_offsets && kind != Kind::reset_offsets && kind != Kind::values;
  if (single) {
    if (const auto found = tags.find(request.tag); found != tags.end()) {
      tag_id = found->second;
      tag = document.object_constraints.tag(tag_id);
      owner = *editor_.constraints.tag_owner(tag_id);
    } else {
      refused.push_back({request.tag, {}, "not_found"});
      return finish(refuse("refused_targets", "The constraint tag does not exist; nothing changed"));
    }
    if (locked(document, owner)) per(tag_id, "locked");
  }
  // A target entry of `tag` by ID.
  const auto entry_of = [&](const std::string& name) -> std::optional<Uuid> {
    const auto found = std::ranges::find_if(tag->targets, [&](const ConstraintTarget& t) { return t.id.text() == name; });
    if (found == tag->targets.end()) { refused.push_back({name, {}, "not_found"}); return std::nullopt; }
    return found->id;
  };
  // An optional object ID (empty clears).
  const auto object_of = [&](const char* (*check)(const Document&, const Uuid&, const Uuid&)) -> std::optional<Uuid> {
    if (!request.object || request.object->empty()) return Uuid{};
    const auto found = nodes.find(*request.object);
    if (found == nodes.end()) { refused.push_back({*request.object, {}, "not_found"}); return std::nullopt; }
    if (check)
      if (const auto* problem = check(document, owner, found->second)) { per(found->second, problem); return std::nullopt; }
    return found->second;
  };

  std::vector<Uuid> owners, objects, listed;
  std::optional<Uuid> entry, object;
  std::optional<ObjectConstraintKind> add_kind;
  std::vector<PropertyEdit> edits;
  switch (kind) {
    case Kind::add: {
      add_kind = parse_object_constraint_kind(request.constraint_kind);
      if (!add_kind || std::ranges::find(kAddable, *add_kind) == kAddable.end())
        return finish(refuse("unknown_kind", "Add transform, parent, aim, limit, distance, path_follow, attach, spring, "
                                             "delay, spring_chain or poses tags (IK: rigs.add_ik)"));
      if (request.ids.empty()) return finish(refuse("limit_exceeded", "Name 1 to 64 owners"));
      owners = resolve(nodes, request.ids, refused);
      objects = resolve(nodes, request.objects, refused);
      if (!objects.empty() && !constraint_kind_has_targets(*add_kind))
        for (const auto& id : objects) per(id, "wrong_kind");
      for (const auto& id : owners) {
        if (locked(document, id)) per(id, "locked");
        else if (!valid_constraint_owner(document, id)) per(id, "not_eligible");
        for (const auto& target : objects)
          if (const auto* problem = target_problem(document, id, target)) per(target, problem);
      }
      break;
    }
    case Kind::remove: case Kind::switch_tags: case Kind::set_offsets: case Kind::reset_offsets:
      if (request.ids.empty()) return finish(refuse("limit_exceeded", "Name 1 to 64 tags"));
      listed = resolve(tags, request.ids, refused);
      for (const auto& id : listed) {
        const auto* value = document.object_constraints.tag(id);
        if (locked(document, *editor_.constraints.tag_owner(id))) per(id, "locked");
        else if (kind == Kind::switch_tags && value->kind != ObjectConstraintKind::transform &&
                 value->kind != ObjectConstraintKind::parent)
          per(id, "wrong_kind");
      }
      break;
    case Kind::values:
      if (request.values.empty()) return finish(refuse("limit_exceeded", "Name 1 to 64 values"));
      for (const auto& edit : request.values) {
        const auto found = tags.find(edit.tag);
        if (found == tags.end()) { refused.push_back({edit.tag, edit.member, "not_found"}); continue; }
        const auto tag_owner = *document.object_constraints.owner_of_tag(found->second);
        auto address = constraint_tag_address(found->second, edit.member);
        if (edit.member.empty() || edit.member.size() > 128 || !animatable_property_type(document, tag_owner, address))
          refused.push_back({edit.tag, edit.member, "unknown_property"});
        else if (locked(document, tag_owner)) refused.push_back({edit.tag, edit.member, "locked"});
        else edits.push_back({std::move(address), edit.value});
      }
      break;
    case Kind::move: break;
    case Kind::rename:
      if (request.name.empty() || request.name.size() > 256) return finish(refuse("invalid_request", "Name a tag with 1 to 256 bytes"));
      break;
    case Kind::transfer:
      if (!request.object) return finish(refuse("invalid_request", "Name the destination object"));
      object = object_of(nullptr);
      if (object && (object->empty() || !valid_constraint_owner(document, *object))) {
        if (!object->empty()) per(*object, "not_eligible");
        else return finish(refuse("invalid_request", "Name the destination object"));
      } else if (object && locked(document, *object)) per(*object, "locked");
      break;
    case Kind::set_target: case Kind::add_target: case Kind::remove_target: case Kind::switch_target:
      if (!constraint_kind_has_targets(tag->kind)) { per(tag_id, "wrong_kind"); break; }
      if (kind != Kind::add_target) entry = entry_of(request.entry);
      if (kind == Kind::set_target || kind == Kind::add_target) {
        object = object_of(target_problem);
        if (kind == Kind::add_target && object && object->empty()) return finish(refuse("invalid_request", "Name the target object"));
      }
      break;
    case Kind::target_selection:
      if (tag->kind != ObjectConstraintKind::attach) { per(tag_id, "wrong_kind"); break; }
      entry = entry_of(request.entry);
      if (entry) {
        object = Uuid{};
        const auto& target = *std::ranges::find(tag->targets, *entry, &ConstraintTarget::id);
        if (request.object && !request.object->empty()) {
          // A Point Selection tag of the entry's target Curve.
          const auto* path = target.object.empty() ? nullptr : document.find_path(target.object);
          if (path)
            for (const auto& selection : path->point_selection_tags)
              if (selection.id.text() == *request.object) object = selection.id;
          if (object->empty()) { refused.push_back({*request.object, {}, "not_found"}); object.reset(); }
        }
      }
      break;
    case Kind::ik_target:
      if (tag->kind != ObjectConstraintKind::ik_chain) per(tag_id, "wrong_kind");
      else object = object_of(target_problem);
      break;
    case Kind::chain_end:
      if (!constraint_kind_is_chain(tag->kind)) per(tag_id, "wrong_kind");
      else if ((object = object_of(nullptr)) && !object->empty() && (!bone_of(document, *object) || !inside(document, *object, owner)))
        per(*object, "not_bone");
      break;
    case Kind::switch_space:
      if (tag->kind != ObjectConstraintKind::parent) per(tag_id, "wrong_kind");
      else if (!request.entry.empty()) entry = entry_of(request.entry);
      else entry = Uuid{};
      break;
  }
  if (!refused.empty()) return finish(refuse("refused_targets", "One or more IDs cannot be used; nothing changed"));

  AutomationCommandScope scope(editor_);
  auto& constraints = editor_.constraints;
  ActionResult result{true, {}};
  switch (kind) {
    case Kind::add: {
      scope.context(owners);
      if (constraints.eligible_owners().size() != owners.size()) {
        (void)scope.finish(false);
        for (const auto& id : owners) per(id, "not_eligible");
        return finish(refuse("refused_targets", "An owner cannot receive a constraint; nothing changed"));
      }
      result = constraints.add_tags(*add_kind);
      if (!result.ok) break;
      const auto created = session.selected_constraint_tags;
      for (const auto& id : created) {
        receipt.created.emplace_back(id.text());
        for (std::size_t i = 0; result.ok && i < objects.size(); ++i)
          result = i == 0 ? constraints.set_target(id, session.document.object_constraints.tag(id)->targets.front().id, objects[i])
                          : constraints.add_target(id, objects[i]);
        if (!result.ok) break;
      }
      break;
    }
    case Kind::remove: result = constraints.remove_tags(listed); break;
    case Kind::move: result = constraints.move_tag(tag_id, request.index); break;
    case Kind::transfer: result = constraints.transfer_tag(tag_id, *object, request.flag); break;
    case Kind::rename: result = constraints.rename_tag(tag_id, request.name); break;
    case Kind::set_target: result = constraints.set_target(tag_id, *entry, *object); break;
    case Kind::add_target: result = constraints.add_target(tag_id, *object); break;
    case Kind::remove_target: result = constraints.remove_target(tag_id, *entry); break;
    case Kind::target_selection: result = constraints.set_target_selection(tag_id, *entry, *object); break;
    case Kind::ik_target: result = constraints.set_ik_target(tag_id, request.flag, *object); break;
    case Kind::chain_end: result = constraints.set_chain_end(tag_id, *object); break;
    case Kind::switch_tags: result = constraints.switch_tags(listed, request.flag); break;
    case Kind::switch_target: result = constraints.switch_target(tag_id, *entry); break;
    case Kind::switch_space: result = constraints.switch_space(tag_id, *entry); break;
    case Kind::set_offsets: result = constraints.set_offsets(listed); break;
    case Kind::reset_offsets: result = constraints.reset_offsets(listed); break;
    case Kind::values: result = constraints.edit_properties(edits); break;
  }
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) { receipt.created.clear(); return finish(refuse("operation_failed", result.message)); }
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  return finish();
}

}  // namespace vecto::core
