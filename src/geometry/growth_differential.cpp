#include "growth_internal.hpp"

namespace vecto::geometry::growth {

void differential(State& s, std::vector<Contour> contours) {
  const auto& p = s.settings;
  const auto cap = static_cast<std::size_t>(p.node_limit);
  std::size_t total{};
  for (auto& contour : contours) {
    if (contour.points.size() > cap - total) {
      contour.points.resize(cap - total); s.warn("Differential Growth reached Node Limit");
    }
    total += contour.points.size();
  }
  for (std::size_t step = 0; step < p.iterations && !s.exhausted; ++step) {
    std::vector<Point> all;
    Grid grid{p.repulsion_radius};
    for (const auto& contour : contours) for (auto point : contour.points) {
      grid.insert(point, all.size()); all.push_back(point);
    }
    std::size_t offset{};
    for (auto& contour : contours) {
      const auto n = contour.points.size();
      if (n < 2) { offset += n; continue; }
      std::vector<Point> moved(n);
      for (std::size_t i = 0; i < n; ++i) {
        const auto origin = contour.points[i];
        moved[i] = origin;
        if (!contour.closed && p.pin_ends && (i == 0 || i + 1 == n)) continue;
        const auto id = offset + i;
        const double radius = s.field("growth.repulsion_radius", p.repulsion_radius, origin, id);
        Point repel{};
        grid.visit(origin, radius, s, [&](std::size_t j) {
          if (j == id) return;
          const auto delta = sub(origin, all[j]); const double d = length(delta);
          if (d > 1e-9 && d < radius) repel = add(repel, mul(delta, (1 - d / radius) / d));
        });
        const auto previous = contour.points[i ? i - 1 : contour.closed ? n - 1 : 0];
        const auto next = contour.points[i + 1 < n ? i + 1 : contour.closed ? 0 : n - 1];
        const double smoothing = s.field("growth.smoothing", p.smoothing, origin, id, 0, 1);
        const double repulsion = s.field("growth.repulsion", p.repulsion, origin, id, 0, 10);
        auto force = add(mul(repel, repulsion), mul(sub(mul(add(previous, next), 0.5), origin), smoothing));
        const double maximum = s.field("growth.step_size", p.step_size, origin, id, 0, 10000);
        if (length(force) > maximum) force = mul(unit(force), maximum);
        const auto result = add(origin, mul(force, s.field("growth.rate", p.rate, origin, id, 0, 1)));
        if (finite(result)) moved[i] = result;
      }
      std::vector<Point> split;
      split.reserve(n * 2);
      for (std::size_t i = 0; i < n; ++i) {
        split.push_back(moved[i]);
        if (i + 1 == n && !contour.closed) continue;
        const auto next = moved[(i + 1) % n];
        const auto middle = mul(add(moved[i], next), 0.5);
        const double threshold = s.field("growth.split_length", p.split_length, middle, offset + i, 0.01);
        if (total < cap && length(sub(moved[i], next)) > threshold &&
            s.field("growth.rate", p.rate, middle, offset + i, 0, 1) > 0) {
          split.push_back(middle); ++total;
        }
      }
      contour.points = std::move(split); offset += n;
    }
  }
  for (const auto& contour : contours) s.contour(contour);
}

} // namespace vecto::geometry::growth
