#include "vecto/core/graph_elements.hpp"
#include <algorithm>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
using T = GraphSocketType;
T operation_type(const PropertyGraphNode& node, const std::vector<GraphValue>& args) {
  if (graph_is_vector_math(node.kind)) {
    // Any Vector3 input makes Vector Math 3D, where Cross gives a Vector3 too.
    bool spatial = false;
    for (std::size_t port = 0; port < args.size(); ++port)
      spatial |= graph_vector_input(node.kind, port) && graph_element_type(args[port]) == T::vector3;
    if (node.kind == K::vector_cross && spatial) return T::vector3;
    if (graph_vector_scalar_output(node.kind)) return T::number;
    return spatial ? T::vector3 : T::vector2;
  }
  switch (node.kind) {
    case K::equal: case K::less: case K::greater: case K::logical_and: case K::logical_or: case K::logical_not: case K::to_boolean: return T::boolean;
    case K::to_integer: case K::string_length: return T::integer;
    case K::vector2: return T::vector2;
    case K::vector3: return T::vector3;
    case K::color: return T::color;
    case K::select: return graph_element_type(args[1]);
    case K::curve_map: return graph_element_type(args[0]);
    case K::noise: return node.noise_output == GraphNoiseOutput::vector2 ? T::vector2 : node.noise_output == GraphNoiseOutput::vector3 ? T::vector3 : T::number;
    default: return graph_node_category(node.kind) == "String" ? T::string : T::number;
  }
}
GraphValue zero(T type) {
  switch (type) {
    case T::integer: return std::int64_t{};
    case T::boolean: return false;
    case T::vector2: return Point{};
    case T::color: return Color{0., 0., 0., 0., ColorSpace::linear_srgb};
    default: return 0.;
  }
}
}
std::optional<GraphValue> graph_element_operation(const PropertyGraphNode& node,
    const std::vector<GraphValue>& args, double seconds, std::string& error) {
  const auto* spec = graph_node_type(node.kind);
  if (!spec || args.size() < spec->input_count || args.empty()) { error = "Element operation inputs are unavailable."; return {}; }
  auto field = std::make_shared<GraphElementField>();
  field->type = operation_type(node, args);
  for (const auto& arg : args) if (const auto* input = std::get_if<GraphElementFieldPtr>(&arg)) {
    if (!*input || (*input)->depth >= 64 || (*input)->work > kGraphLoopWork - field->work) {
      error = "Element expression exceeds its depth or work budget."; return {};
    }
    field->depth = std::max(field->depth, (*input)->depth + 1); field->work += (*input)->work;
  }
  field->sample = [node, args, seconds](const GraphElementContext& context, std::string& error) -> std::optional<GraphValue> {
    std::vector<GraphValue> values; values.reserve(args.size());
    for (std::size_t port = 0; port < args.size(); ++port) {
      const auto value = sample_graph_element(args[port], context, error); if (!value) return {};
      // Vector Math repeats a Number over its vectors' axes itself.
      if (!graph_vector_input(node.kind, port) && graph_number_input(node.kind, port)) {
        if (const auto* p = std::get_if<Point>(&*value)) { values.emplace_back(p->x); continue; }
      }
      values.push_back(*value);
    }
    return graph_operation(node, values, seconds, error);
  };
  return GraphValue{GraphElementFieldPtr{std::move(field)}};
}
GraphElementFieldPtr graph_context_field(std::string_view socket) {
  auto field = std::make_shared<GraphElementField>();
  field->type = socket == "position" ? T::vector2 : socket == "id" ? T::string : T::integer;
  field->sample = [socket = std::string(socket)](const GraphElementContext& context, std::string& error) -> std::optional<GraphValue> {
    const auto count = graph_domain_size(context.view, context.domain);
    if (socket == "count") return std::int64_t(count);
    if (context.index >= count) { error = "Element index is outside its domain."; return {}; }
    if (socket == "index") return std::int64_t(context.index);
    const auto point = context.domain == GraphAttributeDomain::point ? context.index : context.view.curves[context.index].point_first;
    if (socket == "position") return context.view.points[point].attributes.position;
    if (socket == "id") return context.view.points[point].id;
    error = "Unknown element-context output."; return {};
  };
  return field;
}
GraphElementFieldPtr graph_attribute_field(std::string name, GraphAttributeDomain domain, std::string_view socket) {
  auto field = std::make_shared<GraphElementField>();
  field->type = socket == "integer" ? T::integer : socket == "boolean" || socket == "exists" ? T::boolean :
      socket == "vector" ? T::vector2 : socket == "color" ? T::color : T::number;
  field->sample = [name = std::move(name), domain, type = field->type, exists = socket == "exists"]
      (const GraphElementContext& context, std::string& error) -> std::optional<GraphValue> {
    const auto* value = graph_attribute_at(context, name, domain, error);
    if (!error.empty()) return {};
    if (exists) return value != nullptr;
    if (!value) return zero(type);
    const auto result = graph_attribute_graph_value(*value);
    if (graph_element_type(result) != type) { error = "Named attribute '" + name + "' has a different type; use its matching typed output."; return {}; }
    return result;
  };
  return field;
}
} // namespace vecto::core
