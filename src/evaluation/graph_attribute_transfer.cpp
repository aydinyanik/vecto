#include "graph_attribute_transfer.hpp"
#include "vecto/core/graph_attributes.hpp"
#include "vecto/core/evaluator.hpp"
#include "graph_modeling_geometry.hpp"
#include <algorithm>
#include <cmath>
#include <memory>

namespace vecto::core {
namespace {
bool same_structure(const CanonicalPath& left, const CanonicalPath& right) {
  return std::ranges::equal(left.elements, right.elements, {}, &PathElement::verb, &PathElement::verb);
}
std::vector<std::size_t> contour_starts(const CanonicalPath& path) {
  std::vector<std::size_t> result;
  for (std::size_t i = 0; i < path.elements.size(); ++i)
    if (path.elements[i].verb == PathVerb::move) result.push_back(i);
  return result;
}
// Generated topology keeps point identity only where the operation left the
// placed contour unchanged; equal verbs alone could hide reordered points.
bool unchanged(const GraphGeometry::Member& source, const GraphGeometry::Member& output) {
  const auto from = transform_canonical_path(source.path, source.local_matrix);
  const auto to = transform_canonical_path(output.path, output.local_matrix);
  if (!from || !to) return false;
  return std::ranges::equal(from->elements, to->elements, [](const PathElement& left, const PathElement& right) {
    return left.verb == right.verb && std::ranges::equal(left.points, right.points, [](Point a, Point b) {
      return std::abs(a.x - b.x) <= 1e-9 && std::abs(a.y - b.y) <= 1e-9;
    });
  });
}
}

void transfer_graph_attributes(const GraphGeometry::Member& source, GraphGeometry::Member& output, bool pointwise) {
  if (!source.path || !output.path) return;
  if (same_structure(*source.path, *output.path) && (pointwise || unchanged(source, output))) {
    output.attributes = source.attributes;
    output.point_attributes = source.point_attributes;
    output.point_ids = source.point_ids;
    output.point_namespace = source.point_namespace;
    return;
  }
  if (!source.attributes) return;
  const auto from = contour_starts(*source.path);
  const auto to = contour_starts(*output.path);
  if (from.empty() || to.empty() || (from.size() != 1 && from.size() != to.size())) return;
  auto table = std::make_shared<GraphAttributeTable>();
  for (const auto& column : source.attributes->columns) {
    if (column.domain != GraphAttributeDomain::curve || column.values.size() != source.path->elements.size()) continue;
    GraphAttribute result{column.name, column.domain, {}};
    const auto zero = column.values.empty() ? GraphAttributeValue{0.0} : graph_attribute_zero(column.values[from.front()]);
    result.values.assign(output.path->elements.size(), zero);
    for (std::size_t contour = 0; contour < to.size(); ++contour)
      result.values[to[contour]] = column.values[from[from.size() == 1 ? 0 : contour]];
    table->columns.push_back(std::move(result));
  }
  if (!table->columns.empty()) output.attributes = std::move(table);
}

void transfer_graph_attributes_by_index(const GraphGeometry& input, GraphGeometry& output, bool pointwise) {
  for (auto& member : output.members) {
    if (member.attributes || member.point_attributes) continue;
    const GraphGeometry::Member* match{};
    bool unique = true;
    for (const auto& candidate : input.members)
      if (candidate.index == member.index && candidate.count == member.count) {
        unique = !match; if (!unique) break;
        match = &candidate;
      }
    if (match && unique) transfer_graph_attributes(*match, member, pointwise);
  }
}
}
