#pragma once

#include "point_distribution.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {

// Evaluated coordinate chart, never document state. Each operation projects its
// incoming position, so spatial membership follows earlier Effectors, not IDs.
struct DistributionLayout final {
  enum class Kind { grid, radial, path } kind{Kind::grid};
  Point lower{}, period{}, radii{100, 100};
  double normal_offset{}, range_start{}, range_end{1};
  AffineTransform frame{}, inverse_frame{};
  struct Segment { Point a, b; double start{}, length{}; };
  struct Curve { std::vector<Segment> segments; double length{}, start{}; bool closed{}; std::size_t anchors{}; };
  std::vector<Curve> curves;
  double path_length{}, path_step{};
  std::uint32_t path_count{};
  bool combined_path{}, path_anchors{}, follow_tangent{};
  ClonerRadialOrientation radial_orientation{ClonerRadialOrientation::fixed};
  std::size_t sample_work{1};

  static double shifted(double value, double offset, double low, double extent, bool wrap) {
    if (!wrap || extent <= 1e-12 || offset == 0) return value + offset;
    double result = std::fmod(value - low + std::fmod(offset, extent), extent);
    return low + (result < 0 ? result + extent : result);
  }
  void set_frame(AffineTransform value) {
    frame = value; inverse_frame = inverse(value).value_or(AffineTransform{});
  }
  void add_curve(const ReferencePolyline& line) {
    Curve curve; curve.start = path_length; curve.closed = line.closed; curve.anchors = line.anchors.size();
    for (std::size_t i = 1; i < line.points.size(); ++i) {
      const auto a = line.points[i - 1], b = line.points[i];
      const double length = std::hypot(b.x - a.x, b.y - a.y);
      if (length <= 1e-12) continue;
      curve.segments.push_back({a, b, curve.length, length});
      curve.length += length;
    }
    if (!curve.segments.empty()) {
      path_length += curve.length;
      sample_work += curve.segments.size(); curves.push_back(std::move(curve));
    }
  }
  Point shift(Point incoming, Point offset, bool wrap_along, bool wrap_across,
              double* tangent_delta = nullptr) const {
    if (tangent_delta) *tangent_delta = 0;
    if (offset.x == 0 && offset.y == 0) return incoming;
    Point p = transform_point(inverse_frame, incoming), result = p;
    if (kind == Kind::grid) {
      result = {shifted(p.x, offset.x, lower.x, period.x, wrap_along),
                shifted(p.y, offset.y, lower.y, period.y, wrap_across)};
    } else if (kind == Kind::radial) {
      constexpr double degrees = 180.0 / std::numbers::pi;
      const double rx = std::max(1e-12, radii.x), ry = std::max(1e-12, radii.y);
      double angle = std::atan2(p.y * rx, p.x * ry);
      const auto orientation = [&](double a) { return radial_orientation == ClonerRadialOrientation::radial
          ? std::atan2(ry * std::sin(a), rx * std::cos(a)) : std::atan2(ry * std::cos(a), -rx * std::sin(a)); };
      const double incoming_angle = orientation(angle);
      const double base = std::hypot(rx * std::cos(angle), ry * std::sin(angle));
      double across = std::hypot(p.x, p.y) - base - normal_offset;
      across = shifted(across, offset.y, lower.y, period.y, wrap_across);
      const double authored_angle = angle * degrees + 360.0 * std::round(
          (lower.x + period.x * .5 - angle * degrees) / 360.0);
      angle = shifted(authored_angle, offset.x, lower.x, period.x, wrap_along) / degrees;
      const Point ellipse{rx * std::cos(angle), ry * std::sin(angle)};
      const double length = std::hypot(ellipse.x, ellipse.y);
      const double scale = (length + normal_offset + across) / length;
      result = {ellipse.x * scale, ellipse.y * scale};
      if (tangent_delta && radial_orientation != ClonerRadialOrientation::fixed)
        *tangent_delta = (orientation(angle) - incoming_angle) * degrees;
    } else {
      const Curve* nearest{}; double along{}, across{}, incoming_angle{};
      double best = std::numeric_limits<double>::infinity();
      for (const auto& curve : curves) for (const auto& s : curve.segments) {
        const Point tangent{(s.b.x - s.a.x) / s.length, (s.b.y - s.a.y) / s.length};
        const double projected = (p.x - s.a.x) * tangent.x + (p.y - s.a.y) * tangent.y;
        const double distance = std::clamp(projected, 0.0, s.length);
        const Point delta{p.x - s.a.x - distance * tangent.x, p.y - s.a.y - distance * tangent.y};
        const double squared = delta.x * delta.x + delta.y * delta.y;
        if (squared < best) {
          best = squared; nearest = &curve; along = s.start + distance;
          if (!curve.closed && ((&s == &curve.segments.front() && projected < 0) ||
              (&s == &curve.segments.back() && projected > s.length))) along = s.start + projected;
          across = -delta.x * tangent.y + delta.y * tangent.x - normal_offset;
          incoming_angle = std::atan2(tangent.y, tangent.x);
        }
      }
      if (!nearest) return incoming;
      const double length = combined_path ? path_length : nearest->length;
      if (combined_path) along += nearest->start;
      const bool closed = !combined_path && nearest->closed && range_start == 0 && range_end == 1;
      const double span = (range_end - range_start) * length;
      const auto count = path_anchors ? nearest->anchors : path_count;
      const double pitch = path_step > 0 ? path_step : count > 1 ? span / (closed ? count : count - 1) : 0;
      along = shifted(along, offset.x, range_start * length - (closed ? 0 : pitch * .5),
          span + (closed ? 0 : pitch), wrap_along);
      if (closed && wrap_along) along = along - std::floor(along / length) * length;
      else if (!wrap_along && offset.x != 0) along = std::clamp(along, 0.0, length);
      if (combined_path) {
        const auto curve = std::lower_bound(curves.begin(), curves.end(), along,
            [](const Curve& c, double value) { return c.start + c.length < value; });
        nearest = curve == curves.end() ? &curves.back() : &*curve;
        along -= nearest->start;
      }
      across = shifted(across, offset.y, lower.y, period.y, wrap_across) + normal_offset;
      const auto it = std::lower_bound(nearest->segments.begin(), nearest->segments.end(), along,
          [](const Segment& s, double value) { return s.start + s.length < value; });
      const auto& s = it == nearest->segments.end() ? nearest->segments.back() : *it;
      const Point tangent{(s.b.x - s.a.x) / s.length, (s.b.y - s.a.y) / s.length};
      if (tangent_delta && offset.x != 0)
        *tangent_delta = (std::atan2(tangent.y, tangent.x) - incoming_angle) * 180.0 / std::numbers::pi;
      result = {s.a.x + tangent.x * (along - s.start) - tangent.y * across,
                s.a.y + tangent.y * (along - s.start) + tangent.x * across};
    }
    return transform_point(frame, result);
  }
};

inline void configure_layout_rows(DistributionLayout& layout, const PointGenerationIntent& p) {
  const double end = (p.cloner_rows_count ? p.cloner_rows_count - 1 : 0) * p.cloner_rows_spacing;
  layout.lower.y = std::min(0.0, end) - std::abs(p.cloner_rows_spacing) * .5;
  layout.period.y = std::abs(p.cloner_rows_spacing) * p.cloner_rows_count;
}
} // namespace vecto::core
