#include "coordinate_space_mapping.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace vecto::core {
namespace {
constexpr double pi = std::numbers::pi;
Point add(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
Point sub(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
Point mul(Point a, double k) { return {a.x * k, a.y * k}; }
Point blend(Point a, Point b, double t) { return add(a, mul(sub(b, a), t)); }
Point rotate(Point p, double a) {
  return {p.x * std::cos(a) - p.y * std::sin(a), p.x * std::sin(a) + p.y * std::cos(a)};
}
Point along_guide(const CoordinateMapContext& c, double u, double offset) {
  if (c.guide.empty()) return {};
  const double distance = std::clamp(u, 0., 1.) * c.guide_length;
  auto it = std::upper_bound(c.guide.begin(), c.guide.end(), distance,
      [](double d, const CoordinateGuideSegment& s) { return d < s.start; });
  if (it != c.guide.begin()) --it;
  const auto direction = mul(sub(it->to, it->from), 1. / std::max(it->length, 1e-12));
  return add(add(it->from, mul(direction, distance - it->start)), {-direction.y * offset, direction.x * offset});
}
CoordinateMappedPoint target(Point original, const CoordinateSpaceSettings& s, const CoordinateMapContext& c) {
  const auto& b = c.frame;
  const Point center{b.x + b.width * .5, b.y + b.height * .5};
  const double unit = std::max(1e-9, std::min(b.width, b.height) * .5);
  const double u = (original.x - b.x) / b.width, v = (original.y - b.y) / b.height;
  const double angle = 2 * pi * (u - .5);
  Point p = mul(sub(original, center), 1 / unit);
  double z{};
  switch (s.space) {
    case CoordinateSpace::rectangular: break;
    case CoordinateSpace::polar:
    case CoordinateSpace::log_polar:
    case CoordinateSpace::log_spiral: {
      const double r = s.space == CoordinateSpace::polar ? v : std::expm1(3 * v) / std::expm1(3.);
      const double a = angle + (s.space == CoordinateSpace::log_spiral ?
          s.twist * pi / 180 * std::log(std::max(.04, r)) : 0);
      p = {r * std::sin(a), -r * std::cos(a)};
      break;
    }
    case CoordinateSpace::bipolar:
    case CoordinateSpace::elliptic: {
      const Point a{s.pole_a_x, s.pole_a_y}, d{s.pole_b_x - a.x, s.pole_b_y - a.y};
      const double radius = std::max(1e-6, std::hypot(d.x, d.y) * .5);
      const double phi = std::atan2(d.y, d.x);
      if (s.space == CoordinateSpace::bipolar) {
        const double t = 3 * (2 * v - 1);
        const double denominator = std::max(s.pole_limit, std::cosh(t) - std::cos(angle));
        p = {radius * std::sinh(t) / denominator, radius * std::sin(angle) / denominator};
      } else {
        p = {radius * std::cosh(1.3 * v) * std::cos(angle), radius * std::sinh(1.3 * v) * std::sin(angle)};
      }
      p = add(add(a, mul(d, .5)), rotate(p, phi));
      break;
    }
    case CoordinateSpace::parabolic: {
      // One nonnegative coordinate keeps the chart single-covered; letting both
      // coordinates change sign would paint every point twice.
      const double a = 2 * u - 1, d = v;
      p = {a * a - d * d, 2 * a * d};
      break;
    }
    case CoordinateSpace::path:
      p = mul(sub(along_guide(c, u, (v - .5) * b.height), center), 1 / unit);
      break;
    case CoordinateSpace::mobius: {
      using Complex = std::complex<double>;
      const Complex value{p.x, p.y};
      auto denominator = Complex{s.c_real, s.c_imag} * value + Complex{s.d_real, s.d_imag};
      const double length = std::abs(denominator);
      if (length < s.pole_limit) denominator = length > 1e-12 ? denominator * (s.pole_limit / length) : Complex{s.pole_limit, 0};
      const auto mapped = (Complex{s.a_real, s.a_imag} * value + Complex{s.b_real, s.b_imag}) / denominator;
      p = {mapped.real(), mapped.imag()};
      break;
    }
    case CoordinateSpace::spherical:
    case CoordinateSpace::cylindrical:
    case CoordinateSpace::toroidal: {
      const double latitude = pi * (v - .5);
      double x{}, y{};
      if (s.space == CoordinateSpace::spherical) {
        x = std::cos(latitude) * std::sin(angle); y = std::sin(latitude); z = std::cos(latitude) * std::cos(angle);
      } else if (s.space == CoordinateSpace::cylindrical) {
        x = std::sin(angle); y = 2 * v - 1; z = std::cos(angle);
      } else {
        const double ring = (1 + s.tube * std::cos(2 * latitude)) / (1 + s.tube);
        x = ring * std::sin(angle); y = s.tube * std::sin(2 * latitude) / (1 + s.tube); z = ring * std::cos(angle);
      }
      const double turn = s.turn * pi / 180, tilt = s.tilt * pi / 180;
      const double turned_x = x * std::cos(turn) + z * std::sin(turn);
      const double turned_z = z * std::cos(turn) - x * std::sin(turn);
      p = {turned_x, y * std::cos(tilt) - turned_z * std::sin(tilt)};
      z = y * std::sin(tilt) + turned_z * std::cos(tilt);
      break;
    }
  }
  // Bound the two maps with finite poles. Ordinary charts and path references
  // must keep their full extent, including very wide rectangular artwork.
  if (s.space == CoordinateSpace::bipolar || s.space == CoordinateSpace::mobius)
    p = {std::clamp(p.x, -32., 32.), std::clamp(p.y, -32., 32.)};
  return {add(add(center, {s.center_x, s.center_y}), rotate(mul(p, unit * s.scale), s.rotation * pi / 180)), z};
}
} // namespace

CoordinateMappedPoint map_coordinate_space(Point original, const CoordinateSpaceSettings& s,
    const CoordinateMapContext& c) noexcept {
  if (s.progress <= 0 || s.influence <= 0 || c.frame.width <= 0 || c.frame.height <= 0)
    return {original, 0};
  const auto end = target(original, s, c);
  if (s.progress >= 1) return {blend(original, end.position, s.influence), end.depth * s.influence};
  const double t = s.progress, envelope = std::sin(pi * t);
  const Point delta = sub(end.position, original);
  Point result = blend(original, end.position, t);
  const Point center{c.frame.x + c.frame.width * .5 + s.center_x, c.frame.y + c.frame.height * .5 + s.center_y};
  const double sign = s.direction == CoordinateDirection::clockwise ? 1. : -1.;
  if (s.transition == CoordinateTransition::roll) {
    const double q = std::clamp(t + 2 * s.bend_lead * t * (1 - t), 1e-9, 1.);
    const double u = (original.x - c.frame.x) / c.frame.width;
    const double v = (original.y - c.frame.y) / c.frame.height;
    const double angle = 2 * pi * (u - .5);
    const double unit = std::min(c.frame.width, c.frame.height) * .5;
    const double radius = c.frame.width * (1 - q) / (2 * pi * q);
    const Point origin{c.frame.x + c.frame.width * .5, c.frame.y + c.frame.height * .5};
    const double r = radius - (1 - q) * (original.y - origin.y) + q * v * unit;
    const Point rolled = add(origin, {r * std::sin(q * angle), radius - r * std::cos(q * angle)});
    const Point polar = add(origin, {v * unit * std::sin(angle), -v * unit * std::cos(angle)});
    result = add(rolled, mul(sub(end.position, polar), q));
  } else if (s.transition == CoordinateTransition::arc) {
    result = add(result, mul({-delta.y, delta.x}, sign * s.arc * envelope * .5));
  } else if (s.transition == CoordinateTransition::orbit || s.transition == CoordinateTransition::spiral) {
    const Point from = sub(original, center), to = sub(end.position, center);
    const double a = std::atan2(from.y, from.x);
    const double angular = std::clamp((t - s.twist_delay) / (1 - s.twist_delay), 0., 1.);
    const double turn = std::remainder(std::atan2(to.y, to.x) - a, 2 * pi) + sign * 2 * pi * s.winding;
    const double radial = std::pow(t, std::exp2(s.radial_bias * 2));
    double radius = std::lerp(std::hypot(from.x, from.y), std::hypot(to.x, to.y), radial);
    if (s.transition == CoordinateTransition::spiral) radius *= 1 + s.radial_bias * envelope * .75;
    result = add(center, {radius * std::cos(a + angular * turn), radius * std::sin(a + angular * turn)});
  }
  result = add(result, mul(delta, s.overshoot * envelope));
  return {blend(original, result, s.influence), end.depth * t * s.influence};
}
} // namespace vecto::core
