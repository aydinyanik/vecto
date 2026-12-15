#include "node_graph_primitive_fields.hpp"

#include "graph_field_layers.hpp"
#include "primitive_field_sampling.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/graph_node_fields.hpp"
#include "vecto/core/node_graph_primitives.hpp"

namespace vecto::core::graph_engine {

bool graph_node_fielded(const PropertyGraphNode& node, const std::vector<GraphValue>& inputs) noexcept {
  if (!graph_node_takes_fields(node)) return false;
  for (std::size_t port = 0; port < inputs.size(); ++port) {
    if (graph_fx_field_socket(node, port).empty()) continue;
    const auto* field = std::get_if<GraphFieldPtr>(&inputs[port]);
    if (!field || *field) return true;
  }
  return false;
}

std::optional<GraphValue> evaluate_graph_primitive_fields(GraphPass& pass, const Context& ctx,
    const std::vector<GraphValue>& inputs, std::string& error) {
  const auto fail = [&](std::string message) -> std::optional<GraphValue> {
    error = std::move(message);
    return {};
  };
  const auto& node = *ctx.node;
  // Its settings come first; each Field socket carries the Field the graph evaluated for it.
  std::vector<AnimationValue> settings;
  std::vector<GraphFieldSocketValue> wired;
  for (std::size_t port = 0; port < inputs.size(); ++port) {
    if (const auto property = graph_fx_field_socket(node, port); !property.empty()) {
      const auto* field = std::get_if<GraphFieldPtr>(&inputs[port]);
      if (!field) return fail("A Field socket takes a Field.");
      if (*field) wired.emplace_back(std::string(property), *field);
      continue;
    }
    bool converted = false;
    std::visit([&](const auto& value) {
      if constexpr (std::is_constructible_v<AnimationValue, decltype(value)>) {
        settings.emplace_back(value);
        converted = true;
      }
    }, inputs[port]);
    if (!converted) return fail("Primitive input has the wrong type.");
  }
  const auto document = configured_graph_primitive(node, settings);
  if (!document) return fail("Primitive settings are invalid.");
  EvalDiagnostics diagnostics;
  auto fields = std::make_shared<GraphPrimitiveFields>();
  fields->primitive = graph_primitive_object(node.native_type);
  fields->layers = node.field_layers.get();
  fields->eval.authored = pass.authored ? pass.authored : &pass.document;
  fields->eval.frame = pass.frame;
  fields->eval.images = pass.images;
  fields->eval.audio = pass.audio;
  fields->eval.data_tables = pass.data_tables;
  fields->eval.diagnostics = &diagnostics;
  if (!resolve_graph_field_layers(fields->eval, wired, fields->layers, fields->document)) {
    if (auto warning = diagnostics.warning(); !warning.empty()) return fail(std::move(warning));
    // No layer reads a wired Field: the node's own settings.
    return evaluate_graph_primitive_document(*document, nullptr, error);
  }
  fields->eval.sampled = fields->document.get();
  // The node's geometry is in its object's space; Fields are placed in that object's document.
  fields->owner_world = fields->document->world_matrix(ctx.graph().owner).value_or(AffineTransform{});
  auto result = evaluate_graph_primitive_document(*document, fields, error);
  if (auto warning = diagnostics.warning(); !warning.empty()) return fail(std::move(warning));
  return result;
}

}  // namespace vecto::core::graph_engine
