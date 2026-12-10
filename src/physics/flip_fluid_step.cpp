#include "flip_fluid_internal.hpp"
#include <algorithm>

namespace vecto::physics::flip {
namespace {
bool finite(Point p) { return std::isfinite(p.x) && std::isfinite(p.y); }
bool cfl(Point velocity, const Settings& s, double dt) {
  return finite(velocity) && length(velocity) * dt <= s.cell_size * .5;
}
bool body_cfl(const Body& b, const Settings& s, double dt) {
  if (!b.enabled) return true;
  const double travel = (length(b.velocity) + std::abs(b.angular_velocity) * length(b.half_extent)) * dt;
  return std::isfinite(travel) && travel <= s.cell_size * .5 && std::abs(b.angular_velocity) * dt <= .25;
}
bool valid(const Settings& s, const std::vector<Particle>& particles, const Body& b, double dt) {
  if (s.columns < 2 || s.rows < 2 || static_cast<std::size_t>(s.columns) * s.rows > max_cells ||
      particles.empty() || particles.size() > max_particles ||
      !(s.cell_size > 0 && s.cell_size <= 10) || !(s.density > 0 && s.density <= 1e6) ||
      !(s.flip_ratio >= 0 && s.flip_ratio <= 1) || !finite(s.gravity) ||
       s.pressure_iterations < 1 || s.pressure_iterations > 512 ||
       s.constraint_iterations < 1 || s.constraint_iterations > 32 ||
      !(s.pressure_tolerance >= 1e-12 && s.pressure_tolerance <= 1e-4) || !(dt > 0 && dt <= response::max_step_seconds) ||
      !finite(b.center) || !finite(b.velocity) || !finite(b.half_extent) ||
      !(b.mass > 0 && b.mass <= 1e9) || !(b.inertia > 0 && b.inertia <= 1e9) ||
      !(b.half_extent.x > 0 && b.half_extent.y > 0) || !std::isfinite(b.angle) || !std::isfinite(b.angular_velocity)) return false;
  for (const auto& p : particles) {
    if (!finite(p.position) || !finite(p.velocity) || !(p.area > 0 && p.area <= 1e6) ||
        p.position.x <= 0 || p.position.y <= 0 || p.position.x >= s.columns * s.cell_size ||
        p.position.y >= s.rows * s.cell_size || inside_body(p.position, b, -1e-8)) return false;
  }
  return true;
}
bool clear_of_walls(const Body& b, const Settings& s) {
  if (!b.enabled) return true;
  const double c = std::abs(std::cos(b.angle)), v = std::abs(std::sin(b.angle));
  const Point extent{c * b.half_extent.x + v * b.half_extent.y, v * b.half_extent.x + c * b.half_extent.y};
  return b.center.x > extent.x && b.center.y > extent.y &&
      b.center.x + extent.x < s.columns * s.cell_size && b.center.y + extent.y < s.rows * s.cell_size;
}
Point sweep(Point start, Point end, const Body& before, const Body& after, double epsilon, bool& corrected) {
  if (!before.enabled) return end;
  // Bound the rotating local trajectory's deviation from its endpoint chord by
  // max|r''(t)| / 8, t in [0,1]. Inflate the box by that conservative envelope.
  const double turn = std::abs(after.angle - before.angle);
  const double radius = std::max(length(sub(start, before.center)), length(sub(end, after.center)));
  const double relative_travel = length(sub(sub(end, start), sub(after.center, before.center)));
  const double envelope = (turn * turn * radius + 2 * turn * relative_travel) / 8;
  const Point a = rotate(sub(start, before.center), -before.angle);
  Point b = rotate(sub(end, after.center), -after.angle);
  double first{}, last{};
  const Point extent = add(after.half_extent, {epsilon + envelope, epsilon + envelope});
  if (clip_segment(a, b, mul(extent, -1), extent, first, last)) {
    const Point hit = add(a, mul(sub(b, a), std::max(0.0, first - 1e-7)));
    const double dx = std::abs(std::abs(hit.x) - extent.x), dy = std::abs(std::abs(hit.y) - extent.y);
    if (dx < dy) b.x = std::copysign(extent.x + epsilon, hit.x);
    else b.y = std::copysign(extent.y + epsilon, hit.y);
    corrected = true;
  }
  if (std::abs(b.x) < extent.x && std::abs(b.y) < extent.y) {
    if (extent.x - std::abs(b.x) < extent.y - std::abs(b.y)) b.x = std::copysign(extent.x + epsilon, b.x);
    else b.y = std::copysign(extent.y + epsilon, b.y);
    corrected = true;
  }
  return add(after.center, rotate(b, after.angle));
}
Result advance(const Settings& s, const std::vector<Particle>& particles, const Body& body, double dt,
               const response::Island& island, std::stop_token stop) {
  Result out;
  if (stop.stop_requested()) { out.cancelled = true; return out; }
  if (!valid(s, particles, body, dt)) { out.diagnostic = "Invalid or over-budget FLIP proof input"; return out; }
  if (!response::valid(island, out.diagnostic)) return out;
  const auto& driven = island.bodies[island.driven_body];
  if (body.enabled && (std::abs(driven.inverse_mass * body.mass - 1) > 1e-12 ||
      std::abs(driven.inverse_inertia * body.inertia - 1) > 1e-12)) {
    out.diagnostic = "FLIP wet-body mass differs from the captured island"; return out;
  }
  if (!clear_of_walls(body, s)) { out.diagnostic = "Box/tank intersection is outside this proof's boundary model"; return out; }
  const auto reject_cfl = [&]() {
    out.diagnostic = "FLIP CFL budget exhausted (half cell / 0.25 rad); subdivide without advancing the world";
    out.particles.clear(); return out;
  };
  Body forced = body;
  forced.velocity = driven.velocity.linear; forced.angular_velocity = driven.velocity.angular;
  if (!body_cfl(body, s, dt) || !body_cfl(forced, s, dt)) return reject_cfl();
  for (const auto& p : particles) {
    if (!cfl(p.velocity, s, dt) || !cfl(add(p.velocity, mul(s.gravity, dt)), s, dt)) return reject_cfl();
  }
  Grid grid{s, body, {}, {}, {}};
  GridStorageLease lease(grid);
  if (!prepare(grid, particles, out, stop)) return out;
  for (auto& f : grid.faces) if (f.mass > 0) f.velocity += (f.axis ? s.gravity.y : s.gravity.x) * dt;
  if (!project(grid, out, island, stop)) return out;
  if (!body_cfl(grid.body, s, dt)) return reject_cfl();
  for (const auto& f : grid.faces) {
    if (!std::isfinite(f.velocity) || std::abs(f.velocity) * dt > s.cell_size * .5) return reject_cfl();
  }
  prepare_transport(grid);
  out.body = grid.body;
  out.body.center = add(body.center, mul(out.body.velocity, dt));
  const double turn = out.body.angular_velocity * dt;
  out.body.angle += island.normalized_euler_rotation ? std::atan(turn) : turn;
  const auto final_velocity = out.island_velocities[island.driven_body];
  out.body.velocity = final_velocity.linear; out.body.angular_velocity = final_velocity.angular;
  if (!body_cfl(out.body, s, dt)) return reject_cfl();
  if (!clear_of_walls(out.body, s)) { out.diagnostic = "Projected box left resolved tank bounds"; return out; }
  out.particles.reserve(particles.size());
  Point before_momentum{}, after_momentum{};
  double total_mass = 0;
  const double epsilon = s.cell_size * 1e-5;
  for (std::size_t i = 0; i < particles.size(); ++i) {
    if (stop.stop_requested()) { out.cancelled = true; out.particles.clear(); return out; }
    auto p = particles[i];
    const Point pic = sample(grid, grid.stencils[i], false);
    const Point flip = add(p.velocity, sample(grid, grid.stencils[i], true));
    const double mass = p.area * s.density;
    total_mass += mass; before_momentum = add(before_momentum, mul(p.velocity, mass));
    p.velocity = add(mul(flip, s.flip_ratio), mul(pic, 1 - s.flip_ratio));
    after_momentum = add(after_momentum, mul(p.velocity, mass));
    if (!cfl(pic, s, dt) || !cfl(p.velocity, s, dt)) return reject_cfl();
    bool corrected = false;
    const Point initial_motion = transport_velocity(grid, p.position);
    if (!cfl(initial_motion, s, dt)) return reject_cfl();
    const Point middle = add(p.position, mul(initial_motion, .5 * dt));
    const Point motion = transport_velocity(grid, middle);
    if (!cfl(motion, s, dt)) return reject_cfl();
    p.position = sweep(p.position, add(p.position, mul(motion, dt)), body, out.body, epsilon, corrected);
    const Point unclamped = p.position;
    p.position = clamp_to_tank(s, p.position, epsilon);
    if (corrected || p.position != unclamped) ++out.metrics.swept_corrections;
    out.particles.push_back(p);
  }
  const Point impulse = sub(sub(after_momentum, before_momentum), mul(s.gravity, total_mass * dt));
  out.metrics.transfer_momentum_error = length(add(add(impulse, out.metrics.pressure_impulse), out.metrics.wall_impulse));
  return out;
}
} // namespace

bool valid_input(const Settings& s, const std::vector<Particle>& particles, const Body& body, double dt) {
  return valid(s, particles, body, dt) && clear_of_walls(body, s);
}

Result step(const Settings& s, const std::vector<Particle>& particles, const Body& body, double dt,
            std::span<const ConstraintRow> constraints, std::stop_token stop) {
  if (constraints.size() > max_constraints) { Result out; out.diagnostic = "FLIP constraint row budget exhausted"; return out; }
  response::Island island;
  island.bodies.push_back({body.enabled ? 1 / body.mass : 0, body.enabled ? 1 / body.inertia : 0,
      {body.enabled ? add(body.velocity, mul(s.gravity, dt)) : Point{}, body.enabled ? body.angular_velocity : 0}});
  for (const auto& constraint : constraints) {
    response::Row row; row.bodies[0] = 0; row.jacobian[0] = {constraint.linear, constraint.angular};
    row.target = constraint.target_velocity; row.unilateral = constraint.unilateral;
    island.rows.push_back(row);
  }
  return advance(s, particles, body, dt, island, stop);
}

Result step_coupled(const Settings& s, const std::vector<Particle>& particles, const Body& body, double dt,
                    const response::Island& island, std::stop_token stop) {
  return advance(s, particles, body, dt, island, stop);
}
} // namespace vecto::physics::flip
