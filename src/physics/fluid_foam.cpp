#include "fluid_foam.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::physics::flip {
void advance_foam(const core::PhysicsFluidSettings& s, std::vector<core::PhysicsFluidParticle>& particles, double dt) {
  if (!s.record_data || particles.empty() || !(dt > 0) || s.columns < 1 || s.rows < 1 || !(s.cell_size > 0)) return;
  // Every particle ages and low-passes its display velocity; a new particle
  // starts from its own velocity. Sand never foams.
  const double follow = s.data_time_smoothing > 0 ? 1 - std::exp(-dt / s.data_time_smoothing) : 1;
  for (auto& p : particles) {
    const double rate = p.age > 0 ? follow : 1;
    p.display_velocity = {p.display_velocity.x + (p.velocity.x - p.display_velocity.x) * rate,
                          p.display_velocity.y + (p.velocity.y - p.display_velocity.y) * rate};
    p.age += dt;
  }
  if (s.material == core::PhysicsFluidMaterial::granular) return;
  const auto columns = std::size_t(s.columns), rows = std::size_t(s.rows);
  const double h = s.cell_size;
  // Per-cell fill fraction and mean velocity: a cell holding its full share of
  // liquid has fill 1, the interior of a resting pool.
  std::vector<double> fill(columns * rows), mass(columns * rows), vx(columns * rows), vy(columns * rows);
  const auto cell_of = [&](core::Point p) {
    const auto x = std::size_t(std::clamp(std::floor(p.x / h), 0., double(columns - 1)));
    const auto y = std::size_t(std::clamp(std::floor(p.y / h), 0., double(rows - 1)));
    return std::pair{x, y};
  };
  for (const auto& p : particles) {
    const auto [x, y] = cell_of(p.position);
    const auto c = y * columns + x;
    fill[c] += p.area / (h * h); mass[c] += p.area;
    vx[c] += p.area * p.velocity.x; vy[c] += p.area * p.velocity.y;
  }
  const double speed_scale = std::max(s.foam_speed, 1e-6);
  const double decay = std::exp(-dt / std::max(s.foam_lifetime, 1e-6));
  for (auto& p : particles) {
    const auto [x, y] = cell_of(p.position);
    // Surface proximity: the emptiest neighbouring cell inside the tank. Tank
    // walls bound the liquid without exposing a surface.
    double emptiest = 1;
    for (std::size_t j = y ? y - 1 : 0; j <= std::min(y + 1, rows - 1); ++j)
      for (std::size_t i = x ? x - 1 : 0; i <= std::min(x + 1, columns - 1); ++i)
        emptiest = std::min(emptiest, fill[j * columns + i]);
    const double surface = 1 - std::clamp(emptiest / .6, 0., 1.);
    const auto c = y * columns + x;
    const double rx = p.velocity.x - vx[c] / mass[c], ry = p.velocity.y - vy[c] / mass[c];
    const double speed = std::hypot(p.velocity.x, p.velocity.y), shear = std::hypot(rx, ry);
    const double fast = std::clamp((speed - speed_scale) / speed_scale, 0., 1.);
    const double churn = std::clamp((shear - .15 * speed_scale) / (.35 * speed_scale), 0., 1.);
    const double source = std::max(fast * (.35 + .65 * surface), churn * (.5 + .5 * surface));
    p.foam = std::max(p.foam * decay, source);
  }
}
} // namespace vecto::physics::flip
