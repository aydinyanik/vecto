#include "vecto/core/node_graph_primitives.hpp"
#include "node_graph_primitive_fields.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/evaluator.hpp"

namespace vecto::core {

std::optional<GraphValue> evaluate_graph_primitive(const PropertyGraphNode& node,
    const std::vector<GraphValue>& inputs, std::string& error) {
  std::vector<AnimationValue> values;
  for (const auto& input : inputs) std::visit([&](const auto& v) {
    if constexpr (std::is_constructible_v<AnimationValue, decltype(v)>) values.emplace_back(v);
  }, input);
  if (!graph_primitive_type(node.native_type) || values.size() != inputs.size()) {
    error = "Primitive input has the wrong type."; return {};
  }
  const auto document = configured_graph_primitive(node, values);
  if (!document) { error = "Primitive settings are invalid."; return {}; }
  return graph_engine::evaluate_graph_primitive_document(*document, nullptr, error);
}

namespace graph_engine {

std::optional<GraphValue> evaluate_graph_primitive_document(const Document& document,
    std::shared_ptr<const GraphPrimitiveFields> fields, std::string& error) {
  RectangleEvaluator evaluator;
  if (fields) evaluator.set_graph_primitive_fields(std::move(fields));
  const auto update = evaluator.evaluate(document);
  if (update.warning) { error = update.warning->detail; return {}; }
  auto geometry = std::make_shared<GraphGeometry>();
  for (const auto& item : evaluator.scene().items)
    geometry->members.push_back({item.path, item.world_matrix, item.member_index, item.member_count, item.role != DrawRole::stroke});
  return GraphValue{GraphGeometryPtr{std::move(geometry)}};
}

}  // namespace graph_engine
}  // namespace vecto::core
