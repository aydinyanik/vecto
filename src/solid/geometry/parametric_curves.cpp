#include "parametric_recipes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace vecto::solid::parametric {
namespace {
using Kind = core::Parametric3DKind;
constexpr double tau = 2 * std::numbers::pi;

void sweep(Builder& builder, const core::Parametric3DIntent& p, const Curve& curve,
           double tube_radius, unsigned along, bool closed) {
  tube(builder, curve, tube_radius, std::max(12u, along), std::max(12u, unsigned(p.segments / 2)),
       closed, p.bevel_radius, unsigned(p.bevel_segments), p.edges);
}

std::vector<Vector> loop(const core::Parametric3DIntent& p) {
  const unsigned sides = unsigned(p.sides);
  std::vector<Point2> points;
  const bool star = unsigned(p.variant) == 1 || unsigned(p.variant) == 2;
  const unsigned count = star ? sides * 2 : sides;
  for (unsigned i = 0; i < count; ++i) {
    const double a = tau * i / count - tau / 4;
    const double r = star && i % 2 ? std::min(p.inner_radius, p.radius * .95) : p.radius;
    points.push_back({r * std::cos(a), r * std::sin(a)});
  }
  const double bend_radius = p.edges == core::Parametric3DEdge::fillet
      ? std::max(p.bevel_radius, std::min(p.tube_radius, p.radius * .15) * 1.5) : p.bevel_radius;
  const auto rounded = rounded_profile(points, bend_radius, unsigned(p.bevel_segments), p.edges);
  std::vector<Vector> result;
  for (const auto& point : rounded) {
    const Vector next{point.radius, point.height, 0};
    if (result.empty() || length(next - result.back()) > 1e-8) result.push_back(next);
  }
  return result;
}

Curve polyline_curve(std::vector<Vector> points) {
  std::vector<double> lengths{0};
  for (unsigned i = 0; i < points.size(); ++i)
    lengths.push_back(lengths.back() + length(points[(i + 1) % points.size()] - points[i]));
  const double total = lengths.back();
  return [points = std::move(points), lengths = std::move(lengths), total](double t) {
    const double distance = (t - std::floor(t)) * total;
    const auto at = std::upper_bound(lengths.begin(), lengths.end(), distance);
    const auto index = std::min(points.size() - 1, static_cast<std::size_t>(at - lengths.begin() - 1));
    const double blend = (distance - lengths[index]) / std::max(1e-12, lengths[index + 1] - lengths[index]);
    return points[index] * (1 - blend) + points[(index + 1) % points.size()] * blend;
  };
}

void sphere_at(Builder& builder, Vector center, double radius, unsigned segments, Vector scale = {1, 1, 1}) {
  std::vector<ProfilePoint> profile;
  for (unsigned i = 0; i <= segments / 2; ++i) {
    const double a = std::numbers::pi * i / (segments / 2);
    profile.push_back({radius * std::sin(a), -radius * std::cos(a), std::sin(a), -std::cos(a)});
  }
  revolve(builder, profile, segments, 0, 360, scale, center);
}
}

Curve outline_curve(const core::Parametric3DIntent& p) {
  const auto shape = unsigned(p.variant);
  if (shape >= 2) {
    return [p, shape](double t) {
      const double a = tau * t;
      double r = p.radius;
      if (shape == 2) {
        const double valley = std::min(p.inner_radius, p.radius * .95);
        r = valley + (p.radius - valley) * std::pow((1 + std::cos(p.sides * a)) / 2, 2);
      } else if (shape == 3) r *= .8 + .2 * std::cos(p.sides * a);
      return Vector{r * std::cos(a), r * std::sin(a), 0};
    };
  }
  return polyline_curve(loop(p));
}

bool build_curves(Builder& builder, const core::Parametric3DIntent& p) {
  const unsigned segments = unsigned(p.segments);
  if (p.kind == Kind::torus) {
    const double start = p.start_angle * tau / 360, sweep_angle = p.sweep_angle * tau / 360;
    sweep(builder, p, [&](double t) {
      const double a = start + t * sweep_angle;
      return Vector{p.radius * std::cos(a), p.radius * std::sin(a), 0};
    }, std::min(p.tube_radius, p.radius * .95), segments, p.sweep_angle == 360);
    return true;
  }
  if (p.kind == Kind::helix) {
    const double tube_radius = std::min(p.tube_radius,
        p.pitch > 0 && p.turns > 1 ? p.pitch * .48 : p.radius * .45);
    sweep(builder, p, [&](double t) {
      const double a = tau * p.turns * t;
      double radius = p.radius * std::max(.01, 1 - p.taper * t);
      if (unsigned(p.variant) == 1) radius *= std::max(.02, 1 - t);
      if (unsigned(p.variant) >= 2) radius *= std::max(.02, std::sin(std::numbers::pi * t));
      return Vector{radius * std::cos(a), p.pitch * p.turns * (t - .5), radius * std::sin(a)};
    }, tube_radius, unsigned(segments * p.turns), false);
    return true;
  }
  if (p.kind == Kind::spiral) {
    const double inner = std::min(p.inner_radius, p.radius * .95);
    const double separation = std::hypot((p.radius - inner) / p.turns, p.pitch);
    sweep(builder, p, [&](double t) {
      const double a = tau * p.turns * t;
      const double radius = inner + (p.radius - inner) * t;
      return Vector{radius * std::cos(a), radius * std::sin(a), p.pitch * p.turns * (t - .5)};
    }, std::min(p.tube_radius, separation * .45), unsigned(segments * p.turns), false);
    return true;
  }
  if (p.kind == Kind::knot) {
    const unsigned divisor = std::gcd(unsigned(p.sides), unsigned(p.count));
    const unsigned longitudinal = unsigned(p.sides) / divisor;
    const unsigned meridional = unsigned(p.count) / divisor;
    sweep(builder, p, [&](double t) {
      const double a = tau * t, ring = p.radius * (1 + .4 * std::cos(meridional * a));
      return Vector{ring * std::cos(longitudinal * a), ring * std::sin(longitudinal * a),
                    p.radius * .4 * std::sin(meridional * a)};
    }, std::min(p.tube_radius, p.radius * .12),
       std::min(4096u, segments * std::max(longitudinal, meridional)), true);
    return true;
  }
  if (p.kind == Kind::beaded) {
    const auto curve = outline_curve(p);
    for (unsigned i = 0; i < unsigned(p.count); ++i)
      sphere_at(builder, curve(double(i) / p.count), p.tube_radius, std::max(12u, segments / 2));
    return true;
  }
  if (p.kind == Kind::stacked) {
    for (unsigned i = 0; i < unsigned(p.count); ++i) {
      const double t = double(i) / (p.count - 1);
      const double radius = p.radius * std::max(.02, 1 - p.taper * t);
      const Vector offset{0, p.pitch * (i - (p.count - 1) / 2), 0};
      const double minor = std::min(p.thickness / 2, radius * .45);
      if (unsigned(p.variant) == 0) {
        std::vector<ProfilePoint> profile;
        for (unsigned j = 0; j < segments / 2; ++j) {
          const double a = tau * j / (segments / 2);
          profile.push_back({radius - minor + minor * std::cos(a), minor * std::sin(a), std::cos(a), std::sin(a)});
        }
        revolve(builder, profile, segments, 0, 360, {1, 1, 1}, offset);
      } else {
        const std::array<Point2, 4> points{{{0, -p.thickness / 2}, {radius, -p.thickness / 2},
                                          {radius, p.thickness / 2}, {0, p.thickness / 2}}};
        const auto profile = rounded_profile(points, p.bevel_radius, unsigned(p.bevel_segments), p.edges, true);
        revolve(builder, profile, segments, 0, 360, {1, 1, 1}, offset);
      }
    }
    return true;
  }
  return false;
}

}  // namespace vecto::solid::parametric
