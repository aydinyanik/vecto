#pragma once

#include "vecto/core/graph_attributes.hpp"
#include "vecto/core/node_graph_loops.hpp"
#include <functional>

namespace vecto::core {
struct GraphCurveMetrics;
struct GraphCurveRange final {
  std::size_t member{}, first{}, end{}, point_first{}, point_count{};
  bool closed{};
};
struct GraphElementView final {
  GraphGeometryPtr geometry;
  std::vector<GraphLoopPoint> points;
  std::vector<GraphCurveRange> curves;
  std::vector<std::size_t> point_curves;
  // Evaluation scratch; captured source views are prepared before field sampling.
  mutable std::shared_ptr<const GraphCurveMetrics> curve_metrics;
  mutable std::size_t query_work{};
};
// Borrows a view for one synchronous sample; expressions never retain the context.
struct GraphElementContext final {
  const GraphElementView& view;
  GraphAttributeDomain domain{GraphAttributeDomain::point};
  std::size_t index{};
};
struct GraphElementField final {
  GraphSocketType type{GraphSocketType::number};
  std::size_t depth{1}, work{1};
  std::function<std::optional<GraphValue>(const GraphElementContext&, std::string&)> sample;
};
[[nodiscard]] GraphElementView graph_element_view(GraphGeometryPtr, std::string& error);
[[nodiscard]] std::size_t graph_domain_size(const GraphElementView&, GraphAttributeDomain);
[[nodiscard]] const GraphAttributeValue* graph_attribute_at(const GraphElementContext&, std::string_view,
    GraphAttributeDomain, std::string& error);
[[nodiscard]] GraphSocketType graph_element_type(const GraphValue&);
[[nodiscard]] GraphValue graph_convert_element(GraphValue, GraphSocketType);
[[nodiscard]] std::optional<GraphValue> sample_graph_element(const GraphValue&, const GraphElementContext&, std::string& error);
[[nodiscard]] bool graph_element_budget(std::span<const GraphValue>, std::size_t count, std::string& error);
[[nodiscard]] std::optional<GraphValue> graph_element_operation(const PropertyGraphNode&,
    const std::vector<GraphValue>&, double seconds, std::string& error);
[[nodiscard]] GraphElementFieldPtr graph_context_field(std::string_view socket);
[[nodiscard]] GraphElementFieldPtr graph_attribute_field(std::string name, GraphAttributeDomain, std::string_view socket);
[[nodiscard]] std::optional<GraphAttributeValue> graph_attribute_value(const GraphValue&, std::string& error);
[[nodiscard]] GraphValue graph_attribute_graph_value(const GraphAttributeValue&);
void graph_path_bounds(CanonicalPath&);
} // namespace vecto::core
