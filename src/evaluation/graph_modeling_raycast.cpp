#include "graph_modeling_raycast.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
// Crossings this close to the start of a stretch are the point the ray left from.
constexpr double kStartClearance = 1e-6;

double dot(Point a, Point b) {
  return a.x * b.x + a.y * b.y;
}
Point normalized(Point a) {
  const double size = std::hypot(a.x, a.y);
  return size > 1e-12 ? Point{a.x / size, a.y / size} : Point{};
}
Point along(Point origin, Point direction, double distance) {
  return {origin.x + direction.x * distance, origin.y + direction.y * distance};
}

// The curve normal on the side the ray arrives from.
Point facing_normal(Point tangent, Point direction) {
  const Point normal{-tangent.y, tangent.x};
  return dot(normal, direction) > 0. ? Point{-normal.x, -normal.y} : normal;
}
Point reflected(Point direction, Point normal) {
  const double into = 2. * dot(direction, normal);
  return normalized({direction.x - into * normal.x, direction.y - into * normal.y});
}
} // namespace

GraphRayResult graph_trace_ray(const GraphProximityIndex& index, const GraphRayQuery& query,
    std::size_t& work, std::size_t budget, std::string& error) {
  GraphRayResult result;
  Point origin = query.origin;
  Point direction = normalized(query.direction);
  double remaining = std::max(query.reach, 0.);
  double travelled = 0.;

  const auto miss = [&] {
    result.position = along(origin, direction, remaining);
    result.distance = travelled + remaining;
    result.reflection = direction;
    return result;
  };
  if (direction.x == 0. && direction.y == 0.) {
    remaining = 0.;
    return miss();
  }

  const auto bounces = std::clamp<std::int64_t>(query.bounces, 0, kGraphRayBounces);
  for (std::int64_t bounce = 0; bounce < bounces; ++bounce) {
    const auto hits = index.ray(origin, direction, kStartClearance, remaining, true, work, budget, error);
    if (!error.empty()) return {};
    if (hits.empty()) return miss();
    const auto& hit = hits.front();
    travelled += hit.distance;
    remaining -= hit.distance;
    origin = hit.position;
    direction = reflected(direction, facing_normal(hit.tangent, direction));
    ++result.bounce_count;
  }

  const auto wanted = static_cast<std::size_t>(std::max<std::int64_t>(query.hit_index, 0));
  const bool nearest_only = wanted == 0 && !query.count_hits;
  const auto hits = index.ray(origin, direction, kStartClearance, remaining, nearest_only, work, budget, error);
  if (!error.empty()) return {};
  result.hit_count = static_cast<std::int64_t>(hits.size());
  if (wanted >= hits.size()) return miss();

  const auto& hit = hits[wanted];
  result.hit = true;
  result.position = hit.position;
  result.distance = travelled + hit.distance;
  result.tangent = hit.tangent;
  result.normal = facing_normal(hit.tangent, direction);
  result.reflection = reflected(direction, result.normal);
  result.factor = hit.factor;
  result.curve = static_cast<std::int64_t>(hit.curve);
  return result;
}
} // namespace vecto::core
