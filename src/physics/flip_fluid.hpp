#pragma once

#include "vecto/core/physics_fluid.hpp"
#include "physics_constraint_response.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

// Numerical proof boundary, not an authored document type. All positions are
// metres, y is up, and density is kg/m². Pressure unknowns are time-integrated
// 2D pressure (kg/s); the resulting boundary impulses are kg·m/s.
namespace vecto::physics::flip {
using core::Point;

using Particle = core::PhysicsFluidParticle;
struct Body {
  Point center{}, half_extent{.4, .2}, velocity{};
  double angle{}, angular_velocity{}, mass{32}, inertia{2};
  bool enabled{true};
};
// Velocity Jacobian about the body's current COM. Bilateral rows enforce Jv=b;
// unilateral rows enforce Jv>=b with a nonnegative impulse along J^T. The proof
// adapter supplies rigid anchors/frictionless contacts against external supports.
struct ConstraintRow {
  Point linear{};
  double angular{}, target_velocity{};
  bool unilateral{};
};
inline constexpr std::size_t max_constraints = 8;
// Optional fork/join over [0, count) in disjoint contiguous ranges; each range
// writes only its own outputs, so results do not depend on the lane count.
using ParallelRanges = std::function<void(std::size_t count,
                                          const std::function<void(std::size_t, std::size_t)>&)>;
struct Settings : core::PhysicsFluidSettings {
  Point gravity{0, -9.81};
  // Liquid fed by particle systems: emitted particles are usually far smaller
  // than a cell, so cells hold their particle area and compress until packed,
  // as granular cells do, instead of freezing at one particle per cell.
  bool packing{};
  // Tank sides whose artboard wall is off, in grid order (left, right, bottom,
  // top). An open side is free surface: air lies beyond it, and liquid that
  // crosses it leaves the domain.
  std::array<bool, 4> open{};
  ParallelRanges parallel;
};
inline constexpr std::size_t max_cells = core::kFluidMaxCells;
inline constexpr std::size_t max_particles = core::kFluidMaxParticles;
inline constexpr std::size_t max_scratch_bytes = core::kFluidMaxScratchBytes;

struct Metrics {
  int iterations{}, active_cells{}, gauges{}, swept_corrections{};
  int constraint_passes{}, active_constraints{};
  double relative_residual{}, divergence{}, area{};
  Point pressure_impulse{}, wall_impulse{}, projection_balance{};
  Point constraint_impulse{};
  double constraint_torque{}, constraint_velocity_error{}, constraint_impulse_error{};
  double pressure_torque{}, wall_torque{}, projection_torque_balance{};
  double transfer_momentum_error{};
  std::size_t scratch_bytes{};
};
struct Result {
  std::vector<Particle> particles;
  std::vector<response::Motion> island_velocities, island_reactions, integration_velocities;
  Body body;
  Metrics metrics;
  std::string diagnostic;
  bool cancelled{};
  // Nothing was produced, but a shorter step can succeed: liquid would move over
  // half a cell, or the contact active set did not settle within its budget.
  bool retry_shorter{};
  [[nodiscard]] bool ok() const { return diagnostic.empty() && !cancelled; }
};

// A single bounded, transactional substep. The returned body pose is a predictor;
// the adapter commits the solved pressure and support impulses and advances Box2D
// exactly once. Rows describe one rigid body against prescribed supports, not a
// dynamic constraint island, compliant joint, friction or soft-body response.
[[nodiscard]] Result step(const Settings&, const std::vector<Particle>&,
                          const Body&, double dt, std::span<const ConstraintRow> = {}, std::stop_token = {});
// The supplied island already includes its external-force prediction. Only the
// driven body is a wet boundary in this proof. Other members must be enclosed
// by that boundary or dry. Native joint reactions are predictions, not another
// impulse to commit on top of the native joint solver's own reaction.
[[nodiscard]] Result step_coupled(const Settings&, const std::vector<Particle>&,
                                  const Body&, double dt, const response::Island&, std::stop_token = {});
[[nodiscard]] bool inside_body(Point, const Body&, double margin = 0);
[[nodiscard]] bool valid_input(const Settings&, const std::vector<Particle>&, const Body&, double dt);
} // namespace vecto::physics::flip
