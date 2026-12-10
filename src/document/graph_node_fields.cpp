#include "vecto/core/graph_node_fields.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/growth_intent.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/node_graph_primitives.hpp"

#include <algorithm>
#include <iterator>
#include <utility>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {

bool operator==(const GraphFieldLayerList& left, const GraphFieldLayerList& right) {
  return &left.get() == &right.get() || left.get() == right.get();
}

std::optional<GenerateModifierKind> graph_generate_field_kind(const PropertyGraphNode& node) noexcept {
  using K = PropertyGraphNodeKind;
  using G = GenerateModifierKind;
  switch (node.kind) {
    case K::path_offset: return G::path_offset;
    case K::trim_curve: return G::trim;
    case K::rounding: return G::rounding;
    case K::resampler: return G::resampler;
    case K::subdivide: return G::subdivide;
    case K::weld: return G::weld;
    case K::bridge: return G::bridge;
    case K::close_gaps: return G::close_gaps;
    case K::symmetry: return G::symmetry;
    case K::modifier: break;
    default: return std::nullopt;
  }
  constexpr std::string_view prefix = "modifier.generate.";
  if (!node.native_type.starts_with(prefix) || graph_modifier_reference(node)) return std::nullopt;
  const auto kind = parse_generate_modifier_kind(std::string_view(node.native_type).substr(prefix.size()));
  if (!kind) return std::nullopt;
  // The curve kinds a Modifier node evaluates through the Generate path dispatch. Transform and
  // Overlap Trim sample their Fields in their own evaluators; Halftone, Speed Lines, Point Loom,
  // Packing, Circle Packing and Morph are item modifiers; Trail replays its history.
  const bool curve_kind = is_growth_kind(*kind) || *kind == G::extrude || *kind == G::path_outline ||
      *kind == G::sdf_blend || *kind == G::grid_split || *kind == G::vertex_bevel || *kind == G::extend_curve ||
      *kind == G::cross_cut || *kind == G::segmentize || *kind == G::interpolate || *kind == G::triangulate || *kind == G::delaunay ||
      *kind == G::flow_trails || *kind == G::edge_highlight;
  return curve_kind ? kind : std::nullopt;
}

bool graph_node_takes_fields(const PropertyGraphNode& node) noexcept {
  using K = PropertyGraphNodeKind;
  // A Modifier node's deformer types are "modifier.deformer.*"; Rig Binding reads its rig.
  return node.kind == K::primitive || node.kind == K::bend ||
      (node.kind == K::modifier && node.native_type.starts_with("modifier.deformer.") && !graph_modifier_reference(node)) ||
      graph_generate_field_kind(node).has_value();
}

std::vector<PrimitiveFieldTarget> graph_node_field_targets(const PropertyGraphNode& node) {
  if (!graph_node_takes_fields(node)) return {};
  if (node.kind == PropertyGraphNodeKind::primitive) return graph_primitive_field_targets(node);
  const auto configured = configured_graph_native_source(node, node.native_values);
  if (!configured) return {};
  if (graph_generate_field_kind(node)) {
    const auto* generate = configured->document.find_generate_modifier(configured->owner);
    return generate ? generate_field_targets(*generate) : std::vector<PrimitiveFieldTarget>{};
  }
  const auto* deformer = configured->document.find_bend(configured->owner);
  return deformer ? deformer_field_targets(*deformer) : std::vector<PrimitiveFieldTarget>{};
}

bool graph_node_field_sockets_valid(const PropertyGraphNode& node, std::size_t first) {
  if (first >= node.input_properties.size()) return true;
  const auto targets = graph_node_field_targets(node);
  for (std::size_t i = first; i < node.input_properties.size(); ++i) {
    const auto field = graph_field_socket_parameter(node.input_properties[i]);
    if (field.empty() || std::ranges::none_of(targets, [&](const auto& target) { return target.property == field; }) ||
        std::ranges::count(node.input_properties, node.input_properties[i]) != 1)
      return false;
  }
  return true;
}

std::size_t graph_field_socket_offset(const PropertyGraphNode& node) noexcept {
  return fx_graph_member_node(node.kind) ? kFxGraphMaxInputs : 0;
}

std::optional<GraphFieldNodePlace> graph_field_node_place(const Document& document, const Uuid& node) {
  // Document objects are never graph nodes; most Field owners are found here at once.
  if (node.empty() || document.object_of(node) || !document.has_node_graphs()) return std::nullopt;
  for (const auto& owner : graph_objects(document)) {
    const auto* object = document.object_of(owner);
    if (!object) continue;
    for (std::size_t g = 0; g < object->node_graphs.size(); ++g) {
      const auto& nodes = object->node_graphs[g].nodes;
      const auto found = std::ranges::find(nodes, node, &PropertyGraphNode::id);
      if (found == nodes.end()) continue;
      if (!graph_node_takes_fields(*found)) return std::nullopt;
      return GraphFieldNodePlace{owner, g, static_cast<std::size_t>(found - nodes.begin())};
    }
  }
  return std::nullopt;
}

std::optional<Uuid> graph_field_node_object(const Document& document, const Uuid& node) {
  const auto place = graph_field_node_place(document, node);
  return place ? std::optional{place->object} : std::nullopt;
}

const NodeGraphTag* graph_field_node_graph(const Document& document, const Uuid& node) {
  const auto place = graph_field_node_place(document, node);
  const auto* object = place ? document.object_of(place->object) : nullptr;
  return object ? &object->node_graphs[place->graph] : nullptr;
}

const PropertyGraphNode* graph_field_node(const Document& document, const Uuid& node) {
  const auto place = graph_field_node_place(document, node);
  const auto* object = place ? document.object_of(place->object) : nullptr;
  return object ? &object->node_graphs[place->graph].nodes[place->node] : nullptr;
}

const std::vector<FieldAssignment>* graph_node_field_layers(const Document& document, const Uuid& node) {
  const auto* found = graph_field_node(document, node);
  return found ? &*found->field_layers : nullptr;
}

std::vector<FieldAssignment>* mutable_graph_node_field_layers(Document& document, const Uuid& node) {
  // Find the node without detaching, then write only its object.
  const auto place = graph_field_node_place(document, node);
  auto* object = place ? document.mutable_object_of(place->object) : nullptr;
  if (!object || place->graph >= object->node_graphs.size()) return nullptr;
  auto& nodes = object->node_graphs[place->graph].nodes;
  return place->node < nodes.size() ? &nodes[place->node].field_layers.write() : nullptr;
}

bool graph_node_field_layers_valid(const PropertyGraphNode& node, const std::vector<FieldAssignment>& layers) {
  if (layers.empty()) return true;
  if (!graph_node_takes_fields(node) || !valid_field_layers(layers)) return false;
  const auto offset = graph_field_socket_offset(node);
  return std::ranges::all_of(layers, [&](const FieldAssignment& layer) {
    if (layer.kind != FieldLayerKind::source) return true;
    for (std::size_t index = 0; index < node.input_properties.size(); ++index) {
      const auto port = offset + index;
      if (!graph_field_socket_parameter(node.input_properties[index]).empty() && port < node.inputs.size() &&
          node.inputs[port] == layer.field_id)
        return true;
    }
    return false;
  });
}

void sync_graph_node_field_layers(NodeGraphTag& graph) {
  for (auto& node : graph.nodes) {
    if (!graph_node_takes_fields(node)) {
      if (!node.field_layers.get().empty()) node.field_layers = std::vector<FieldAssignment>{};
      continue;
    }
    // Unwired Field sockets go with their ports; later ports move down.
    bool pruned = false;
    for (std::size_t index = node.input_properties.size(); index-- > 0;) {
      const auto port = index;
      if (graph_field_socket_parameter(node.input_properties[index]).empty() ||
          (port < node.inputs.size() && node.inputs[port]))
        continue;
      node.input_properties.erase(node.input_properties.begin() + static_cast<std::ptrdiff_t>(index));
      if (port < node.inputs.size()) node.inputs.erase(node.inputs.begin() + static_cast<std::ptrdiff_t>(port));
      if (port < node.input_outputs.size())
        node.input_outputs.erase(node.input_outputs.begin() + static_cast<std::ptrdiff_t>(port));
      pruned = true;
    }
    // A geometry node keeps at least the five ports its configure function gives it.
    if (pruned && node.inputs.size() < 5) node.inputs.resize(5);
    // The wired Field sources, in socket order, with the settings they drive.
    using Source = std::pair<Uuid, std::vector<std::string>>;
    std::vector<Source> sources;
    for (std::size_t index = 0; index < node.input_properties.size(); ++index) {
      const auto property = graph_field_socket_parameter(node.input_properties[index]);
      if (property.empty() || index >= node.inputs.size() || !node.inputs[index]) continue;
      auto found = std::ranges::find(sources, *node.inputs[index], &Source::first);
      if (found == sources.end()) found = sources.insert(sources.end(), Source{*node.inputs[index], {}});
      found->second.emplace_back(property);
    }
    const auto& layers = node.field_layers.get();
    std::size_t kept = 0;
    const bool current = std::ranges::all_of(layers, [&](const FieldAssignment& layer) {
      if (layer.kind != FieldLayerKind::source) return true;
      const auto source = std::ranges::find(sources, layer.field_id, &Source::first);
      if (source == sources.end() || layer.target_properties != source->second) return false;
      ++kept;
      return true;
    });
    if (current && kept == sources.size()) continue;
    auto& edited = node.field_layers.write();
    std::erase_if(edited, [&](const FieldAssignment& layer) {
      return layer.kind == FieldLayerKind::source &&
          std::ranges::find(sources, layer.field_id, &Source::first) == sources.end();
    });
    for (const auto& [source, targets] : sources) {
      auto layer = std::ranges::find(edited, source, &FieldAssignment::field_id);
      if (layer == edited.end()) {
        // A new Field layer's defaults, named after its source node, read at each element:
        // a graph's geometry varies per element (MAT-012b).
        FieldAssignment added{source};
        if (const auto* from = graph_node(graph, source))
          added.name = from->name.empty() ? std::string(graph_family_label(from->kind)) : from->name;
        // A deformer reads its layers where each point moves, as on a scene deformer.
        if (node.kind == PropertyGraphNodeKind::primitive) added.point_sampling = FieldPointSampling::per_point;
        edited.push_back(std::move(added));
        layer = std::prev(edited.end());
      }
      layer->target_properties = targets;
    }
  }
}

}  // namespace vecto::core
