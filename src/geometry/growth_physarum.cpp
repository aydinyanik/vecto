#include "growth_internal.hpp"

#include <deque>

namespace vecto::geometry::growth {

void physarum(State& s, const std::vector<Point>& points) {
  const auto& p = s.settings;
  Point low = points.front(), high = low;
  for (const auto point : points) {
    low.x = std::min(low.x, point.x); low.y = std::min(low.y, point.y);
    high.x = std::max(high.x, point.x); high.y = std::max(high.y, point.y);
  }
  low = sub(low, {p.padding, p.padding}); high = add(high, {p.padding, p.padding});
  // Bound the trail lattice independently of document dimensions. No GPU readback.
  const double cell = std::max({p.cell_size, (high.x - low.x) / 255, (high.y - low.y) / 255});
  if (cell > p.cell_size * 1.001) s.warn("Physarum trail grid capped at 256 × 256 cells; effective Cell Size increased");
  const auto width = static_cast<std::size_t>(std::ceil((high.x - low.x) / cell)) + 1;
  const auto height = static_cast<std::size_t>(std::ceil((high.y - low.y) / cell)) + 1;
  std::vector<double> trail(width * height), next(trail.size());
  const auto index = [&](Point point) {
    const auto x = static_cast<std::size_t>(std::clamp((point.x - low.x) / cell, 0.0, double(width - 1)));
    const auto y = static_cast<std::size_t>(std::clamp((point.y - low.y) / cell, 0.0, double(height - 1)));
    return y * width + x;
  };
  struct Agent { Point point; double angle; std::deque<Point> history; };
  const auto count = static_cast<std::size_t>(p.agent_count);
  const auto history = std::max<std::size_t>(2, std::min(static_cast<std::size_t>(p.trail_length), s.segment_limit / count + 1));
  if (history < p.trail_length) s.warn("Physarum trail history shortened to the output segment limit");
  std::vector<Agent> agents;
  for (std::size_t i = 0; i < count; ++i) {
    const auto point = points[i % points.size()];
    agents.push_back({point, s.random.next() * 2 * std::numbers::pi, {point}});
    trail[index(point)] += s.field("growth.deposit", p.deposit, point, i, 0, 100);
  }
  // Diffusion/decay fields are fixed in generator space for this replay; sample
  // once per cell, rather than rebuilding Field stacks on every time step.
  std::vector<double> decay(trail.size()), diffusion(trail.size());
  for (std::size_t y = 0; y < height; ++y) for (std::size_t x = 0; x < width; ++x) {
    const auto i = y * width + x;
    const Point location{low.x + x * cell, low.y + y * cell};
    decay[i] = s.field("growth.decay", p.decay, location, i, 0, 1);
    diffusion[i] = s.field("growth.diffusion", p.diffusion, location, i, 0, 1);
  }
  for (std::size_t step = 0; step < p.iterations && !s.exhausted; ++step) {
    for (std::size_t i = 0; i < count && !s.exhausted; ++i) {
      if (!s.tick()) break;
      auto& agent = agents[i];
      const double rate = s.field("growth.rate", p.rate, agent.point, i, 0, 1);
      if (rate == 0) continue;
      const double distance = s.field("growth.sensor_distance", p.sensor_distance, agent.point, i, 0, 10000);
      const double angle = s.field("growth.sensor_angle", p.sensor_angle, agent.point, i, 0, 180) * radians;
      const double turn = s.field("growth.turn_angle", p.turn_angle, agent.point, i, 0, 180) * radians;
      const auto sense = [&](double a) { return trail[index(add(agent.point, mul(direction(a), distance)))]; };
      const double front = sense(agent.angle), left = sense(agent.angle - angle), right = sense(agent.angle + angle);
      if (front < left || front < right) {
        if (left == right) agent.angle += s.random.next() < 0.5 ? -turn : turn;
        else agent.angle += left > right ? -turn : turn;
      }
      const double stride = s.field("growth.step_size", p.step_size, agent.point, i, 0, 10000) * rate;
      const auto moved = add(agent.point, mul(direction(agent.angle), stride));
      if (moved.x < low.x || moved.x > high.x || moved.y < low.y || moved.y > high.y) {
        agent.angle = s.random.next() * 2 * std::numbers::pi;
      } else agent.point = moved;
      const auto cell_index = index(agent.point);
      trail[cell_index] = std::min(1e6, trail[cell_index] +
          s.field("growth.deposit", p.deposit, agent.point, i, 0, 100) * rate);
      agent.history.push_back(agent.point);
      if (agent.history.size() > history) agent.history.pop_front();
    }
    for (std::size_t y = 0; y < height && !s.exhausted; ++y)
      for (std::size_t x = 0; x < width; ++x) {
        if (!s.tick()) break;
        const auto i = y * width + x;
        const double average = (trail[i] + trail[y * width + (x ? x - 1 : x)] +
            trail[y * width + std::min(x + 1, width - 1)] +
            trail[(y ? y - 1 : y) * width + x] + trail[std::min(y + 1, height - 1) * width + x]) / 5;
        next[i] = (trail[i] + (average - trail[i]) * diffusion[i]) * (1 - decay[i]);
      }
    trail.swap(next);
  }
  for (const auto& agent : agents) s.contour({{agent.history.begin(), agent.history.end()}, false});
}

} // namespace vecto::geometry::growth
