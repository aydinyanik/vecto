#include "graph_modeling_topology.hpp"
#include "vecto/core/point_population.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
using D = GraphAttributeDomain;
struct Anchor {
  Point position{}, left{}, right{};
  bool has_left{}, has_right{};
  std::size_t source{};
};
Point mix(Point a, Point b, double t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }
template<class T> std::optional<T> sample(const GraphValue& value, const GraphElementContext& context, std::string& error) {
  auto result = sample_graph_element(value, context, error);
  if (result) if (const auto* typed = std::get_if<T>(&*result)) return *typed;
  if (error.empty()) error = "Topology expression returned an incompatible type.";
  return {};
}
std::vector<Anchor> anchors(const GraphElementView& view, const GraphCurveRange& curve) {
  const auto& member = view.geometry->members[curve.member]; const auto& path = *member.path;
  std::vector<Anchor> result; result.reserve(curve.point_count);
  for (std::size_t i = 0; i < curve.point_count; ++i) {
    const auto& point = view.points[curve.point_first + i];
    Anchor anchor; anchor.position = point.attributes.position; anchor.left = anchor.right = anchor.position;
    anchor.source = curve.point_first + i;
    auto incoming = point.element;
    if (i == 0 && curve.closed && curve.end >= curve.first + 3 &&
        view.points[curve.point_first + curve.point_count - 1].element != curve.end - 2 &&
        path.elements[curve.end - 2].verb != PathVerb::move &&
        path.elements[curve.end - 2].points[graph_endpoint(path.elements[curve.end - 2])] == path.elements[curve.first].points[0]) incoming = curve.end - 2;
    const auto& in = path.elements[incoming];
    if (in.verb == PathVerb::cubic || in.verb == PathVerb::quadratic) {
      anchor.has_left = true;
      const auto control = transform_point(member.local_matrix, in.points[in.verb == PathVerb::cubic ? 1 : 0]);
      anchor.left = in.verb == PathVerb::cubic ? control : mix(anchor.position, control, 2. / 3.);
    }
    if (point.element + 1 < curve.end) {
      const auto& out = path.elements[point.element + 1];
      if (out.verb == PathVerb::cubic || out.verb == PathVerb::quadratic) {
        anchor.has_right = true;
        const auto control = transform_point(member.local_matrix, out.points[0]);
        anchor.right = out.verb == PathVerb::cubic ? control : mix(anchor.position, control, 2. / 3.);
      }
    }
    result.push_back(anchor);
  }
  return result;
}
struct Builder {
  CanonicalPath path;
  std::vector<std::size_t> sources;
  std::vector<std::string> suffixes;
  std::size_t points{};
  bool append(std::span<const Anchor> list, bool closed, std::string suffix, std::string& error) {
    if (list.empty()) return true;
    if (list.size() > kGraphLoopIterations - points || list.size() + 2 > kGraphLoopElements - sources.size()) {
      error = "Topology output exceeds the point/element budget."; return false;
    }
    points += list.size();
    const auto push = [&](PathElement element, std::size_t source) {
      path.elements.push_back(element); sources.push_back(source); suffixes.push_back(suffix);
    };
    push({PathVerb::move, {list.front().position}}, list.front().source);
    const auto segment = [&](const Anchor& from, const Anchor& to) {
      if (from.has_right || to.has_left) push({PathVerb::cubic, {from.right, to.left, to.position}}, to.source);
      else push({PathVerb::line, {to.position}}, to.source);
    };
    for (std::size_t i = 1; i < list.size(); ++i) segment(list[i - 1], list[i]);
    if (closed) {
      if (list.size() > 1 && (list.back().has_right || list.front().has_left)) segment(list.back(), list.front());
      push({PathVerb::close, {}}, list.front().source);
    }
    return true;
  }
};
bool edit_handles(std::vector<Anchor>& list, const GraphElementView& view, bool closed,
    const PropertyGraphNode& node, const std::vector<GraphValue>& args, std::string& error) {
  const auto snapshot = list;
  for (std::size_t i = 0; i < list.size(); ++i) {
    auto& a = list[i]; const GraphElementContext context{view, D::point, a.source};
    const auto selected = sample<bool>(args[1], context, error); if (!selected) return false;
    if (!*selected) continue;
    const auto& side = std::get<std::string>(args[node.kind == K::set_handle_position ? 3 : 2]);
    const bool left = side != "Right" && (i > 0 || closed), right = side != "Left" && (i + 1 < list.size() || closed);
    if (node.kind == K::set_handle_position) {
      const auto p = sample<Point>(args[2], context, error); if (!p) return false;
      const bool offset = std::get<std::string>(args[4]) == "Offset";
      if (left) { a.left = offset ? Point{a.left.x + p->x, a.left.y + p->y} : *p; a.has_left = true; }
      if (right) { a.right = offset ? Point{a.right.x + p->x, a.right.y + p->y} : *p; a.has_right = true; }
    } else {
      const auto& mode = std::get<std::string>(args[3]);
      const auto previous = snapshot[(i + list.size() - 1) % list.size()].position;
      const auto next = snapshot[(i + 1) % list.size()].position;
      if (mode == "Vector") {
        if (left) { a.left = mix(a.position, previous, 1. / 3.); a.has_left = true; }
        if (right) { a.right = mix(a.position, next, 1. / 3.); a.has_right = true; }
      } else if (mode == "Auto") {
        const auto p = i > 0 || closed ? previous : a.position;
        const auto n = i + 1 < list.size() || closed ? next : a.position;
        if (left) { a.left = {a.position.x - (n.x - p.x) / 6., a.position.y - (n.y - p.y) / 6.}; a.has_left = true; }
        if (right) { a.right = {a.position.x + (n.x - p.x) / 6., a.position.y + (n.y - p.y) / 6.}; a.has_right = true; }
      } else if (mode != "Free") {
        // The selected side is aligned to the opposite side; Both retains the right handle as reference.
        auto align = [&](Point reference, Point target) {
          const auto dx = reference.x - a.position.x, dy = reference.y - a.position.y;
          const auto length = std::hypot(dx, dy);
          const auto scale = mode == "Mirrored" ? 1. : (length > 0 ? std::hypot(target.x - a.position.x, target.y - a.position.y) / length : 0.);
          return Point{a.position.x - dx * scale, a.position.y - dy * scale};
        };
        if (left) { a.left = align(a.right, a.left); a.has_left = true; }
        else if (right) { a.right = align(a.left, a.right); a.has_right = true; }
      }
    }
    if (!graph_valid_position(a.left, error) || !graph_valid_position(a.right, error)) return false;
  }
  return true;
}
}
GraphGeometryPtr evaluate_graph_topology(const PropertyGraphNode& node, const std::vector<GraphValue>& args,
    std::string_view socket, std::string& error) {
  if (node.kind == K::bezier_segment) {
    auto path = std::make_shared<CanonicalPath>();
    for (const auto& arg : args) if (!graph_valid_position(std::get<Point>(arg), error)) return {};
    path->elements = {{PathVerb::move, {std::get<Point>(args[0])}},
        {PathVerb::cubic, {std::get<Point>(args[1]), std::get<Point>(args[2]), std::get<Point>(args[3])}}};
    graph_path_bounds(*path);
    GraphGeometry::Member member; member.path = path;
    member.point_ids = std::make_shared<const std::vector<std::string>>(std::initializer_list<std::string>{node.id.text() + "/start", node.id.text() + "/end"});
    auto result = std::make_shared<GraphGeometry>(); result->members.push_back(member); return result;
  }
  const auto view = graph_element_view(std::get<GraphGeometryPtr>(args[0]), error);
  if (!error.empty() || !graph_element_budget(args, view.points.size(), error)) return {};
  const bool elements = node.kind == K::delete_elements || node.kind == K::separate_geometry || node.kind == K::duplicate_elements || node.kind == K::sort_elements;
  const auto domain = elements && std::get<std::string>(args[1]) == "Curve" ? D::curve : D::point;
  std::vector<std::size_t> order(view.curves.size()); std::iota(order.begin(), order.end(), 0);
  std::vector<double> weights(graph_domain_size(view, domain));
  if (node.kind == K::sort_elements) {
    for (std::size_t i = 0; i < weights.size(); ++i) {
      auto value = sample<double>(args[2], {view, domain, i}, error); if (!value) return {};
      if (!std::isfinite(*value)) { error = "Sort weights must be finite."; return {}; } weights[i] = *value;
    }
    if (domain == D::curve) std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return weights[a] < weights[b]; });
    else if (std::ranges::all_of(view.curves, [](const auto& curve) { return curve.point_count == 1 && !curve.closed; })) {
      std::vector<std::size_t> points(view.points.size()); std::iota(points.begin(), points.end(), 0);
      std::stable_sort(points.begin(), points.end(), [&](auto a, auto b) { return weights[a] < weights[b]; });
      return graph_points_only(view, points, error);
    }
  }
  Builder builder;
  for (const auto index : order) {
    const auto& curve = view.curves[index]; auto list = anchors(view, curve); bool closed = curve.closed;
    if (list.empty()) continue;
    if (node.kind == K::set_handle_position || node.kind == K::set_handle_type) {
      if (!edit_handles(list, view, closed, node, args, error)) return {};
    } else if (node.kind == K::set_curve_closed) {
      const auto selected = sample<bool>(args[1], {view, D::curve, index}, error); if (!selected) return {};
      if (*selected) { const auto value = sample<bool>(args[2], {view, D::curve, index}, error); if (!value) return {}; closed = *value; }
    } else if (node.kind == K::sort_elements) {
      if (domain == D::point) std::stable_sort(list.begin(), list.end(), [&](const auto& a, const auto& b) { return weights[a.source] < weights[b.source]; });
    } else if (elements) {
      std::vector<Anchor> kept;
      for (const auto& anchor : list) {
        const GraphElementContext context{view, domain, domain == D::curve ? index : anchor.source};
        const auto selected = sample<bool>(args[2], context, error); if (!selected) return {};
        if (node.kind == K::duplicate_elements) {
          if (!*selected) continue;
          auto copies = sample<std::int64_t>(args[3], context, error); if (!copies) return {};
          if (*copies < 0 || *copies > std::int64_t(kGraphLoopIterations)) { error = "Copies must be between 0 and 100000."; return {}; }
          for (std::int64_t copy = 0; copy < *copies; ++copy) {
            const auto suffix = "/" + node.id.text() + "/copy/" + std::to_string(copy);
            if (!builder.append(domain == D::curve ? std::span<const Anchor>{list} : std::span<const Anchor>{&anchor, 1},
                domain == D::curve && closed, suffix, error)) return {};
          }
          if (domain == D::curve) break;
        } else if (node.kind == K::delete_elements ? !*selected : (*selected == (socket == "selection"))) kept.push_back(anchor);
      }
      if (node.kind == K::duplicate_elements) continue;
      list = std::move(kept);
    }
    if (!builder.append(list, closed, {}, error)) return {};
  }
  return graph_remap_points(view, std::move(builder.path), builder.sources, error, builder.suffixes);
}
} // namespace vecto::core
