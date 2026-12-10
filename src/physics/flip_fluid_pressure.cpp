#include "flip_fluid_internal.hpp"
#include <algorithm>
#include <numeric>
#include <limits>
#include <sstream>

namespace vecto::physics::flip {
namespace {
constexpr std::array<double, 4> signs{-1, 1, -1, 1};
double inner(const std::vector<double>& a, const std::vector<double>& b) {
  return std::inner_product(a.begin(), a.end(), b.begin(), 0.0);
}
double pressure(const std::vector<double>& p, int index) { return index < 0 ? 0 : p[index]; }
Wrench transpose_body(const Grid& grid, const std::vector<double>& p) {
  Wrench force;
  for (std::size_t i = 0; i < p.size(); ++i) {
    force.linear = add(force.linear, mul(grid.cells[i].body.linear, p[i]));
    force.angular += grid.cells[i].body.angular * p[i];
  }
  return force;
}
void multiply(const Grid& grid, const RigidResponse& rigid, const std::vector<double>& p, std::vector<double>& out) {
  std::fill(out.begin(), out.end(), 0);
  // Schur complement J M^-1 J^T. The rigid low-rank term resolves added mass
  // WITHIN this pressure solve; PCG never writes to or advances the live body.
  const auto response = rigid.apply(transpose_body(grid, p));
  for (const auto& f : grid.faces) {
    if (f.mass <= 0 || f.open <= 1e-12) continue;
    const double v = f.open * f.open / f.mass * (pressure(p, f.negative) - pressure(p, f.positive));
    if (f.negative >= 0) out[f.negative] += v;
    if (f.positive >= 0) out[f.positive] -= v;
  }
  for (std::size_t i = 0; i < p.size(); ++i) {
    const auto& c = grid.cells[i];
    out[i] += dot(c.body.linear, response.linear) + c.body.angular * response.angular;
    if (!c.active || c.gauge) out[i] = 0;
  }
}
std::vector<double> divergence(const Grid& grid) {
  std::vector<double> out(grid.cells.size());
  for (std::size_t i = 0; i < out.size(); ++i) {
    const auto& cell = grid.cells[i];
    if (!cell.active) continue;
    out[i] = dot(cell.body.linear, grid.body.velocity) + cell.body.angular * grid.body.angular_velocity;
    for (int k = 0; k < 4; ++k) {
      const auto& f = grid.faces[cell.faces[k]];
      out[i] += signs[k] * f.open * f.velocity;
    }
  }
  return out;
}
double divergence_roundoff(const Grid& grid) {
  double norm{};
  for (const auto& cell : grid.cells) {
    if (!cell.active) continue;
    double flux = std::abs(cell.body.linear.x * grid.body.velocity.x) +
        std::abs(cell.body.linear.y * grid.body.velocity.y) +
        std::abs(cell.body.angular * grid.body.angular_velocity);
    for (const auto id : cell.faces) flux += std::abs(grid.faces[id].open * grid.faces[id].velocity);
    norm = std::hypot(norm, flux);
  }
  // Uniform free fall is divergence-free up to cancellation of face fluxes.
  // A relative residual against that near-zero input must not reject the frame.
  return 64 * std::numeric_limits<double>::epsilon() * norm;
}
} // namespace
bool project_fixed(Grid& grid, const RigidResponse& rigid, Result& result, std::stop_token stop) {
  auto rhs = divergence(grid);
  const double original_norm = std::sqrt(inner(rhs, rhs));
  if (!std::isfinite(original_norm)) { result.diagnostic = "Non-finite pressure input"; return false; }
  std::vector<double> p(rhs.size()), r = rhs, z(rhs.size()), direction(rhs.size()), product(rhs.size()), diagonal(rhs.size());
  for (std::size_t i = 0; i < rhs.size(); ++i) {
    const auto& c = grid.cells[i];
    if (!c.active || c.gauge) { r[i] = 0; diagonal[i] = 1; continue; }
    const auto response = rigid.apply(c.body);
    diagonal[i] = dot(c.body.linear, response.linear) + c.body.angular * response.angular;
    for (const auto id : c.faces) {
      const auto& f = grid.faces[id];
      if (f.mass > 0) diagonal[i] += f.open * f.open / f.mass;
    }
    if (!(diagonal[i] > 0) || !std::isfinite(diagonal[i])) {
      result.diagnostic = "Unresolved isolated liquid cell"; return false;
    }
    z[i] = r[i] / diagonal[i];
  }
  direction = z;
  double rz = inner(r, z);
  const double roundoff = divergence_roundoff(grid);
  const double tolerance = std::max(grid.settings.pressure_tolerance * std::max(original_norm, 1e-12), roundoff);
  double residual_norm = std::sqrt(inner(r, r));
  while (residual_norm > tolerance && result.metrics.iterations < grid.settings.pressure_iterations) {
    if (stop.stop_requested()) { result.cancelled = true; return false; }
    multiply(grid, rigid, direction, product);
    const double denominator = inner(direction, product);
    if (!(denominator > 0) || !std::isfinite(denominator)) {
      result.diagnostic = "Pressure system lost positive definiteness"; return false;
    }
    const double alpha = rz / denominator;
    for (std::size_t i = 0; i < p.size(); ++i) {
      p[i] += alpha * direction[i]; r[i] -= alpha * product[i]; z[i] = r[i] / diagonal[i];
    }
    const double next_rz = inner(r, z), beta = next_rz / rz;
    for (std::size_t i = 0; i < p.size(); ++i) direction[i] = z[i] + beta * direction[i];
    rz = next_rz; ++result.metrics.iterations;
    residual_norm = std::sqrt(inner(r, r));
  }
  if (!std::isfinite(residual_norm) || residual_norm > tolerance) {
    result.diagnostic = "FLIP pressure iteration budget exhausted"; return false;
  }
  auto reaction = transpose_body(grid, p);
  reaction.linear = mul(reaction.linear, -1); reaction.angular *= -1;
  result.metrics.pressure_impulse = reaction.linear; result.metrics.pressure_torque = reaction.angular;
  const auto motion = rigid.apply(reaction);
  grid.body.velocity = add(grid.body.velocity, motion.linear);
  grid.body.angular_velocity += motion.angular;
  Point balance = reaction.linear;
  double moment = cross(grid.body.center, reaction.linear) + reaction.angular;
  for (auto& f : grid.faces) {
    if (f.mass <= 0) continue;
    const double impulse = -f.open * (pressure(p, f.negative) - pressure(p, f.positive));
    f.velocity += impulse / f.mass;
    const Point vector = f.axis ? Point{0, impulse} : Point{impulse, 0};
    balance = add(balance, vector); moment += cross(f.center, vector);
  }
  for (std::size_t i = 0; i < p.size(); ++i) {
    result.metrics.wall_impulse = sub(result.metrics.wall_impulse, mul(grid.cells[i].wall.linear, p[i]));
    result.metrics.wall_torque -= grid.cells[i].wall.angular * p[i];
  }
  result.metrics.projection_balance = add(balance, result.metrics.wall_impulse);
  result.metrics.projection_torque_balance = moment + result.metrics.wall_torque;
  const auto residual = divergence(grid); // Includes removed gauge equations.
  result.metrics.divergence = std::sqrt(inner(residual, residual));
  const double scale = std::max({original_norm, 1e-12,
      std::max(roundoff, divergence_roundoff(grid)) / grid.settings.pressure_tolerance});
  result.metrics.relative_residual = result.metrics.divergence / scale;
  if (!std::isfinite(result.metrics.relative_residual) || result.metrics.relative_residual > grid.settings.pressure_tolerance * 20) {
    std::ostringstream detail;
    detail << "Coupled boundary continuity did not converge (input " << original_norm
           << ", residual " << result.metrics.divergence << ')';
    result.diagnostic = detail.str(); return false;
  }
  return true;
}
} // namespace vecto::physics::flip
