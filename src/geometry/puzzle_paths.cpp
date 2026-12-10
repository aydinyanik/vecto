#include "puzzle_internal.hpp"

#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::geometry::puzzle_detail {
namespace {

using point_math::add;
using point_math::cross;
using point_math::dot;
using point_math::length;
using point_math::mul;
using point_math::orientation;
using point_math::sub;

void push_distinct(Polyline& points, Point point) {
  if (!points.empty() && points.back().x == point.x && points.back().y == point.y) {
    return;
  }
  points.push_back(point);
}

void finish_contour(std::vector<Contour>& contours, Contour& current) {
  auto& points = current.points;
  if (current.closed && points.size() > 1 && points.front().x == points.back().x &&
      points.front().y == points.back().y) {
    points.pop_back();
  }
  const std::size_t minimum = current.closed ? 3 : 2;
  if (points.size() >= minimum) {
    contours.push_back(std::move(current));
  }
  current = {};
}

bool finite(Point point) {
  return std::isfinite(point.x) && std::isfinite(point.y);
}

double segment_parameter(Point point, Point a, Point b) {
  const Point direction = sub(b, a);
  const double squared = dot(direction, direction);
  if (squared <= 0.0) {
    return 0.0;
  }
  return std::clamp(dot(sub(point, a), direction) / squared, 0.0, 1.0);
}

bool on_segment(Point a, Point b, Point point) {
  return std::min(a.x, b.x) <= point.x && point.x <= std::max(a.x, b.x) &&
      std::min(a.y, b.y) <= point.y && point.y <= std::max(a.y, b.y);
}

int sign(double value) {
  return value > 0.0 ? 1 : (value < 0.0 ? -1 : 0);
}

void build_bands(Region& region) {
  std::size_t segments = region_segment_count(region);
  const auto band_count = std::clamp<std::size_t>(segments / 8, 1, 1024);
  region.band_height = region.bounds.height > 0.0
      ? region.bounds.height / static_cast<double>(band_count)
      : 1.0;
  region.bands.assign(band_count, {});
  const auto band_of = [&](double y) {
    const double offset = (y - region.bounds.y) / region.band_height;
    const auto last = static_cast<double>(band_count - 1);
    return static_cast<std::size_t>(std::clamp(std::floor(offset), 0.0, last));
  };
  for (std::uint32_t ring = 0; ring < region.rings.size(); ++ring) {
    const auto& points = region.rings[ring];
    for (std::uint32_t index = 0; index < points.size(); ++index) {
      const Point a = points[index];
      const Point b = points[(index + 1) % points.size()];
      const std::size_t first = band_of(std::min(a.y, b.y));
      const std::size_t last = band_of(std::max(a.y, b.y));
      for (std::size_t band = first; band <= last; ++band) {
        region.bands[band].push_back({ring, index});
      }
    }
  }
}

}  // namespace

std::vector<Contour> flatten_contours(const core::CanonicalPath& path, double tolerance) {
  std::vector<Contour> contours;
  Contour current;
  Point start{};
  Point last{};
  bool open = false;
  const auto begin_at = [&](Point point) {
    finish_contour(contours, current);
    current.points.push_back(point);
    start = point;
    last = point;
    open = true;
  };
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case core::PathVerb::move:
        begin_at(element.points[0]);
        break;
      case core::PathVerb::line:
        if (!open) {
          begin_at(last);
        }
        push_distinct(current.points, element.points[0]);
        last = element.points[0];
        break;
      case core::PathVerb::quadratic: {
        if (!open) {
          begin_at(last);
        }
        const Point control = element.points[0];
        const Point end = element.points[1];
        const Point c1 = add(last, mul(sub(control, last), 2.0 / 3.0));
        const Point c2 = add(end, mul(sub(control, end), 2.0 / 3.0));
        append_cubic_points(last, c1, c2, end, tolerance, current.points);
        last = end;
        break;
      }
      case core::PathVerb::cubic:
        if (!open) {
          begin_at(last);
        }
        append_cubic_points(last, element.points[0], element.points[1], element.points[2],
                            tolerance, current.points);
        last = element.points[2];
        break;
      case core::PathVerb::close:
        current.closed = true;
        finish_contour(contours, current);
        last = start;
        open = false;
        break;
    }
  }
  finish_contour(contours, current);
  std::erase_if(contours, [](const Contour& contour) {
    return !std::ranges::all_of(contour.points, finite);
  });
  return contours;
}

Region make_region(const core::CanonicalPath& path, double tolerance) {
  std::vector<Polyline> rings;
  for (auto& contour : flatten_contours(path, tolerance)) {
    if (contour.points.size() >= 3) {
      rings.push_back(std::move(contour.points));
    }
  }
  return make_region(std::move(rings), path.fill_rule);
}

Region make_region(std::vector<Polyline> rings, core::FillRule fill_rule) {
  Region region;
  region.fill_rule = fill_rule;
  for (auto& ring : rings) {
    if (ring.size() >= 3 && std::abs(signed_area(ring)) > 0.0) {
      region.rings.push_back(std::move(ring));
    }
  }
  if (region.rings.empty()) {
    return region;
  }
  bool first = true;
  for (const auto& ring : region.rings) {
    for (const Point point : ring) {
      point_math::include_point(region.bounds, first, point);
    }
  }
  build_bands(region);
  return region;
}

std::size_t region_segment_count(const Region& region) noexcept {
  std::size_t count = 0;
  for (const auto& ring : region.rings) {
    count += ring.size();
  }
  return count;
}

bool region_contains(const Region& region, Point point) {
  const auto& bounds = region.bounds;
  if (region.rings.empty() || point.y < bounds.y || point.y > bounds.y + bounds.height ||
      point.x < bounds.x || point.x > bounds.x + bounds.width) {
    return false;
  }
  const double offset = (point.y - bounds.y) / region.band_height;
  const auto last = static_cast<double>(region.bands.size() - 1);
  const auto band = static_cast<std::size_t>(std::clamp(std::floor(offset), 0.0, last));
  int winding = 0;
  for (const auto& reference : region.bands[band]) {
    const auto& ring = region.rings[reference.ring];
    const Point a = ring[reference.index];
    const Point b = ring[(reference.index + 1) % ring.size()];
    if (a.y <= point.y && b.y > point.y && orientation(a, b, point) > 0.0) {
      ++winding;
    } else if (b.y <= point.y && a.y > point.y && orientation(a, b, point) < 0.0) {
      --winding;
    }
  }
  return region.fill_rule == core::FillRule::even_odd ? (winding % 2) != 0 : winding != 0;
}

double signed_area(std::span<const Point> ring) noexcept {
  double twice = 0.0;
  for (std::size_t index = 0; index < ring.size(); ++index) {
    twice += cross(ring[index], ring[(index + 1) % ring.size()]);
  }
  return twice * 0.5;
}

Point area_centroid(std::span<const Point> ring) noexcept {
  double twice = 0.0;
  double x = 0.0;
  double y = 0.0;
  for (std::size_t index = 0; index < ring.size(); ++index) {
    const Point a = ring[index];
    const Point b = ring[(index + 1) % ring.size()];
    const double term = cross(a, b);
    twice += term;
    x += (a.x + b.x) * term;
    y += (a.y + b.y) * term;
  }
  if (std::abs(twice) <= std::numeric_limits<double>::min() || ring.empty()) {
    return ring.empty() ? Point{} : ring.front();
  }
  return {x / (3.0 * twice), y / (3.0 * twice)};
}

bool ring_contains(std::span<const Point> ring, Point point) noexcept {
  int winding = 0;
  for (std::size_t index = 0; index < ring.size(); ++index) {
    const Point a = ring[index];
    const Point b = ring[(index + 1) % ring.size()];
    if (a.y <= point.y && b.y > point.y && orientation(a, b, point) > 0.0) {
      ++winding;
    } else if (b.y <= point.y && a.y > point.y && orientation(a, b, point) < 0.0) {
      --winding;
    }
  }
  return winding != 0;
}

double polyline_length(std::span<const Point> points, bool closed) noexcept {
  double total = 0.0;
  for (std::size_t index = 1; index < points.size(); ++index) {
    total += length(sub(points[index], points[index - 1]));
  }
  if (closed && points.size() > 2) {
    total += length(sub(points.front(), points.back()));
  }
  return total;
}

Point point_at_length(std::span<const Point> points, bool closed, double distance) noexcept {
  if (points.empty()) {
    return {};
  }
  const double total = polyline_length(points, closed);
  if (total <= 0.0) {
    return points.front();
  }
  if (closed) {
    distance = std::fmod(distance, total);
    if (distance < 0.0) {
      distance += total;
    }
  } else {
    distance = std::clamp(distance, 0.0, total);
  }
  const std::size_t count = closed ? points.size() : points.size() - 1;
  for (std::size_t index = 0; index < count; ++index) {
    const Point a = points[index];
    const Point b = points[(index + 1) % points.size()];
    const double span = length(sub(b, a));
    if (distance <= span && span > 0.0) {
      return point_math::lerp(a, b, distance / span);
    }
    distance -= span;
  }
  return closed ? points.front() : points.back();
}

NearestPoint nearest_on_region(const Region& region, Point point) noexcept {
  NearestPoint best;
  double best_squared = std::numeric_limits<double>::infinity();
  for (std::size_t ring = 0; ring < region.rings.size(); ++ring) {
    const auto& points = region.rings[ring];
    double travelled = 0.0;
    for (std::size_t index = 0; index < points.size(); ++index) {
      const Point a = points[index];
      const Point b = points[(index + 1) % points.size()];
      const double t = segment_parameter(point, a, b);
      const Point candidate = point_math::lerp(a, b, t);
      const Point delta = sub(candidate, point);
      const double squared = dot(delta, delta);
      const double span = length(sub(b, a));
      if (squared < best_squared) {
        best_squared = squared;
        best = {candidate, ring, travelled + span * t, std::sqrt(squared)};
      }
      travelled += span;
    }
  }
  return best;
}

bool segments_touch(Point a, Point b, Point c, Point d) noexcept {
  const int o1 = sign(orientation(a, b, c));
  const int o2 = sign(orientation(a, b, d));
  const int o3 = sign(orientation(c, d, a));
  const int o4 = sign(orientation(c, d, b));
  if (o1 != o2 && o3 != o4) {
    return true;
  }
  return (o1 == 0 && on_segment(a, b, c)) || (o2 == 0 && on_segment(a, b, d)) ||
      (o3 == 0 && on_segment(c, d, a)) || (o4 == 0 && on_segment(c, d, b));
}

bool polylines_touch(std::span<const Point> a, std::span<const Point> b) noexcept {
  if (a.size() < 2 || b.size() < 2) {
    return false;
  }
  const core::Rect b_bounds = points_bounds(b);
  for (std::size_t i = 1; i < a.size(); ++i) {
    const Point a0 = a[i - 1];
    const Point a1 = a[i];
    const core::Rect segment{std::min(a0.x, a1.x), std::min(a0.y, a1.y),
                             std::abs(a1.x - a0.x), std::abs(a1.y - a0.y)};
    if (!rects_overlap(segment, b_bounds)) {
      continue;
    }
    for (std::size_t j = 1; j < b.size(); ++j) {
      const Point b0 = b[j - 1];
      const Point b1 = b[j];
      if (std::max(b0.x, b1.x) < segment.x || std::min(b0.x, b1.x) > segment.x + segment.width ||
          std::max(b0.y, b1.y) < segment.y || std::min(b0.y, b1.y) > segment.y + segment.height) {
        continue;
      }
      if (segments_touch(a0, a1, b0, b1)) {
        return true;
      }
    }
  }
  return false;
}

core::Rect points_bounds(std::span<const Point> points) noexcept {
  core::Rect bounds{};
  bool first = true;
  for (const Point point : points) {
    point_math::include_point(bounds, first, point);
  }
  return bounds;
}

bool rects_overlap(core::Rect a, core::Rect b, double margin) noexcept {
  return a.x <= b.x + b.width + margin && b.x <= a.x + a.width + margin &&
      a.y <= b.y + b.height + margin && b.y <= a.y + a.height + margin;
}

std::uint64_t mix_hash(std::uint64_t value) noexcept {
  value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
  value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
  return value ^ (value >> 31U);
}

std::uint64_t combine_hash(std::uint64_t seed, std::uint64_t value) noexcept {
  return mix_hash(seed ^ (value + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U)));
}

double unit_random(std::uint64_t key, std::uint32_t seed, unsigned channel) noexcept {
  const std::uint64_t mixed = mix_hash(key ^ (std::uint64_t{seed} << 32U) ^
                                       (0x9e3779b97f4a7c15ULL * (channel + 1U)));
  return static_cast<double>(mixed >> 11U) * 0x1.0p-53;
}

EdgePath polyline_edge_path(std::span<const Point> points) {
  EdgePath path;
  if (points.empty()) {
    return path;
  }
  path.start = points.front();
  path.segments.reserve(points.size() - 1);
  for (std::size_t index = 1; index < points.size(); ++index) {
    path.segments.push_back({false, {}, {}, points[index]});
  }
  return path;
}

EdgePath reversed(const EdgePath& path) {
  EdgePath result;
  if (path.segments.empty()) {
    result.start = path.start;
    return result;
  }
  result.start = path.segments.back().end;
  result.segments.reserve(path.segments.size());
  for (std::size_t index = path.segments.size(); index-- > 0;) {
    const auto& segment = path.segments[index];
    const Point previous = index == 0 ? path.start : path.segments[index - 1].end;
    result.segments.push_back({segment.cubic, segment.control2, segment.control1, previous});
  }
  return result;
}

void append_cubic_points(Point p0, Point p1, Point p2, Point p3, double tolerance,
                         Polyline& output) {
  const Point d1 = add(sub(p0, mul(p1, 2.0)), p2);
  const Point d2 = add(sub(p1, mul(p2, 2.0)), p3);
  const double deviation = std::max(length(d1), length(d2));
  const double steps = std::ceil(std::sqrt(0.75 * deviation / std::max(tolerance, 1e-12)));
  const int count = static_cast<int>(std::clamp(std::isfinite(steps) ? steps : 1.0, 1.0, 256.0));
  for (int step = 1; step <= count; ++step) {
    const double t = static_cast<double>(step) / count;
    push_distinct(output, point_math::cubic_point(p0, p1, p2, p3, t));
  }
}

void flatten_edge_path(const EdgePath& path, double tolerance, Polyline& output) {
  push_distinct(output, path.start);
  Point previous = path.start;
  for (const auto& segment : path.segments) {
    if (segment.cubic) {
      append_cubic_points(previous, segment.control1, segment.control2, segment.end, tolerance,
                          output);
    } else {
      push_distinct(output, segment.end);
    }
    previous = segment.end;
  }
}

}  // namespace vecto::geometry::puzzle_detail
