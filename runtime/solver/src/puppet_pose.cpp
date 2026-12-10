#include "vecto/core/puppet_pose.hpp"

#include "vecto/core/portable_math.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <queue>
#include <utility>

namespace vecto::core {
namespace {
using Adjacency = std::vector<std::vector<std::pair<std::uint32_t, float>>>;
Adjacency adjacency_of(const PuppetMesh& mesh) {
  Adjacency next(mesh.rest.size());
  for (const auto& t : mesh.triangles)
    for (std::size_t k = 0; k < 3; ++k) {
      const auto a = t[k], b = t[(k + 1) % 3];  // inner edges twice: harmless for Dijkstra
      const auto length = float(portable::length(mesh.rest[a].x - mesh.rest[b].x, mesh.rest[a].y - mesh.rest[b].y));
      next[a].emplace_back(b, length), next[b].emplace_back(a, length);
    }
  return next;
}

// Distance along the mesh edges from the seeds (vertex, start distance) to every vertex;
// unreached islands stay infinite.
std::vector<float> geodesic(const Adjacency& next, std::span<const std::pair<std::uint32_t, float>> seeds) {
  std::vector<float> distance(next.size(), std::numeric_limits<float>::infinity());
  using Entry = std::pair<float, std::uint32_t>;
  std::priority_queue<Entry, std::vector<Entry>, std::greater<>> queue;
  for (const auto& [v, d] : seeds)
    if (d < distance[v]) distance[v] = d, queue.emplace(d, v);
  while (!queue.empty()) {
    const auto [d, v] = queue.top();
    queue.pop();
    if (d > distance[v]) continue;
    for (const auto& [w, step] : next[v])
      if (d + step < distance[w]) distance[w] = d + step, queue.emplace(d + step, w);
  }
  return distance;
}
}  // namespace

std::optional<PuppetMeshLocation> puppet_pin_location(const PuppetMesh& mesh, Point rest) noexcept {
  if (auto inside = mesh.locate(rest)) return inside;
  const auto edge = mesh.nearest_boundary(rest);
  if (!edge || edge->distance > 2 * mesh.spacing) return std::nullopt;
  const Point a = mesh.rest[edge->a], b = mesh.rest[edge->b];
  return mesh.locate({a.x + (b.x - a.x) * edge->t, a.y + (b.y - a.y) * edge->t});
}

PuppetMeshPin pin_from(Point rest, const AffineTransform& map, PuppetPinType type, double in_front) noexcept {
  PuppetMeshPin pin;
  pin.type = type;
  pin.rest = rest;
  pin.in_front = in_front;
  pin.position = {map.a * rest.x + map.c * rest.y + map.tx, map.b * rest.x + map.d * rest.y + map.ty};
  pin.rotation = portable::atan2(map.b - map.c, map.a + map.d) * 180 / std::numbers::pi;
  const double size = std::sqrt(std::abs(map.a * map.d - map.b * map.c));
  pin.scale = std::isfinite(size) && size > 1e-6 ? size : 1;
  return pin;
}

PuppetMeshPin pin_from(const PuppetPinRecipe& recipe, const AffineTransform& map, double in_front) noexcept {
  auto pin = pin_from(recipe.rest, map, recipe.type, in_front);
  pin.where = recipe.where;
  return pin;
}

PuppetReach puppet_reach(const PuppetMesh& mesh, std::span<const Point> rests) {
  const auto next = adjacency_of(mesh);
  PuppetReach result;
  for (const auto rest : rests) {
    std::vector<std::pair<std::uint32_t, float>> seeds;
    if (const auto at = puppet_pin_location(mesh, rest))
      for (const auto v : mesh.triangles[at->triangle])
        seeds.emplace_back(v, float(portable::length(mesh.rest[v].x - rest.x, mesh.rest[v].y - rest.y)));
    result.distance.push_back(geodesic(next, seeds));
  }
  return result;
}

PuppetReach puppet_spread(const PuppetMesh& mesh) {
  const auto next = adjacency_of(mesh);
  std::vector<std::pair<std::uint32_t, float>> seeds;
  for (const auto& edge : mesh.boundary) seeds.emplace_back(edge[0], 0.0F), seeds.emplace_back(edge[1], 0.0F);
  const auto inward = geodesic(next, seeds);
  std::vector<std::pair<float, std::uint32_t>> core(mesh.components, {-1.0F, 0});
  for (std::uint32_t v = 0; v < inward.size(); ++v) {
    auto& best = core[mesh.vertex_component[v]];
    if (std::isfinite(inward[v]) && inward[v] > best.first) best = {inward[v], v};
  }
  seeds.clear();
  for (const auto& [d, v] : core)
    if (d >= 0) seeds.emplace_back(v, 0.0F);
  PuppetReach result;
  auto& spread = result.distance.emplace_back(geodesic(next, seeds));
  std::vector<float> longest(mesh.components, 0);
  for (std::uint32_t v = 0; v < spread.size(); ++v)
    if (std::isfinite(spread[v])) longest[mesh.vertex_component[v]] = std::max(longest[mesh.vertex_component[v]], spread[v]);
  for (std::uint32_t v = 0; v < spread.size(); ++v) {
    const float range = longest[mesh.vertex_component[v]];
    spread[v] = std::isfinite(spread[v]) && range > 0 ? spread[v] / range : 0;
  }
  return result;
}

bool puppet_depth_varies(std::span<const double> in_front) noexcept {
  return std::ranges::any_of(in_front, [&](double value) { return value != in_front.front(); });
}

void puppet_part_depth(const PuppetMesh& mesh, std::span<const double> in_front, const PuppetReach& reach, double base,
                       std::vector<float>& depth) {
  const double soft = mesh.spacing;
  depth.assign(mesh.rest.size(), float(base));
  for (std::size_t v = 0; v < depth.size(); ++v) {
    double sum = 0, total = 0;
    for (std::size_t h = 0; h < in_front.size(); ++h) {
      const double g = reach.distance[h][v];
      if (!std::isfinite(g)) continue;
      // 1 / (g + soft)^4 as two exact-rounding products, not std::pow (D8).
      const double s = g + soft;
      const double s2 = s * s;
      const double w = 1 / (s2 * s2);
      sum += w * in_front[h], total += w;
    }
    if (total > 0) depth[v] = float(sum / total);
  }
}

void puppet_part_order(const PuppetMesh& mesh, std::span<const float> depth, double base, const PuppetReach& spread,
                       std::vector<float>& order) {
  constexpr float kSpread = 0.9F;  // under one In Front step
  order.resize(mesh.rest.size());
  for (std::size_t v = 0; v < order.size(); ++v)
    order[v] = (depth.empty() ? float(base) : depth[v]) + kSpread * spread.distance[0][v];
}

void pose_puppet_part(const PuppetMesh& mesh, const PuppetSystem* system, std::span<const PuppetMeshPin> pins,
                      PuppetEngine engine, std::uint32_t refinement, PuppetWorkspace& workspace, PuppetPose& pose,
                      const ParallelRunner& runner) {
  if (system && !pins.empty()) {
    solve_puppet(*system, pins, engine, refinement, workspace, pose, runner);
  } else {
    pose.positions.assign(mesh.rest.begin(), mesh.rest.end());
    pose.linear.assign(mesh.rest.size(), {1, 0, 0, 1});
    pose.pins.clear();
    pose.pin_reach = 0;
  }
  puppet_hold_part(mesh, pins, pose, workspace.targets);
}

void puppet_hold_part(const PuppetMesh& mesh, std::span<const PuppetMeshPin> pins, PuppetPose& pose,
                      std::vector<std::array<Point, 2>>& targets) {
  targets.clear();
  for (const auto& pin : pins)
    if (puppet_pin_places(pin.type)) targets.push_back({pin.rest, pin.position});
  if (!targets.empty()) puppet_hold_pins(mesh, pose, targets);
}

}  // namespace vecto::core
