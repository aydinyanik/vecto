#include "vecto/core/automation_fields.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/image_field_source.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "vecto/core/sampler_animation.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

// API-010: the Fields tab (set_field_layer_lists), Field drop (drop_field_object), Effector list
// (set_effector_assignments) and remap-curve (set_node_profiles) commands over explicit IDs.
namespace vecto::core {
namespace {
using Nodes = std::unordered_map<std::string_view, Uuid>;
using Refusal = std::optional<LifecycleRefusal>;
constexpr std::array<std::string_view, 10> kProfiles{"remap", "along-remap", "noise-remap", "step-remap",
                                                     "shader-remap", "sampler-remap",
                                                     // API-029: 3D particle look and Trail curves.
                                                     "particle-size-life", "particle-opacity-life",
                                                     "particle-trail-width", "particle-trail-opacity"};

bool finite(const std::optional<Point>& value) { return !value || (std::isfinite(value->x) && std::isfinite(value->y)); }
bool finite(const std::optional<double>& value) { return !value || std::isfinite(*value); }
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }

// A curve edit starts from the displayed points: a point with an ID keeps unspecified fields.
Refusal curve_points(const std::vector<SplineProfilePoint>& current, const std::vector<DeformerRemapPoint>& request,
                     std::vector<SplineProfilePoint>& out) {
  for (const auto& point : request) {
    if (!finite(point.position) || !finite(point.value) || !finite(point.in_handle) || !finite(point.out_handle))
      return invalid("Curve coordinates must be finite");
    SplineProfilePoint value;
    if (!point.id.empty()) {
      const auto found = std::ranges::find_if(current, [&](const SplineProfilePoint& p) { return p.id.text() == point.id; });
      if (found == current.end()) return LifecycleRefusal{"unknown_point", "The curve has no point " + point.id};
      value = *found;
    } else if (!point.position || !point.value) {
      return invalid("A new curve point needs position and value");
    } else {
      value.id = make_uuid_v7();
    }
    if (point.position) value.position = *point.position;
    if (point.value) value.value = *point.value;
    if (point.in_handle) value.in_handle = *point.in_handle;
    if (point.out_handle) value.out_handle = *point.out_handle;
    if (point.linked) value.tangents_linked = *point.linked;
    out.push_back(value);
  }
  return std::nullopt;
}

template <typename T>
void assign(T& member, const std::optional<T>& value) { if (value) member = *value; }

Refusal settings(FieldAssignment& layer, const FieldLayerSpec& spec) {
  for (const auto& point : {spec.vector_low, spec.vector_high})
    if (point && !(std::isfinite(point->x) && std::isfinite(point->y))) return invalid("Vector ranges must be finite");
  for (const auto& value : {spec.strength, spec.low, spec.high, spec.input_low, spec.input_high, spec.echo_frames,
                            spec.echo_fade, spec.echo_spring, spec.echo_damping})
    if (!finite(value)) return invalid("Layer settings must be finite");
  if (spec.echo_frames && std::floor(*spec.echo_frames) != *spec.echo_frames) return invalid("echo_frames is an integer");
  assign(layer.enabled, spec.enabled);
  assign(layer.name, spec.name);
  assign(layer.mode, spec.mode);
  assign(layer.blend_mode, spec.blend);
  assign(layer.strength, spec.strength);
  assign(layer.value_type, spec.value_type);
  assign(layer.vector_low, spec.vector_low);
  assign(layer.vector_high, spec.vector_high);
  assign(layer.low, spec.low);
  assign(layer.high, spec.high);
  assign(layer.input_low, spec.input_low);
  assign(layer.input_high, spec.input_high);
  assign(layer.target_properties, spec.attributes);
  assign(layer.clone_space, spec.clone_space);
  assign(layer.point_sampling, spec.point_sampling);
  assign(layer.point_detail, spec.point_detail);
  assign(layer.growth_output, spec.growth_output);
  assign(layer.echo_response, spec.echo_response);
  if (spec.echo_frames) layer.echo_frames = static_cast<std::int64_t>(std::clamp(*spec.echo_frames, -1.0, 1e6));
  assign(layer.echo_fade, spec.echo_fade);
  assign(layer.echo_spring, spec.echo_spring);
  assign(layer.echo_damping, spec.echo_damping);
  if (spec.remap) {
    if (layer.kind != FieldLayerKind::remap) return invalid("Only F-Curve Remap layers take remap points");
    if (spec.remap->size() < 2) return invalid("A remap curve needs at least two points");
    std::vector<SplineProfilePoint> points;
    if (auto refusal = curve_points(layer.remap, *spec.remap, points)) return refusal;
    layer.remap = std::move(points);
  }
  return std::nullopt;
}

// The owner's next list from its displayed layers, as the Fields tab builds it.
// The property prefix of a Field's named object list; empty if it has no such list.
std::string_view field_object_list_prefix(FieldKind kind, std::string_view list) {
  if (kind == FieldKind::object && list == "objects") return kFieldObjectsPrefix;
  if (kind == FieldKind::curvature && list == "sources") return kFieldCurvatureSourcesPrefix;
  if (kind == FieldKind::curvature && list == "occluders") return kFieldCurvatureOccludersPrefix;
  if (kind == FieldKind::growth && list == "sources") return kFieldGrowthSourcesPrefix;
  if (kind == FieldKind::growth && list == "seeds") return kFieldGrowthSeedsPrefix;
  if (kind == FieldKind::growth && list == "bridges") return kFieldGrowthBridgesPrefix;
  return {};
}

Refusal build_layers(const Document& document, const Nodes& nodes, const std::vector<FieldAssignment>& shown,
                     const std::vector<FieldLayerSpec>& specs, std::vector<FieldAssignment>& out, std::vector<Uuid>& added) {
  std::unordered_map<std::string, Uuid> keys;
  for (const auto& spec : specs) {
    FieldAssignment layer;
    if (!spec.id.empty()) {
      const auto found = std::ranges::find_if(shown, [&](const FieldAssignment& item) { return item.id.text() == spec.id; });
      if (found == shown.end()) return LifecycleRefusal{"unknown_layer", "The owner has no layer " + spec.id};
      if (!spec.key.empty()) return invalid("An existing layer takes no key");
      if (std::ranges::find(out, found->id, &FieldAssignment::id) != out.end()) return invalid("A layer is listed twice");
      layer = *found;
      if (spec.kind && *spec.kind != layer.kind) return invalid("A layer's kind cannot change");
      if (!spec.field.empty() && spec.field != layer.field_id.text()) return invalid("A source layer's Field cannot change");
    } else {
      layer.kind = spec.kind.value_or(FieldLayerKind::source);
      if (layer.kind == FieldLayerKind::source) {
        const auto field = nodes.find(spec.field);
        if (field == nodes.end() || !document.find_field(field->second))
          return LifecycleRefusal{"unknown_field", "A new source layer needs an existing Field"};
        layer.field_id = field->second;
      } else if (!spec.field.empty()) {
        return invalid("Only source layers reference a Field");
      }
      if (layer.kind == FieldLayerKind::remap)  // the Add Layer menu's linear curve
        layer.remap = {{make_uuid_v7(), 0.0, 0.0, {}, {1.0 / 3.0, 1.0 / 3.0}},
                       {make_uuid_v7(), 1.0, 1.0, {-1.0 / 3.0, -1.0 / 3.0}, {}}};
      if (!spec.key.empty() && !keys.emplace(spec.key, layer.id).second) return invalid("Layer keys must be unique");
      added.push_back(layer.id);
    }
    if (spec.parent_set && spec.parent.empty()) {
      layer.parent_id.reset();
    } else if (spec.parent_set) {
      std::optional<Uuid> parent;
      if (const auto key = keys.find(spec.parent); key != keys.end()) parent = key->second;
      for (const auto& prior : out) if (prior.id.text() == spec.parent) parent = prior.id;
      if (!parent) return LifecycleRefusal{"unknown_layer", "A parent must be a layer listed earlier: " + spec.parent};
      layer.parent_id = parent;
    } else if (spec.id.empty()) {
      layer.parent_id.reset();
    }
    if (auto refusal = settings(layer, spec)) return refusal;
    out.push_back(std::move(layer));
  }
  if (!valid_field_layers(out))
    return invalid("Not a valid layer list: parents must be group layers listed before their children (16 deep), "
                   "and settings, attributes and remap curves within range");
  return std::nullopt;
}
}  // namespace

FieldEditReceipt AutomationCommands::edit_fields(const AutomationState& expected, const FieldEditRequest& request) {
  auto& session = editor_.session_;
  FieldEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  const auto nodes = automation_field_nodes(document);
  const auto resolve = [&](const std::string& text, std::vector<Uuid>& ids) -> std::optional<Uuid> {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { receipt.refused.push_back({text, {}, "not_found"}); return std::nullopt; }
    if (std::ranges::find(ids, found->second) != ids.end()) { receipt.refused.push_back({text, {}, "duplicate"}); return std::nullopt; }
    ids.push_back(found->second);
    return found->second;
  };
  const auto refuse = [&](const Uuid& id, const char* code) { receipt.refused.push_back({std::string(id.text()), {}, code}); };
  const auto editable = [&](const Uuid& id) {
    return !document.effective_lock(id, LockScope::full_branch) && !document.effective_lock(id, LockScope::hierarchy);
  };
  const auto refused = [&] {
    return finish(LifecycleRefusal{"refused_targets", "One or more targets cannot be edited; nothing changed"});
  };
  const auto& shown = editor_.session.evaluated_document();  // what the inspector edits from
  const auto selection = session.selection;
  const auto history = session.history_revision;
  ActionResult result{true, {}};
  std::vector<Uuid> owners;
  std::vector<std::vector<Uuid>> before;  // assign: each owner's layer IDs before the drop

  switch (request.kind) {
    case FieldEditKind::layers: {
      if (request.lists.empty() || request.lists.size() > kFieldTargets)
        return finish(LifecycleRefusal{"limit_exceeded", "Edit 1 to 16 Field layer lists"});
      for (const auto& list : request.lists)
        if (list.layers.size() > kFieldLayers) return finish(LifecycleRefusal{"limit_exceeded", "At most 256 layers per list"});
      for (const auto& list : request.lists)
        if (const auto id = resolve(list.owner, owners)) {
          if (!field_layers(document, *id)) refuse(*id, "not_applicable");
          else if (!field_owner_editable(document, *id)) refuse(*id, "locked");
        }
      if (!receipt.refused.empty()) return refused();
      std::vector<std::pair<Uuid, std::vector<FieldAssignment>>> lists;
      for (std::size_t i = 0; i < owners.size(); ++i) {
        const auto* current = field_layers(shown, owners[i]);
        if (!current) return finish(LifecycleRefusal{"operation_failed", "The Field layer list is not evaluated"});
        std::vector<FieldAssignment> next;
        std::vector<Uuid> added;
        if (auto refusal = build_layers(document, nodes, *current, request.lists[i].layers, next, added))
          return finish(std::move(refusal));
        for (const auto& layer : added) receipt.added.emplace_back(owners[i], layer);
        lists.emplace_back(owners[i], std::move(next));
      }
      result = editor_.fields.set_field_layer_lists(std::move(lists));
      break;
    }
    case FieldEditKind::assign: {
      if (request.destinations.empty() || request.destinations.size() > kFieldTargets || request.attributes.size() > kFieldAttributes)
        return finish(LifecycleRefusal{"limit_exceeded", "Assign to 1 to 16 owners with at most 64 attributes"});
      std::vector<Uuid> sources;
      const auto source = resolve(request.source, sources);
      if (source && !document.find_field(*source) && !document.find_path(*source) && !document.find_primitive(*source) &&
          !is_image_field_source(document, *source))
        refuse(*source, "not_applicable");
      for (const auto& destination : request.destinations)
        if (const auto id = resolve(destination.owner, owners)) {
          if (!field_layers(document, *id)) refuse(*id, "not_applicable");
          else if (!field_owner_editable(document, *id)) refuse(*id, "locked");
        }
      if (!receipt.refused.empty()) return refused();
      std::vector<FieldLayerInsertion> insertions;
      for (std::size_t i = 0; i < owners.size(); ++i) {
        const auto& layers = *field_layers(document, owners[i]);
        const auto& destination = request.destinations[i];
        FieldLayerInsertion insertion{owners[i], std::nullopt, 0};
        if (!destination.parent.empty()) {
          const auto group = std::ranges::find_if(layers, [&](const FieldAssignment& layer) {
            return layer.id.text() == destination.parent && layer.kind == FieldLayerKind::group; });
          if (group == layers.end()) return finish(LifecycleRefusal{"unknown_layer", "No group layer " + destination.parent});
          insertion.parent = group->id;
        }
        const auto siblings = static_cast<std::size_t>(std::ranges::count(layers, insertion.parent, &FieldAssignment::parent_id));
        insertion.index = destination.index.value_or(siblings);
        if (insertion.index > siblings) return finish(invalid("The insertion gap is past the group's last layer"));
        insertions.push_back(insertion);
        std::vector<Uuid> ids;
        for (const auto& layer : layers) ids.push_back(layer.id);
        before.push_back(std::move(ids));
      }
      result = editor_.fields.drop_field_object(*source, std::move(insertions), request.attributes);
      if (result.ok)
        for (std::size_t i = 0; i < owners.size(); ++i)
          if (const auto* layers = field_layers(session.document, owners[i]))
            for (const auto& layer : *layers) {
              if (std::ranges::find(before[i], layer.id) != before[i].end()) continue;
              receipt.added.emplace_back(owners[i], layer.id);
              if (layer.field_id != *source) receipt.created.push_back(layer.field_id);
            }
      break;
    }
    case FieldEditKind::objects: {
      // The inspector's list edits, as one undo step: clear, then add each in order.
      const auto owner = resolve(request.owner, owners);
      const auto* field = owner ? document.find_field(*owner) : nullptr;
      if (owner && !field) refuse(*owner, "not_applicable");
      else if (owner && !editable(*owner)) refuse(*owner, "locked");
      if (!receipt.refused.empty()) return refused();
      const auto prefix = field_object_list_prefix(field->kind, request.list);
      if (prefix.empty()) return finish(invalid("This Field has no object list " + request.list));
      if (request.objects.size() > kMaxObjectFieldObjects)
        return finish(LifecycleRefusal{"limit_exceeded", "Field object list limit reached"});
      std::vector<PropertyEdit> edits{{std::string(prefix) + "clear", {}}};
      for (const auto& object : request.objects) edits.push_back({std::string(prefix) + "add", object});
      result = editor_.properties.set_target_properties(edits, {*owner}, "Set Field Objects");
      break;
    }
    case FieldEditKind::effectors: {
      if (request.effectors.size() > kFieldEffectors)
        return finish(LifecycleRefusal{"limit_exceeded", "At most 64 Effector assignments"});
      const auto owner = resolve(request.owner, owners);
      if (owner && !automation_effector_owner(document, *owner)) refuse(*owner, "not_applicable");
      else if (owner && !editable(*owner)) refuse(*owner, "locked");
      if (!receipt.refused.empty()) return refused();
      const auto* current = sampler_assignments(shown, *owner);
      if (!current) return finish(LifecycleRefusal{"operation_failed", "The Effector list is not evaluated"});
      std::vector<EffectorAssignment> next;
      for (const auto& spec : request.effectors) {
        const auto found = nodes.find(spec.effector);
        if (found == nodes.end() || !document.find_effector(found->second))
          return finish(LifecycleRefusal{"unknown_effector", "No Effector " + spec.effector});
        if (std::ranges::find(next, found->second, &EffectorAssignment::effector_id) != next.end())
          return finish(invalid("An Effector is listed twice"));
        if (!finite(spec.strength)) return finish(invalid("Strength must be finite"));
        const auto existing = std::ranges::find(*current, found->second, &EffectorAssignment::effector_id);
        EffectorAssignment assignment = existing != current->end() ? *existing : EffectorAssignment{found->second, 1.0, {}, {}, {}, {}};
        assign(assignment.strength, spec.strength);
        assign(assignment.member_anchor, spec.member_anchor);
        assign(assignment.text_grouping, spec.text_grouping);
        next.push_back(assignment);
      }
      // The command records a step even for an unchanged list; an unchanged request is a no-op here.
      if (next == *current) { receipt.committed = true; return finish(); }
      result = editor_.fields.set_effector_assignments(*owner, std::move(next));
      break;
    }
    case FieldEditKind::profile: {
      if (request.targets.empty() || request.targets.size() > kFieldTargets || request.points.size() > kFieldProfilePoints)
        return finish(LifecycleRefusal{"limit_exceeded", "Edit 1 to 16 targets with at most 64 points"});
      if (std::ranges::find(kProfiles, request.profile) == kProfiles.end())
        return finish(invalid("Unknown profile; see the describe's profiles"));
      if (request.points.size() < 2) return finish(invalid("A curve needs at least two points"));
      for (const auto& text : request.targets)
        if (const auto id = resolve(text, owners)) {
          const auto profiles = automation_field_profiles(document, *id);
          if (std::ranges::find(profiles, request.profile) == profiles.end()) refuse(*id, "not_applicable");
          else if (!editable(*id)) refuse(*id, "locked");
        }
      if (!receipt.refused.empty()) return refused();
      const auto* primary = node_profile(shown, owners.front(), request.profile);
      if (!primary) return finish(LifecycleRefusal{"operation_failed", "The curve is not evaluated"});
      std::vector<SplineProfilePoint> points;
      if (auto refusal = curve_points(*primary, request.points, points)) return finish(std::move(refusal));
      result = editor_.fields.set_node_profiles(owners, request.profile, points, request.replace_values);
      break;
    }
  }
  const bool recorded = session.history_revision != history;
  if (!result.ok || !recorded) {
    // A refused command, or a no-op that changed nothing: the caller's selection stays.
    session.selection = selection;
    receipt.added.clear();
    receipt.created.clear();
    if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
    receipt.committed = true;
    return finish();
  }
  if (request.kind == FieldEditKind::assign) ++session.selection_intent_generation;
  receipt.committed = receipt.history_recorded = true;
  receipt.label = std::string(editor_.session.undo_label());
  receipt.selection = session.selection.ordered;
  return finish();
}

}  // namespace vecto::core
