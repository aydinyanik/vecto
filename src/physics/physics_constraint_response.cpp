#include "physics_constraint_response.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace vecto::physics::response {
namespace {
std::array<double, 3> components(Motion v) { return {v.linear.x, v.linear.y, v.angular}; }
Motion motion(std::span<const double> v) { return {{v[0], v[1]}, v[2]}; }
double inner(std::span<const double> a, std::span<const double> b) {
  return std::inner_product(a.begin(), a.end(), b.begin(), 0.0);
}
void accumulate(Motion& a, Motion b, double scale) {
  a.linear.x += b.linear.x * scale; a.linear.y += b.linear.y * scale; a.angular += b.angular * scale;
}
bool finite(Motion v) {
  return std::isfinite(v.linear.x) && std::isfinite(v.linear.y) && std::isfinite(v.angular);
}
} // namespace

double rate(const Row& row, std::span<const Motion> velocity) {
  double result = 0;
  for (int k = 0; k < 2; ++k) if (row.bodies[k] != no_body) {
    const auto a = components(row.jacobian[k]), b = components(velocity[row.bodies[k]]);
    result += inner(a, b);
  }
  return result;
}

bool valid(const Island& island, std::string& diagnostic) {
  if (island.bodies.empty() || island.bodies.size() > max_bodies || island.rows.size() > max_rows || island.relaxed_rows.size() > max_rows ||
      island.driven_body >= island.bodies.size()) {
    diagnostic = "Constraint island body/row budget exhausted or invalid driven body"; return false;
  }
  for (const auto& body : island.bodies) if (!finite(body.velocity) ||
      !(body.inverse_mass >= 0 && body.inverse_mass <= 1e12) ||
      !(body.inverse_inertia >= 0 && body.inverse_inertia <= 1e12)) {
    diagnostic = "Invalid constraint island mass or velocity"; return false;
  }
  if (island.point_relaxation) {
    const auto& point = *island.point_relaxation;
    if (!island.relaxed_rows.empty() || island.contact_relaxation || !(point.dt > 0 && point.dt <= max_step_seconds) ||
        point.bodies[0] == point.bodies[1]) {
      diagnostic = "Invalid point-joint relaxation phase"; return false;
    }
    for (int k = 0; k < 2; ++k) if (point.bodies[k] >= island.bodies.size() ||
        !std::isfinite(point.anchors[k].x) || !std::isfinite(point.anchors[k].y) ||
        std::hypot(point.anchors[k].x, point.anchors[k].y) > 1e4) {
      diagnostic = "Invalid point-joint relaxation anchor"; return false;
    }
  }
  if (island.contact_relaxation) {
    const auto& contact = *island.contact_relaxation;
    if (!island.relaxed_rows.empty() || island.bodies.size() != 2 || island.rows.size() != 1 ||
        island.rows[0].bodies != std::array<std::size_t, 2>{0, 1} || !island.rows[0].unilateral ||
        !(contact.dt > 0 && contact.dt <= max_step_seconds) || !std::isfinite(contact.separation) ||
        std::abs(contact.separation) > 1 || !finite({contact.normal, 0}) ||
        std::abs(std::hypot(contact.normal.x, contact.normal.y) - 1) > 1e-6) {
      diagnostic = "Invalid single-contact relaxation phase"; return false;
    }
    for (auto anchor : contact.anchors) if (!finite({anchor, 0}) || std::hypot(anchor.x, anchor.y) > 1e4) {
      diagnostic = "Invalid single-contact relaxation anchor"; return false;
    }
  }
  for (const auto* rows : {&island.rows, &island.relaxed_rows}) for (const auto& row : *rows) {
    double norm = 0;
    if (!std::isfinite(row.target) || !(row.compliance >= 0 && row.compliance <= 1e12)) {
      diagnostic = "Invalid constraint island material"; return false;
    }
    for (int k = 0; k < 2; ++k) {
      if (row.bodies[k] == no_body) continue;
      const auto j = components(row.jacobian[k]);
      if (row.bodies[k] >= island.bodies.size() || !finite(row.jacobian[k]) ||
          std::hypot(j[0], j[1]) > 2 || std::abs(j[2]) > 1e4) {
        diagnostic = "Invalid constraint island Jacobian"; return false;
      }
      norm += inner(j, j);
    }
    if (norm < 1e-24) { diagnostic = "Empty constraint island Jacobian"; return false; }
    if (rows == &island.relaxed_rows && row.unilateral) {
      diagnostic = "Unilateral native relaxation response is not implemented"; return false;
    }
  }
  return true;
}

bool relax_point_joint(const Island& island, std::span<const Motion> integration,
                       std::vector<Motion>& velocities, std::vector<Motion>& reactions,
                       std::size_t& scratch_bytes, std::string& diagnostic) {
  if (!valid(island, diagnostic)) return false;
  if (!island.point_relaxation || integration.size() != island.bodies.size() || reactions.size() != island.bodies.size()) {
    diagnostic = "Incomplete point-joint relaxation state"; return false;
  }
  Island relaxed; relaxed.bodies = island.bodies; relaxed.driven_body = island.driven_body;
  const auto& point = *island.point_relaxation;
  std::array<Point, 2> anchors;
  for (std::size_t i = 0; i < integration.size(); ++i) relaxed.bodies[i].velocity = integration[i];
  for (int k = 0; k < 2; ++k) {
    const double angle = std::atan(point.dt * integration[point.bodies[k]].angular);
    const auto p = point.anchors[k];
    anchors[k] = {std::cos(angle) * p.x - std::sin(angle) * p.y, std::sin(angle) * p.x + std::cos(angle) * p.y};
  }
  for (int axis = 0; axis < 2; ++axis) {
    Row row; row.bodies = point.bodies;
    for (int k = 0; k < 2; ++k) {
      const double sign = k ? 1 : -1;
      row.jacobian[k].linear = axis ? Point{0, sign} : Point{sign, 0};
      row.jacobian[k].angular = sign * (axis ? anchors[k].x : -anchors[k].y);
    }
    relaxed.rows.push_back(row);
  }
  Response response; const std::array<std::uint8_t, 2> active{1, 1};
  if (!response.prepare(relaxed, active, diagnostic)) return false;
  const auto delta = response.reactions(response.impulses({}));
  velocities = response.velocities({});
  for (std::size_t i = 0; i < reactions.size(); ++i) accumulate(reactions[i], delta[i], 1);
  scratch_bytes += response.scratch_bytes() + relaxed.bodies.capacity() * sizeof(Body) +
      relaxed.rows.capacity() * sizeof(Row) + delta.capacity() * sizeof(Motion);
  return true;
}

bool Response::prepare(const Island& island, std::span<const std::uint8_t> active, std::string& diagnostic) {
  *this = {};
  if (!valid(island, diagnostic)) return false;
  if (active.size() != island.rows.size()) { diagnostic = "Invalid constraint active set"; return false; }
  island_ = &island;
  const auto dofs = 3 * island.bodies.size(), dimensions = dofs + island.rows.size();
  scale_.resize(dofs); base_velocity_.reserve(island.bodies.size());
  for (std::size_t i = 0; i < island.bodies.size(); ++i) {
    const auto& body = island.bodies[i]; base_velocity_.push_back(body.velocity);
    scale_[3 * i] = scale_[3 * i + 1] = std::sqrt(body.inverse_mass);
    scale_[3 * i + 2] = std::sqrt(body.inverse_inertia);
  }
  for (std::size_t i = 0; i < island.rows.size(); ++i) {
    if (!active[i]) continue;
    const auto& row = island.rows[i];
    std::vector<double> remaining(dimensions), coefficients(island.rows.size());
    for (int end = 0; end < 2; ++end) if (row.bodies[end] != no_body) {
      const auto j = components(row.jacobian[end]);
      for (int k = 0; k < 3; ++k) remaining[3 * row.bodies[end] + k] += j[k] * scale_[3 * row.bodies[end] + k];
    }
    remaining[dofs + i] = std::sqrt(row.compliance);
    const double original_norm = std::sqrt(inner(remaining, remaining));
    for (int pass = 0; pass < 2; ++pass) for (std::size_t k = 0; k < basis_.size(); ++k) {
      const double value = inner(remaining, basis_[k]); coefficients[k] += value;
      for (std::size_t j = 0; j < dimensions; ++j) remaining[j] -= value * basis_[k][j];
    }
    double target = row.target - rate(row, base_velocity_);
    for (std::size_t k = 0; k < baseline_.size(); ++k) target -= coefficients[k] * baseline_[k];
    const double norm = std::sqrt(inner(remaining, remaining));
    if (!std::isfinite(target) || !std::isfinite(norm)) {
      diagnostic = "Non-finite constraint response factorization"; return false;
    }
    if (norm <= 1e-10 * original_norm || original_norm == 0) {
      if (std::abs(target) > 1e-8) { diagnostic = "Inconsistent or unresolved island constraints"; return false; }
      continue;
    }
    if (!std::isfinite(target / norm)) { diagnostic = "Constraint response exceeds numeric range"; return false; }
    for (auto& v : remaining) v /= norm;
    coefficients[basis_.size()] = norm;
    basis_.push_back(std::move(remaining)); lower_.push_back(std::move(coefficients));
    baseline_.push_back(target / norm); row_ids_.push_back(i);
  }
  for (std::size_t i = 0; i < island.bodies.size(); ++i) {
    std::array<double, 3> correction{};
    for (std::size_t k = 0; k < basis_.size(); ++k) for (int j = 0; j < 3; ++j)
      correction[j] += scale_[3 * i + j] * basis_[k][3 * i + j] * baseline_[k];
    accumulate(base_velocity_[i], motion(correction), 1);
    if (!finite(base_velocity_[i])) { diagnostic = "Non-finite constrained base velocity"; return false; }
  }
  mobility_.resize(island.bodies.size());
  for (int axis = 0; axis < 3; ++axis) {
    const auto driven = 3 * island.driven_body + axis;
    for (std::size_t i = 0; i < island.bodies.size(); ++i) {
      std::array<double, 3> column{};
      for (int j = 0; j < 3; ++j) {
        const auto index = 3 * i + j;
        double value = index == driven ? 1 : 0;
        for (const auto& basis : basis_) value -= basis[index] * basis[driven];
        column[j] = scale_[index] * value * scale_[driven];
      }
      mobility_[i][axis] = motion(column);
    }
  }
  if (scratch_bytes() > max_scratch_bytes) { diagnostic = "Constraint response scratch budget exhausted"; return false; }
  return true;
}

Motion Response::apply(std::size_t body, Motion impulse) const {
  Motion result;
  const auto p = components(impulse);
  for (int k = 0; k < 3; ++k) accumulate(result, mobility_[body][k], p[k]);
  return result;
}

std::vector<double> Response::impulses(Motion pressure) const {
  const auto p = components(pressure);
  std::vector<double> lambda(basis_.size()), result(island_->rows.size());
  for (std::size_t k = basis_.size(); k-- > 0;) {
    double value = baseline_[k];
    for (int j = 0; j < 3; ++j) value -= basis_[k][3 * island_->driven_body + j] * scale_[3 * island_->driven_body + j] * p[j];
    for (std::size_t j = k + 1; j < basis_.size(); ++j) value -= lower_[j][k] * lambda[j];
    lambda[k] = value / lower_[k][k]; result[row_ids_[k]] = lambda[k];
  }
  return result;
}

std::vector<Motion> Response::velocities(Motion pressure) const {
  auto result = base_velocity_;
  for (std::size_t i = 0; i < result.size(); ++i) accumulate(result[i], apply(i, pressure), 1);
  return result;
}

std::vector<Motion> Response::reactions(std::span<const double> impulses) const {
  std::vector<Motion> result(island_->bodies.size());
  for (std::size_t i = 0; i < impulses.size(); ++i) for (int k = 0; k < 2; ++k)
    if (island_->rows[i].bodies[k] != no_body) accumulate(result[island_->rows[i].bodies[k]], island_->rows[i].jacobian[k], impulses[i]);
  return result;
}

std::size_t Response::scratch_bytes() const {
  std::size_t bytes = sizeof(*this) + (scale_.capacity() + baseline_.capacity()) * sizeof(double) +
      row_ids_.capacity() * sizeof(std::size_t) + base_velocity_.capacity() * sizeof(Motion) +
      mobility_.capacity() * sizeof(std::array<Motion, 3>) + (basis_.capacity() + lower_.capacity()) * sizeof(std::vector<double>);
  for (const auto& v : basis_) bytes += v.capacity() * sizeof(double);
  for (const auto& v : lower_) bytes += v.capacity() * sizeof(double);
  // Peak QR/impulse work vectors, in addition to retained response data.
  return bytes + (scale_.size() + 5 * island_->rows.size()) * sizeof(double);
}
} // namespace vecto::physics::response
