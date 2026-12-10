#include "vecto/core/automation_fields.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "vecto/core/sampler_animation.hpp"

#include <algorithm>
#include <functional>
#include <unordered_map>

// API-010: Field/Effector creation through the desktop's Create › Field/Effector commands and a
// side-effect free describe of their wiring (docs/slices/API-010-fields.md).
namespace vecto::core {
namespace {
bool reads_field(const std::vector<FieldAssignment>& layers, const Uuid& field) {
  return std::ranges::any_of(layers, [&](const FieldAssignment& layer) {
    return layer.kind == FieldLayerKind::source && layer.field_id == field;
  });
}
}  // namespace

bool automation_effector_owner(const Document& document, const Uuid& id) {
  if (document.point_source(id) || document.find_text(id) || document.find_blend(id)) return true;
  const auto* generate = document.find_generate_modifier(id);
  return generate && (clones_child_sources(generate->kind) || generate->kind == GenerateModifierKind::image_trace ||
                      generate->kind == GenerateModifierKind::halftone || generate->kind == GenerateModifierKind::speed_lines ||
                      generate->kind == GenerateModifierKind::repeat || generate->kind == GenerateModifierKind::connect_nearest);
}

std::unordered_map<std::string_view, Uuid> automation_field_nodes(const Document& document) {
  std::unordered_map<std::string_view, Uuid> nodes;
  for (const auto& definition : document.appearance.style_definitions()) {
    for (const auto& effect : definition.effects) nodes.emplace(effect.id.text(), effect.id);
    // API-030: audio effects own Field layer lists (the Fields tab of a selected audio effect).
    if (definition.audio_fx)
      for (const auto& effect : definition.audio_fx->effects) nodes.emplace(effect.id.text(), effect.id);
  }
  for (const auto& tag : document.surface_materials.all().tags) nodes.emplace(tag.id.text(), tag.id);
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  // An object graph's FX nodes own Field layer lists like Style FX (MAT-012a), and a graph
  // Primitive node owns the Fields list of the Fields wired into it (MAT-012b).
  if (document.has_node_graphs())
    for (const auto& owner : graph_objects(document))
      if (const auto* object = document.object_of(owner))
        for (const auto& graph : object->node_graphs) {
          for (const auto& effect : graph_effects(graph)) nodes.emplace(effect.id.text(), effect.id);
          for (const auto& node : graph.nodes)
            if (graph_node_takes_fields(node)) nodes.emplace(node.id.text(), node.id);
        }
  return nodes;
}

std::vector<std::string_view> automation_field_profiles(const Document& document, const Uuid& id) {
  if (const auto* field = document.find_field(id)) {
    std::vector<std::string_view> result{"remap"};
    if (field->kind == FieldKind::path) result.emplace_back("along-remap");
    if (field->kind == FieldKind::noise) result.emplace_back("noise-remap");
    return result;
  }
  if (const auto* effector = document.find_effector(id)) {
    if (effector->kind == EffectorKind::step) return {"step-remap"};
    if (effector->kind == EffectorKind::shader) return {"shader-remap"};
    if (effector->kind == EffectorKind::sampler) return {"sampler-remap"};
  }
  // API-029: the Size/Opacity over Life curves of 3D particle Emitters and Groups, the Width/Opacity along Trail curves.
  if (const auto* group = document.find_group(id); group && group->particles_3d) {
    if (particle_3d_has_appearance(group->particles_3d->role)) return {"particle-size-life", "particle-opacity-life"};
    if (group->particles_3d->role == Particle3DRole::trail) return {"particle-trail-width", "particle-trail-opacity"};
  }
  return {};
}

HierarchyReceipt AutomationCommands::create_field(const AutomationState& expected, const CreateRequest& request,
                                                  std::vector<std::string> attributes) {
  std::function<ActionResult(CreationMode)> run;
  const std::string_view kind = request.kind;
  if (kind.starts_with("field.")) {
    if (const auto field = parse_field_kind(kind.substr(6)))
      run = [this, field, attributes = std::move(attributes)](CreationMode mode) {
        return editor_.fields.create_field(*field, mode, attributes);
      };
  } else if (kind.starts_with("effector.")) {
    if (const auto effector = parse_effector_kind(kind.substr(9)))
      run = [this, effector](CreationMode mode) { return editor_.fields.create_effector(*effector, mode); };
  }
  // The desktop's plain click creates at the artboard root: neither kind wraps by default.
  // It assigns an Effector to selected Cloners/Text/Blends and a Field to selected Effectors.
  return create_in_context(expected, request, false, run);
}

FieldDescribeResult AutomationCommands::describe_fields(std::span<const std::string> targets) const {
  FieldDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = LifecycleRefusal{"document_closed", "No document is open"}; return result; }
  if (targets.empty() || targets.size() > kFieldTargets) {
    result.refusal = LifecycleRefusal{"limit_exceeded", "Describe 1 to 16 targets"};
    return result;
  }
  const auto& document = editor_.session_.document;
  const auto nodes = automation_field_nodes(document);
  std::vector<Uuid> ids;
  for (const auto& text : targets) {
    const auto found = nodes.find(text);
    if (found == nodes.end()) { result.refused.push_back({text, {}, "not_found"}); continue; }
    if (std::ranges::find(ids, found->second) != ids.end()) { result.refused.push_back({text, {}, "duplicate"}); continue; }
    ids.push_back(found->second);
  }
  if (!result.refused.empty()) {
    result.refusal = LifecycleRefusal{"refused_targets", "Unknown targets; nothing was described"};
    return result;
  }
  std::size_t described_layers{};
  for (const auto& id : ids) {
    FieldDescription entry;
    entry.id = id;
    entry.enabled = document.enabled_of(id).value_or(true);
    if (const auto effect = field_effect(document, id))  // an FX owner reports its own toggle
      if (const auto* entries = document.effects.effect_entries(effect->definition, effect->effect))
        for (const auto& item : *entries)
          if (item.id == id) entry.enabled = item.enabled;
    if (const auto* field = document.find_field(id)) {
      entry.role = "field";
      entry.kind = "field." + std::string(field_kind_name(field->kind));
    } else if (const auto* effector = document.find_effector(id)) {
      entry.role = "effector";
      entry.kind = "effector." + std::string(effector_kind_name(effector->kind));
    }
    for (const auto profile : automation_field_profiles(document, id))
      if (const auto* points = node_profile(document, id, profile)) {
        FieldProfileDescription item{std::string(profile), *points};
        if (item.points.size() > kFieldProfilePoints) item.points.resize(kFieldProfilePoints);
        entry.profiles.push_back(std::move(item));
      }
    // An FX is not a node: the objects wearing its Style are the ones it makes use the Field.
    std::vector<Uuid> fx_readers;
    if (!entry.role.empty())
      for (const auto& definition : document.appearance.style_definitions())
        if (std::ranges::any_of(definition.effects, [&](const auto& effect) { return reads_field(effect_field_layers(effect), id); }))
          for (auto& wearer : document.appearance.style_owners(definition.id)) fx_readers.push_back(std::move(wearer));
    if (!entry.role.empty())
      for (const auto& owner : document.visible_order()) {
        const auto* layers = field_layers(document, owner);
        const auto* effectors = sampler_assignments(document, owner);
        const bool uses = (layers && reads_field(*layers, id)) ||
                          (effectors && std::ranges::any_of(*effectors, [&](const EffectorAssignment& assignment) {
                              return assignment.effector_id == id; })) ||
                          std::ranges::any_of(fx_readers, [&](const Uuid& reader) { return reader == owner; });
        if (!uses) continue;
        ++entry.used_by_count;
        if (entry.used_by.size() < kFieldUsedBy) entry.used_by.push_back(owner);
      }
    if (const auto* layers = field_layers(document, id)) {
      entry.layer_count = layers->size();
      const auto room = kFieldLayers - std::min(kFieldLayers, described_layers);
      entry.layers.emplace(layers->begin(), layers->begin() + static_cast<std::ptrdiff_t>(std::min(room, layers->size())));
      described_layers += entry.layers->size();
    }
    if (automation_effector_owner(document, id))
      if (const auto* effectors = sampler_assignments(document, id)) {
        entry.effectors = *effectors;
        if (entry.effectors->size() > kFieldEffectors) entry.effectors->resize(kFieldEffectors);
      }
    result.targets.push_back(std::move(entry));
  }
  return result;
}

}  // namespace vecto::core
