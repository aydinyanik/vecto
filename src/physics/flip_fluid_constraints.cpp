#include "flip_fluid_internal.hpp"
#include <algorithm>

namespace vecto::physics::flip {
bool project(Grid& grid, Result& out, const response::Island& island, std::stop_token stop) {
  constexpr double velocity_tolerance = 1e-8, impulse_tolerance = 1e-8;
  std::vector<double> velocities; velocities.reserve(grid.faces.size());
  for (const auto& face : grid.faces) velocities.push_back(face.velocity);
  std::vector<response::Motion> forced;
  for (const auto& body : island.bodies) forced.push_back(body.velocity);
  std::vector<std::uint8_t> active(island.rows.size());
  for (std::size_t i = 0; i < island.rows.size(); ++i)
    active[i] = !island.rows[i].unilateral || response::rate(island.rows[i], forced) <= island.rows[i].target + velocity_tolerance;
  const auto grid_bytes = out.metrics.scratch_bytes;
  for (int pass = 0; pass < grid.settings.constraint_iterations; ++pass) {
    if (stop.stop_requested()) { out.cancelled = true; return false; }
    ++out.metrics.constraint_passes;
    RigidResponse response; response.driven = island.driven_body;
    if (!response.island.prepare(island, active, out.diagnostic)) return false;
    const auto coupled_bytes = response.island.scratch_bytes() + (island.rows.capacity() + island.relaxed_rows.capacity()) * sizeof(response::Row) +
        island.bodies.capacity() * sizeof(response::Body) + 5 * island.bodies.size() * sizeof(response::Motion) +
        active.size() * (sizeof(std::uint8_t) + sizeof(double));
    out.metrics.scratch_bytes = std::max(out.metrics.scratch_bytes, grid_bytes + coupled_bytes);
    if (out.metrics.scratch_bytes > max_scratch_bytes) { out.diagnostic = "FLIP coupled scratch budget exhausted"; return false; }
    const auto base = response.island.velocities({})[island.driven_body];
    grid.body.velocity = base.linear; grid.body.angular_velocity = base.angular;
    for (std::size_t i = 0; i < velocities.size(); ++i) grid.faces[i].velocity = velocities[i];
    out.metrics.wall_impulse = {}; out.metrics.wall_torque = 0;
    set_gauges(grid, response, out.metrics);
    if (!project_fixed(grid, response, out, stop)) return false;
    const Wrench pressure{out.metrics.pressure_impulse, out.metrics.pressure_torque};
    const auto impulses = response.island.impulses(pressure);
    const auto motions = response.island.velocities(pressure);
    std::size_t change = island.rows.size(); double worst = impulse_tolerance;
    for (std::size_t i = 0; i < island.rows.size(); ++i) {
      if (island.rows[i].unilateral && active[i] && -impulses[i] > worst) { worst = -impulses[i]; change = i; }
    }
    if (change < island.rows.size()) { active[change] = false; continue; }
    worst = velocity_tolerance;
    for (std::size_t i = 0; i < island.rows.size(); ++i) {
      const double closing = island.rows[i].target - response::rate(island.rows[i], motions);
      if (island.rows[i].unilateral && !active[i] && closing > worst) { worst = closing; change = i; }
    }
    if (change < island.rows.size()) { active[change] = true; continue; }
    for (std::size_t i = 0; i < island.rows.size(); ++i) {
      const auto& row = island.rows[i];
      const double error = response::rate(row, motions) + row.compliance * impulses[i] - row.target;
      out.metrics.constraint_velocity_error = std::max(out.metrics.constraint_velocity_error,
          active[i] ? std::abs(error) : std::max(0.0, -error));
      if (row.unilateral)
        out.metrics.constraint_impulse_error = std::max(out.metrics.constraint_impulse_error, std::max(0.0, -impulses[i]));
      if (active[i]) ++out.metrics.active_constraints;
    }
    if (out.metrics.constraint_velocity_error > velocity_tolerance ||
        out.metrics.constraint_impulse_error > impulse_tolerance) {
      out.diagnostic = "Coupled island constraints did not converge"; return false;
    }
    out.integration_velocities = motions;
    out.island_velocities = motions;
    out.island_reactions = response.island.reactions(impulses);
    if (island.point_relaxation) {
      if (!response::relax_point_joint(island, motions, out.island_velocities, out.island_reactions,
                                      out.metrics.scratch_bytes, out.diagnostic)) return false;
      if (out.metrics.scratch_bytes > max_scratch_bytes) { out.diagnostic = "FLIP relaxation scratch budget exhausted"; return false; }
    }
    if (island.contact_relaxation) {
      if (!response::relax_contact(island, pressure, motions, out.island_velocities, out.island_reactions,
                                  out.metrics.scratch_bytes, out.diagnostic)) return false;
      if (out.metrics.scratch_bytes > max_scratch_bytes) { out.diagnostic = "FLIP relaxation scratch budget exhausted"; return false; }
    }
    if (!island.relaxed_rows.empty()) {
      response::Island relaxed;
      relaxed.bodies = island.bodies; relaxed.rows = island.relaxed_rows; relaxed.driven_body = island.driven_body;
      response::Response final_response;
      const std::vector<std::uint8_t> bilateral(relaxed.rows.size(), 1);
      if (!final_response.prepare(relaxed, bilateral, out.diagnostic)) return false;
      out.metrics.scratch_bytes += final_response.scratch_bytes() + relaxed.rows.capacity() * sizeof(response::Row) +
          relaxed.bodies.capacity() * sizeof(response::Body);
      if (out.metrics.scratch_bytes > max_scratch_bytes) { out.diagnostic = "FLIP relaxation scratch budget exhausted"; return false; }
      out.island_velocities = final_response.velocities(pressure);
      out.island_reactions = final_response.reactions(final_response.impulses(pressure));
    }
    out.metrics.constraint_impulse = out.island_reactions[island.driven_body].linear;
    out.metrics.constraint_torque = out.island_reactions[island.driven_body].angular;
    return true;
  }
  out.diagnostic = "FLIP constraint active-set budget exhausted"; return false;
}
} // namespace vecto::physics::flip
