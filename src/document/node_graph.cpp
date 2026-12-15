#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_data.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/node_graph_modeling.hpp"
#include "vecto/core/trim_intent.hpp"
#include "vecto/core/node_graph_clip_timing.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/node_graph_primitives.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <unordered_map>
#include <functional>
#include <chrono>
#include <deque>
#include <type_traits>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
// An FX Graph (fx_graph.hpp): owner = its Style definition, tag = the FX Graph effect.
// Its node groups keep the graph flat (fx_graph_groups.hpp), so a path into them names
// the level the editor shows and resolves to the same graph.
template <class D> match_const_t<D, NodeGraphTag>* fx_graph_in(D& doc, const NodeGraphRef& ref) noexcept(std::is_const_v<D>) {
  if constexpr (std::is_const_v<D>) {
    const auto* definition = doc.appearance.find_style_definition(ref.owner);
    if (!definition) return nullptr;
    const auto found = std::ranges::find(definition->effects, ref.tag, &EffectEntry::id);
    return found != definition->effects.end() && found->type == EffectType::fx_graph ? &*found->graph : nullptr;
  } else {
    auto* definition = doc.template mutable_find<StyleDefinitionIntent>(ref.owner);
    if (!definition) return nullptr;
    const auto found = std::ranges::find(definition->effects, ref.tag, &EffectEntry::id);
    return found != definition->effects.end() && found->type == EffectType::fx_graph ? &found->graph.write() : nullptr;
  }
}
template <class D> match_const_t<D, NodeGraphTag>* node_graph_in(D& doc, const NodeGraphRef& ref) noexcept(std::is_const_v<D>) {
  if (auto* graph = fx_graph_in(doc, ref)) return graph;
  const auto scopes = graph_scopes_in(doc, ref.owner);
  const auto it = std::ranges::find(scopes, ref.tag, &NodeGraphTag::id);
  match_const_t<D, NodeGraphTag>* graph = it == scopes.end() ? nullptr : &*it;
  for (const auto& id : ref.path) {
    const auto* node = graph ? graph_node_settings(std::as_const(*graph), id) : nullptr;
    graph = node && node->kind == PropertyGraphNodeKind::group ? find_in<NodeGraphTag>(doc, node->group_definition) : nullptr;
  }
  return graph;
}
}  // namespace
const NodeGraphTag* node_graph(const Document& doc, const NodeGraphRef& ref) noexcept { return node_graph_in(doc, ref); }
NodeGraphTag* mutable_node_graph(Document& doc, const NodeGraphRef& ref) { return node_graph_in(doc, ref); }

const NodeGraphTag* graph_instance_source(const Document& document, const NodeGraphTag& graph) noexcept {
  if (graph.instance_tag.empty()) return &graph;
  const auto* owner = document.object_of(graph.instance_owner);
  if (!owner) return nullptr;
  const auto at = std::ranges::find(owner->node_graphs, graph.instance_tag, &NodeGraphTag::id);
  // Instances always link to an original; a chained source is invalid.
  return at == owner->node_graphs.end() || !at->instance_tag.empty() ? nullptr : &*at;
}
NodeGraphTag resolved_graph_settings(const NodeGraphTag& graph) {
  auto resolved = graph;
  for (auto& node : resolved.nodes) if (!node.settings_source.empty()) {
    if (const auto* settings = graph_node_settings(graph, node.id)) {
      auto value = *settings;
      value.id = node.id; value.name = node.name; value.position = node.position; value.inputs = node.inputs;
      value.input_outputs = node.input_outputs; value.input_properties = node.input_properties;
      value.settings_source = node.settings_source; value.settings_on_card = node.settings_on_card;
      node = std::move(value);
    }
  }
  return resolved;
}
std::string graph_enabled_property(const Uuid& tag) { return "graph." + tag.text() + ".enabled"; }
std::string graph_number_property(const Uuid& tag, const Uuid& node) {
  return "graph." + tag.text() + "." + node.text() + ".value";
}
std::string graph_input_property(const Uuid& tag, const Uuid& node, std::size_t port) {
  return "graph." + tag.text() + "." + node.text() + ".input." + std::to_string(port);
}
bool valid_node_graph(const NodeGraphTag& graph) noexcept {
  if (!is_uuid_v7(graph.id.text()) || graph.name.empty()) return false;
  if (!graph.instance_tag.empty() && (!is_uuid_v7(graph.instance_owner.text()) || !is_uuid_v7(graph.instance_tag.text()) ||
      graph.instance_tag == graph.id || !graph.nodes.empty() || !graph.group_inputs.empty() || !graph.group_outputs.empty())) return false;
  std::unordered_set<std::string> ids{graph.id.text()};
  bool has_viewer{};
  for (const auto& node : graph.nodes) {
    if (!is_uuid_v7(node.id.text()) || !ids.insert(node.id.text()).second ||
        !std::isfinite(node.position.x) || !std::isfinite(node.position.y)) return false;
    const auto* type = graph_node_type(node.kind);
    if (!type) return false;
    if (node.kind == PropertyGraphNodeKind::viewer) {
      if (has_viewer || !node.settings_source.empty()) return false;
      has_viewer = true;
    }
    const auto* linked = &node;
    for (std::size_t depth = 0; linked && !linked->settings_source.empty(); ++depth) {
      if (depth >= graph.nodes.size() || !is_uuid_v7(linked->settings_source.text())) return false;
      linked = graph_node(graph, linked->settings_source);
      if (linked && (!graph_node_type(linked->kind) || graph_node_family(linked->kind) != graph_node_family(node.kind))) return false;
      if (linked && graph_is_native(node.kind) && linked->native_type != node.native_type) return false;
    }
    if (node.kind == PropertyGraphNodeKind::number &&
        (!std::isfinite(node.number) || std::abs(node.number) > 100000)) return false;
    if (node.kind == PropertyGraphNodeKind::curve_map && !node.shape_profile.empty() && !valid_trim_profile(node.shape_profile, 1.)) return false;
    if (node.kind == PropertyGraphNodeKind::integer && (node.integer < INT32_MIN || node.integer > INT32_MAX)) return false;
    if (node.kind == PropertyGraphNodeKind::geometry_output && node.enum_value != GeometryOutput::curves &&
        node.enum_value != GeometryOutput::points_only) return false;
    if (node.kind == PropertyGraphNodeKind::noise &&
        (!valid_scalar_noise_settings(node.noise) || graph_noise_output_name(node.noise_output).empty())) return false;
    if (graph_is_native(node.kind) && !valid_graph_native(node)) return false;
    if (!graph_node_field_layers_valid(node, node.field_layers.get())) return false;
    if (graph_is_vector_math(node.kind)) for (const auto value : node.vector_values)
      if (!std::isfinite(value.x) || !std::isfinite(value.y) || std::abs(value.x) > 100000 || std::abs(value.y) > 100000) return false;
    if (!valid_graph_noise_transform(node.noise_transform)) return false;
    for (std::size_t port = 0; port < node.string_values.size(); ++port)
      if (graph_string_parameter(node.kind, port) && !valid_graph_string(node.string_values[port])) return false;
    if (graph_has_input_values(node.kind)) for (const auto value : node.input_values)
      if (!std::isfinite(value) || std::abs(value) > 100000) return false;
    if (graph_is_raycast(node.kind) && (node.input_values[3] < 0 || node.input_values[4] < 0)) return false;
    if (node.kind == PropertyGraphNodeKind::sample_field &&
        (node.input_values[2] < 0 || node.input_values[3] < 1 || node.input_values[4] < 0)) return false;
    if (graph_node_has_target(node) && (!node.reference.target.empty() && !is_uuid_v7(node.reference.target.text()))) return false;
    if (graph_samples_track(node.kind) && !valid_graph_track_scope(node.scope)) return false;
    if (node.kind == PropertyGraphNodeKind::group_value && (node.integer < 0 || node.integer > 11 || node.group_values.size() != 1 ||
        !node.value_socket || int(node.value_socket->type) != node.integer || node.group_values[0].socket != node.value_socket->id ||
        node.group_values[0].value.index() != node.value_socket->initial.index())) return false;
    if (graph_is_modeling(node.kind) && !valid_graph_modeling(node)) return false;
    if (graph_is_data(node.kind) && !valid_graph_data_node(node)) return false;
    // An Image Output's Interpretation: 0 Color, 1 Data, 2 Data RGB (graph_image_outputs.hpp).
    if (node.kind == PropertyGraphNodeKind::fx_output && (node.integer < 0 || node.integer > 2)) return false;
    if ((node.kind == PropertyGraphNodeKind::fx_stage || node.kind == PropertyGraphNodeKind::fx_rasterize) &&
        !valid_graph_string(node.string_values[0]))
      return false;
    const bool fx_image = node.kind == PropertyGraphNodeKind::fx_stage || node.kind == PropertyGraphNodeKind::fx_merge ||
                          node.kind == PropertyGraphNodeKind::fx_output || node.kind == PropertyGraphNodeKind::fx_input;
    const bool fx_parameters = node.kind == PropertyGraphNodeKind::fx_stage || node.kind == PropertyGraphNodeKind::fx_merge;
    const auto storage = fx_image ? kFxGraphMaxInputs + (fx_parameters ? node.input_properties.size() : 0)
        : graph_has_socket_controls(node.kind) || graph_has_reference(node.kind) || graph_is_native(node.kind) || graph_is_group(node.kind)
        ? node.input_properties.size() : graph_storage_input_count(node.kind);
    if (node.inputs.size() < 5 || node.inputs.size() > std::max(std::size_t{5}, storage) ||
        node.input_outputs.size() > node.inputs.size() || node.input_properties.size() > 4096) return false;
    std::unordered_set<std::string> properties;
    for (const auto& id : node.input_properties) if (id.empty() || !properties.insert(id).second) return false;
    for (std::size_t port = 0; port < node.inputs.size(); ++port) {
      if (const auto& input = node.inputs[port]) {
        const auto* source = graph_node(graph, *input);
        const auto* source_type = source ? graph_node_type(source->kind) : nullptr;
        if (port >= storage || !source_type || (!source_type->has_output && !graph_has_reference(source->kind))) return false;
        if (graph_named_outputs(source->kind) == graph_input_output(node, port).empty()) return false;
        if (graph_is_modeling(source->kind)) {
          const auto outputs = graph_modeling_sockets(*source, true);
          if (std::ranges::none_of(outputs, [&](const auto& output) { return output.id.text() == graph_input_output(node, port); })) return false;
        }
      }
    }
  }
  std::unordered_map<std::string, unsigned> state;
  const auto acyclic = [&](auto&& self, const PropertyGraphNode& node) -> bool {
    auto& visited = state[node.id.text()];
    if (visited) return visited == 2;
    visited = 1;
    for (std::size_t port = 0; port < graph_input_count(node); ++port)
      if (graph_input_active(node.kind, port))
      if (const auto input = graph_input(node, port); input && !self(self, *graph_node(graph, *input))) return false;
    state[node.id.text()] = 2;
    return true;
  };
  for (const auto& node : graph.nodes) if (!acyclic(acyclic, node)) return false;
  return valid_graph_loops(graph);
}
bool same_graph_program(const NodeGraphTag& a, const NodeGraphTag& b) {
  auto normalized = [](NodeGraphTag g) {
    g.name.clear();
    for (auto& node : g.nodes) { node.position = {}; node.name.clear(); node.settings_on_card = false; }
    return g;
  };
  return normalized(a) == normalized(b);
}
bool Document::replace_node_graphs(const Uuid& owner, std::vector<NodeGraphTag> graphs,
                                  bool presentation_only) {
  auto* object = mutable_object_of(owner);
  if (!object || effective_lock(owner, LockScope::full_branch) ||
      effective_lock(owner, LockScope::transform)) return false;
  if (!presentation_only) for (auto& graph : graphs) for (auto& node : graph.nodes) {
    if (node.kind == PropertyGraphNodeKind::group && !node.settings_source.empty())
      if (const auto* source = graph_node_settings(graph, node.id)) node.group_definition = source->group_definition;
    configure_graph_properties(*this, owner, node); configure_graph_group(*this, node);
  }
  // FX node members go with their nodes; image wiring keeps the one-way rule (graph_effects.hpp).
  if (!presentation_only) for (auto& graph : graphs) {
    (void)prune_graph_effects(graph);
    sync_graph_field_layers(graph);
  }
  std::unordered_set<std::string> ids;
  for (const auto& graph : graphs) {
    if (!valid_node_graph(graph) || !ids.insert(graph.id.text()).second) return false;
    for (const auto& node : graph.nodes) if (!ids.insert(node.id.text()).second) return false;
    if (!graph_image_refusal(graph, this).empty()) return false;
  }
  if (presentation_only) {
    if (graphs.size() != object->node_graphs.size()) return false;
    for (std::size_t i = 0; i < graphs.size(); ++i)
      if (!same_graph_program(graphs[i], object->node_graphs[i])) return false;
  }
  if (graphs == object->node_graphs) return true;
  // Object Image reads its own object only before the graph (Original), and never through a
  // chain of objects that reads this one (procedural-materials.md 4.1).
  bool reads_objects{};
  for (const auto& graph : graphs)
    for (const auto& effect : graph_effects(graph)) {
      if (effect.type != EffectType::object_image) continue;
      if (effect.object_image_source && *effect.object_image_source == owner &&
          effect.object_image.stage == ObjectImageStage::rendered) return false;
      reads_objects = reads_objects || effect.object_image_source.has_value();
    }
  auto previous = std::move(object->node_graphs); object->node_graphs = std::move(graphs);
  if (!valid_graph_groups(*this) || (reads_objects && !presentation_only && !finite())) {
    if (auto* restored = mutable_object_of(owner)) restored->node_graphs = std::move(previous);
    return false;
  }
  if (presentation_only) return true;
  // Tracks of deleted nodes go with them; an object's effect.* tracks are its graph FX, and
  // appearance.entry.* tracks no entry holds were a deleted Rasterize node's fills.
  std::erase_if(mutable_animation_tracks(), [&](const auto& track) {
    return track.owner == owner &&
        (track.property.starts_with(kNodeGraphPrefix) || track.property.starts_with("effect.") ||
         track.property.starts_with("appearance.entry.")) &&
        !animatable_property_type(*this, owner, track.property);
  });
  mark_changed({owner}, true);
  return true;
}

} // namespace vecto::core
