#include "vecto/core/blend_spline.hpp"

#include <cmath>
#include <cstddef>

namespace vecto::core {
namespace {

// Natural cubic spline (zero curvature at both ends) with unit spacing:
// m[i-1] + 4 m[i] + m[i+1] = 3 (d[i-1] + d[i]), 2 m[0] + m[1] = 3 d[0],
// m[n-1] + 2 m[n] = 3 d[n-1]. Solved with the Thomas algorithm.
std::vector<double> natural_cubic(std::span<const double> slopes) {
  const std::size_t count = slopes.size() + 1;
  std::vector<double> lower(count, 1.0);
  std::vector<double> diagonal(count, 4.0);
  std::vector<double> upper(count, 1.0);
  std::vector<double> right(count);
  diagonal.front() = 2.0;
  diagonal.back() = 2.0;
  right.front() = 3.0 * slopes.front();
  right.back() = 3.0 * slopes.back();
  for (std::size_t index = 1; index + 1 < count; ++index)
    right[index] = 3.0 * (slopes[index - 1] + slopes[index]);
  for (std::size_t index = 1; index < count; ++index) {
    const double factor = lower[index] / diagonal[index - 1];
    diagonal[index] -= factor * upper[index - 1];
    right[index] -= factor * right[index - 1];
  }
  std::vector<double> tangents(count);
  tangents.back() = right.back() / diagonal.back();
  for (std::size_t index = count - 1; index-- > 0;)
    tangents[index] = (right[index] - upper[index] * tangents[index + 1]) / diagonal[index];
  return tangents;
}

// Modified Akima ("makima"): slopes are extended by two on each side, and the
// weights include the mean slope so flat runs and equal slopes stay calm.
std::vector<double> modified_akima(std::span<const double> slopes) {
  const std::size_t count = slopes.size();
  std::vector<double> extended(count + 4);
  for (std::size_t index = 0; index < count; ++index) extended[index + 2] = slopes[index];
  extended[1] = 2.0 * extended[2] - extended[3];
  extended[0] = 2.0 * extended[1] - extended[2];
  extended[count + 2] = 2.0 * extended[count + 1] - extended[count];
  extended[count + 3] = 2.0 * extended[count + 2] - extended[count + 1];
  std::vector<double> tangents(count + 1);
  for (std::size_t key = 0; key <= count; ++key) {
    // Around source `key`: d[key-2], d[key-1], d[key], d[key+1].
    const double before2 = extended[key];
    const double before = extended[key + 1];
    const double after = extended[key + 2];
    const double after2 = extended[key + 3];
    const double weight_before = std::abs(after2 - after) + std::abs(after2 + after) * 0.5;
    const double weight_after = std::abs(before - before2) + std::abs(before + before2) * 0.5;
    const double total = weight_before + weight_after;
    tangents[key] = total > 1e-12
        ? (weight_before * before + weight_after * after) / total
        : (before + after) * 0.5;
  }
  return tangents;
}

double sign(double value) noexcept {
  return value > 0.0 ? 1.0 : value < 0.0 ? -1.0 : 0.0;
}

// PCHIP end condition: a one-sided three-point estimate, limited so the end
// segment cannot overshoot.
double monotone_end(double near, double far) noexcept {
  double tangent = (3.0 * near - far) * 0.5;
  if (sign(tangent) != sign(near))
    tangent = 0.0;
  else if (sign(near) != sign(far) && std::abs(tangent) > std::abs(3.0 * near))
    tangent = 3.0 * near;
  return tangent;
}

// Fritsch-Carlson with unit spacing: a zero tangent at every local extremum and
// the harmonic mean of the neighboring slopes elsewhere.
std::vector<double> monotone(std::span<const double> slopes) {
  const std::size_t count = slopes.size();
  std::vector<double> tangents(count + 1);
  tangents.front() = monotone_end(slopes[0], slopes[1]);
  tangents.back() = monotone_end(slopes[count - 1], slopes[count - 2]);
  for (std::size_t key = 1; key < count; ++key) {
    const double before = slopes[key - 1];
    const double after = slopes[key];
    tangents[key] = before * after <= 0.0 ? 0.0 : 2.0 * before * after / (before + after);
  }
  return tangents;
}

// Periodic cubic spline with unit spacing: m[i-1] + 4 m[i] + m[i+1] =
// 3 (d[i-1] + d[i]) with wrapped indices. The cyclic tridiagonal system is solved
// with the Sherman-Morrison correction of the Thomas algorithm.
std::vector<double> periodic_cubic(std::span<const double> slopes) {
  const std::size_t count = slopes.size();
  std::vector<double> right(count);
  for (std::size_t index = 0; index < count; ++index)
    right[index] = 3.0 * (slopes[(index + count - 1) % count] + slopes[index]);
  // A = T + u v^T with u = (gamma, 0, ..., 0, 1) and v = (1, 0, ..., 0, 1 / gamma);
  // T keeps the 1-4-1 band with corrected corner diagonals.
  const double gamma = -4.0;
  std::vector<double> diagonal(count, 4.0);
  diagonal.front() -= gamma;
  diagonal.back() -= 1.0 / gamma;
  const auto solve = [&](std::vector<double> values) {
    std::vector<double> band = diagonal;
    for (std::size_t index = 1; index < count; ++index) {
      const double factor = 1.0 / band[index - 1];
      band[index] -= factor;
      values[index] -= factor * values[index - 1];
    }
    values.back() /= band.back();
    for (std::size_t index = count - 1; index-- > 0;)
      values[index] = (values[index] - values[index + 1]) / band[index];
    return values;
  };
  const auto base = solve(right);
  std::vector<double> correction_input(count, 0.0);
  correction_input.front() = gamma;
  correction_input.back() = 1.0;
  const auto correction = solve(std::move(correction_input));
  const double scale = (base.front() + base.back() / gamma) /
      (1.0 + correction.front() + correction.back() / gamma);
  std::vector<double> tangents(count);
  for (std::size_t index = 0; index < count; ++index)
    tangents[index] = base[index] - scale * correction[index];
  return tangents;
}

// The modified Akima weights of `modified_akima`, reading wrapped slopes.
std::vector<double> periodic_akima(std::span<const double> slopes) {
  const std::size_t count = slopes.size();
  const auto slope = [&](std::size_t offset, std::size_t key) {
    return slopes[(key + count * 2 + offset - 2) % count];
  };
  std::vector<double> tangents(count);
  for (std::size_t key = 0; key < count; ++key) {
    const double before2 = slope(0, key);
    const double before = slope(1, key);
    const double after = slope(2, key);
    const double after2 = slope(3, key);
    const double weight_before = std::abs(after2 - after) + std::abs(after2 + after) * 0.5;
    const double weight_after = std::abs(before - before2) + std::abs(before + before2) * 0.5;
    const double total = weight_before + weight_after;
    tangents[key] = total > 1e-12
        ? (weight_before * before + weight_after * after) / total
        : (before + after) * 0.5;
  }
  return tangents;
}

// Fritsch-Carlson at every source of the loop, so no end condition is needed.
std::vector<double> periodic_monotone(std::span<const double> slopes) {
  const std::size_t count = slopes.size();
  std::vector<double> tangents(count);
  for (std::size_t key = 0; key < count; ++key) {
    const double before = slopes[(key + count - 1) % count];
    const double after = slopes[key];
    tangents[key] = before * after <= 0.0 ? 0.0 : 2.0 * before * after / (before + after);
  }
  return tangents;
}

}  // namespace

std::vector<double> blend_spline_closed_tangents(std::span<const double> slopes, BlendSpline mode) {
  if (slopes.size() < 3 || mode == BlendSpline::linear) return {};
  if (mode == BlendSpline::cubic) return periodic_cubic(slopes);
  if (mode == BlendSpline::akima) return periodic_akima(slopes);
  return periodic_monotone(slopes);
}

std::vector<double> blend_spline_tangents(std::span<const double> slopes, BlendSpline mode) {
  if (slopes.empty() || mode == BlendSpline::linear) return {};
  if (slopes.size() == 1) return {slopes.front(), slopes.front()};
  if (mode == BlendSpline::cubic) return natural_cubic(slopes);
  if (mode == BlendSpline::akima) return modified_akima(slopes);
  return monotone(slopes);
}

}  // namespace vecto::core
