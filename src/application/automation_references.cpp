#include "vecto/core/automation_commands.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/instance_overrides.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/reference_animation.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

// API-007: object references over explicit targets through the inspector pickers' and the
// Instance inspector's own commands (docs/slices/API-007-references.md).
namespace vecto::core {
namespace {
using Nodes = std::unordered_map<std::string_view, Uuid>;
Nodes node_index(const Document& document) {
  // Resolve against existing nodes so untrusted text is never interned.
  Nodes nodes;
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}

std::vector<Uuid> resolve(const Nodes& nodes, std::span<const std::string> targets,
                          std::vector<PropertyTargetRefusal>& refused) {
  std::vector<Uuid> ids;
  for (const auto& text : targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { refused.push_back({text, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { refused.push_back({text, {}, "duplicate"}); continue; }
    ids.push_back(found->second);
  }
  return ids;
}

std::optional<Uuid> reference_of(const std::optional<AnimationValue>& value) {
  const auto* text = value ? std::get_if<std::string>(&*value) : nullptr;
  if (!text || !is_uuid_v7(*text)) return std::nullopt;
  return Uuid{*text};
}

std::string_view accepts(std::string_view property) {
  using enum ProceduralReferenceRule;
  if (property == kInstanceSource) return "any_node";
  if (!procedural_reference_property(property)) return "property_rule";
  switch (procedural_reference_rule(property)) {
    case object: return "object";
    case object_no_image: return "object_no_image";
    case path: return "path";
    case path_field: return "path_field";
    case image_field: return "image_field";
    case point_field: return "point_field";
    case point_cloud: return "point_cloud";
    case fluid_source: return "fluid_source";
    case slice_cutters: return "slice_cutters";
    case fit_boundary: return "fit_boundary";
    case maze_solution: return "maze_solution";
    case effector_target: return "effector_target";
    case mask_source: return "mask_source";
  }
  return "property_rule";
}

// The undo label of the inspector tab whose picker edits the property.
std::string reference_label(std::string_view property) {
  if (property == kMaskObjectSource) return "Set Mask Source";
  if (property.starts_with("cloner.")) return "Edit Cloner Attribute";
  if (property.starts_with("spline.") || property.starts_with("deformer.")) return "Set Deformer Property";
  if (property.starts_with("effector.") || property.starts_with("field.")) return "Set Properties";
  return "Edit Generator Reference";
}

// Make Master's own preconditions, then a dry run of the document exchange.
std::string make_master_blocker(const Document& document, const Uuid& id, const InstanceIntent& instance) {
  if (document.find_container_animation_track(id, kInstanceSource))
    return "Make Master requires a fixed source: remove the instance.source track first";
  if (!instance.overrides.empty()) return "Reset the Instance's overrides before making it the master";
  Document candidate = document;
  std::string error;
  if (!candidate.make_instance_master(id, &error))
    return error.empty() ? "Instance cannot become master because its hierarchy, locks, or references are incompatible" : error;
  return {};
}
}  // namespace

std::span<const std::string_view> reference_catalog_properties() {
  static const auto ids = [] {
    std::vector<std::string_view> result;
    for (const auto& definition : property_definitions()) {
      if (definition.type != PropertyType::string) continue;
      const auto binding = bind_authored_property(definition.id);
      if (binding.property && !binding.property->type_of && reference_animation_type(binding.property->type))
        result.push_back(definition.id);
    }
    return result;
  }();
  return ids;
}

ReferenceDescribeResult AutomationCommands::describe_references(std::span<const std::string> targets) const {
  ReferenceDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kReferenceTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Describe 1 to 64 targets"};
    return result;
  }
  const auto& document = editor_.session_.document;
  const auto ids = resolve(node_index(document), targets, result.refused);
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown targets; nothing was described"};
    return result;
  }
  const auto& frame = editor_.session.evaluated_document();
  for (const auto& id : ids) result.targets.push_back({id, {}, std::nullopt});
  const auto state_of = [&](const Uuid& id, std::string_view property, std::string_view label, bool required) {
    const auto* track = document.find_container_animation_track(id, property);
    return ReferencePropertyState{property, label, accepts(property), required,
        animatable_property_type(document, id, property).has_value(), track != nullptr, !track || track->enabled,
        reference_of(animation_base_value(document, id, property)), reference_of(animation_base_value(frame, id, property))};
  };
  for (std::size_t i = 0; i < ids.size(); ++i) {
    const auto* instance = document.find_instance(ids[i]);
    if (!instance) continue;
    auto& target = result.targets[i];
    target.references.push_back(state_of(ids[i], kInstanceSource, "Reference / Master", true));
    InstanceReferenceState state;
    state.source = instance->source;
    state.keyed_source = document.find_container_animation_track(ids[i], kInstanceSource) != nullptr;
    state.override_count = instance->overrides.size();
    for (const auto& value : instance->overrides) {
      const auto applied = instance_override_target(document, *instance, value);
      if (!applied) ++state.inactive_count;
      if (state.overrides.size() == kReferenceOverrides) { state.overrides_truncated = true; continue; }
      state.overrides.push_back({value.property, applied, applied.has_value()});
    }
    auto overridable = instance_overridable_properties(document, *instance, instance->source);
    if (overridable.size() > kReferenceOverridable) { overridable.resize(kReferenceOverridable); state.overridable_truncated = true; }
    state.overridable = std::move(overridable);
    state.make_master = make_master_blocker(document, ids[i], *instance);
    target.instance = std::move(state);
  }
  for (const auto property : reference_catalog_properties()) {
    const auto eligible = editor_.eligible_targets(property, ids, &frame);
    if (eligible.empty()) continue;
    const auto* definition = find_property_definition(property);
    for (std::size_t i = 0; i < ids.size(); ++i)
      if (std::ranges::find(eligible, ids[i]) != eligible.end())
        result.targets[i].references.push_back(state_of(ids[i], property, definition->label, false));
  }
  return result;
}

ReferenceEditReceipt AutomationCommands::edit_references(const AutomationState& expected,
                                                         const ReferenceEditRequest& request) {
  auto& session = editor_.session_;
  ReferenceEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto kind = request.kind;
  if (request.targets.empty() || request.targets.size() > kReferenceTargets || request.properties.size() > kReferenceProperties)
    return finish(LifecycleRefusal{"limit_exceeded", "Edit 1 to 64 targets and at most 64 properties"});
  if (request.frame && (kind != ReferenceEditKind::set || !std::isfinite(*request.frame)))
    return finish(LifecycleRefusal{"invalid_request", "Only reference sets key, at a finite frame"});
  if (kind == ReferenceEditKind::make_master && request.targets.size() != 1)
    return finish(LifecycleRefusal{"invalid_request", "Make Master takes exactly one Instance"});
  if (kind == ReferenceEditKind::localize && request.properties.empty())
    return finish(LifecycleRefusal{"invalid_request", "Name the fields to localize"});
  const bool instance_source = request.property == kInstanceSource;
  const auto catalog = reference_catalog_properties();
  if (kind == ReferenceEditKind::set && !instance_source &&
      std::ranges::find(catalog, std::string_view(request.property)) == catalog.end())
    return finish(LifecycleRefusal{"unknown_property", "Not a reference property of the shared catalog"});

  const auto& document = session.document;
  const auto& frame = editor_.session.evaluated_document();
  const auto nodes = node_index(document);
  std::optional<Uuid> source;
  if (kind == ReferenceEditKind::set && request.source) {
    const auto found = nodes.find(*request.source);
    if (found == nodes.end()) return finish(LifecycleRefusal{"not_found", "The referenced source does not exist"});
    source = found->second;
  }
  const auto ids = resolve(nodes, request.targets, receipt.refused);
  const auto refuse = [&](const Uuid& id, std::string property, const char* code) {
    receipt.refused.push_back({std::string(id.text()), std::move(property), code});
  };
  const bool instance_kind = kind != ReferenceEditKind::set || instance_source;
  const auto eligible = instance_kind ? std::vector<Uuid>{} : editor_.eligible_targets(request.property, ids, &frame);
  std::vector<Uuid> valid;
  for (const auto& id : ids) {
    const auto* instance = document.find_instance(id);
    if (instance_kind ? !instance || !document.contains_node(instance->source)
                      : std::ranges::find(eligible, id) == eligible.end()) { refuse(id, {}, "not_applicable"); continue; }
    if (kind == ReferenceEditKind::set) {
      const AnimationPropertyAddress address{id, request.property};
      if (document.effective_lock(id, LockScope::full_branch) || !animation_component_editable(document, address)) {
        refuse(id, request.property, "locked"); continue;
      }
      if (instance_source && !source) { refuse(id, request.property, "required"); continue; }
      if (source && *source == id) { refuse(id, request.property, "cycle"); continue; }
      if (request.frame) {
        if (!animatable_property_type(document, id, request.property)) { refuse(id, request.property, "not_animatable"); continue; }
        if (const auto* track = document.find_container_animation_track(id, request.property); track && !track->enabled) {
          refuse(id, request.property, "track_disabled"); continue;
        }
      }
    }
    if (kind == ReferenceEditKind::make_master &&
        (document.effective_lock(id, LockScope::hierarchy) || document.effective_lock(instance->source, LockScope::hierarchy))) {
      refuse(id, {}, "locked"); continue;
    }
    if (kind == ReferenceEditKind::localize)
      for (const auto& property : request.properties)
        if (!find_instance_override(*instance, instance->source, property) &&
            !instance_property_overridable(document, *instance, instance->source, property))
          refuse(id, property, "not_overridable");
    valid.push_back(id);
  }

  // The picker's own validation: the property's rule, then whole-document dependency validation.
  const AnimationValue value = source ? source->text() : std::string{};
  if (kind == ReferenceEditKind::set && receipt.refused.empty()) {
    const auto binding = bind_authored_property(request.property);
    Document scratch = document;
    for (const auto& id : valid)
      if (!binding.property || !assign_bound(binding, scratch, id, value)) refuse(id, request.property, "wrong_kind");
    if (receipt.refused.empty() && !scratch.finite()) {
      for (const auto& id : valid) {
        Document single = document;
        if (!assign_bound(binding, single, id, value) || !single.finite()) refuse(id, request.property, "cycle");
      }
      if (receipt.refused.empty())
        for (const auto& id : valid) refuse(id, request.property, "cycle");
    }
  }
  if (!receipt.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  if (kind == ReferenceEditKind::make_master) {
    if (document.find_container_animation_track(valid.front(), kInstanceSource))
      return finish(LifecycleRefusal{"keyed_source", "Make Master requires a fixed source: remove the instance.source track first"});
    if (!document.find_instance(valid.front())->overrides.empty())
      return finish(LifecycleRefusal{"has_overrides", "Reset the Instance's overrides before making it the master"});
  }

  // Unchanged targets are filtered out, so a no-op call commits without an undo step.
  std::vector<Uuid> changing;
  for (const auto& id : valid) {
    // Every kind but a procedural set targets Instances only (checked above).
    static const InstanceIntent none;
    const auto* found = document.find_instance(id);
    const auto& instance = found ? *found : none;
    const auto overrides_where = [&](auto&& predicate) { return std::ranges::any_of(instance.overrides, predicate); };
    bool differs{};
    switch (kind) {
      case ReferenceEditKind::set:
        differs = request.frame || editor_.timeline_.auto_key || document.find_container_animation_track(id, request.property) ||
            reference_of(animation_base_value(document, id, request.property)) != source;
        break;
      case ReferenceEditKind::make_master: differs = true; break;
      case ReferenceEditKind::localize:
        differs = std::ranges::any_of(request.properties, [&](const std::string& property) {
          return !find_instance_override(instance, instance.source, property);
        });
        break;
      case ReferenceEditKind::unlocalize:
        differs = overrides_where([&](const InstanceOverride& o) {
          return o.path == std::vector{instance.source} &&
              (request.properties.empty() || std::ranges::find(request.properties, o.property) != request.properties.end());
        });
        break;
      case ReferenceEditKind::reset_overrides: differs = !instance.overrides.empty(); break;
      case ReferenceEditKind::clear_inactive:
        differs = overrides_where([&](const InstanceOverride& o) { return !instance_override_target(document, instance, o); });
        break;
    }
    if (differs) changing.push_back(id);
  }
  receipt.committed = true;
  if (changing.empty()) return finish();

  const auto history = session.history_revision;
  auto& hierarchy = editor_.hierarchy;
  const auto view_nodes = [&] {
    std::vector<ViewNodeRef> result;
    for (const auto& id : changing) result.push_back({id, {document.find_instance(id)->source}});
    return result;
  };
  ActionResult result;
  switch (kind) {
    case ReferenceEditKind::set:
      if (request.frame) {
        // Explicit-frame keys are Step keys; they never move the playhead or touch base intent.
        receipt.label = "Key Properties";
        result = editor_.structural_action(receipt.label, [&] {
          auto candidate = session.document;
          for (const auto& id : changing)
            if (!candidate.upsert_animation_key(id, request.property, *request.frame, value, AnimationInterpolation::step))
              return false;
          if (!candidate.finite()) return false;
          session.document = std::move(candidate);
          return true;
        });
      } else if (instance_source) {
        receipt.label = "Set Instance Reference";
        result = hierarchy.set_instance_reference(changing, *source);
      } else {
        receipt.label = reference_label(request.property);
        result = editor_.properties.set_target_properties({{request.property, std::get<std::string>(value)}}, changing,
                                                          receipt.label);
      }
      break;
    case ReferenceEditKind::make_master: {
      // The Instance's ID is replaced by a fresh master; its old source becomes an Instance.
      const auto old_source = document.find_instance(changing.front())->source;
      receipt.label = "Make Instance Master";
      result = hierarchy.make_instance_master(changing.front());
      if (result.ok) {
        receipt.master = session.selection.primary;  // the desktop selects the new master
        changing = {old_source};
        if (receipt.master) changing.push_back(*receipt.master);
      }
      break;
    }
    case ReferenceEditKind::localize:
      receipt.label = "Localize";
      result = hierarchy.localize_instance_fields(view_nodes(), request.properties);
      break;
    case ReferenceEditKind::unlocalize:
      receipt.label = "Reset Overrides";
      result = hierarchy.reset_instance_overrides(view_nodes(), request.properties);
      break;
    case ReferenceEditKind::reset_overrides:
      receipt.label = "Reset All Overrides";
      result = hierarchy.reset_all_instance_overrides(changing);
      break;
    case ReferenceEditKind::clear_inactive:
      receipt.label = "Clear Inactive Overrides";
      result = hierarchy.clear_inactive_instance_overrides(changing);
      break;
  }
  if (!result.ok) {
    receipt.committed = false;
    return finish(LifecycleRefusal{"operation_failed", result.message});
  }
  receipt.history_recorded = session.history_revision != history;
  if (!receipt.history_recorded) receipt.label.clear();
  receipt.changed = std::move(changing);
  return finish();
}

}  // namespace vecto::core
