#include "growth_internal.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <map>
#include <set>

namespace vecto::geometry::growth {
namespace {
using Edge = std::pair<std::size_t, std::size_t>;

using point_math::dot;
double distance_to_segment(Point p, Point a, Point b) {
  const auto delta = sub(b, a);
  const auto squared = dot(delta, delta);
  const double t = squared > 0 ? std::clamp(dot(sub(p, a), delta) / squared, 0.0, 1.0) : 0;
  return length(sub(p, add(a, mul(delta, t))));
}

struct Graph final {
  std::vector<Point> vertices;
  std::vector<Edge> edges;
};

// Build a welded undirected graph, splitting long edges at vertices that lie
// on them. This also removes reversed, partially overlapping and differently
// subdivided copies, rather than only identical endpoint pairs.
bool build_graph(const State& source, State& work, Graph& graph) {
  const double tolerance = source.settings.fuse_distance;
  Grid weld_grid{tolerance};
  std::map<std::pair<double, double>, std::size_t> exact;
  const auto vertex = [&](Point point) {
    const auto key = std::pair{point.x, point.y};
    if (const auto found = exact.find(key); found != exact.end()) return found->second;
    std::size_t found = graph.vertices.size();
    double nearest = tolerance;
    if (tolerance > 0) weld_grid.visit(point, tolerance, work, [&](std::size_t i) {
      const double distance = length(sub(point, graph.vertices[i]));
      if (distance < nearest || (distance == nearest && i < found)) { found = i; nearest = distance; }
    });
    if (found == graph.vertices.size()) {
      graph.vertices.push_back(point); weld_grid.insert(point, found);
    }
    exact.emplace(key, found);
    return found;
  };
  std::set<Edge> raw;
  std::size_t start{}, previous{};
  bool active{};
  double total_length{};
  for (const auto& element : source.path.elements) {
    if (!work.tick()) return false;
    if (element.verb == PathVerb::move) {
      start = previous = vertex(element.points[0]); active = true;
    } else if (active && (element.verb == PathVerb::line || element.verb == PathVerb::close)) {
      const auto next = element.verb == PathVerb::close ? start : vertex(element.points[0]);
      if (previous != next && raw.insert(std::minmax(previous, next)).second)
        total_length += length(sub(graph.vertices[previous], graph.vertices[next]));
      previous = next;
    } else return false; // Growth simulations emit linear geometry only.
    if (work.exhausted) return false;
  }
  if (raw.empty()) return true;
  Grid segment_grid{std::max(tolerance, total_length / static_cast<double>(raw.size()))};
  for (std::size_t i = 0; i < graph.vertices.size(); ++i) segment_grid.insert(graph.vertices[i], i);
  std::set<Edge> unique;
  for (const auto& [a, b] : raw) {
    const auto delta = sub(graph.vertices[b], graph.vertices[a]);
    const double squared = dot(delta, delta);
    std::vector<std::pair<double, std::size_t>> cuts{{0, a}, {1, b}};
    const double epsilon = std::max(1e-9, tolerance);
    segment_grid.visit(mul(add(graph.vertices[a], graph.vertices[b]), 0.5),
        std::sqrt(squared) * 0.5 + epsilon, work, [&](std::size_t i) {
      if (i == a || i == b) return;
      const double t = dot(sub(graph.vertices[i], graph.vertices[a]), delta) / squared;
      if (t > 0 && t < 1 && distance_to_segment(graph.vertices[i], graph.vertices[a], graph.vertices[b]) <= epsilon)
        cuts.emplace_back(t, i);
    });
    if (work.exhausted) return false;
    std::ranges::sort(cuts);
    for (std::size_t i = 1; i < cuts.size(); ++i) {
      unique.insert(std::minmax(cuts[i - 1].second, cuts[i].second));
      if (unique.size() > source.segment_limit) return false;
    }
  }
  graph.edges.assign(unique.begin(), unique.end());
  return true;
}

void append_range(CanonicalPath& path, const std::vector<Point>& points,
                  std::size_t first, std::size_t last, double error) {
  if (last == first) return;
  bool straight = true;
  for (auto i = first + 1; i < last; ++i)
    straight &= distance_to_segment(points[i], points[first], points[last]) <= 1e-9;
  if (straight) {
    path.elements.push_back({PathVerb::line, {points[last], {}, {}}});
    return;
  }
  if (error > 0) {
    std::vector<PencilSample> samples;
    samples.reserve((last - first) * 2 + 1);
    for (auto i = first; i < last; ++i) {
      samples.push_back({points[i]});
      samples.push_back({mul(add(points[i], points[i + 1]), 0.5)});
    }
    samples.push_back({points[last]});
    // The shared fitter is coordinate-independent; here its error and samples
    // are both in generator-local units. Midpoints constrain inter-vertex bends.
    const auto fitted = fit_pencil_cleanup_with_error(samples, error, false);
    if (fitted && fitted.cubics.size() < last - first) {
      for (const auto& cubic : fitted.cubics)
        path.elements.push_back({PathVerb::cubic, {cubic.control1, cubic.control2, cubic.end}});
      return;
    }
  }
  // Keep the original shape if fitting cannot reduce it. Even with zero error,
  // remove redundant collinear points without moving corners or junctions.
  std::vector<Point> kept{points[first]};
  for (auto i = first + 1; i <= last; ++i) {
    while (kept.size() > 1 && distance_to_segment(kept.back(), kept[kept.size() - 2], points[i]) <= 1e-9)
      kept.pop_back();
    kept.push_back(points[i]);
  }
  for (std::size_t i = 1; i < kept.size(); ++i)
    path.elements.push_back({PathVerb::line, {kept[i], {}, {}}});
}

void append_chain(CanonicalPath& path, const std::vector<Point>& points, double error) {
  if (points.size() < 2) return;
  path.elements.push_back({PathVerb::move, {points.front(), {}, {}}});
  std::size_t first{};
  for (std::size_t i = 1; i + 1 < points.size(); ++i) {
    // Preserve sharp authored/simulated turns (including Eden's lattice corners).
    if (dot(unit(sub(points[i], points[i - 1])), unit(sub(points[i + 1], points[i]))) < std::cos(30 * radians)) {
      append_range(path, points, first, i, error); first = i;
    }
  }
  append_range(path, points, first, points.size() - 1, error);
  if (points.front() == points.back()) {
    if (path.elements.back().verb == PathVerb::line) path.elements.pop_back();
    path.elements.push_back({PathVerb::close, {}});
  }
}

CanonicalPath joined_path(const Graph& graph, double error) {
  std::vector<std::vector<std::size_t>> incident(graph.vertices.size());
  for (std::size_t i = 0; i < graph.edges.size(); ++i) {
    incident[graph.edges[i].first].push_back(i);
    incident[graph.edges[i].second].push_back(i);
  }
  std::vector<bool> used(graph.edges.size());
  CanonicalPath result;
  const auto walk = [&](std::size_t start, std::size_t edge) {
    std::vector<Point> points{graph.vertices[start]};
    auto node = start;
    while (!used[edge]) {
      used[edge] = true;
      const auto [a, b] = graph.edges[edge];
      node = node == a ? b : a;
      points.push_back(graph.vertices[node]);
      if (incident[node].size() != 2 || node == start) break;
      edge = incident[node][0] == edge ? incident[node][1] : incident[node][0];
    }
    append_chain(result, points, error);
  };
  for (std::size_t node = 0; node < incident.size(); ++node)
    if (incident[node].size() != 2)
      for (const auto edge : incident[node]) if (!used[edge]) walk(node, edge);
  for (std::size_t edge = 0; edge < used.size(); ++edge)
    if (!used[edge]) walk(graph.edges[edge].first, edge); // Closed degree-two loops.
  return result;
}
} // namespace

void optimize_output(State& s) {
  // A separate bounded cleanup budget also permits compacting a simulation
  // that stopped at its work limit. On overflow keep its complete raw output.
  State work{s.settings, s.context, s.segment_limit};
  Graph graph;
  if (!build_graph(s, work, graph)) {
    s.warn("Growth output cleanup limit reached; raw output retained"); return;
  }
  s.path = joined_path(graph, s.settings.simplify_error);
}
} // namespace vecto::geometry::growth
