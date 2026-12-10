#include "vecto/core/node_graph_loops.hpp"
#include "vecto/core/point_population.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
std::size_t endpoint(const PathElement& e) {
  return e.verb == PathVerb::cubic ? 2 : e.verb == PathVerb::quadratic ? 1 : 0;
}
void bounds(CanonicalPath& path) {
  bool first = true; Point low{}, high{};
  for (const auto& e : path.elements) if (e.verb != PathVerb::close)
    for (std::size_t i = 0; i <= endpoint(e); ++i) {
      const auto p = e.points[i];
      if (first) { low = high = p; first = false; }
      else { low.x = std::min(low.x, p.x); low.y = std::min(low.y, p.y); high.x = std::max(high.x, p.x); high.y = std::max(high.y, p.y); }
    }
  path.bounds = {low.x, low.y, high.x - low.x, high.y - low.y};
}
// The point domain in order, with its budgets and closing-point rule. Calls
// visit(member index, member, element, endpoint, anchors) per point; `anchors` is
// filled only when `want_anchors`, but the provenance budget is charged either way.
// Returns false with `error` set when a budget refuses the domain.
template <class Visit>
bool walk_loop_points(const GraphGeometry& geometry, bool want_anchors, std::string& error, Visit&& visit) {
  std::size_t elements{}, provenance_work{}, count{};
  for (std::size_t m = 0; m < geometry.members.size(); ++m) {
    const auto& member = geometry.members[m]; if (!member.path) continue;
    const auto& path = *member.path;
    if (path.elements.size() > kGraphLoopElements - elements) { error = "Point domain exceeds the 200000-element budget."; return false; }
    elements += path.elements.size();
    std::vector<Uuid> anchors;
    if (!path.point_anchors.empty() && want_anchors) {
      anchors.resize(path.elements.size());
      for (const auto& anchor : path.point_anchors) {
        const auto end = std::min(anchor.end, anchors.size());
        for (auto i = anchor.first; i < end; ++i) {
          if (++provenance_work > kGraphLoopWork) { error = "Point provenance exceeds its work budget."; return false; }
          if (anchors[i].empty()) anchors[i] = anchor.anchor;
        }
      }
    } else if (!path.point_anchors.empty()) {
      // The same charge as the loop above, one range at a time.
      for (const auto& anchor : path.point_anchors) {
        const auto end = std::min(anchor.end, path.elements.size());
        if (anchor.first >= end) continue;
        provenance_work += end - anchor.first;
        if (provenance_work > kGraphLoopWork) { error = "Point provenance exceeds its work budget."; return false; }
      }
    }
    Point start{}; std::size_t contour{};
    for (std::size_t i = 0; i < path.elements.size(); ++i) {
      const auto& e = path.elements[i]; if (e.verb == PathVerb::close) continue;
      const auto p = e.points[endpoint(e)];
      if (e.verb == PathVerb::move) { start = p; contour = i; }
      // Explicit closing segments reference the first anchor, not a new point.
      const bool same_id = !member.point_ids || i >= member.point_ids->size() || contour >= member.point_ids->size() ||
          (*member.point_ids)[i] == (*member.point_ids)[contour];
      if (same_id && i != contour && p == start && i + 1 < path.elements.size() && path.elements[i + 1].verb == PathVerb::close) continue;
      if (count >= kGraphLoopIterations) { error = "Point loop exceeds the 100000-point budget."; return false; }
      ++count;
      visit(m, member, i, p, anchors);
    }
  }
  return true;
}
}
std::vector<GraphLoopPoint> graph_loop_points(const GraphGeometry& geometry, std::string& error) {
  std::vector<GraphLoopPoint> result;
  const bool complete = walk_loop_points(geometry, true, error, [&](std::size_t m, const GraphGeometry::Member& member,
      std::size_t i, Point p, const std::vector<Uuid>& anchors) {
      GraphLoopPoint point; point.member = m; point.element = i;
      if (!anchors.empty()) point.anchor = anchors[i];
      if (member.point_attributes && i < member.point_attributes->size()) point.attributes = (*member.point_attributes)[i];
      else point.attributes.position = p;
      set_point_matrix(point.attributes, compose(member.local_matrix, point_matrix(point.attributes)));
      std::string identity = point.attributes.id.text();
      if (identity.empty() && point.attributes.point_id) identity = std::to_string(*point.attributes.point_id);
      if (identity.empty()) identity = point.anchor.text();
      if (identity.empty()) identity = "element/" + std::to_string(i);
      point.id = member.point_namespace + "/" + std::to_string(member.index) + "/" + std::to_string(m) + "/" + identity;
      if (member.point_ids && i < member.point_ids->size()) point.id =
          (member.point_namespace.empty() ? "" : member.point_namespace + "/") + (*member.point_ids)[i];
      result.push_back(std::move(point));
  });
  if (!complete) return {};
  return result;
}
std::optional<GraphValue> graph_geometry_property(std::span<const GraphLoopPoint> points, std::size_t index,
    std::string_view property, std::string& error) {
  if (property == "count") return std::int64_t(points.size());
  if (index >= points.size()) { error = "Point Index is outside the geometry's point domain."; return {}; }
  const auto& point = points[index]; const auto& p = point.attributes;
  if (property == "position") return p.position;
  if (property == "id") return point.id;
  if (property == "rotation") return p.rotation;
  if (property == "scale") return p.scale;
  if (property == "value") return p.value;
  if (property == "opacity") return p.opacity;
  if (property == "color") return p.color;
  if (property == "hue") return p.hue;
  if (property == "saturation") return p.saturation;
  if (property == "lightness") return p.lightness;
  if (property == "progress") return points.size() > 1 ? double(index) / double(points.size() - 1) : 0.;
  error = "Unknown geometry property."; return {};
}
GraphGeometryPtr graph_set_point_position(const GraphGeometry& geometry, std::size_t index, Point position, std::string& error) {
  if (!std::isfinite(position.x) || !std::isfinite(position.y)) { error = "Point position must be finite."; return {}; }
  // Only the addressed point's member and element are needed, not every point record.
  struct Address final { std::size_t member{}, element{}; };
  std::optional<Address> point;
  std::size_t visited{};
  (void)walk_loop_points(geometry, false, error, [&](std::size_t m, const GraphGeometry::Member&, std::size_t i, Point,
      const std::vector<Uuid>&) {
    if (visited++ == index) point = Address{m, i};
  });
  if (!error.empty()) return {};
  if (!point) { error = "Point Index is outside the geometry's point domain."; return {}; }
  auto output = std::make_shared<GraphGeometry>(geometry);
  auto& member = output->members[point->member];
  const auto inv = inverse(member.local_matrix);
  if (!inv) { error = "Set Point Position requires an invertible member transform."; return {}; }
  auto path = std::make_shared<CanonicalPath>(*member.path);
  auto& e = path->elements[point->element];
  const auto local = transform_point(*inv, position), previous = e.points[endpoint(e)];
  const Point delta{local.x - previous.x, local.y - previous.y};
  const auto move = [&](Point& p) { p.x += delta.x; p.y += delta.y; };
  move(e.points[endpoint(e)]);
  if (e.verb == PathVerb::cubic) move(e.points[1]);
  if (e.verb == PathVerb::quadratic) move(e.points[0]);
  const auto next = point->element + 1;
  std::optional<std::size_t> closing;
  if (next < path->elements.size() && (path->elements[next].verb == PathVerb::cubic || path->elements[next].verb == PathVerb::quadratic))
    move(path->elements[next].points[0]);
  if (e.verb == PathVerb::move) {
    for (std::size_t j = next; j + 1 < path->elements.size() && path->elements[j].verb != PathVerb::move; ++j)
      if (path->elements[j + 1].verb == PathVerb::close && path->elements[j].verb != PathVerb::close &&
          path->elements[j].points[endpoint(path->elements[j])] == previous &&
          (!member.point_ids || j >= member.point_ids->size() || point->element >= member.point_ids->size() ||
              (*member.point_ids)[j] == (*member.point_ids)[point->element])) {
        closing = j;
        auto& last = path->elements[j]; move(last.points[endpoint(last)]);
        if (last.verb == PathVerb::cubic) move(last.points[1]);
        if (last.verb == PathVerb::quadratic) move(last.points[0]);
      }
  }
  // Keep topology, handle offsets, provenance and selection membership intact.
  bounds(*path); member.path = path;
  if (member.point_attributes) {
    auto attrs = std::make_shared<std::vector<PointCloudPoint>>(*member.point_attributes);
    if (point->element < attrs->size()) (*attrs)[point->element].position = local;
    if (closing && *closing < attrs->size()) (*attrs)[*closing].position = local;
    member.point_attributes = attrs;
  }
  return output;
}
} // namespace vecto::core
