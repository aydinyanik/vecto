#include "generate_convex_hull.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::EvaluationQuality;
using core::PathElement;
using core::PathVerb;
using core::Point;

constexpr double kParameterEpsilon = 1.0e-12;
constexpr int kMaximumSubdivisionDepth = 18;
constexpr std::size_t kMaximumHullSamples = 400'000;

using point_math::add;
using point_math::lerp;
using point_math::mul;
using point_math::orientation;
using point_math::sub;
using point_math::update_bounds;
double distance_squared(Point a, Point b) {
  const Point delta = sub(a, b);
  return delta.x * delta.x + delta.y * delta.y;
}

double point_line_distance(Point point, Point start, Point end) {
  const Point edge = sub(end, start);
  const Point offset = sub(point, start);
  const double squared = edge.x * edge.x + edge.y * edge.y;
  const double t = squared > 0.0
      ? std::clamp((offset.x * edge.x + offset.y * edge.y) / squared, 0.0, 1.0)
      : 0.0;
  return std::hypot(offset.x - t * edge.x, offset.y - t * edge.y);
}

struct SourceSegment final {
  PathVerb verb{PathVerb::line};
  // Every segment is also represented as a cubic for adaptive sampling.
  std::array<Point, 4> cubic{};
  // Quadratic control point. It remains authoritative for exact quadratic
  // interval reconstruction rather than round-tripping through cubic form.
  Point quadratic_control{};
};

bool same_point(Point a, Point b, double epsilon) {
  return distance_squared(a, b) <= epsilon * epsilon;
}

std::vector<SourceSegment> collect_segments(
    const std::vector<CanonicalPath>& input) {
  std::vector<SourceSegment> segments;
  for (const auto& path : input) {
    Point cursor{};
    Point contour_start{};
    bool active = false;
    for (const auto& element : path.elements) {
      switch (element.verb) {
        case PathVerb::move:
          cursor = contour_start = element.points[0];
          active = true;
          break;
        case PathVerb::line:
          if (active) {
            const Point end = element.points[0];
            segments.push_back({PathVerb::line, {cursor, cursor, end, end}, {}});
            cursor = end;
          }
          break;
        case PathVerb::quadratic:
          if (active) {
            const Point control = element.points[0];
            const Point end = element.points[1];
            segments.push_back({PathVerb::quadratic,
                {cursor, lerp(cursor, control, 2.0 / 3.0),
                 lerp(end, control, 2.0 / 3.0), end}, control});
            cursor = end;
          }
          break;
        case PathVerb::cubic:
          if (active) {
            segments.push_back({PathVerb::cubic,
                {cursor, element.points[0], element.points[1], element.points[2]}, {}});
            cursor = element.points[2];
          }
          break;
        case PathVerb::close:
          if (active && !same_point(cursor, contour_start, 1.0e-12))
            segments.push_back({PathVerb::line,
                {cursor, cursor, contour_start, contour_start}, {}});
          cursor = contour_start;
          active = false;
          break;
      }
    }
  }
  return segments;
}

struct CubicSplit final {
  std::array<Point, 4> left{};
  std::array<Point, 4> right{};
};

CubicSplit split_cubic(const std::array<Point, 4>& value, double t) {
  const Point p01 = lerp(value[0], value[1], t);
  const Point p12 = lerp(value[1], value[2], t);
  const Point p23 = lerp(value[2], value[3], t);
  const Point p012 = lerp(p01, p12, t);
  const Point p123 = lerp(p12, p23, t);
  const Point point = lerp(p012, p123, t);
  return {{value[0], p01, p012, point},
          {point, p123, p23, value[3]}};
}

std::array<Point, 4> cubic_interval(const std::array<Point, 4>& source,
                                    double first, double last) {
  bool reverse = first > last;
  if (reverse) std::swap(first, last);
  std::array<Point, 4> interval = source;
  if (last < 1.0 - kParameterEpsilon)
    interval = split_cubic(interval, last).left;
  if (first > kParameterEpsilon) {
    const double local = last > kParameterEpsilon ? first / last : 0.0;
    interval = split_cubic(interval, local).right;
  }
  if (reverse) std::reverse(interval.begin(), interval.end());
  return interval;
}

struct Quadratic final { Point start{}, control{}, end{}; };
struct QuadraticSplit final { Quadratic left{}, right{}; };

QuadraticSplit split_quadratic(Quadratic value, double t) {
  const Point first = lerp(value.start, value.control, t);
  const Point second = lerp(value.control, value.end, t);
  const Point point = lerp(first, second, t);
  return {{value.start, first, point}, {point, second, value.end}};
}

Quadratic quadratic_interval(const SourceSegment& source,
                              double first, double last) {
  bool reverse = first > last;
  if (reverse) std::swap(first, last);
  Quadratic interval{source.cubic[0], source.quadratic_control, source.cubic[3]};
  if (last < 1.0 - kParameterEpsilon)
    interval = split_quadratic(interval, last).left;
  if (first > kParameterEpsilon) {
    const double local = last > kParameterEpsilon ? first / last : 0.0;
    interval = split_quadratic(interval, local).right;
  }
  if (reverse) std::swap(interval.start, interval.end);
  return interval;
}

struct Contact final {
  std::size_t segment{};
  std::size_t ordinal{};
  double parameter{};
};

struct Sample final {
  Point point{};
  Contact contact{};
};

bool append_sample(std::vector<Sample>& samples, Point point,
                   std::size_t segment, std::size_t ordinal, double parameter) {
  if (samples.size() >= kMaximumHullSamples) return false;
  samples.push_back({point, {segment, ordinal, parameter}});
  return true;
}

bool sample_cubic(const std::array<Point, 4>& cubic, double tolerance, std::size_t segment,
                  std::size_t& ordinal, std::vector<Sample>& output) {
  auto is_flat = [tolerance](const std::array<Point, 4>& piece) {
    return std::max(point_line_distance(piece[1], piece[0], piece[3]),
                    point_line_distance(piece[2], piece[0], piece[3])) <= tolerance;
  };
  auto emit_piece = [&](const std::array<Point, 4>& piece, double, double last) {
    ++ordinal;
    return append_sample(output, piece[3], segment, ordinal, last);
  };
  return point_math::subdivide_cubic(cubic, 0, kMaximumSubdivisionDepth, true, is_flat,
                                     emit_piece);
}

struct HullVertex final {
  Point point{};
  std::vector<Contact> contacts;
};

std::vector<HullVertex> merge_samples(std::vector<Sample> samples,
                                      double point_epsilon) {
  std::ranges::sort(samples, [](const Sample& left, const Sample& right) {
    if (left.point.x != right.point.x) return left.point.x < right.point.x;
    if (left.point.y != right.point.y) return left.point.y < right.point.y;
    if (left.contact.segment != right.contact.segment)
      return left.contact.segment < right.contact.segment;
    return left.contact.parameter < right.contact.parameter;
  });
  std::vector<HullVertex> vertices;
  for (const auto& sample : samples) {
    if (!vertices.empty() &&
        same_point(vertices.back().point, sample.point, point_epsilon)) {
      vertices.back().contacts.push_back(sample.contact);
    } else {
      vertices.push_back({sample.point, {sample.contact}});
    }
  }
  return vertices;
}

std::vector<HullVertex> convex_vertices(std::vector<HullVertex> points,
                                        double orientation_epsilon) {
  if (points.size() <= 2) return points;
  std::vector<HullVertex> lower;
  for (const auto& point : points) {
    while (lower.size() >= 2 &&
           orientation(lower[lower.size() - 2].point, lower.back().point,
                 point.point) <= orientation_epsilon)
      lower.pop_back();
    lower.push_back(point);
  }
  std::vector<HullVertex> upper;
  for (auto iterator = points.rbegin(); iterator != points.rend(); ++iterator) {
    while (upper.size() >= 2 &&
           orientation(upper[upper.size() - 2].point, upper.back().point,
                 iterator->point) <= orientation_epsilon)
      upper.pop_back();
    upper.push_back(*iterator);
  }
  lower.pop_back();
  upper.pop_back();
  lower.insert(lower.end(), std::make_move_iterator(upper.begin()),
               std::make_move_iterator(upper.end()));
  return lower;
}

struct SourceEdge final {
  std::size_t segment{};
  double first{};
  double last{};
};

std::optional<SourceEdge> source_edge(const HullVertex& first,
                                      const HullVertex& last) {
  for (const auto& left : first.contacts) {
    for (const auto& right : last.contacts) {
      if (left.segment != right.segment || left.ordinal == right.ordinal)
        continue;
      const auto ordinal_delta = left.ordinal > right.ordinal
          ? left.ordinal - right.ordinal : right.ordinal - left.ordinal;
      // Exact curve reconstruction is allowed only across adjacent adaptive
      // samples. This prevents a concave interval hidden inside a hull chord
      // from being reintroduced into the result.
      if (ordinal_delta == 1)
        return SourceEdge{left.segment, left.parameter, right.parameter};
    }
  }
  return std::nullopt;
}

bool mergeable(const std::optional<SourceEdge>& first,
               const std::optional<SourceEdge>& second) {
  if (!first || !second || first->segment != second->segment ||
      std::abs(first->last - second->first) > kParameterEpsilon)
    return false;
  return (first->last - first->first) * (second->last - second->first) > 0.0;
}

void append_source_interval(CanonicalPath& path, const SourceSegment& source,
                            double first, double last) {
  if (source.verb == PathVerb::line) {
    const Point end = lerp(source.cubic[0], source.cubic[3], last);
    path.elements.push_back({PathVerb::line, {{end, {}, {}}}});
    return;
  }
  if (source.verb == PathVerb::quadratic) {
    const auto interval = quadratic_interval(source, first, last);
    path.elements.push_back(
        {PathVerb::quadratic, {{interval.control, interval.end, {}}}});
    return;
  }
  const auto interval = cubic_interval(source.cubic, first, last);
  path.elements.push_back(
      {PathVerb::cubic, {{interval[1], interval[2], interval[3]}}});
}

double hull_tolerance(EvaluationQuality quality, double extent) {
  double absolute = 0.05;
  double relative = 0.0005;
  switch (quality) {
    case EvaluationQuality::interactive:
      absolute = 0.5;
      relative = 0.005;
      break;
    case EvaluationQuality::preview:
      break;
    case EvaluationQuality::final:
      absolute = 0.005;
      relative = 0.00005;
      break;
  }
  // Pixel-like absolute tolerances must not collapse a very small document
  // curve into one chord. The relative cap keeps behavior scale-stable.
  return std::max(1.0e-12, std::min(absolute, extent * relative));
}

}  // namespace

GenerateResult evaluate_convex_hull(const std::vector<CanonicalPath>& input,
                                    std::size_t max_output_segments,
                                    EvaluationQuality quality) {
  const auto segments = collect_segments(input);
  if (segments.empty()) return {};

  double minimum_x = segments.front().cubic[0].x;
  double maximum_x = minimum_x;
  double minimum_y = segments.front().cubic[0].y;
  double maximum_y = minimum_y;
  for (const auto& segment : segments) {
    for (Point point : segment.cubic) {
      minimum_x = std::min(minimum_x, point.x);
      maximum_x = std::max(maximum_x, point.x);
      minimum_y = std::min(minimum_y, point.y);
      maximum_y = std::max(maximum_y, point.y);
    }
  }
  const double extent = std::max(maximum_x - minimum_x, maximum_y - minimum_y);
  const double point_epsilon = std::max(1.0e-10, extent * 1.0e-12);
  const double orientation_epsilon = std::max(1.0e-16, extent * extent * 1.0e-14);

  std::vector<Sample> samples;
  samples.reserve(segments.size() * 8);
  const double tolerance = hull_tolerance(quality, extent);
  for (std::size_t index = 0; index < segments.size(); ++index) {
    std::size_t ordinal{};
    if (!append_sample(samples, segments[index].cubic[0], index, ordinal, 0.0) ||
        !sample_cubic(segments[index].cubic, tolerance, index, ordinal, samples))
      return {{}, true};
  }

  auto hull = convex_vertices(merge_samples(std::move(samples), point_epsilon),
                              orientation_epsilon);
  if (hull.size() < 2) return {};
  if (hull.size() == 2) {
    if (max_output_segments < 1) return {{}, true};
    CanonicalPath path;
    path.elements = {{PathVerb::move, {{hull[0].point, {}, {}}}},
                     {PathVerb::line, {{hull[1].point, {}, {}}}}};
    update_bounds(path);
    return {{{std::move(path), GenerateRole::primary}}, false};
  }

  std::vector<std::optional<SourceEdge>> edges;
  edges.reserve(hull.size());
  for (std::size_t index = 0; index < hull.size(); ++index)
    edges.push_back(source_edge(hull[index], hull[(index + 1) % hull.size()]));

  std::size_t start{};
  for (std::size_t index = 0; index < edges.size(); ++index) {
    const std::size_t previous = (index + edges.size() - 1) % edges.size();
    if (!mergeable(edges[previous], edges[index])) {
      start = index;
      break;
    }
  }

  CanonicalPath path;
  path.elements.push_back({PathVerb::move, {{hull[start].point, {}, {}}}});
  std::size_t emitted{};
  for (std::size_t offset = 0; offset < edges.size();) {
    const std::size_t index = (start + offset) % edges.size();
    if (!edges[index]) {
      path.elements.push_back({PathVerb::line,
          {{hull[(index + 1) % hull.size()].point, {}, {}}}});
      ++offset;
      ++emitted;
    } else {
      SourceEdge interval = *edges[index];
      std::size_t run = 1;
      while (offset + run < edges.size()) {
        const std::size_t next = (start + offset + run) % edges.size();
        const std::size_t previous = (next + edges.size() - 1) % edges.size();
        if (!mergeable(edges[previous], edges[next])) break;
        interval.last = edges[next]->last;
        ++run;
      }
      append_source_interval(path, segments[interval.segment],
                             interval.first, interval.last);
      offset += run;
      ++emitted;
    }
    if (emitted > max_output_segments) return {{}, true};
  }
  path.elements.push_back({PathVerb::close, {}});
  update_bounds(path);
  return {{{std::move(path), GenerateRole::primary}}, false};
}

}  // namespace vecto::geometry
