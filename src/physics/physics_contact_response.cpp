#include "physics_constraint_response.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::physics::response {
bool relax_contact(const Island& island, Motion pressure, std::span<const Motion> integration,
                   std::vector<Motion>& velocities, std::vector<Motion>& reactions,
                   std::size_t& scratch_bytes, std::string& diagnostic) {
  if (!valid(island, diagnostic)) return false;
  if (!island.contact_relaxation || integration.size() != 2) {
    diagnostic = "Incomplete single-contact relaxation state"; return false;
  }
  const auto& contact = *island.contact_relaxation;
  // Match the locked native contact's float separation arithmetic. Its anchors
  // stay fixed in J; only this geometric bias rotates them after integration.
  struct Vector { float x, y; };
  const auto vec = [](Point p) { return Vector{float(p.x), float(p.y)}; };
  const auto dot = [](Vector a, Vector b) { return a.x * b.x + a.y * b.y; };
  const auto sub = [](Vector a, Vector b) { return Vector{a.x - b.x, a.y - b.y}; };
  const auto add = [](Vector a, Vector b) { return Vector{a.x + b.x, a.y + b.y}; };
  const float dt = float(contact.dt);
  const auto rotate = [&](Point p, double angular) {
    const float turn = dt * float(angular), scale = 1 / std::sqrt(1 + turn * turn);
    const float c = scale, s = turn * scale;
    return Vector{c * float(p.x) - s * float(p.y), s * float(p.x) + c * float(p.y)};
  };
  std::array<Vector, 2> displacement;
  for (int k = 0; k < 2; ++k) {
    const auto& v = integration[k];
    if (!std::isfinite(v.linear.x) || !std::isfinite(v.linear.y) || !std::isfinite(v.angular) ||
        std::abs(dt * v.angular) > .25 || std::hypot(v.linear.x, v.linear.y) * dt > 1) {
      diagnostic = "Single-contact integration exceeds the bounded response interval"; return false;
    }
    displacement[k] = {dt * float(v.linear.x), dt * float(v.linear.y)};
  }
  const auto normal = vec(contact.normal);
  const float base = float(contact.separation) - dot(sub(vec(contact.anchors[1]), vec(contact.anchors[0])), normal);
  const auto delta = add(sub(displacement[1], displacement[0]),
      sub(rotate(contact.anchors[1], integration[1].angular), rotate(contact.anchors[0], integration[0].angular)));
  const float separation = base + dot(delta, normal);
  Island relaxed; relaxed.bodies = island.bodies; relaxed.rows = island.rows; relaxed.driven_body = island.driven_body;
  auto& row = relaxed.rows.front();
  row.target = -std::max(0.f, separation) / dt;
  row.compliance = 0;
  auto free = relaxed.bodies;
  auto& driven = free[island.driven_body];
  driven.velocity.linear.x += driven.inverse_mass * pressure.linear.x;
  driven.velocity.linear.y += driven.inverse_mass * pressure.linear.y;
  driven.velocity.angular += driven.inverse_inertia * pressure.angular;
  const std::array<Motion, 2> free_velocity{free[0].velocity, free[1].velocity};
  const std::array<std::uint8_t, 1> active{std::uint8_t(rate(row, free_velocity) < row.target)};
  Response response;
  if (!response.prepare(relaxed, active, diagnostic)) return false;
  velocities = response.velocities(pressure);
  reactions = response.reactions(response.impulses(pressure));
  scratch_bytes += response.scratch_bytes() + relaxed.rows.capacity() * sizeof(Row) +
      (relaxed.bodies.capacity() + free.capacity()) * sizeof(Body);
  return true;
}
} // namespace vecto::physics::response
