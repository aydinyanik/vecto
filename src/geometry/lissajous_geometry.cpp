#include "vecto/core/primitive_paths.hpp"
#include "primitive_point_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace vecto::core {

CanonicalPath make_lissajous_path(const PrimitiveIntent& primitive, const PrimitivePointFields* points) {
  CanonicalPath path;
  path.fill_rule = FillRule::even_odd;
  if (!std::isfinite(primitive.width) || primitive.width <= 0.0 ||
      !std::isfinite(primitive.height) || primitive.height <= 0.0 ||
      !std::isfinite(primitive.lissajous_phase) ||
      primitive.lissajous_frequency_x < 1 || primitive.lissajous_frequency_x > 64 ||
      primitive.lissajous_frequency_y < 1 || primitive.lissajous_frequency_y > 64)
    return path;

  const auto divisor = std::gcd(primitive.lissajous_frequency_x,
                               primitive.lissajous_frequency_y);
  const auto a = primitive.lissajous_frequency_x / divisor;
  const auto b = primitive.lissajous_frequency_y / divisor;
  // Object-local cubic Hermite curve: each harmonic advances by <= pi/16.
  // Positional error is < 4e-6 of the amplitude per axis; at most 2048 cubics.
  const auto segments = 32u * std::max(a, b);
  const double step = 2.0 * std::numbers::pi / segments;
  // Size and phase may be read per point; the frequencies are whole-object.
  const auto sample_of = [&](const PrimitiveIntent& values, double t) {
    const double x = values.width * 0.5, y = values.height * 0.5;
    const double phase = std::remainder(values.lissajous_phase, 360.0) * std::numbers::pi / 180.0;
    return std::pair{Point{x * std::sin(a * t + phase), y * std::sin(b * t)},
                     Point{x * a * std::cos(a * t + phase), y * b * std::cos(b * t)}};
  };
  if (points) {
    append_point_field_curve(path, primitive, *points, sample_of, 0.0, 2.0 * std::numbers::pi, segments);
    path.elements.push_back({PathVerb::close, {}});
    update_point_field_bounds(path);
    return path;
  }
  const auto sample = [&](double t) { return sample_of(primitive, t); };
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
    const Point c1{previous.first.x + previous.second.x * step / 3.0,
                   previous.first.y + previous.second.y * step / 3.0};
    const Point c2{next.first.x - next.second.x * step / 3.0,
                   next.first.y - next.second.y * step / 3.0};
    path.elements.push_back({PathVerb::cubic, {{c1, c2, next.first}}});
    include(c1); include(c2); include(next.first);
    previous = next;
  }
  path.elements.push_back({PathVerb::close, {}});
  path.bounds = bounds;
  return path;
}

} // namespace vecto::core
