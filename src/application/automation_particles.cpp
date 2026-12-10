#include "vecto/core/automation_particles.hpp"
#include "automation_physics_names.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

// API-029 (docs/slices/API-029-particles.md): 3D Particle Systems and their particle objects of explicit targets or
// artboards, particle-object creation through API-006's flow and the look gradient through the inspector's command.
namespace vecto::core {
namespace {
using Ids = std::unordered_map<std::string_view, Uuid>;
constexpr std::string_view kProfiles[]{"particle-size-life", "particle-opacity-life", "particle-trail-width",
                                       "particle-trail-opacity"};
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

Ids node_index(const Document& document) {
  Ids nodes;  // untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}
const Particle3DIntent* particles(const Document& document, const Uuid& id) {
  const auto* group = document.find_group(id);
  return group && group->particles_3d ? &*group->particles_3d : nullptr;
}
std::string_view role_token(Particle3DRole role) {
  const auto* info = particle_3d_role_info(role);
  return info ? info->id : std::string_view{};
}
std::optional<Uuid> system_of(const Document& document, const Uuid& id) {
  for (std::optional<Uuid> node = id; node; node = document.parent_of(*node)) {
    const auto* value = particles(document, *node);
    if (!value) return std::nullopt;
    if (value->role == Particle3DRole::system) return node;
  }
  return std::nullopt;
}

ParticleObjectView object_view(const Document& document, const Uuid& id, const Uuid& system, std::size_t depth) {
  const auto& value = *particles(document, id);
  ParticleObjectView view;
  view.id = id.text();
  view.name = document.name_of(id);
  view.role = role_token(value.role);
  view.system = system.text();
  if (const auto parent = document.parent_of(id)) view.parent = std::string(parent->text());
  view.depth = depth;
  view.enabled = document.enabled_of(id).value_or(true);
  for (const auto& definition : property_definitions()) {
    if (!definition.id.starts_with("particles3d.") || definition.id == kParticle3DEventSource ||
        definition.id == kParticle3DChangeTarget || definition.id == kParticle3DEmitterSource)
      continue;
    if (auto base = animation_base_value(document, id, definition.id))
      view.values.emplace_back(definition.id, std::move(*base));
  }
  const auto reference = [&]() -> std::optional<std::string> {
    if (value.target.empty()) return std::nullopt;
    return std::string(value.target.text());
  };
  if (value.role == Particle3DRole::emitter) view.event_source = reference();
  if (value.role == Particle3DRole::emitter && !value.source.empty()) view.emitter_source = std::string(value.source.text());
  if (value.role == Particle3DRole::change_group) view.change_target = reference();
  if (value.role == Particle3DRole::condition) view.condition_test = particle_3d_condition_test_text(value);
  for (const auto& condition : particle_3d_condition_chain(document, id)) view.conditions.emplace_back(condition.text());
  for (const auto& object : value.avoid_objects) view.avoid_objects.emplace_back(object.text());
  for (const auto& object : value.surface_objects) view.surface_objects.emplace_back(object.text());
  for (const auto& object : value.form_objects) view.form_objects.emplace_back(object.text());
  if (const auto* children = document.children_of(id))
    for (const auto& child : *children)
      if (!particles(document, child)) view.sources.emplace_back(child.text());
  for (const auto profile : kProfiles)
    if (const auto* points = node_profile(document, id, profile)) view.profiles.push_back({std::string(profile), *points});
  if (particle_3d_has_appearance(value.role)) view.gradient = value.look_color_life;
  if (particle_3d_has_appearance(value.role) || value.role == Particle3DRole::system) {
    const auto resolved = document.surface_materials.resolve_object(id);
    if (!resolved.material.empty()) {
      view.material = resolved.material.text();
      view.material_tag = resolved.tag.text();
    }
  }
  if (value.role == Particle3DRole::trail) view.gradient = value.trail_gradient;
  if (is_particle_3d_target(document, id))
    for (const auto& force : document.physics.physics_forces())
      for (const auto& target : force.targets)
        if (target.owner == id)
          view.forces.push_back({std::string(force.id.text()),
                                 std::string(physics_names::kForces[static_cast<std::size_t>(force.kind)]), target.multiplier});
  return view;
}
}  // namespace

std::vector<std::string> automation_particle_kinds() {
  std::vector<std::string> result;
  for (const auto& info : kParticle3DRoles) result.push_back("particles." + std::string(info.id));
  return result;
}

ParticleDescribeResult AutomationCommands::describe_particles(std::span<const std::string> targets,
                                                              std::span<const std::string> artboards) const {
  ParticleDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (targets.size() > kParticleTargets || artboards.size() > kParticleTargets) {
    result.refusal = refuse("limit_exceeded", "Name at most 64 targets or artboards");
    return result;
  }
  if (!targets.empty() && !artboards.empty()) {
    result.refusal = refuse("invalid_request", "Name targets or artboards, not both");
    return result;
  }
  const auto& document = session.document;
  std::size_t count{};
  const auto add = [&](const Uuid& id, const Uuid& system, std::size_t depth) {
    if (count++ < kParticleDescribed) result.objects.push_back(object_view(document, id, system, depth));
    else result.truncated = true;
  };
  if (!targets.empty()) {
    const auto nodes = node_index(document);
    std::vector<Uuid> ids;
    for (const auto& name : targets) {
      const auto found = nodes.find(name);
      if (found == nodes.end()) result.refused.push_back({name, {}, "not_found"});
      else if (std::ranges::find(ids, found->second) != ids.end()) result.refused.push_back({name, {}, "duplicate"});
      else if (!particles(document, found->second)) result.refused.push_back({name, {}, "not_particle"});
      else ids.push_back(found->second);
    }
    if (!result.refused.empty()) {
      result.refusal = refuse("refused_targets", "One or more targets are not 3D particle objects");
      return result;
    }
    for (const auto& id : ids) {
      const auto system = system_of(document, id);
      std::size_t depth{};
      for (auto node = std::optional{id}; system && node && *node != *system; node = document.parent_of(*node)) ++depth;
      add(id, system.value_or(Uuid{}), depth);
    }
    return result;
  }
  std::vector<Uuid> boards;
  if (artboards.empty()) {
    boards.push_back(session.active_artboard_id);
  } else {
    for (const auto& name : artboards) {
      const auto found = std::ranges::find_if(document.artboards(), [&](const auto& board) { return board.id.text() == name; });
      if (found == document.artboards().end()) result.refused.push_back({name, {}, "not_found"});
      else if (std::ranges::find(boards, found->id) == boards.end()) boards.push_back(found->id);
    }
    if (!result.refused.empty()) { result.refusal = refuse("refused_targets", "One or more artboards do not exist"); return result; }
  }
  // Every system of the artboards with its particle objects, depth first in hierarchy (evaluation) order.
  const auto walk = [&](const auto& self, const Uuid& id, const Uuid& system, std::size_t depth) -> void {
    add(id, system, depth);
    if (const auto* children = document.children_of(id))
      for (const auto& child : *children)
        if (particles(document, child)) self(self, child, system, depth + 1);
  };
  for (const auto& id : document.visible_order()) {
    const auto* value = particles(document, id);
    const auto* board = document.owning_artboard(id);
    if (value && value->role == Particle3DRole::system && board && std::ranges::find(boards, board->id) != boards.end())
      walk(walk, id, id, 0);
  }
  return result;
}

HierarchyReceipt AutomationCommands::create_particle_object(const AutomationState& expected, const CreateRequest& request) {
  std::function<ActionResult(CreationMode)> run;
  const std::string_view kind = request.kind;
  if (kind.starts_with("particles."))
    for (const auto& info : kParticle3DRoles)
      if (info.id == kind.substr(10))
        run = [this, role = info.role](CreationMode mode) { return editor_.creation.create_particles_3d(role, mode); };
  // Selection-aware creation wraps the references (a System or Emitter around shapes, a Condition around operators)
  // unless the command nests the new object inside a selected System, Group, Condition or appearance owner.
  auto receipt = create_in_context(expected, request, true, run);
  if (receipt.committed && receipt.resolved == CreationMode::parent && !receipt.created.empty()) {
    const auto parent = editor_.session_.document.parent_of(receipt.created.front());
    if (parent && std::ranges::any_of(receipt.placements, [&](const HierarchyPlacement& item) {
          return item.id == *parent && std::ranges::find(receipt.created, item.id) == receipt.created.end();
        }))
      receipt.resolved = CreationMode::child;
  }
  return receipt;
}

ParticleEditReceipt AutomationCommands::set_particle_gradient(const AutomationState& expected,
                                                              const ParticleGradientRequest& request) {
  ParticleEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.targets.empty() || request.targets.size() > kParticleTargets)
    return finish(refuse("limit_exceeded", "Edit 1 to 64 targets"));
  if (request.stops.size() < 2 || request.stops.size() > kParticleGradientStops)
    return finish(refuse("invalid_request", "A gradient needs 2 to 256 stops"));
  const auto& document = editor_.session_.document;
  const auto nodes = node_index(document);
  std::vector<Uuid> ids;
  for (const auto& name : request.targets) {
    const auto found = nodes.find(name);
    if (found == nodes.end()) { receipt.refused.push_back({name, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { receipt.refused.push_back({name, {}, "duplicate"}); continue; }
    const auto* value = particles(document, found->second);
    const bool applies = value && (request.trail ? value->role == Particle3DRole::trail : particle_3d_has_appearance(value->role));
    if (!applies) { receipt.refused.push_back({name, {}, value ? "not_applicable" : "not_particle"}); continue; }
    if (document.effective_lock(found->second, LockScope::full_branch) ||
        document.effective_lock(found->second, LockScope::hierarchy)) {
      receipt.refused.push_back({name, {}, "locked"});
      continue;
    }
    ids.push_back(found->second);
  }
  if (!receipt.refused.empty()) return finish(refuse("refused_targets", "One or more targets were refused; nothing changed"));
  // Requested stops keep the IDs the describe reports; a stop without one is new.
  const auto* shown = particles(editor_.session.evaluated_document(), ids.front());
  const auto& current = shown ? (request.trail ? shown->trail_gradient : shown->look_color_life) : std::vector<GradientStop>{};
  std::vector<GradientStop> stops;
  for (const auto& stop : request.stops) {
    if (!std::isfinite(stop.offset) || stop.offset < 0 || stop.offset > 1)
      return finish(refuse("invalid_value", "Stop offsets are finite numbers from 0 to 1"));
    GradientStop value{make_uuid_v7(), stop.offset, stop.color, stop.interpolation, stop.midpoint};
    if (!valid_gradient_stop_shape(value))
      return finish(refuse("out_of_range", "Stop midpoints are between 0.05 and 0.95"));
    if (!stop.id.empty()) {
      const auto found = std::ranges::find_if(current, [&](const GradientStop& s) { return s.id.text() == stop.id; });
      if (found == current.end()) return finish(refuse("unknown_stop", "The gradient has no stop " + stop.id));
      value.id = found->id;
    }
    stops.push_back(value);
  }
  const auto history = editor_.session_.history_revision;
  const auto result = editor_.fields.set_particle_look_gradient(ids, stops, request.replace_values, request.trail);
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  receipt.committed = true;
  receipt.history_recorded = editor_.session_.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

ParticleEditReceipt AutomationCommands::set_particle_objects(const AutomationState& expected,
                                                             const ParticleObjectsRequest& request) {
  ParticleEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.targets.empty() || request.targets.size() > kParticleTargets)
    return finish(refuse("limit_exceeded", "Edit 1 to 64 targets"));
  const auto* list = particle_3d_object_list(request.role);
  if (!list) return finish(refuse("invalid_request", "Only Avoid, Follow Surface and Form operators list objects"));
  if (request.objects.size() > kParticle3DAvoidObjectLimit)
    return finish(refuse("limit_exceeded", "This " + std::string(list->noun) + " lists at most 8 objects"));
  const auto& document = editor_.session_.document;
  const auto nodes = node_index(document);
  std::vector<Uuid> ids;
  for (const auto& name : request.targets) {
    const auto found = nodes.find(name);
    if (found == nodes.end()) { receipt.refused.push_back({name, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { receipt.refused.push_back({name, {}, "duplicate"}); continue; }
    const auto* value = particles(document, found->second);
    if (!value || value->role != list->role) {
      receipt.refused.push_back({name, {}, value ? "not_applicable" : "not_particle"});
      continue;
    }
    if (document.effective_lock(found->second, LockScope::full_branch) ||
        document.effective_lock(found->second, LockScope::hierarchy)) {
      receipt.refused.push_back({name, {}, "locked"});
      continue;
    }
    ids.push_back(found->second);
  }
  if (!receipt.refused.empty()) return finish(refuse("refused_targets", "One or more targets were refused; nothing changed"));
  // The inspector list's edits: clear, then add each object; the editor validates every object.
  std::vector<PropertyEdit> edits{{std::string(list->prefix) + "clear", {}}};
  for (const auto& object : request.objects) {
    const auto found = nodes.find(object);
    if (found == nodes.end()) return finish(refuse("unknown_object", "No object " + object));
    edits.push_back({std::string(list->prefix) + "add", std::string(found->second.text())});
  }
  const auto history = editor_.session_.history_revision;
  const auto result = editor_.properties.set_target_properties(edits, ids,
      list->role == Particle3DRole::avoid ? "Set Avoid Objects" :
      list->role == Particle3DRole::form ? "Set Form Objects" : "Set Follow Surface Surfaces");
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  receipt.committed = true;
  receipt.history_recorded = editor_.session_.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}
}  // namespace vecto::core
