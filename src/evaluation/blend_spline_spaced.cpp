#include "vecto/core/blend_spline.hpp"

#include <cmath>
#include <cstddef>
#include <utility>

namespace vecto::core {
namespace {

double sign(double value) noexcept {
  return value > 0.0 ? 1.0 : value < 0.0 ? -1.0 : 0.0;
}

// Solves a tridiagonal system with the Thomas algorithm. lower[0] and
// upper.back() are unused.
std::vector<double> solve_tridiagonal(const std::vector<double>& lower, std::vector<double> diagonal,
                                      const std::vector<double>& upper, std::vector<double> right) {
  const std::size_t count = diagonal.size();
  for (std::size_t index = 1; index < count; ++index) {
    const double factor = lower[index] / diagonal[index - 1];
    diagonal[index] -= factor * upper[index - 1];
    right[index] -= factor * right[index - 1];
  }
  right.back() /= diagonal.back();
  for (std::size_t index = count - 1; index-- > 0;)
    right[index] = (right[index] - upper[index] * right[index + 1]) / diagonal[index];
  return right;
}

// Natural cubic spline at uneven spacing. Interior rows keep the second
// derivative continuous:
//   h[i] m[i-1] + 2 (h[i-1] + h[i]) m[i] + h[i-1] m[i+1] = 3 (h[i] d[i-1] + h[i-1] d[i]),
// and both ends have zero curvature: 2 m[0] + m[1] = 3 d[0], m[n-1] + 2 m[n] = 3 d[n-1].
std::vector<double> spaced_natural_cubic(std::span<const double> slopes, std::span<const double> spacing) {
  const std::size_t count = slopes.size() + 1;
  std::vector<double> lower(count, 1.0);
  std::vector<double> diagonal(count, 2.0);
  std::vector<double> upper(count, 1.0);
  std::vector<double> right(count);
  right.front() = 3.0 * slopes.front();
  right.back() = 3.0 * slopes.back();
  for (std::size_t index = 1; index + 1 < count; ++index) {
    const double before = spacing[index - 1];
    const double after = spacing[index];
    lower[index] = after;
    diagonal[index] = 2.0 * (before + after);
    upper[index] = before;
    right[index] = 3.0 * (after * slopes[index - 1] + before * slopes[index]);
  }
  return solve_tridiagonal(lower, std::move(diagonal), upper, std::move(right));
}

// The periodic form of spaced_natural_cubic: every row is an interior row with
// wrapped indices. The cyclic system is solved with the Sherman-Morrison
// correction of the Thomas algorithm.
std::vector<double> spaced_periodic_cubic(std::span<const double> slopes, std::span<const double> spacing) {
  const std::size_t count = slopes.size();
  std::vector<double> lower(count);
  std::vector<double> diagonal(count);
  std::vector<double> upper(count);
  std::vector<double> right(count);
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t previous = (index + count - 1) % count;
    const double before = spacing[previous];
    const double after = spacing[index];
    lower[index] = after;
    diagonal[index] = 2.0 * (before + after);
    upper[index] = before;
    right[index] = 3.0 * (after * slopes[previous] + before * slopes[index]);
  }
  // A = T + u v^T with u = (gamma, 0, ..., 0, corner_low) and
  // v = (1, 0, ..., 0, corner_high / gamma), where corner_high = A[0][n-1] and
  // corner_low = A[n-1][0].
  const double corner_high = lower.front();
  const double corner_low = upper.back();
  const double gamma = -diagonal.front();
  diagonal.front() -= gamma;
  diagonal.back() -= corner_low * corner_high / gamma;
  const auto base = solve_tridiagonal(lower, diagonal, upper, right);
  std::vector<double> correction_input(count, 0.0);
  correction_input.front() = gamma;
  correction_input.back() = corner_low;
  const auto correction = solve_tridiagonal(lower, diagonal, upper, std::move(correction_input));
  const double scale = (base.front() + corner_high * base.back() / gamma) /
      (1.0 + correction.front() + corner_high * correction.back() / gamma);
  std::vector<double> tangents(count);
  for (std::size_t index = 0; index < count; ++index)
    tangents[index] = base[index] - scale * correction[index];
  return tangents;
}

// Fritsch-Carlson interior tangent with Moler's spacing weights: zero at a
// local extremum, otherwise a weighted harmonic mean of the two slopes.
double spaced_monotone_interior(double before, double after, double before_gap, double after_gap) noexcept {
  if (before * after <= 0.0) return 0.0;
  const double weight_before = 2.0 * after_gap + before_gap;
  const double weight_after = after_gap + 2.0 * before_gap;
  return (weight_before + weight_after) / (weight_before / before + weight_after / after);
}

// PCHIP end condition at uneven spacing: a one-sided three-point estimate,
// limited so the end segment cannot overshoot.
double spaced_monotone_end(double near, double far, double near_gap, double far_gap) noexcept {
  double tangent = ((2.0 * near_gap + far_gap) * near - near_gap * far) / (near_gap + far_gap);
  if (sign(tangent) != sign(near))
    tangent = 0.0;
  else if (sign(near) != sign(far) && std::abs(tangent) > std::abs(3.0 * near))
    tangent = 3.0 * near;
  return tangent;
}

std::vector<double> spaced_monotone(std::span<const double> slopes, std::span<const double> spacing) {
  const std::size_t count = slopes.size();
  std::vector<double> tangents(count + 1);
  tangents.front() = spaced_monotone_end(slopes[0], slopes[1], spacing[0], spacing[1]);
  tangents.back() = spaced_monotone_end(slopes[count - 1], slopes[count - 2],
                                        spacing[count - 1], spacing[count - 2]);
  for (std::size_t key = 1; key < count; ++key)
    tangents[key] = spaced_monotone_interior(slopes[key - 1], slopes[key], spacing[key - 1], spacing[key]);
  return tangents;
}

std::vector<double> spaced_periodic_monotone(std::span<const double> slopes, std::span<const double> spacing) {
  const std::size_t count = slopes.size();
  std::vector<double> tangents(count);
  for (std::size_t key = 0; key < count; ++key) {
    const std::size_t previous = (key + count - 1) % count;
    tangents[key] = spaced_monotone_interior(slopes[previous], slopes[key], spacing[previous], spacing[key]);
  }
  return tangents;
}

}  // namespace

std::vector<double> blend_spline_spaced_tangents(std::span<const double> slopes, std::span<const double> spacing,
                                                 BlendSpline mode) {
  if (slopes.empty() || slopes.size() != spacing.size() || mode == BlendSpline::linear) return {};
  if (slopes.size() == 1) return {slopes.front(), slopes.front()};
  // Modified Akima weights read only the slopes, so the unit form applies as is.
  if (mode == BlendSpline::akima) return blend_spline_tangents(slopes, mode);
  if (mode == BlendSpline::cubic) return spaced_natural_cubic(slopes, spacing);
  return spaced_monotone(slopes, spacing);
}

std::vector<double> blend_spline_spaced_closed_tangents(std::span<const double> slopes,
                                                        std::span<const double> spacing, BlendSpline mode) {
  if (slopes.size() < 3 || slopes.size() != spacing.size() || mode == BlendSpline::linear) return {};
  if (mode == BlendSpline::akima) return blend_spline_closed_tangents(slopes, mode);
  if (mode == BlendSpline::cubic) return spaced_periodic_cubic(slopes, spacing);
  return spaced_periodic_monotone(slopes, spacing);
}

}  // namespace vecto::core
