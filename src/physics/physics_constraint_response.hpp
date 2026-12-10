#pragma once

#include "vecto/core/document_value_types.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::physics::response {
using core::Point;
// Include the float-rounded 60 Hz interval actually advanced by the native world.
inline constexpr double max_step_seconds = double(1.f / 60);
// Metric COM velocities (m/s, rad/s), or conjugate impulses (kg m/s, kg m²/s).
struct Motion {
  Point linear{};
  double angular{};
  bool operator==(const Motion&) const = default;
};
struct Body {
  double inverse_mass{}, inverse_inertia{};
  Motion velocity{}; // Includes the caller's external-force prediction exactly once.
};
inline constexpr std::size_t no_body = static_cast<std::size_t>(-1);
inline constexpr std::size_t max_bodies = 32, max_rows = 64;
inline constexpr std::size_t max_scratch_bytes = 256 * 1024;
struct Row {
  std::array<std::size_t, 2> bodies{no_body, no_body};
  std::array<Motion, 2> jacobian{};
  // Jv + compliance * lambda = target. Unilateral rows additionally require
  // lambda >= 0; an inactive row requires Jv >= target. Compliance is inverse
  // mass/inertia in this velocity/impulse equation, not a hard-pin substitute.
  double target{}, compliance{};
  bool unilateral{};
};
// One native point joint's post-integration relaxation. Anchors are metric
// world-space offsets from each COM at the beginning of this substep.
struct PointRelaxation {
  std::array<std::size_t, 2> bodies{};
  std::array<Point, 2> anchors{};
  double dt{};
};
// One frictionless native contact. Unlike a joint, its velocity Jacobian keeps
// the initial arms; only the separation is updated by the integrated pose.
struct ContactRelaxation {
  std::array<Point, 2> anchors{};
  Point normal{};
  double separation{}, dt{};
};
struct Island {
  std::vector<Body> bodies;
  std::vector<Row> rows; // Response during pose integration / pressure exchange.
  // Optional bilateral response after native velocity relaxation, from the SAME
  // free velocities and pressure impulse. It never advances time a second time.
  std::vector<Row> relaxed_rows;
  std::optional<PointRelaxation> point_relaxation;
  std::optional<ContactRelaxation> contact_relaxation;
  std::size_t driven_body{};
  bool normalized_euler_rotation{};
};
double rate(const Row&, std::span<const Motion>);
bool valid(const Island&, std::string& diagnostic);
// Apply only the final velocity correction at the already-predicted pose.
// Reactions accumulate deltas; this function does not integrate another step.
bool relax_point_joint(const Island&, std::span<const Motion> integration,
                       std::vector<Motion>& velocities, std::vector<Motion>& reactions,
                       std::size_t& scratch_bytes, std::string& diagnostic);
bool relax_contact(const Island&, Motion pressure, std::span<const Motion> integration,
                   std::vector<Motion>& velocities, std::vector<Motion>& reactions,
                   std::size_t& scratch_bytes, std::string& diagnostic);

// Bounded mass-weighted QR, including one auxiliary dimension per compliant
// row. Every pressure application sees the same symmetric PSD inverse mass.
// This class never mutates a native world, integrates time or accumulates loads.
// The source Island must outlive this response; queries require successful prepare.
class Response {
public:
  bool prepare(const Island&, std::span<const std::uint8_t> active, std::string& diagnostic);
  Motion apply(std::size_t body, Motion driven_impulse) const;
  std::vector<double> impulses(Motion driven_impulse) const;
  std::vector<Motion> velocities(Motion driven_impulse) const;
  std::vector<Motion> reactions(std::span<const double> impulses) const;
  std::size_t scratch_bytes() const;
private:
  const Island* island_{};
  std::vector<double> scale_, baseline_;
  std::vector<std::vector<double>> basis_, lower_;
  std::vector<std::size_t> row_ids_;
  std::vector<Motion> base_velocity_;
  std::vector<std::array<Motion, 3>> mobility_;
};
} // namespace vecto::physics::response
