#include "vecto/core/graph_elements.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
GraphElementView graph_element_view(GraphGeometryPtr geometry, std::string& error) {
  GraphElementView view; view.geometry = std::move(geometry);
  if (!view.geometry) { error = "Connect geometry to evaluate an element domain."; return view; }
  view.points = graph_loop_points(*view.geometry, error);
  if (!error.empty()) return view;
  view.point_curves.resize(view.points.size());
  std::size_t next{};
  for (std::size_t m = 0; m < view.geometry->members.size(); ++m) {
    const auto& member = view.geometry->members[m]; if (!member.path) continue;
    const auto& elements = member.path->elements;
    for (std::size_t begin = 0; begin < elements.size();) {
      auto end = begin + 1;
      while (end < elements.size() && elements[end].verb != PathVerb::move) ++end;
      const auto first = next;
      while (next < view.points.size() && view.points[next].member == m && view.points[next].element < end)
        view.point_curves[next++] = view.curves.size();
      view.curves.push_back({m, begin, end, first, next - first, elements[end - 1].verb == PathVerb::close});
      begin = end;
    }
  }
  return view;
}
std::size_t graph_domain_size(const GraphElementView& view, GraphAttributeDomain domain) {
  return domain == GraphAttributeDomain::point ? view.points.size() : view.curves.size();
}
const GraphAttributeValue* graph_attribute_at(const GraphElementContext& context, std::string_view name,
    GraphAttributeDomain domain, std::string& error) {
  if (context.index >= graph_domain_size(context.view, context.domain)) { error = "Attribute index is outside its domain."; return nullptr; }
  const auto& view = context.view;
  const auto curve = context.domain == GraphAttributeDomain::point ? view.point_curves[context.index] : context.index;
  const auto& range = view.curves[curve];
  const auto point = context.domain == GraphAttributeDomain::point ? context.index : range.point_first;
  const auto& member = view.geometry->members[range.member];
  const auto element = domain == GraphAttributeDomain::curve ? range.first : view.points[point].element;
  if (member.attributes) for (const auto& column : member.attributes->columns)
    if (column.name == name && column.domain == domain && element < column.values.size()) return &column.values[element];
  return nullptr;
}
GraphSocketType graph_element_type(const GraphValue& value) {
  if (const auto* field = std::get_if<GraphElementFieldPtr>(&value)) return *field ? (*field)->type : GraphSocketType::number;
  constexpr std::array types{GraphSocketType::number, GraphSocketType::integer, GraphSocketType::boolean, GraphSocketType::string,
      GraphSocketType::vector2, GraphSocketType::color, GraphSocketType::geometry, GraphSocketType::field, GraphSocketType::vector3,
      GraphSocketType::particles, GraphSocketType::prototypes, GraphSocketType::field};
  return types[value.index()];
}
std::optional<GraphValue> sample_graph_element(const GraphValue& value, const GraphElementContext& context, std::string& error) {
  if (const auto* field = std::get_if<GraphElementFieldPtr>(&value)) {
    if (!*field || !(*field)->sample) { error = "Element expression is unavailable."; return {}; }
    return (*field)->sample(context, error);
  }
  return value;
}
GraphValue graph_convert_element(GraphValue value, GraphSocketType type) {
  const auto convert = [type](const GraphValue& input) -> GraphValue {
    if (type == GraphSocketType::number) { if (const auto* p = std::get_if<Point>(&input)) return p->x; }
    if (type == GraphSocketType::vector2) { if (const auto* n = std::get_if<double>(&input)) return Point{*n, *n}; }
    return input;
  };
  const auto actual = graph_element_type(value);
  if (!((type == GraphSocketType::number && actual == GraphSocketType::vector2) ||
      (type == GraphSocketType::vector2 && actual == GraphSocketType::number))) return value;
  if (const auto* source = std::get_if<GraphElementFieldPtr>(&value); source && *source) {
    auto field = std::make_shared<GraphElementField>(); field->type = type;
    field->depth = (*source)->depth + 1; field->work = (*source)->work + 1;
    field->sample = [value, convert](const GraphElementContext& context, std::string& error) -> std::optional<GraphValue> {
      const auto sampled = sample_graph_element(value, context, error);
      return sampled ? std::optional<GraphValue>{convert(*sampled)} : std::nullopt;
    };
    return GraphElementFieldPtr{field};
  }
  return convert(value);
}
bool graph_element_budget(std::span<const GraphValue> values, std::size_t count, std::string& error) {
  std::size_t work{1};
  for (const auto& value : values) if (const auto* field = std::get_if<GraphElementFieldPtr>(&value); field && *field) {
    if ((*field)->depth > 64) { error = "Element expression exceeds its depth budget."; return false; }
    if ((*field)->work > kGraphLoopWork - std::min(work, kGraphLoopWork)) { error = "Element expression exceeds the work budget."; return false; }
    work += (*field)->work;
  }
  if (count > kGraphLoopWork / work) { error = "Element evaluation exceeds the 1000000-operation budget."; return false; }
  return true;
}
std::optional<GraphAttributeValue> graph_attribute_value(const GraphValue& value, std::string& error) {
  return std::visit([&](const auto& v) -> std::optional<GraphAttributeValue> {
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::is_same_v<T, double> || std::is_same_v<T, Point> || std::is_same_v<T, Color> || std::is_same_v<T, bool> || std::is_same_v<T, std::int64_t>) {
      bool valid = true;
      if constexpr (std::is_same_v<T, double>) valid = std::isfinite(v);
      if constexpr (std::is_same_v<T, Point>) valid = std::isfinite(v.x) && std::isfinite(v.y);
      if constexpr (std::is_same_v<T, Color>) valid = valid_color(v);
      if (valid) return GraphAttributeValue{v};
    }
    error = "Attribute value must have a supported finite type."; return {};
  }, value);
}
GraphValue graph_attribute_graph_value(const GraphAttributeValue& value) {
  return std::visit([](const auto& v) -> GraphValue { return v; }, value);
}
void graph_path_bounds(CanonicalPath& path) {
  bool first = true; Point low{}, high{};
  for (const auto& e : path.elements) if (e.verb != PathVerb::close) {
    const std::size_t count = e.verb == PathVerb::cubic ? 3 : e.verb == PathVerb::quadratic ? 2 : 1;
    for (std::size_t i = 0; i < count; ++i) {
      const auto p = e.points[i];
      if (first) { low = high = p; first = false; }
      else { low.x = std::min(low.x, p.x); low.y = std::min(low.y, p.y); high.x = std::max(high.x, p.x); high.y = std::max(high.y, p.y); }
    }
  }
  path.bounds = {low.x, low.y, high.x - low.x, high.y - low.y};
}
} // namespace vecto::core
