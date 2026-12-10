#include "curvature_region.hpp"
#include "field_reference.hpp"
#include "vecto/core/evaluator.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core::curvature {
namespace {
std::shared_ptr<const CanonicalPath> closed_union(const std::vector<std::shared_ptr<const CanonicalPath>>& paths) {
  std::vector<std::shared_ptr<const CanonicalPath>> operands;
  for (const auto& path : paths) {
    if (!path) continue;
    auto closed = std::make_shared<CanonicalPath>();
    closed->bounds = path->bounds; closed->fill_rule = path->fill_rule;
    std::size_t start = 0;
    for (std::size_t i = 0; i < path->elements.size(); ++i) {
      const auto verb = path->elements[i].verb;
      if (verb == PathVerb::move) start = i;
      if (verb == PathVerb::close)
        closed->elements.insert(closed->elements.end(), path->elements.begin() + std::ptrdiff_t(start),
                                path->elements.begin() + std::ptrdiff_t(i + 1));
    }
    if (!closed->elements.empty()) operands.push_back(std::move(closed));
  }
  if (operands.empty()) return {};
  const auto merged = evaluate_boolean_paths(operands, BooleanMode::union_);
  return merged.path ? normalize_canonical_fill(*merged.path).path : nullptr;
}
Point unit_normal(Point a, Point b) {
  const double length = std::hypot(b.x - a.x, b.y - a.y);
  return length > 0 ? Point{(b.y - a.y) / length, (a.x - b.x) / length} : Point{};
}
Point average(Point a, Point b) {
  const double length = std::hypot(a.x + b.x, a.y + b.y);
  return length > 1e-12 ? Point{(a.x + b.x) / length, (a.y + b.y) / length} : b;
}
}  // namespace

std::vector<VisibilitySegment> region_segments(const std::vector<std::shared_ptr<const CanonicalPath>>& paths,
    const std::vector<std::shared_ptr<const CanonicalPath>>& subtract) {
  auto region = closed_union(paths);
  if (!region) return {};
  if (const auto cut = closed_union(subtract))
    region = evaluate_boolean_paths({region, cut}, BooleanMode::difference).path;
  if (!region) return {};
  const auto reference = field_reference::build_reference(*region, {}, true, false, 0.05);
  std::vector<VisibilitySegment> result;
  for (const auto& contour : reference.contours()) {
    if (!contour.closed || contour.pieces.size() < 3) continue;
    std::vector<Point> vertices;
    for (const auto& piece : contour.pieces) vertices.push_back(piece.start);
    // Query the resolved fill, not the input winding: holes and mirrored sources
    // need outward normals too. Choose a long edge to avoid degenerate probes.
    const auto longest = std::ranges::max_element(contour.pieces, {}, &field_reference::Piece::length);
    const auto normal = unit_normal(longest->start, longest->end);
    const double epsilon = std::min(0.001, longest->length * 1e-4);
    const Point left{(longest->start.x + longest->end.x) * 0.5 - normal.x * epsilon,
                     (longest->start.y + longest->end.y) * 0.5 - normal.y * epsilon};
    if (!reference.inside(left)) std::ranges::reverse(vertices);
    const auto count = vertices.size();
    for (std::size_t i = 0; i < count; ++i) {
      const auto a = vertices[i], b = vertices[(i + 1) % count];
      const auto n = unit_normal(a, b);
      result.push_back({a, b, average(unit_normal(vertices[(i + count - 1) % count], a), n),
                       average(n, unit_normal(b, vertices[(i + 2) % count]))});
    }
  }
  return result;
}
}  // namespace vecto::core::curvature
