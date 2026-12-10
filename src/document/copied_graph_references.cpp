#include "copied_graph_references.hpp"

#include "vecto/core/document_primitives.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/property_address_remap.hpp"

namespace vecto::core {
void remap_copied_graph_references(std::vector<NodeGraphTag>& graphs, const std::function<Uuid(const Uuid&)>& mapped,
                                   const std::vector<std::pair<std::string, Uuid>>& tag_renames,
                                    const std::function<const std::unordered_map<std::string, Uuid>&(
                                        const GraphObjectReference&)>& renewed,
                                    const std::unordered_map<std::string, Uuid>* bindings) {
  for (auto& graph : graphs) {
    // Resolve every absolute target before selecting maps for connected source nodes.
    for (auto& node : graph.nodes) {
      if (node.reference.absolute) node.reference.target = mapped(node.reference.target);
    }
    const auto components = [&](const PropertyGraphNode& node) {
      auto resolved = bindings ? *bindings : std::unordered_map<std::string, Uuid>{};
      const auto* settings = graph_node_settings(graph, node.id);
      if (renewed && settings) {
        for (const auto& [id, replacement] : renewed(settings->reference)) resolved[id] = replacement;
      }
      return resolved;
    };
    const auto remap = [&](std::string& property, const std::unordered_map<std::string, Uuid>& resolved) {
      if (constraint_tag_property(property)) {
        for (const auto& [old, replacement] : tag_renames) {
          if (const auto offset = property.find(old); offset != std::string::npos) {
            property.replace(offset, old.size(), replacement.text());
          }
        }
      }
      property = remap_property_address(std::move(property), resolved);
    };
    for (auto& node : graph.nodes) {
      const auto resolved = components(node);
      node.scope = remap_property_address(std::move(node.scope), resolved);
      for (auto& property : node.input_properties) remap(property, resolved);
      for (std::size_t port = 0; port < node.input_outputs.size(); ++port) {
        const PropertyGraphNode* source = nullptr;
        if (port < node.inputs.size() && node.inputs[port]) {
          source = graph_node(graph, *node.inputs[port]);
        }
        remap(node.input_outputs[port], source ? components(*source) : resolved);
      }
    }
  }
}
}  // namespace vecto::core
