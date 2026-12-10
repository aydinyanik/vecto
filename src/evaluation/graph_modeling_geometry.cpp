#include "graph_modeling_geometry.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
std::size_t graph_endpoint(const PathElement& e) {
  return e.verb == PathVerb::cubic ? 2 : e.verb == PathVerb::quadratic ? 1 : 0;
}
bool graph_valid_position(Point p, std::string& error) {
  if (std::isfinite(p.x) && std::isfinite(p.y) && std::abs(p.x) <= 1e9 && std::abs(p.y) <= 1e9) return true;
  error = "Point coordinates must be finite and within +/-1000000000 owner-local units."; return false;
}
GraphAttributeValue graph_attribute_zero(const GraphAttributeValue& value) {
  return std::visit([](const auto& v) -> GraphAttributeValue {
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::is_same_v<T, Color>) return Color{0., 0., 0., 0., ColorSpace::linear_srgb};
    else return T{};
  }, value);
}
bool graph_attribute_budget(const GraphGeometry& geometry, std::string& error) {
  std::size_t cells{};
  for (const auto& member : geometry.members) if (member.attributes) {
    if (member.attributes->columns.size() > kGraphAttributeColumns) { error = "Geometry exceeds the 64-attribute budget."; return false; }
    for (const auto& column : member.attributes->columns) {
      if (column.values.size() > kGraphAttributeCells - cells) { error = "Geometry exceeds the 1000000-attribute-cell budget."; return false; }
      cells += column.values.size();
    }
  }
  return true;
}
void graph_reverse_member_metadata(GraphGeometry::Member& member) {
  const auto reverse = [&](auto& values) {
    for (std::size_t first = 0; first < member.path->elements.size();) {
      const auto& elements = member.path->elements;
      if (elements[first].verb != PathVerb::move) { ++first; continue; }
      auto end = first + 1;
      while (end < elements.size() && elements[end].verb != PathVerb::move && elements[end].verb != PathVerb::close) ++end;
      if (end <= values.size()) std::reverse(values.begin() + static_cast<std::ptrdiff_t>(first), values.begin() + static_cast<std::ptrdiff_t>(end));
      first = end;
    }
  };
  if (member.point_attributes) {
    auto copy = std::make_shared<std::vector<PointCloudPoint>>(*member.point_attributes); reverse(*copy); member.point_attributes = copy;
  }
  if (member.point_ids) {
    auto copy = std::make_shared<std::vector<std::string>>(*member.point_ids); reverse(*copy); member.point_ids = copy;
  }
  if (member.attributes) {
    auto copy = std::make_shared<GraphAttributeTable>(*member.attributes);
    for (auto& column : copy->columns) if (column.domain == GraphAttributeDomain::point) reverse(column.values);
    member.attributes = copy;
  }
}
GraphGeometryPtr graph_remap_points(const GraphElementView& view, CanonicalPath path,
    std::span<const std::size_t> sources, std::string& error, std::span<const std::string> suffixes) {
  if (sources.size() != path.elements.size() || sources.size() > kGraphLoopElements ||
      (!suffixes.empty() && suffixes.size() != sources.size())) { error = "Point remapping exceeds its geometry budget."; return {}; }
  auto result = std::make_shared<GraphGeometry>();
  if (sources.empty()) return result;
  if (sources.front() >= view.points.size()) { error = "Point remapping source is unavailable."; return {}; }
  const auto& first_member = view.geometry->members[view.points[sources.front()].member];
  path.fill_rule = first_member.path->fill_rule;
  if (!path_has_only_points(path)) for (const auto& member : view.geometry->members)
    if (member.path && member.path->fill_rule != path.fill_rule) {
      error = "Curve reconstruction requires matching fill rules; process differing members separately."; return {};
    }
  auto table = std::make_shared<GraphAttributeTable>();
  for (const auto& member : view.geometry->members) if (member.attributes) for (const auto& column : member.attributes->columns) {
    if (column.values.empty()) continue;
    const auto at = std::ranges::find_if(table->columns, [&](const auto& out) { return out.name == column.name && out.domain == column.domain; });
    if (at != table->columns.end()) {
      if (at->values.front().index() != column.values.front().index()) { error = "Attribute '" + column.name + "' has conflicting types."; return {}; }
    } else {
      if (table->columns.size() >= kGraphAttributeColumns || sources.size() > kGraphAttributeCells / (table->columns.size() + 1)) {
        error = "Point remapping exceeds the attribute budget."; return {};
      }
      table->columns.push_back({column.name, column.domain, std::vector<GraphAttributeValue>(sources.size(), graph_attribute_zero(column.values.front()))});
    }
  }
  auto attributes = std::make_shared<std::vector<PointCloudPoint>>(); attributes->reserve(sources.size());
  auto ids = std::make_shared<std::vector<std::string>>(); ids->reserve(sources.size());
  for (std::size_t i = 0; i < sources.size(); ++i) {
    if (sources[i] >= view.points.size()) { error = "Point remapping source is unavailable."; return {}; }
    const auto& source = view.points[sources[i]];
    auto point = source.attributes;
    point.position = path.elements[i].points[graph_endpoint(path.elements[i])];
    attributes->push_back(point); ids->push_back(source.id + (suffixes.empty() ? "" : suffixes[i]));
    const GraphElementContext context{view, GraphAttributeDomain::point, sources[i]};
    for (auto& column : table->columns)
      if (const auto* value = graph_attribute_at(context, column.name, column.domain, error)) column.values[i] = *value;
    if (!error.empty()) return {};
    if (!source.anchor.empty()) path.point_anchors.push_back({source.anchor, i, i + 1});
  }
  graph_path_bounds(path);
  GraphGeometry::Member member; member.path = std::make_shared<CanonicalPath>(std::move(path));
  member.filled_region = !path_has_only_points(*member.path) && (path_has_only_points(*first_member.path) || first_member.filled_region);
  member.point_attributes = std::move(attributes); member.point_ids = std::move(ids);
  if (!table->columns.empty()) member.attributes = std::move(table);
  result->members.push_back(std::move(member)); return result;
}
GraphGeometryPtr graph_points_only(const GraphElementView& view, std::span<const std::size_t> order, std::string& error) {
  CanonicalPath path; path.elements.reserve(order.size());
  for (auto i : order) {
    if (i >= view.points.size()) { error = "Point index is outside the geometry."; return {}; }
    path.elements.push_back({PathVerb::move, {view.points[i].attributes.position, {}, {}}});
  }
  return graph_remap_points(view, std::move(path), order, error);
}
} // namespace vecto::core
