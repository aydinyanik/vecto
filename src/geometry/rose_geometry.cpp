#include "vecto/core/primitive_paths.hpp"
#include "primitive_point_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace vecto::core {

CanonicalPath make_rose_path(const PrimitiveIntent& primitive, const PrimitivePointFields* points) {
  CanonicalPath path;
  path.fill_rule = FillRule::even_odd;
  if (!std::isfinite(primitive.radius) || primitive.radius <= 0.0 ||
      !std::isfinite(primitive.start_angle) || primitive.rose_numerator < 1 ||
      primitive.rose_numerator > 64 || primitive.rose_denominator < 1 ||
      primitive.rose_denominator > 64) return path;

  const auto divisor = std::gcd(primitive.rose_numerator, primitive.rose_denominator);
  const auto p = primitive.rose_numerator / divisor;
  const auto q = primitive.rose_denominator / divisor;
  const bool half_period = (p % 2 != 0) && (q % 2 != 0);
  // Use u = theta/q: integer frequencies avoid ratio-dependent closure drift.
  const double period = std::numbers::pi * (half_period ? 1.0 : 2.0);
  // Cubic Hermite interpolation: highest harmonic advances at most pi/16.
  // Its local positional error is below 4e-6 * R, with bounded work (<=4096).
  const auto segments = (p + q) * (half_period ? 16u : 32u);
  const double step = period / segments;
  // Radius and rotation may be read per point; the petal counts are whole-object.
  const auto sample_of = [&](const PrimitiveIntent& values, double u) {
    const double rotation = std::remainder(values.start_angle, 360.0) * std::numbers::pi / 180.0;
    const double r = values.radius * std::cos(p * u);
    const double dr = -values.radius * p * std::sin(p * u);
    const double c = std::cos(q * u + rotation), s = std::sin(q * u + rotation);
    return std::pair{Point{r * c, r * s},
                     Point{dr * c - q * r * s, dr * s + q * r * c}};
  };
  if (points) {
    append_point_field_curve(path, primitive, *points, sample_of, 0.0, period, segments);
    path.elements.push_back({PathVerb::close, {}});
    update_point_field_bounds(path);
    return path;
  }
  const auto sample = [&](double u) { return sample_of(primitive, u); };
  const auto first = sample(0.0);
  auto previous = first;
  path.elements.reserve(segments + 2);
  path.elements.push_back({PathVerb::move, {{first.first, {}, {}}}});
  Rect bounds{first.first.x, first.first.y, 0.0, 0.0};
  const auto include = [&](Point point) {
    const double right = std::max(bounds.x + bounds.width, point.x);
    const double bottom = std::max(bounds.y + bounds.height, point.y);
    bounds.x = std::min(bounds.x, point.x);
    bounds.y = std::min(bounds.y, point.y);
    bounds.width = right - bounds.x;
    bounds.height = bottom - bounds.y;
  };
  for (unsigned index = 1; index <= segments; ++index) {
    const auto next = index == segments ? first : sample(index * step);
    const Point a{previous.first.x + previous.second.x * step / 3.0,
                  previous.first.y + previous.second.y * step / 3.0};
    const Point b{next.first.x - next.second.x * step / 3.0,
                  next.first.y - next.second.y * step / 3.0};
    path.elements.push_back({PathVerb::cubic, {{a, b, next.first}}});
    include(a); include(b); include(next.first);
    previous = next;
  }
  path.elements.push_back({PathVerb::close, {}});
  path.bounds = bounds;
  return path;
}

} // namespace vecto::core
