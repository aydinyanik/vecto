#include "path_delete_fit.hpp"
#include "vecto/geometry/pencil_fit.hpp"
#include "../geometry/point_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>

namespace vecto::core {
namespace {
using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::dot;
using geometry::point_math::length;
using geometry::point_math::cubic_point;

Point direction(Point handle, Point fallback) {
  if (length(handle) > 1e-12) return mul(handle, 1 / length(handle));
  return length(fallback) > 1e-12 ? mul(fallback, 1 / length(fallback)) : Point{1, 0};
}

double distance_squared(Point point, std::span<const Point> line) {
  double best = std::numeric_limits<double>::max();
  for (std::size_t i = 1; i < line.size(); ++i) {
    const auto delta = sub(line[i], line[i-1]);
    const auto square = dot(delta, delta);
    const auto t = square > 0 ? std::clamp(dot(sub(point, line[i-1]), delta) / square, 0., 1.) : 0.;
    const auto residual = sub(point, add(line[i-1], mul(delta, t)));
    best = std::min(best, dot(residual, residual));
  }
  return best;
}

struct Error final {
  double maximum{}, sum{};
  bool operator<(const Error& other) const {
    return maximum < other.maximum || (maximum == other.maximum && sum < other.sum);
  }
};
} // namespace

std::pair<Point, Point> fit_deleted_point_cubic(
    Point start, Point left1, Point left2, Point removed,
    Point right1, Point right2, Point end) {
  // Fixed work per deletion. Samples describe the original geometry, never a previous fit.
  constexpr std::size_t steps = 64;
  std::array<Point, 2 * steps + 1> source;
  std::array<geometry::PencilSample, 2 * steps + 1> samples;
  std::array<double, 2 * steps + 1> weights;
  for (std::size_t i = 0; i < source.size(); ++i) {
    const auto t = static_cast<double>(i % steps) / static_cast<double>(steps);
    source[i] = i < steps ? cubic_point(start, left1, left2, removed, t) :
        cubic_point(removed, right1, right2, end, i == 2 * steps ? 1. : t);
    samples[i].position = source[i];
  }
  double arc_length = 0;
  for (std::size_t i = 1; i < source.size(); ++i) arc_length += length(sub(source[i], source[i-1]));
  if (arc_length <= 1e-12) return {left1, right2};
  for (std::size_t i = 0; i < source.size(); ++i)
    weights[i] = std::max(arc_length * 1e-12, .5 * length(sub(
        source[std::min(i+1, source.size()-1)], source[i == 0 ? 0 : i-1])));
  // A missing endpoint handle leaves the curve's own tangent along the next
  // control point, not along the chord to the removed anchor.
  const auto first = direction(sub(left1, start),
      direction(sub(left2, start), sub(removed, start)));
  const auto last = direction(sub(right2, end),
      direction(sub(right1, end), sub(removed, end)));
  const auto controls = [&](Point lengths) {
    return std::pair{add(start, mul(first, lengths.x)), add(end, mul(last, lengths.y))};
  };
  const auto measure = [&](Point lengths) {
    const auto [control1, control2] = controls(lengths);
    std::array<Point, steps + 1> trial;
    for (std::size_t i = 0; i < trial.size(); ++i)
      trial[i] = cubic_point(start, control1, control2, end, static_cast<double>(i) / steps);
    Error error;
    // Both directions matter: matching the original samples alone can hide a bulge or loop.
    for (const auto point : source) {
      const auto square = distance_squared(point, trial);
      error.maximum = std::max(error.maximum, square); error.sum += square;
    }
    for (const auto point : trial) {
      const auto square = distance_squared(point, source);
      error.maximum = std::max(error.maximum, square); error.sum += square;
    }
    return error;
  };
  // Removing an interior point must not destroy the surviving endpoint's authored
  // tangent span. A merely positive length can converge to an invisible handle
  // and a visible corner even though its limiting derivative remains aligned.
  const Point minimum{length(sub(left1, start)), length(sub(right2, end))};
  const auto preserve_handles = [&](Point lengths) {
    return Point{std::max(minimum.x, lengths.x), std::max(minimum.y, lengths.y)};
  };
  Point best = minimum;
  auto error = measure(best);
  // Reuse the shared Pencil/Clean Up fitting foundation, including geometric reparameterization.
  if (const auto fit = geometry::fit_pencil_cubic_candidate(samples, {first, last}, weights)) {
    const Point candidate = preserve_handles(
        {length(sub(fit->cubic.control1, start)), length(sub(fit->cubic.control2, end))});
    const auto candidate_error = measure(candidate);
    if (candidate_error < error) { best = candidate; error = candidate_error; }
  }
  // Refine the worst geometric deviation, rather than assigning half the cubic to each old segment.
  // Retain the original tangent spans; opposite handles are never changed.
  constexpr std::array<Point, 8> directions{{{1, 0}, {-1, 0}, {0, 1}, {0, -1},
                                            {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}};
  double step = arc_length * .125;
  for (unsigned iteration = 0; iteration < 64 && step > arc_length * 1e-6; ++iteration) {
    auto next = best;
    for (const auto offset : directions) {
      const auto candidate = preserve_handles(add(best, mul(offset, step)));
      const auto candidate_error = measure(candidate);
      if (candidate_error < error) { next = candidate; error = candidate_error; }
    }
    if (next == best) step *= .5;
    best = next;
  }
  return controls(best);
}
} // namespace vecto::core
