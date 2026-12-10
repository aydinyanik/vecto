#include "field_spaced_resample.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::geometry {

std::optional<std::vector<core::Point>> uniform_spaced_resample(
    const std::vector<core::Point>& points, bool closed, double spacing,
    std::size_t max_segments, double epsilon) {
  using point_math::length;
  using point_math::lerp;
  using point_math::sub;
  std::vector<core::Point> output;
  if (points.size() < 2) return output;
  if (!std::isfinite(spacing) || spacing <= 0.0) return std::nullopt;
  const std::size_t edges = closed ? points.size() : points.size() - 1;
  std::vector<double> cumulative{0.0};
  for (std::size_t edge = 0; edge < edges; ++edge)
    cumulative.push_back(cumulative.back() + length(sub(points[(edge + 1) % points.size()], points[edge])));
  const double total = cumulative.back();
  if (!std::isfinite(total)) return std::nullopt;
  if (total <= epsilon) return output;
  const double requested = std::max(1.0, std::ceil(total / spacing));
  if (!std::isfinite(requested) || requested > static_cast<double>(max_segments) ||
      requested >= static_cast<double>(std::numeric_limits<std::size_t>::max()))
    return std::nullopt;
  const auto intervals = static_cast<std::size_t>(requested);
  const std::size_t endpoint = closed ? 0 : 1;
  if (intervals > max_segments || intervals > output.max_size() - endpoint) return std::nullopt;
  const std::size_t count = intervals + endpoint;
  output.reserve(count);
  for (std::size_t sample = 0; sample < count; ++sample) {
    const double target = total * static_cast<double>(sample) / static_cast<double>(intervals);
    if (target <= 0.0) {
      output.push_back(points.front());
    } else if (target >= total) {
      output.push_back(closed ? points.front() : points.back());
    } else {
      const auto upper = std::upper_bound(cumulative.begin(), cumulative.end(), target);
      const auto edge = static_cast<std::size_t>(upper - cumulative.begin() - 1);
      const double span = cumulative[edge + 1] - cumulative[edge];
      output.push_back(lerp(points[edge], points[(edge + 1) % points.size()],
                            span > epsilon ? (target - cumulative[edge]) / span : 0.0));
    }
  }
  return output;
}

std::vector<core::Point> field_spaced_resample(
    const std::vector<core::Point>& points, bool closed, double spacing,
    const FieldSpacing& spacing_at) {
  using core::Point;
  using point_math::length;
  using point_math::lerp;
  using point_math::sub;
  constexpr double kEpsilon = 1e-9;
  if (points.size() < 2) return {};
  struct Span final { Point start{}, end{}; double units{}; };
  std::vector<Span> spans;
  double total_units{};
  const std::size_t edge_count = closed ? points.size() : points.size() - 1;
  for (std::size_t edge = 0; edge < edge_count; ++edge) {
    const Point start = points[edge];
    const Point end = points[(edge + 1) % points.size()];
    const double edge_length = length(sub(end, start));
    const std::size_t probes = std::clamp<std::size_t>(
        static_cast<std::size_t>(std::ceil(edge_length /
            std::max(0.5, spacing * 0.5))), 8, 256);
    Point previous = start;
    for (std::size_t probe = 0; probe < probes; ++probe) {
      const Point next = lerp(start, end,
          static_cast<double>(probe + 1) / probes);
      const Point midpoint = lerp(previous, next, 0.5);
      const double local_spacing = spacing_at(edge, midpoint,
          static_cast<std::uint32_t>(spans.size()));
      const double units = length(sub(next, previous)) /
          std::max(0.01, local_spacing);
      spans.push_back({previous, next, units});
      total_units += units;
      previous = next;
    }
  }
  if (total_units <= kEpsilon) return {};
  const std::size_t intervals = std::clamp<std::size_t>(
      static_cast<std::size_t>(std::ceil(total_units)), 1, 32768);
  const std::size_t count = closed ? intervals : intervals + 1;
  std::vector<Point> output;
  output.reserve(count);
  std::size_t span_index{};
  double consumed{};
  for (std::size_t sample = 0; sample < count; ++sample) {
    const double target = total_units * static_cast<double>(sample) / intervals;
    while (span_index + 1 < spans.size() &&
           consumed + spans[span_index].units < target) {
      consumed += spans[span_index].units;
      ++span_index;
    }
    const auto& span = spans[span_index];
    const double amount = span.units > kEpsilon
        ? std::clamp((target - consumed) / span.units, 0.0, 1.0) : 0.0;
    output.push_back(lerp(span.start, span.end, amount));
  }
  return output;
}

}  // namespace vecto::geometry
