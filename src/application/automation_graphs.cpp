#include "vecto/core/surface_material.hpp"
#include "../evaluation/shader_graph_compiler.hpp"
#include "../evaluation/shader_graph_resolve.hpp"
#include "../evaluation/shader_camera_inputs.hpp"
#include "automation_graph_support.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/automation_graphs.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/node_graph_lists.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/node_graph_primitives.hpp"

#include <algorithm>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

// API-020: the node catalog (the graph editor's add menu candidates) and a side-effect free describe of graph tags
// on explicit objects or explicit graph refs (docs/slices/API-020-graphs.md).
namespace vecto::core {
namespace automation_graph {
std::optional<Uuid> object(const Document& document, std::string_view id) {
  for (const auto& node : document.visible_order())
    if (node.text() == id && document.object_of(node)) return node;
  return std::nullopt;
}
const PropertyGraphNode* node(const NodeGraphTag& graph, std::string_view id) {
  const auto found = std::ranges::find_if(graph.nodes, [&](const PropertyGraphNode& n) { return n.id.text() == id; });
  return found == graph.nodes.end() ? nullptr : &*found;
}
std::optional<Uuid> material(const Document& document, std::string_view id) {
  for (const auto& item : document.surface_materials.all().items)
    if (item.id.text() == id && item.graph) return item.id;
  return std::nullopt;
}
std::optional<NodeGraphRef> resolve(const Document& document, const GraphRefSpec& spec, std::string& code) {
  code = "unknown_graph";
  auto owner = object(document, spec.owner);
  if (!owner) owner = material(document, spec.owner);
  if (!owner) { code = "not_found"; return std::nullopt; }
  const auto graphs = graph_scopes(document, *owner);
  const auto tag = std::ranges::find_if(graphs, [&](const NodeGraphTag& g) { return g.id.text() == spec.graph; });
  if (tag == graphs.end()) return std::nullopt;
  NodeGraphRef ref{*owner, tag->id, {}};
  for (const auto& id : spec.path) {
    const auto* graph = node_graph(document, ref);
    const auto* group = graph ? node(*graph, id) : nullptr;
    if (!group || group->kind != PropertyGraphNodeKind::group) return std::nullopt;
    ref.path.push_back(group->id);
  }
  if (!node_graph(document, ref)) return std::nullopt;
  return ref;
}
bool known_address(const Document& document, const Uuid& owner, std::string_view property) {
  constexpr std::size_t id = 36;
  // An FX node's parameter: effect.<member>.<field> on the object whose graph holds it.
  if (property.starts_with("effect.") && property.size() > 7 + id + 1 && property[7 + id] == '.')
    return graph_effect_tag(document, owner, Uuid{std::string(property.substr(7, id))}) != nullptr;
  if (!property.starts_with(kNodeGraphPrefix)) return false;
  const auto rest = property.substr(kNodeGraphPrefix.size());
  if (rest.size() < id + 2 || rest[id] != '.') return false;
  const auto scopes = graph_scopes(document, owner);
  const auto tag = std::ranges::find_if(scopes, [&](const NodeGraphTag& g) { return g.id.text() == rest.substr(0, id); });
  if (tag == scopes.end()) return false;
  const auto tail = rest.substr(id + 1);
  if (tail == "enabled") return true;
  return tail.size() > id + 1 && tail[id] == '.' && node(*tag, tail.substr(0, id));
}
}  // namespace automation_graph

namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

// The authored parameter fields a node may carry; animatable_property_type keeps the ones its kind binds.
std::vector<std::string> parameter_fields(const Document& document, const PropertyGraphNode& node) {
  std::vector<std::string> fields{"value", "mode", "source_look", "integer", "enum", "noise_output", "noise_normalize"};
  const auto ports = std::min<std::size_t>(std::max<std::size_t>(graph_input_count(node), 1), 5);
  for (std::size_t port = 0; port < ports; ++port) {
    const auto n = std::to_string(port);
    fields.push_back("input." + n);
    fields.push_back("string." + n);
    if (port < 3) {
      fields.push_back("boolean." + n);
      fields.push_back("vector." + n + ".x");
      fields.push_back("vector." + n + ".y");
    }
  }
  if (node.kind == PropertyGraphNodeKind::noise) {
    for (const auto field : kGraphNoiseFields) fields.push_back("noise." + std::string(field));
    // A Material graph Noise's 3D Mapping; bound only there.
    for (const auto field : kGraphNoiseTransformFields)
      for (const auto axis : {".x", ".y", ".z"}) fields.push_back(std::string(field) + axis);
  }
  if (graph_is_native(node.kind))
    if (const auto type = graph_native_type(node))
      for (const auto& property : type->properties) fields.push_back(property.id);
  if (graph_has_socket_controls(node.kind) || graph_is_group(node.kind) || node.kind == PropertyGraphNodeKind::group_value)
    for (const auto& property : graph_group_controls(document, node).properties) fields.push_back(property.id);
  return fields;
}

GraphDescription describe_graph(const Document& document, const GraphEvaluation& evaluation, const NodeGraphRef& ref,
                                 std::size_t index) {
  GraphDescription result;
  result.ref = ref;
  result.graph = node_graph(document, ref);
  result.index = index;
  const auto& graph = *result.graph;
  const auto owner = graph_authored_ref(document, ref).owner;
  result.enabled = graph.enabled;
  if (ref.path.empty()) result.link = property_link(document, ref.owner, graph);
  for (const auto& node : graph.nodes) {
    if (result.nodes.size() == kGraphDescribedNodes) { result.truncated = true; break; }
    GraphNodeDescription item{&node, {}};
    std::unordered_set<std::string> seen;
    for (const auto& field : parameter_fields(document, node)) {
      if (item.parameters.size() == (graph_is_list(node.kind) ? kGraphListParameters : kGraphNodeParameters) ||
          !seen.insert(field).second) continue;
      const auto property = graph_parameter_property(graph.id, node.id, field);
      const auto type = animatable_property_type(document, owner, property);
      const auto value = type ? animation_base_value(document, owner, property) : std::nullopt;
      if (!value) continue;
      const auto* track = document.find_container_animation_track(owner, property);
      item.parameters.push_back({owner, property, field, *type, *value, track && !track->keys.empty()});
    }
    // An FX node's parameters are its member's FX fields (graph_effects.hpp).
    if (fx_graph_member_node(node.kind)) {
      const auto members = graph_effects(graph);
      const auto member = std::ranges::find(members, node.id, &EffectEntry::id);
      if (member != members.end())
        for (const auto& parameter : graph_effect_properties(document, owner, *member)) {
          if (item.parameters.size() == kGraphNodeParameters) break;
          const auto type = animatable_property_type(document, owner, parameter.id);
          const auto value = type ? animation_base_value(document, owner, parameter.id) : std::nullopt;
          if (!value) continue;
          const auto* track = document.find_container_animation_track(owner, parameter.id);
          const auto field = parameter.id.substr(std::string_view("effect.").size() + 37);
          item.parameters.push_back({owner, parameter.id, field, *type, *value, track && !track->keys.empty()});
        }
    }
    // A Gradient Ramp's stops (shader-graph.md 11): offset, color and midpoint per stop.
    for (const auto& stop : node.gradient_stops)
      for (const auto* field : {"offset", "color", "midpoint"}) {
        if (item.parameters.size() == kGraphNodeParameters) break;
        const auto name = "stop." + stop.id.text() + "." + field;
        const auto property = graph_parameter_property(graph.id, node.id, name);
        const auto type = animatable_property_type(document, owner, property);
        const auto value = type ? animation_base_value(document, owner, property) : std::nullopt;
        if (!value) continue;
        const auto* track = document.find_container_animation_track(owner, property);
        item.parameters.push_back({owner, property, name, *type, *value, track && !track->keys.empty()});
      }
    result.nodes.push_back(std::move(item));
  }
  if (document.surface_materials.graph(ref.owner)) {
    // Diagnostics only: frame 0 carries every Sample Field warning (6.6).
    ShaderCompileContext context;
    context.fields = shader_field_inputs(document, ref.owner, graph, 0.0, 0.0);
    // A picked camera that is missing or invalid warns; an unpicked one has no shaded object here.
    context.cameras = shader_camera_inputs(document, ref.owner, graph, Uuid{});
    const auto compiled = compile_shader_graph(graph, context);
    if (!compiled.diagnostic.empty()) result.diagnostics.emplace_back(compiled.node, compiled.diagnostic);
    for (const auto& warning : compiled.warnings) result.diagnostics.emplace_back(warning.node, warning.text);
    GraphDescription::MaterialProgram summary;
    summary.reads_particles = std::ranges::any_of(graph.nodes, [](const PropertyGraphNode& node) {
      return node.kind == PropertyGraphNodeKind::shader_particle_info;
    });
    if (const auto& program = compiled.program.program) {
      summary.varying = true;
      const auto record = SG_HEADER_WORDS + SG_SEGMENT_SURFACE * SG_SEGMENT_WORDS;
      summary.instructions = program->words[record + 1];
      summary.registers = program->words[record + 2];
      summary.pool_rows = program->pool.size() / 4;
    }
    result.material = summary;
  }
  for (const auto& diagnostic : evaluation.diagnostics)
    if (diagnostic.graph.owner == ref.owner && diagnostic.graph.tag == ref.tag && result.diagnostics.size() < 64)
      result.diagnostics.emplace_back(diagnostic.node, diagnostic.message);
  return result;
}
}  // namespace

std::vector<GraphCatalogEntry> graph_catalog() {
  std::vector<GraphCatalogEntry> result;
  const auto add = [&](const GraphNodeType& type, PropertyGraphNode candidate, std::string label) {
    const auto family = graph_node_family(type.kind);
    result.push_back({std::string(type.id), candidate.native_type, std::move(label),
                      std::string(graph_node_type(family)->id), std::move(candidate)});
  };
  const auto natives = [&](const GraphNodeType& type, std::span<const NativeGraphNodeType> kinds, auto configure) {
    for (const auto& native : kinds) {
      PropertyGraphNode candidate;
      if (configure(candidate, native.id)) add(type, std::move(candidate), native.label);
    }
  };
  for (const auto& type : kGraphNodeTypes) {
    using K = PropertyGraphNodeKind;
    if (graph_is_group(type.kind) || type.kind == K::group_value || type.kind == K::loop_end || type.kind == K::viewer) continue;
    // Image nodes (docs/features/procedural-materials.md, section 4.1): Object Image and Image
    // Output, and one FX or Merge node per FX kind a graph node can hold (`type` names it).
    // A Repeat zone is made from its Repeat End (fx_repeat).
    if (type.kind == K::fx_repeat_begin) continue;
    // The FX Graph's Input node is made with its FX Graph; object graphs read objects through
    // Object Image (an fx_stage member, type object_image).
    if (type.kind == K::fx_input) continue;
    if (type.kind == K::fx_output) {
      PropertyGraphNode candidate;
      candidate.kind = type.kind;
      add(type, std::move(candidate), "Image Output");
      continue;
    }
    if (type.kind == K::fx_rasterize) {
      for (const auto effect : {EffectType::rasterize, EffectType::rasterize_attribute}) {
        PropertyGraphNode candidate;
        candidate.kind = type.kind;
        candidate.native_type = std::string(effect_type_name(effect));
        add(type, std::move(candidate), std::string(effect_type_display_name(effect)));
      }
      continue;
    }
    if (type.kind == K::fx_stage || type.kind == K::fx_merge) {
      for (std::size_t at = 0; at < static_cast<std::size_t>(EffectType::unknown); ++at) {
        const auto effect = static_cast<EffectType>(at);
        const bool merge = effect == EffectType::merge;
        if (merge != (type.kind == K::fx_merge) ||
            (!fx_graph_node_effect(effect) && !fx_graph_only_effect(effect) && effect != EffectType::object_image))
          continue;
        PropertyGraphNode candidate;
        candidate.kind = type.kind;
        candidate.native_type = std::string(effect_type_name(effect));
        add(type, std::move(candidate), std::string(effect_type_display_name(effect)));
      }
      continue;
    }
    if (type.kind == K::primitive) { natives(type, graph_primitive_types(), configure_graph_primitive); continue; }
    if (type.kind == K::modifier) { natives(type, graph_modifier_types(), configure_graph_modifier); continue; }
    if (type.kind == K::field) { natives(type, graph_field_types(), configure_graph_field); continue; }
    PropertyGraphNode candidate;
    candidate.kind = type.kind;
    candidate.input_values = graph_input_defaults(type.kind);
    if (graph_is_native(type.kind) && !configure_graph_native(candidate, type.id)) continue;
    auto label = std::string(graph_family_label(type.kind));
    if (graph_has_modes(type.kind)) label += " · " + std::string(graph_mode_label(type.kind));
    add(type, std::move(candidate), std::move(label));
  }
  return result;
}

GraphDescribeResult AutomationCommands::describe_graphs(std::span<const std::string> targets,
                                                        std::span<const GraphRefSpec> graphs) const {
  GraphDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (targets.size() > kGraphTargets || graphs.size() > kGraphTargets)
    { result.refusal = refuse("limit_exceeded", "Describe at most 16 objects and 16 graphs"); return result; }
  if (targets.empty() && graphs.empty()) { result.refusal = refuse("invalid_request", "Name targets or graphs"); return result; }
  const auto& document = editor_.session_.document;
  const auto& evaluation = editor_.node_graphs.graph_evaluation();
  for (const auto& target : targets) {
    // An object, or a Material (its graph, shader-graph.md 12).
    auto owner = automation_graph::object(document, target);
    if (!owner) owner = automation_graph::material(document, target);
    if (!owner) { result.refused.push_back({target, {}, "not_found"}); continue; }
    GraphTargetDescription item{*owner, {}, false};
    const auto tags = graph_scopes(document, *owner);
    for (std::size_t i = 0; i < tags.size(); ++i) {
      if (item.graphs.size() == kGraphDescribedGraphs) { item.truncated = true; break; }
      item.graphs.push_back(describe_graph(document, evaluation, {*owner, tags[i].id, {}}, i));
    }
    result.targets.push_back(std::move(item));
  }
  for (const auto& spec : graphs) {
    std::string code;
    const auto ref = automation_graph::resolve(document, spec, code);
    if (!ref) { result.refused.push_back({spec.owner, spec.graph, code}); continue; }
    const auto tags = graph_scopes(document, ref->owner);
    const auto at = static_cast<std::size_t>(std::ranges::find(tags, ref->tag, &NodeGraphTag::id) - tags.begin());
    result.graphs.push_back(describe_graph(document, evaluation, *ref, at));
  }
  if (!result.refused.empty()) {
    result.targets.clear();
    result.graphs.clear();
    result.refusal = refuse("refused_targets", "One or more objects or graphs do not exist");
  }
  return result;
}

}  // namespace vecto::core
