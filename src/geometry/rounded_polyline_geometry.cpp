#include "primitive_geometry_helpers.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {

using geometry::point_math::cubic_point;
using geometry::point_math::include_point;

constexpr double kPi = 3.14159265358979323846264338327950288;

void close(CanonicalPath& path) { path.elements.push_back({PathVerb::close, {}}); }

void include_cubic_axis(double p0, double p1, double p2, double p3,
                        Point c0, Point c1, Point c2, Point c3,
                        Rect& bounds, bool& first) noexcept {
  const double a = -p0 + 3.0 * p1 - 3.0 * p2 + p3;
  const double b = 2.0 * (p0 - 2.0 * p1 + p2);
  const double c = p1 - p0;
  constexpr double epsilon = 1.0e-14;
  if (std::abs(a) <= epsilon) {
    if (std::abs(b) > epsilon) {
      const double t = -c / b;
      if (t > 0.0 && t < 1.0)
        include_point(bounds, first, cubic_point(c0, c1, c2, c3, t));
    }
    return;
  }
  const double discriminant = b * b - 4.0 * a * c;
  if (discriminant < 0.0) return;
  const double root = std::sqrt(discriminant);
  for (const double t : {(-b - root) / (2.0 * a),
                         (-b + root) / (2.0 * a)}) {
    if (t > 0.0 && t < 1.0)
      include_point(bounds, first, cubic_point(c0, c1, c2, c3, t));
  }
}

} // namespace

RoundedCorner round_corner(Point previous, Point vertex, Point next, double radius) {
  RoundedCorner corner;
  corner.incoming = corner.outgoing = vertex;
  const Point previous_ray{previous.x - vertex.x, previous.y - vertex.y};
  const Point next_ray{next.x - vertex.x, next.y - vertex.y};
  const double previous_length = std::hypot(previous_ray.x, previous_ray.y);
  const double next_length = std::hypot(next_ray.x, next_ray.y);
  if (radius <= 0.0 || previous_length <= 1.0e-12 || next_length <= 1.0e-12) return corner;
  const Point a{previous_ray.x / previous_length, previous_ray.y / previous_length};
  const Point b{next_ray.x / next_length, next_ray.y / next_length};
  const double theta = std::acos(std::clamp(a.x * b.x + a.y * b.y, -1.0, 1.0));
  const double tangent = std::tan(theta * 0.5);
  const double sweep = kPi - theta;
  if (!std::isfinite(tangent) || tangent <= 1.0e-12 || sweep <= 1.0e-12) return corner;
  const double distance = std::min(radius / tangent, std::min(previous_length, next_length) * 0.499999);
  if (distance <= 1.0e-12) return corner;
  const double actual_radius = distance * tangent;
  const double handle = 4.0 / 3.0 * std::tan(sweep * 0.25) * actual_radius;
  corner.incoming = {vertex.x + a.x * distance, vertex.y + a.y * distance};
  corner.outgoing = {vertex.x + b.x * distance, vertex.y + b.y * distance};
  corner.control_in = {corner.incoming.x - a.x * handle, corner.incoming.y - a.y * handle};
  corner.control_out = {corner.outgoing.x - b.x * handle, corner.outgoing.y - b.y * handle};
  corner.rounded = true;
  return corner;
}

CanonicalPath make_rounded_polyline(const std::vector<Point>& vertices,
                                    const std::vector<double>& radii, bool closed) {
  CanonicalPath path;
  if (vertices.size() < (closed ? 3u : 2u) || vertices.size() != radii.size()) return path;

  const bool has_rounding = std::ranges::any_of(
      radii, [](double radius) { return radius > 0.0; });
  Rect bounds{};
  bool first = true;
  if (!has_rounding) {
    for (std::size_t index = 0; index < vertices.size(); ++index) {
      path.elements.push_back({index == 0 ? PathVerb::move : PathVerb::line,
                               {{vertices[index], {}, {}}}});
      include_point(bounds, first, vertices[index]);
    }
    if (closed) close(path);
    path.bounds = bounds;
    return path;
  }

  std::vector<RoundedCorner> corners(vertices.size());
  for (std::size_t index = 0; index < vertices.size(); ++index) {
    const bool end = !closed && (index == 0 || index + 1 == vertices.size());
    corners[index] = round_corner(vertices[(index + vertices.size() - 1) % vertices.size()], vertices[index],
                                  vertices[(index + 1) % vertices.size()], end ? 0.0 : radii[index]);
  }

  Point current = closed ? corners.back().outgoing : corners.front().outgoing;
  path.elements.push_back({PathVerb::move, {{current, {}, {}}}});
  include_point(bounds, first, current);
  for (std::size_t index = closed ? 0 : 1; index < corners.size(); ++index) {
    const auto& corner = corners[index];
    path.elements.push_back({PathVerb::line, {{corner.incoming, {}, {}}}});
    include_point(bounds, first, corner.incoming);
    current = corner.incoming;
    if (!corner.rounded) continue;
    path.elements.push_back({PathVerb::cubic,
                             {{corner.control_in, corner.control_out,
                               corner.outgoing}}});
    include_point(bounds, first, corner.outgoing);
    include_cubic_axis(current.x, corner.control_in.x, corner.control_out.x,
                       corner.outgoing.x, current, corner.control_in,
                       corner.control_out, corner.outgoing, bounds, first);
    include_cubic_axis(current.y, corner.control_in.y, corner.control_out.y,
                       corner.outgoing.y, current, corner.control_in,
                       corner.control_out, corner.outgoing, bounds, first);
    current = corner.outgoing;
  }
  if (closed) close(path);
  path.bounds = bounds;
  return path;
}

} // namespace vecto::core
