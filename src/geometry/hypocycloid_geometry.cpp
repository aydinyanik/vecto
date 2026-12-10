#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/hypocycloid.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "primitive_point_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {

std::vector<HypocycloidMember> hypocycloid_members(const PrimitiveIntent& primitive) {
  std::vector<HypocycloidMember> result;
  if (!std::isfinite(primitive.radius) || primitive.radius <= 0.0 ||
      primitive.radius > 1000000.0 || !std::isfinite(primitive.hypocycloid_phase) ||
      primitive.hypocycloid_cusps < 3 || primitive.hypocycloid_cusps > 64 ||
      primitive.hypocycloid_levels < 1 || primitive.hypocycloid_levels > 62)
    return result;
  const auto count = std::min(primitive.hypocycloid_levels, primitive.hypocycloid_cusps - 2);
  const double r = primitive.radius / primitive.hypocycloid_cusps;
  const double phase = std::remainder(primitive.hypocycloid_phase, 360.0) *
      std::numbers::pi / 180.0;
  AffineTransform pose;
  result.reserve(count);
  for (std::uint32_t level = 0; level < count; ++level) {
    const auto cusps = primitive.hypocycloid_cusps - level;
    result.push_back({r * cusps, cusps, pose});
    // Z_k(t)=r[(k-1)e^it+e^-i(k-1)t]. The child cusp parameters
    // t=phase+2*pi*j/(k-1) all lie on Z_k after this translation/rotation.
    // This is the snug nested motion (with slipping), not no-slip rolling.
    const double center_angle = -(cusps - 1.0) * phase;
    const AffineTransform child{std::cos(phase), std::sin(phase),
        -std::sin(phase), std::cos(phase), r * std::cos(center_angle),
        r * std::sin(center_angle)};
    pose = compose(pose, child);
  }
  return result;
}

namespace {
// Per point: each sample poses the nested levels with the values read there.
CanonicalPath point_field_hypocycloid(const PrimitiveIntent& primitive, const PrimitivePointFields& points) {
  CanonicalPath path;
  const auto members = hypocycloid_members(primitive);
  for (std::uint32_t level = 0; level < members.size(); ++level) {
    if (points.hypocycloid_level && *points.hypocycloid_level != level) continue;
    const auto sample = [level](const PrimitiveIntent& values, double t) -> std::pair<Point, Point> {
      const auto posed = hypocycloid_members(values);
      if (level >= posed.size()) return {};
      const auto& member = posed[level];
      const double r = member.radius / member.cusps, harmonic = member.cusps - 1.0;
      const Point derivative{-r * harmonic * (std::sin(t) + std::sin(harmonic * t)),
                              r * harmonic * (std::cos(t) - std::cos(harmonic * t))};
      const auto& m = member.to_object;
      return {transform_point(m, {r * (harmonic * std::cos(t) + std::cos(harmonic * t)),
                                  r * (harmonic * std::sin(t) - std::sin(harmonic * t))}),
              {m.a * derivative.x + m.c * derivative.y, m.b * derivative.x + m.d * derivative.y}};
    };
    append_point_field_curve(path, primitive, points, sample, 0.0, 2.0 * std::numbers::pi, 32u * members[level].cusps);
    path.elements.push_back({PathVerb::close, {}});
  }
  update_point_field_bounds(path);
  return path;
}
}  // namespace

CanonicalPath make_hypocycloid_path(const PrimitiveIntent& primitive, const PrimitivePointFields* points) {
  if (points) return point_field_hypocycloid(primitive, *points);
  CanonicalPath path;
  bool first_point = true;
  const auto include = [&](Point point) {
    if (first_point) { path.bounds = {point.x, point.y, 0.0, 0.0}; first_point = false; }
    const double right = std::max(path.bounds.x + path.bounds.width, point.x);
    const double bottom = std::max(path.bounds.y + path.bounds.height, point.y);
    path.bounds.x = std::min(path.bounds.x, point.x);
    path.bounds.y = std::min(path.bounds.y, point.y);
    path.bounds.width = right - path.bounds.x;
    path.bounds.height = bottom - path.bounds.y;
  };
  for (const auto& member : hypocycloid_members(primitive)) {
    const double r = member.radius / member.cusps, harmonic = member.cusps - 1.0;
    // 32 Hermite cubics per cusp: exact cusp boundaries, harmonic advances
    // by < pi/16, positional error < 4e-6 of the rolling-circle amplitude.
    const auto segments = 32u * member.cusps;
    const double step = 2.0 * std::numbers::pi / segments;
    const auto sample = [&](std::uint32_t index) {
      const double t = index * step;
      const Point position{r * (harmonic * std::cos(t) + std::cos(harmonic * t)),
                           r * (harmonic * std::sin(t) - std::sin(harmonic * t))};
      const Point derivative = index % 32u == 0 ? Point{} :
          Point{-r * harmonic * (std::sin(t) + std::sin(harmonic * t)),
                 r * harmonic * (std::cos(t) - std::cos(harmonic * t))};
      return std::pair{position, derivative};
    };
    const auto first = sample(0);
    auto previous = first;
    const auto start = transform_point(member.to_object, first.first);
    path.elements.push_back({PathVerb::move, {{start, {}, {}}}});
    include(start);
    for (std::uint32_t index = 1; index <= segments; ++index) {
      const auto next = index == segments ? first : sample(index);
      const auto c1 = transform_point(member.to_object,
          {previous.first.x + previous.second.x * step / 3.0,
           previous.first.y + previous.second.y * step / 3.0});
      const auto c2 = transform_point(member.to_object,
          {next.first.x - next.second.x * step / 3.0,
           next.first.y - next.second.y * step / 3.0});
      const auto end = transform_point(member.to_object, next.first);
      path.elements.push_back({PathVerb::cubic, {{c1, c2, end}}});
      include(c1); include(c2); include(end);
      previous = next;
    }
    path.elements.push_back({PathVerb::close, {}});
  }
  return path;
}
} // namespace vecto::core
