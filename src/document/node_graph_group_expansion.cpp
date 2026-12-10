#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
std::string path_prefix(const NodeGraphRef& ref) {
  std::string prefix;
  for (const auto& id : ref.path) prefix += id.text() + '/';
  return prefix;
}
struct Endpoint { std::optional<Uuid> node; std::string socket; };
Endpoint endpoint(const NodeGraphTag& graph, const NodeGraphRef& ref, const std::optional<Uuid>& id, std::string_view socket) {
  if (!id) return {};
  const auto* source = graph_node(graph, *id);
  if (!source) return {id, std::string(socket)};
  auto prefix = path_prefix(ref);
  if (source->kind == PropertyGraphNodeKind::group) return {Uuid{prefix + id->text() + "/o/" + std::string(socket)}, {}};
  if (source->kind == PropertyGraphNodeKind::group_input) return {Uuid{prefix + "i/" + std::string(socket)}, {}};
  return {Uuid{prefix + id->text()}, std::string(socket)};
}
PropertyGraphNode proxy(const GraphSocketDefinition& spec, const GraphSocketValue* value, Uuid id, const Endpoint& input) {
  PropertyGraphNode node; node.id = std::move(id); node.kind = PropertyGraphNodeKind::group_value;
  node.integer = static_cast<std::int64_t>(spec.type);
  node.group_values.push_back(value ? *value : GraphSocketValue{spec.id, spec.initial, spec.initial_y, spec.initial_z});
  node.input_properties = {std::string(graph_socket_type_name(spec.type))};
  node.inputs[0] = input.node; node.input_outputs = {input.socket};
  return node;
}
}
Uuid expanded_graph_node(const GraphNodeRef& ref) { return Uuid{path_prefix(ref.graph) + ref.node.text()}; }
ExpandedNodeGraph expand_node_graph(const Document& doc, const NodeGraphRef& root, const NodeGraphTag& graph) {
  ExpandedNodeGraph result; result.graph = graph; result.graph.nodes.clear();
  const auto append = [&](PropertyGraphNode node, GraphNodeRef origin) {
    if (result.graph.nodes.size() >= GraphEvaluationCache::limit) {
      if (result.diagnostics.empty()) result.diagnostics.push_back({origin.graph, origin.node, "Group expansion exceeds the node budget."});
      return;
    }
    result.origins.insert_or_assign(node.id.text(), std::move(origin)); result.graph.nodes.push_back(std::move(node));
  };
  const auto expand = [&](auto&& self, const NodeGraphTag& source, const NodeGraphRef& ref, std::size_t depth) -> void {
    if (depth > 32 || result.graph.nodes.size() > GraphEvaluationCache::limit) {
      result.diagnostics.push_back({ref, {}, "Group expansion exceeds the nesting or node budget."}); return;
    }
    auto resolved = resolved_graph_settings(source);
    for (const auto& node : resolved.nodes) {
      if (!result.diagnostics.empty()) return;
      if (node.kind == PropertyGraphNodeKind::group_input || node.kind == PropertyGraphNodeKind::group_output) continue;
      if (node.kind != PropertyGraphNodeKind::group) {
        auto flat = node; flat.id = expanded_graph_node({ref, node.id});
        if (!node.loop_partner.empty()) flat.loop_partner = expanded_graph_node({ref, node.loop_partner});
        if (!node.settings_source.empty() && graph_node_settings(source, node.id)) flat.settings_source = {};
        flat.input_outputs.resize(flat.inputs.size());
        for (std::size_t p = 0; p < flat.inputs.size(); ++p) {
          const auto from = endpoint(resolved, ref, node.inputs[p], graph_input_output(node, p));
          flat.inputs[p] = from.node; flat.input_outputs[p] = from.socket;
        }
        append(std::move(flat), {ref, node.id}); continue;
      }
      const auto* definition = doc.find_node_group(node.group_definition);
      if (std::ranges::find(result.definitions, node.group_definition) == result.definitions.end()) result.definitions.push_back(node.group_definition);
      if (!definition) { result.diagnostics.push_back({ref, node.id, "Node Group definition is missing."}); continue; }
      auto child = ref; child.path.push_back(node.id);
      const auto prefix = path_prefix(child);
      const auto input_node = std::ranges::find(definition->nodes, PropertyGraphNodeKind::group_input, &PropertyGraphNode::kind);
      for (std::size_t p = 0; p < definition->group_inputs.size(); ++p) {
        const auto& spec = definition->group_inputs[p];
        const auto at = std::ranges::find(node.group_values, spec.id, &GraphSocketValue::socket);
        append(proxy(spec, at == node.group_values.end() ? nullptr : &*at, Uuid{prefix + "i/" + spec.id.text()},
            endpoint(resolved, ref, graph_input(node, p), graph_input_output(node, p))),
            {child, input_node == definition->nodes.end() ? Uuid{} : input_node->id, spec.id.text()});
      }
      self(self, *definition, child, depth + 1);
      const auto output = std::ranges::find(definition->nodes, PropertyGraphNodeKind::group_output, &PropertyGraphNode::kind);
      for (std::size_t p = 0; p < definition->group_outputs.size(); ++p) {
        const auto& spec = definition->group_outputs[p];
        const GraphSocketValue* value{};
        if (output != definition->nodes.end()) {
          const auto at = std::ranges::find(output->group_values, spec.id, &GraphSocketValue::socket);
          if (at != output->group_values.end()) value = &*at;
        }
        append(proxy(spec, value, Uuid{prefix + "o/" + spec.id.text()}, output == definition->nodes.end() ? Endpoint{} :
            endpoint(*definition, child, graph_input(*output, p), graph_input_output(*output, p))), {ref, node.id, spec.id.text()});
      }
    }
  };
  expand(expand, graph, root, 0);
  if (!valid_graph_loops(result.graph)) result.diagnostics.push_back({root, {}, "Loop zone violation: grouped dependencies cross a boundary or write inside a loop."});
  if (!result.diagnostics.empty()) result.graph.nodes.clear();
  return result;
}
} // namespace vecto::core
