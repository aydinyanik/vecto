#include "graph_field_layers.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/eval_context.hpp"

#include <algorithm>

namespace vecto::core {

bool resolve_graph_field_layers(const EvalContext& eval, std::span<const GraphFieldSocketValue> wired,
                                std::vector<FieldAssignment>& layers, std::shared_ptr<const Document>& source) {
  std::vector<FieldAssignment> resolved;
  std::vector<std::shared_ptr<const GraphField>> fields;
  for (const auto& layer : layers) {
    if (layer.kind != FieldLayerKind::source) {
      resolved.push_back(layer);
      continue;
    }
    const auto socket = std::ranges::find_if(wired, [&](const GraphFieldSocketValue& candidate) {
      return std::ranges::find(layer.target_properties, candidate.first) != layer.target_properties.end();
    });
    if (socket == wired.end() || !socket->second || !socket->second->document) continue;
    const auto& field = socket->second;
    fields.push_back(field);
    auto replacement = layer;
    if (field->layers.empty()) {
      replacement.field_id = field->target;
      resolved.push_back(std::move(replacement));
      continue;
    }
    // A Field List: its stack composes inside this layer, which keeps its settings.
    replacement.kind = FieldLayerKind::group;
    replacement.field_id = {};
    resolved.push_back(replacement);
    for (auto child : field->layers) {
      if (!child.parent_id) child.parent_id = replacement.id;
      child.target_properties = replacement.target_properties;
      resolved.push_back(std::move(child));
    }
  }
  if (fields.empty()) return false;
  // Every wired Field must sample from one document: a graph's constructed Fields live in its
  // workspace, a copy of the scene that also holds the scene's own Fields.
  const auto holds_all = [&](const Document& candidate) {
    return std::ranges::all_of(resolved, [&](const FieldAssignment& layer) {
      return layer.kind != FieldLayerKind::source || candidate.find_field(layer.field_id);
    });
  };
  for (const auto& field : fields)
    if (holds_all(*field->document)) {
      source = field->document;
      layers = std::move(resolved);
      return true;
    }
  eval.warn("A node's wired Fields come from different graph evaluations; they are not applied.");
  return false;
}

}  // namespace vecto::core
