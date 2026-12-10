#pragma once

#include "curl_internal.hpp"
#include "vecto/core/point_population.hpp"
#include <cmath>

namespace vecto::core::curl_detail {

struct CurlBudget final {
  std::size_t samples{2'000'000}, segments{};
  bool exhausted{};
  bool sample() noexcept {
    if (!samples) { exhausted = true; return false; }
    --samples; return true;
  }
};

inline Point cubic_point(Point start, const CubicSegment& segment, double t) noexcept {
  return geometry::point_math::cubic_point(start, segment.control1, segment.control2,
                                           segment.end, t);
}

template<class Map>
bool append_curl_interval(const Map& map, double from, double to, Point start, Piece& output) {
  if (map.budget.exhausted || map.budget.segments >= kMaximumSegments) return false;
  const double middle = (from + to) * 0.5;
  if (middle == from || middle == to) return false;
  const auto left = map.integral(from, middle), right = map.integral(middle, to);
  const auto displacement = add(left, right), end = add(start, displacement);
  if (!is_finite(end.x) || !is_finite(end.y)) return false;
  const CubicSegment fitted{add(start, mul(map.derivative(from), (to - from) / 3.0)),
      sub(end, mul(map.derivative(to), (to - from) / 3.0)), end};
  auto delta = sub(displacement, map.integral(from, to));
  bool accepted = std::hypot(delta.x, delta.y) <= 0.001;
  for (const double fraction : {1.0 / 6.0, 1.0 / 3.0, 0.5, 2.0 / 3.0, 5.0 / 6.0}) {
    const auto actual = add(start, map.integral(from, from + (to - from) * fraction));
    delta = sub(actual, cubic_point(start, fitted, fraction));
    accepted = accepted && std::hypot(delta.x, delta.y) <= 0.01;
  }
  if (map.budget.exhausted) return false;
  if (accepted) {
    ++map.budget.segments;
    output.segments.push_back(fitted);
    return true;
  }
  return append_curl_interval(map, from, middle, start, output) &&
      append_curl_interval(map, middle, to, output.segments.back().end, output);
}

}  // namespace vecto::core::curl_detail
