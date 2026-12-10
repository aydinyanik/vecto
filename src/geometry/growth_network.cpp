#include "growth_internal.hpp"
#include "vecto/core/evaluated_shared_vector.hpp"

#include <numeric>
#include <queue>

namespace vecto::geometry::growth {

void network(State& s, const std::vector<Point>& points, bool shortest) {
  const auto n = points.size();
  if (n < 2) return;
  const auto& p = s.settings;
  const auto infinity = std::numeric_limits<double>::infinity();
  const auto distance = [&](std::size_t a, std::size_t b) {
    const double d = length(sub(points[a], points[b]));
    return p.max_edge > 0 && d > p.max_edge ? infinity : d;
  };
  // Per-vertex traversal costs are sampled once. Symmetric edge costs preserve
  // undirected MST/Dijkstra semantics and avoid O(n²) Field stack evaluation.
  std::vector<double> costs(n);
  for (std::size_t i = 0; i < n; ++i)
    costs[i] = s.field("growth.edge_cost", p.edge_cost, points[i], i, 0.001, 1000);
  const auto weight = [&](std::size_t a, std::size_t b) {
    return distance(a, b) * (costs[a] + costs[b]) * 0.5;
  };
  std::vector<double> best(n, infinity);
  std::vector<std::size_t> parent(n, n);
  std::vector<bool> visited(n);
  if (!shortest) {
    // Exact Prim on the complete radius-constrained graph. A disconnected graph
    // yields a minimum spanning forest, with stable input-index tie breaking.
    for (std::size_t iteration = 0; iteration < n; ++iteration) {
      std::size_t a = n;
      for (std::size_t i = 0; i < n; ++i)
        if (!visited[i] && (a == n || best[i] < best[a])) a = i;
      if (a == n) break;
      visited[a] = true;
      if (parent[a] != n) s.edge(points[parent[a]], points[a]);
      for (std::size_t b = 0; b < n; ++b) {
        if (!s.tick()) return;
        if (visited[b]) continue;
        const auto cost = weight(a, b);
        if (cost < best[b]) { best[b] = cost; parent[b] = a; }
      }
    }
    return;
  }
  const auto start = static_cast<std::size_t>(p.start_index), end = static_cast<std::size_t>(p.end_index);
  if (start >= n || end >= n) { s.warn("Start or End Point is outside the sampled input"); return; }
  std::vector<std::vector<std::pair<std::size_t, double>>> graph(n);
  for (std::size_t a = 0; a < n; ++a) {
    std::vector<std::pair<double, std::size_t>> neighbors;
    for (std::size_t b = 0; b < n; ++b) {
      if (!s.tick()) return;
      if (a != b) {
        const auto d = distance(a, b);
        if (std::isfinite(d)) neighbors.emplace_back(d, b);
      }
    }
    const auto count = std::min(neighbors.size(), static_cast<std::size_t>(p.neighbors));
    std::partial_sort(neighbors.begin(), neighbors.begin() + count, neighbors.end());
    for (std::size_t i = 0; i < count; ++i) {
      const auto b = neighbors[i].second;
      const auto cost = weight(a, b);
      graph[a].emplace_back(b, cost); graph[b].emplace_back(a, cost);
    }
  }
  using Entry = std::pair<double, std::size_t>;
  std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
  best[start] = 0; queue.emplace(0, start);
  while (!queue.empty()) {
    const auto [cost, a] = queue.top(); queue.pop();
    if (visited[a]) continue;
    visited[a] = true;
    if (a == end) break;
    for (const auto& [b, edge] : graph[a]) if (cost + edge < best[b]) {
      best[b] = cost + edge; parent[b] = a; queue.emplace(best[b], b);
    }
  }
  if (!visited[end]) { s.warn("No route: increase Graph Neighbors or Maximum Edge Length"); return; }
  Contour route;
  for (auto i = end; i != n; i = parent[i]) route.points.push_back(points[i]);
  std::ranges::reverse(route.points);
  s.contour(route);
}

} // namespace vecto::geometry::growth
