#include "growth_internal.hpp"

namespace vecto::geometry::growth {

void colonize(State& s, const std::vector<Point>& points) {
  const auto& p = s.settings;
  const auto root = static_cast<std::size_t>(p.start_index);
  if (root >= points.size()) { s.warn("Start Point is outside the sampled input"); return; }
  std::vector<Point> nodes{points[root]};
  std::vector<bool> consumed(points.size());
  consumed[root] = true;
  Grid grid{p.attraction_radius};
  grid.insert(nodes[0], 0);
  const auto cap = static_cast<std::size_t>(p.node_limit);
  for (std::size_t step = 0; step < p.iterations && nodes.size() < cap && !s.exhausted; ++step) {
    std::vector<Point> sums(nodes.size());
    std::vector<unsigned> counts(nodes.size());
    for (std::size_t a = 0; a < points.size(); ++a) {
      if (consumed[a]) continue;
      const auto attractor = points[a];
      const double radius = s.field("growth.attraction_radius", p.attraction_radius, attractor, a);
      const double kill = s.field("growth.kill_radius", p.kill_radius, attractor, a);
      std::size_t nearest = nodes.size();
      double best = std::max(radius, kill);
      grid.visit(attractor, best, s, [&](std::size_t i) {
        const auto d = length(sub(nodes[i], attractor));
        if (d < best || (d == best && i < nearest)) { best = d; nearest = i; }
      });
      if (nearest == nodes.size()) continue;
      if (best <= kill) { consumed[a] = true; continue; }
      if (best > radius) continue;
      sums[nearest] = add(sums[nearest], unit(sub(attractor, nodes[nearest])));
      ++counts[nearest];
    }
    const auto previous_size = nodes.size();
    for (std::size_t i = 0; i < previous_size && nodes.size() < cap && !s.exhausted; ++i) {
      if (!counts[i]) continue;
      const auto origin = nodes[i];
      const double rate = s.field("growth.rate", p.rate, origin, i, 0, 1);
      const double step_size = s.field("growth.step_size", p.step_size, origin, i, 0, 10000) * rate;
      if (step_size < 1e-6) continue;
      const double bias = s.field("growth.tropism", p.tropism, origin, i, 0, 10);
      const double angle = s.field("growth.tropism_angle", p.tropism_angle, origin, i, -360, 360) * radians;
      const auto heading = unit(add(mul(sums[i], 1.0 / counts[i]), mul(direction(angle), bias)));
      if (length(heading) < 1e-9) continue;
      const auto next = add(origin, mul(heading, step_size));
      bool duplicate = false;
      grid.visit(next, step_size * 0.1, s, [&](std::size_t j) {
        duplicate |= length(sub(next, nodes[j])) < step_size * 0.1;
      });
      if (duplicate || !finite(next)) continue;
      if (!s.edge(origin, next)) continue;
      grid.insert(next, nodes.size()); nodes.push_back(next);
    }
    if (nodes.size() == previous_size) break;
  }
}

void aggregate(State& s, const std::vector<Point>& points) {
  const auto& p = s.settings;
  const auto cap = static_cast<std::size_t>(p.node_limit);
  std::vector<Point> nodes(points.begin(), points.begin() + std::min(points.size(), cap));
  const double contact = p.particle_radius * 2;
  Grid grid{contact};
  Point center{};
  for (std::size_t i = 0; i < nodes.size(); ++i) { grid.insert(nodes[i], i); center = add(center, nodes[i]); }
  center = mul(center, 1.0 / nodes.size());
  double extent = contact;
  for (const auto point : nodes) extent = std::max(extent, length(sub(point, center)));
  for (std::size_t walker = 0; walker < p.iterations && nodes.size() < cap && !s.exhausted; ++walker) {
    const double launch = extent + std::max(p.launch_margin, contact);
    auto position = add(center, mul(direction(s.random.next() * 2 * std::numbers::pi), launch));
    for (std::size_t step = 0; step < p.walk_steps && !s.exhausted; ++step) {
      if (!s.tick()) break;
      std::size_t nearest = nodes.size();
      double best = contact;
      grid.visit(position, contact, s, [&](std::size_t i) {
        const auto d = length(sub(position, nodes[i]));
        if (d < best || (d == best && i < nearest)) { best = d; nearest = i; }
      });
      if (nearest != nodes.size()) {
        const double chance = s.field("growth.stickiness", p.stickiness, position, walker, 0, 1) *
            s.field("growth.rate", p.rate, position, walker, 0, 1);
        if (s.random.next() < chance) {
          auto normal = unit(sub(position, nodes[nearest]));
          if (length(normal) < 1e-9) normal = direction(s.random.next() * 2 * std::numbers::pi);
          const auto next = add(nodes[nearest], mul(normal, contact));
          if (!s.edge(nodes[nearest], next)) break;
          grid.insert(next, nodes.size()); nodes.push_back(next);
          extent = std::max(extent, length(sub(next, center)));
          break;
        }
      }
      // A step cannot tunnel through a seed particle.
      const double stride = std::min(contact * 0.5,
          s.field("growth.step_size", p.step_size, position, walker, 0, 10000));
      position = add(position, mul(direction(s.random.next() * 2 * std::numbers::pi), stride));
      if (length(sub(position, center)) > launch * 2) break;
    }
  }
}

} // namespace vecto::geometry::growth
