#include "vecto/geometry/pencil_fit.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/brush_behavior.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace vecto::geometry {
namespace {

using core::Point;

constexpr double kDuplicateDistance = 1.0e-4;
constexpr double kPressureError = 0.02;
constexpr std::size_t kMaximumFitDepth = 64;

using point_math::add;
using point_math::dot;
using point_math::mul;
using point_math::sub;
double length_squared(Point p) noexcept { return dot(p, p); }
double distance_squared(Point a, Point b) noexcept {
  return length_squared(sub(a, b));
}
Point normalized(Point p) noexcept {
  const double length = std::hypot(p.x, p.y);
  return length > 1.0e-12 ? mul(p, 1.0 / length) : Point{};
}
Point negate(Point p) noexcept { return {-p.x, -p.y}; }

Point cubic_point(const std::array<Point, 4>& cubic, double t) noexcept {
  return point_math::cubic_point(cubic[0], cubic[1], cubic[2], cubic[3], t);
}

std::vector<double> chord_parameters(std::span<const PencilSample> samples,
                                     std::size_t first, std::size_t last) {
  std::vector<double> result(last - first + 1, 0.0);
  for (std::size_t index = first + 1; index <= last; ++index) {
    result[index - first] = result[index - first - 1] +
        std::sqrt(distance_squared(samples[index - 1].position,
                                   samples[index].position));
  }
  const double total = result.back();
  if (total <= 1.0e-12) return result;
  for (double& value : result) value /= total;
  return result;
}

std::array<Point, 4> generate_cubic(
    std::span<const PencilSample> samples, std::size_t first,
    std::size_t last, const std::vector<double>& parameters,
    Point start_tangent, Point end_tangent,
    std::span<const double> weights = {}) noexcept {
  const Point start = samples[first].position;
  const Point end = samples[last].position;
  double c00 = 0.0, c01 = 0.0, c11 = 0.0, x0 = 0.0, x1 = 0.0;
  for (std::size_t index = 0; index < parameters.size(); ++index) {
    const double t = parameters[index];
    const double u = 1.0 - t;
    const double b0 = u * u * u;
    const double b1 = 3.0 * u * u * t;
    const double b2 = 3.0 * u * t * t;
    const double b3 = t * t * t;
    const Point a0 = mul(start_tangent, b1);
    const Point a1 = mul(end_tangent, b2);
    const Point base = add(mul(start, b0 + b1), mul(end, b2 + b3));
    const Point residual = sub(samples[first + index].position, base);
    const double weight = weights.empty() ? 1.0 : weights[first + index];
    c00 += weight*dot(a0, a0); c01 += weight*dot(a0, a1); c11 += weight*dot(a1, a1);
    x0 += weight*dot(a0, residual); x1 += weight*dot(a1, residual);
  }
  const double determinant = c00 * c11 - c01 * c01;
  double alpha1 = 0.0, alpha2 = 0.0;
  if (std::abs(determinant) > 1.0e-12) {
    alpha1 = (x0 * c11 - x1 * c01) / determinant;
    alpha2 = (c00 * x1 - c01 * x0) / determinant;
  }
  const double segment_length = std::sqrt(distance_squared(start, end));
  const double epsilon = 1.0e-6 * segment_length;
  // Few, regular samples can be matched by an enormous looping S-curve that
  // still passes through them; reject such handles so the range splits instead.
  const double limit = 2.0 * segment_length;
  if (!std::isfinite(alpha1) || !std::isfinite(alpha2) ||
      alpha1 < epsilon || alpha2 < epsilon || alpha1 > limit || alpha2 > limit) {
    alpha1 = alpha2 = segment_length / 3.0;
  }
  return {start, add(start, mul(start_tangent, alpha1)),
          add(end, mul(end_tangent, alpha2)), end};
}

std::pair<double, std::size_t> maximum_error(
    const std::vector<PencilSample>& samples, std::size_t first,
    std::size_t last, const std::array<Point, 4>& cubic,
    const std::vector<double>& parameters) noexcept {
  double maximum = 0.0;
  std::size_t split = first + (last - first) / 2;
  for (std::size_t index = 1; index + 1 < parameters.size(); ++index) {
    const double error = distance_squared(
        cubic_point(cubic, parameters[index]), samples[first + index].position);
    if (error > maximum) {
      maximum = error;
      split = first + index;
    }
  }
  return {maximum, split};
}

bool fit_range(const std::vector<PencilSample>& samples, std::size_t first,
               std::size_t last, Point start_tangent, Point end_tangent,
               double squared_error, std::size_t depth,
               std::vector<FittedPencilCubic>& output) {
  if (depth > kMaximumFitDepth || last <= first) return false;
  if (last == first + 1) {
    const double distance = std::sqrt(distance_squared(
        samples[first].position, samples[last].position)) / 3.0;
    output.push_back({samples[first].position,
                      add(samples[first].position,
                          mul(start_tangent, distance)),
                      add(samples[last].position,
                          mul(end_tangent, distance)),
                      samples[last].position, first, last});
    return true;
  }

  const auto parameters = chord_parameters(samples, first, last);
  const auto cubic = generate_cubic(samples, first, last, parameters,
                                    start_tangent, end_tangent);
  const auto [error, split] = maximum_error(samples, first, last, cubic,
                                            parameters);
  if (error <= squared_error) {
    output.push_back({cubic[0], cubic[1], cubic[2], cubic[3], first, last});
    return true;
  }
  if (split <= first || split >= last) return false;
  Point center_tangent = normalized(sub(samples[split - 1].position,
                                             samples[split + 1].position));
  if (length_squared(center_tangent) <= 1.0e-20)
    center_tangent = normalized(sub(samples[split].position,
                                         samples[split + 1].position));
  return fit_range(samples, first, split, start_tangent, center_tangent,
                   squared_error, depth + 1, output) &&
      fit_range(samples, split, last, negate(center_tangent), end_tangent,
                squared_error, depth + 1, output);
}

double approximate_partial_length(const FittedPencilCubic& cubic,
                                  double end_parameter) noexcept {
  const std::array<Point, 4> points{cubic.start, cubic.control1,
                                    cubic.control2, cubic.end};
  constexpr std::size_t steps = 24;
  Point previous = points[0];
  double length = 0.0;
  for (std::size_t index = 1; index <= steps; ++index) {
    const double t = end_parameter * static_cast<double>(index) /
        static_cast<double>(steps);
    const Point current = cubic_point(points, t);
    length += std::sqrt(distance_squared(previous, current));
    previous = current;
  }
  return length;
}

void simplify_pressure_range(const std::vector<core::PathPressureKnot>& source,
                             std::size_t first, std::size_t last,
                             std::vector<bool>& keep) {
  if (last <= first + 1) return;
  const auto& a = source[first];
  const auto& b = source[last];
  const double span = b.position - a.position;
  double maximum = -1.0;
  std::size_t split = first;
  for (std::size_t index = first + 1; index < last; ++index) {
    const double t = span > 1.0e-12
        ? (source[index].position - a.position) / span : 0.0;
    const double expected = a.pressure + (b.pressure - a.pressure) * t;
    const double error = std::max({std::abs(source[index].pressure - expected),
        std::abs(source[index].tilt_x-std::lerp(a.tilt_x,b.tilt_x,t)),
        std::abs(source[index].tilt_y-std::lerp(a.tilt_y,b.tilt_y,t)),
        std::abs(source[index].velocity-std::lerp(a.velocity,b.velocity,t))/1000.,
        std::abs(source[index].roll-core::brush_roll_lerp(a.roll,b.roll,t))});
    if (error > maximum) { maximum = error; split = index; }
  }
  if (maximum > kPressureError) {
    keep[split] = true;
    simplify_pressure_range(source, first, split, keep);
    simplify_pressure_range(source, split, last, keep);
  }
}

std::vector<core::PathPressureKnot> build_pressure(
    const std::vector<PencilSample>& samples,
    const std::vector<FittedPencilCubic>& cubics) {
  std::vector<double> segment_lengths;
  segment_lengths.reserve(cubics.size());
  double total = 0.0;
  for (const auto& cubic : cubics) {
    const double length = approximate_partial_length(cubic, 1.0);
    segment_lengths.push_back(length);
    total += length;
  }
  if (total <= 1.0e-12) return {};
  std::vector<core::PathPressureKnot> dense;
  double before = 0.0;
  for (std::size_t segment = 0; segment < cubics.size(); ++segment) {
    const auto& cubic = cubics[segment];
    const auto parameters = chord_parameters(samples, cubic.first_sample,
                                              cubic.last_sample);
    for (std::size_t index = 0; index < parameters.size(); ++index) {
      if (segment != 0 && index == 0) continue;
      const double local_length = approximate_partial_length(cubic,
                                                              parameters[index]);
      const auto& sample=samples[cubic.first_sample+index];
      dense.push_back({std::clamp((before + local_length) / total, 0.0, 1.0),
          std::clamp(sample.pressure, 0.0, 1.0),sample.tilt_x,sample.tilt_y,sample.velocity,sample.roll});
    }
    before += segment_lengths[segment];
  }
  if (dense.empty()) return {};
  dense.front().position = 0.0;
  dense.back().position = 1.0;
  std::vector<bool> keep(dense.size(), false);
  keep.front() = keep.back() = true;
  simplify_pressure_range(dense, 0, dense.size() - 1, keep);
  std::vector<core::PathPressureKnot> simplified;
  for (std::size_t index = 0; index < dense.size(); ++index)
    if (keep[index]) simplified.push_back(dense[index]);
  return simplified;
}

}  // namespace

double pencil_fit_error_pixels(double smoothing) noexcept {
  return 0.5 + 3.5 * (std::clamp(smoothing, 0.0, 100.0) / 100.0);
}

double pencil_cleanup_error_pixels(double cleanup) noexcept {
  return 0.5 + 31.5 * (std::clamp(cleanup, 0.0, 100.0) / 100.0);
}

namespace {
PencilFitResult fit_with_error(const std::vector<PencilSample>& input,
                               double error, bool closed) {
  PencilFitResult result;
  if (!std::isfinite(error) || error <= 0.0) {
    result.error = "Pencil fitting error must be finite and positive";
    return result;
  }
  std::vector<PencilSample> samples;
  samples.reserve(input.size() + (closed ? 1U : 0U));
  for (auto sample : input) {
    if (!core::is_finite(sample.position.x) ||
        !core::is_finite(sample.position.y) ||
        !std::isfinite(sample.pressure) || !std::isfinite(sample.tilt_x) || !std::isfinite(sample.tilt_y) ||
        !std::isfinite(sample.velocity) || std::abs(sample.tilt_x)>1 || std::abs(sample.tilt_y)>1 ||
        sample.velocity<0 || sample.velocity>1000000 || !std::isfinite(sample.roll) || std::abs(sample.roll)>1) {
      result.error = "Pencil input contains a non-finite sample";
      return result;
    }
    sample.pressure = sample.pressure_available
        ? std::clamp(sample.pressure, 0.0, 1.0) : 1.0;
    if (!samples.empty() && distance_squared(samples.back().position,
                                             sample.position) <=
            kDuplicateDistance * kDuplicateDistance)
      continue;
    samples.push_back(sample);
  }
  result.accepted_samples = samples.size();
  result.pressure_available = !samples.empty() &&
      std::ranges::all_of(samples, &PencilSample::pressure_available);
  if (samples.size() < 2) {
    result.error = "Pencil stroke needs two distinct positions";
    return result;
  }
  if (closed) {
    PencilSample closure = samples.front();
    closure.pressure = samples.back().pressure;
    if (distance_squared(samples.back().position, closure.position) >
        kDuplicateDistance * kDuplicateDistance)
      samples.push_back(closure);
    if (samples.size() < 3) {
      result.error = "Closed Pencil stroke needs two distinct positions";
      return result;
    }
  }
  const Point start_tangent = normalized(sub(samples[1].position,
                                                   samples[0].position));
  const Point end_tangent = normalized(sub(
      samples[samples.size() - 2].position, samples.back().position));
  if (!fit_range(samples, 0, samples.size() - 1, start_tangent, end_tangent,
                 error * error, 0, result.cubics)) {
    result.cubics.clear();
    result.error = "Pencil curve fitting failed";
    return result;
  }
  result.pressure = build_pressure(samples, result.cubics);
  result.maximum_error_pixels = error;
  return result;
}
}  // namespace

PencilFitResult fit_pencil_stroke(const std::vector<PencilSample>& input,
                                  double smoothing, bool closed) {
  if (!std::isfinite(smoothing)) {
    PencilFitResult result;
    result.error = "Pencil smoothing must be finite";
    return result;
  }
  return fit_with_error(input, pencil_fit_error_pixels(smoothing), closed);
}

PencilFitResult fit_pencil_cleanup(const std::vector<PencilSample>& input,
                                   double cleanup, bool closed) {
  if (!std::isfinite(cleanup)) {
    PencilFitResult result;
    result.error = "Pencil cleanup must be finite";
    return result;
  }
  return fit_with_error(input, pencil_cleanup_error_pixels(cleanup), closed);
}

PencilFitResult fit_pencil_cleanup_with_error(
    const std::vector<PencilSample>& input, double maximum_error_pixels,
    bool closed) {
  return fit_with_error(input, maximum_error_pixels, closed);
}

std::optional<PencilCubicCandidate> fit_pencil_cubic_candidate(
    std::span<const PencilSample> samples, std::array<Point, 2> tangents,
    std::span<const double> weights) {
  if (samples.size() < 2 || (!weights.empty() && weights.size() != samples.size())) return {};
  for (const auto& sample : samples)
    if (!std::isfinite(sample.position.x) || !std::isfinite(sample.position.y)) return {};
  for (const auto weight : weights) if (!std::isfinite(weight) || weight <= 0) return {};
  for (auto& tangent : tangents) {
    if (!std::isfinite(tangent.x) || !std::isfinite(tangent.y) || length_squared(tangent) < 1e-20) return {};
    tangent = normalized(tangent);
  }
  auto parameters = chord_parameters(samples, 0, samples.size()-1);
  if (parameters.back() == 0) return {};
  auto cubic = generate_cubic(samples, 0, samples.size()-1, parameters, tangents[0], tangents[1], weights);
  const auto objective = [&](const auto& c, const auto& u) {
    double value{};
    for (std::size_t i = 1; i+1 < samples.size(); ++i)
      value += (weights.empty() ? 1. : weights[i])*distance_squared(cubic_point(c, u[i]), samples[i].position);
    return value;
  };
  auto error = objective(cubic, parameters);
  // Refit handles after bounded Newton projection. A raw chord parameter is
  // not a geometric distance: splitting on it alone over-segments long arcs.
  std::vector<double> next(parameters.size());
  for (unsigned iteration = 0; iteration < 6; ++iteration) {
    next.front() = 0; next.back() = 1;
    for (std::size_t i = 1; i+1 < parameters.size(); ++i) {
      const auto t = parameters[i], s = 1-t;
      const auto q = cubic_point(cubic, t), residual = sub(q, samples[i].position);
      const auto d = add(add(mul(sub(cubic[1], cubic[0]), 3*s*s),
          mul(sub(cubic[2], cubic[1]), 6*s*t)), mul(sub(cubic[3], cubic[2]), 3*t*t));
      const auto dd = add(mul(add(sub(cubic[2], mul(cubic[1], 2)), cubic[0]), 6*s),
                          mul(add(sub(cubic[3], mul(cubic[2], 2)), cubic[1]), 6*t));
      const auto denominator = dot(d, d)+dot(residual, dd);
      const auto projected = denominator > 1e-20 ? t-dot(residual, d)/denominator : t;
      next[i] = std::clamp(projected, 0., 1.);
    }
    // Project across the whole parameter domain, not just half a raster-sample
    // interval. The latter makes convergence depend on image resolution.
    for (unsigned damping = 0; damping < 12; ++damping) {
      bool ordered = true;
      for (std::size_t i = 1; i < next.size(); ++i) ordered = ordered && next[i] > next[i-1];
      if (ordered) break;
      for (std::size_t i = 1; i+1 < next.size(); ++i) next[i] = (next[i]+parameters[i])*.5;
    }
    for (std::size_t i = 1; i < next.size(); ++i)
      if (!(next[i] > next[i-1])) { next = parameters; break; }
    auto candidate = generate_cubic(samples, 0, samples.size()-1, next, tangents[0], tangents[1], weights);
    const auto candidate_error = objective(candidate, next);
    if (!std::isfinite(candidate_error) || candidate_error >= error) break;
    const auto improvement = error-candidate_error;
    error = candidate_error; cubic = candidate; parameters.swap(next);
    if (improvement < 1e-10*(1+error)) break;
  }
  for (const auto p : cubic) if (!std::isfinite(p.x) || !std::isfinite(p.y)) return {};
  return PencilCubicCandidate{{cubic[0], cubic[1], cubic[2], cubic[3], 0, samples.size()-1}, std::move(parameters)};
}

}  // namespace vecto::geometry
