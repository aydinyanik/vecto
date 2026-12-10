#include "parametric_recipes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::solid::parametric {
namespace {
using Kind = core::Parametric3DKind;
constexpr double pi = std::numbers::pi;

void spherical(Builder& builder, const core::Parametric3DIntent& p) {
  const double radius = p.kind == Kind::ellipsoid ? 1 : p.radius;
  const double first = p.kind == Kind::dome ? 0 : std::min(p.latitude_start, p.latitude_end - .1) * pi / 180;
  const double last = p.kind == Kind::dome ? pi / 2 : std::max(p.latitude_end, p.latitude_start + .1) * pi / 180;
  const double top = -radius * std::cos(first), bottom = -radius * std::cos(last);
  const double requested = p.kind == Kind::ellipsoid
      ? p.bevel_radius / std::max({p.width, p.height, p.depth}) * 2 : p.bevel_radius;
  const double bevel = p.edges == core::Parametric3DEdge::none ? 0 : requested;
  const unsigned edge_steps = p.edges == core::Parametric3DEdge::bevel ? 1 : unsigned(p.bevel_segments);
  const double top_bevel = first < 1e-9 ? 0 : std::min({bevel, (radius - std::abs(top)) * .45, (bottom - top) * .24});
  const double bottom_bevel = pi - last < 1e-9 ? 0 : std::min({bevel, (radius - std::abs(bottom)) * .45, (bottom - top) * .24});
  std::vector<ProfilePoint> profile;
  profile.push_back({0, top, 0, -1});
  double theta_start = first, theta_end = last;
  if (top_bevel > 1e-12) {
    const double cy = top + top_bevel;
    const double cx = std::sqrt(std::max(0., (radius - top_bevel) * (radius - top_bevel) - cy * cy));
    const double end = std::atan2(cy, cx);
    theta_start = end + pi / 2;
    if (p.edges == core::Parametric3DEdge::bevel) profile.push_back({cx, top, 0, -1});
    for (unsigned i = 0; i <= edge_steps; ++i) {
      const double a = -pi / 2 + (end + pi / 2) * i / edge_steps;
      const double normal = p.edges == core::Parametric3DEdge::bevel ? (end - pi / 2) / 2 : a;
      profile.push_back({cx + top_bevel * std::cos(a), cy + top_bevel * std::sin(a), std::cos(normal), std::sin(normal)});
    }
  } else if (first > 1e-9) {
    profile.push_back({radius * std::sin(first), top, 0, -1});
  }
  double bottom_cx{}, bottom_cy{}, bottom_angle{};
  if (bottom_bevel > 1e-12) {
    bottom_cy = bottom - bottom_bevel;
    bottom_cx = std::sqrt(std::max(0., (radius - bottom_bevel) * (radius - bottom_bevel) - bottom_cy * bottom_cy));
    bottom_angle = std::atan2(bottom_cy, bottom_cx);
    theta_end = bottom_angle + pi / 2;
  }
  const unsigned steps = std::max(4u, unsigned(p.segments / 2));
  for (unsigned i = 0; i <= steps; ++i) {
    const double a = theta_start + (theta_end - theta_start) * i / steps;
    profile.push_back({radius * std::sin(a), -radius * std::cos(a), std::sin(a), -std::cos(a)});
  }
  if (bottom_bevel > 1e-12) {
    for (unsigned i = 0; i <= edge_steps; ++i) {
      const double a = bottom_angle + (pi / 2 - bottom_angle) * i / edge_steps;
      const double normal = p.edges == core::Parametric3DEdge::bevel ? (bottom_angle + pi / 2) / 2 : a;
      profile.push_back({bottom_cx + bottom_bevel * std::cos(a), bottom_cy + bottom_bevel * std::sin(a),
                         std::cos(normal), std::sin(normal)});
    }
    if (p.edges == core::Parametric3DEdge::bevel) profile.push_back({bottom_cx, bottom, 0, 1});
  } else if (pi - last > 1e-9) {
    profile.push_back({radius * std::sin(last), bottom, 0, 1});
  }
  profile.push_back({0, bottom, 0, 1});
  Vector scale{1, 1, 1}, offset;
  if (p.kind == Kind::ellipsoid) scale = {p.width / 2, p.height / 2, p.depth / 2};
  if (p.kind == Kind::dome) {
    scale.y = p.cap_height / p.radius;
    offset.y = p.cap_height / 2;
  }
  revolve(builder, profile, unsigned(p.segments), p.start_angle, p.sweep_angle, scale, offset);
}

void capsule(Builder& builder, const core::Parametric3DIntent& p) {
  const double body = p.kind == Kind::capsule ? std::max(0., p.height / 2 - p.radius) : p.height / 2;
  const double cap_height = p.kind == Kind::capsule ? p.radius : p.cap_height;
  const unsigned steps = std::max(4u, unsigned(p.segments / 4));
  std::vector<ProfilePoint> profile;
  for (unsigned i = 0; i <= steps; ++i) {
    const double a = pi / 2 * i / steps;
    const double r = p.radius * std::sin(a), y = -body - cap_height * std::cos(a);
    const auto normal = unit({std::sin(a) / p.radius, -std::cos(a) / cap_height, 0});
    profile.push_back({r, y, normal.x, normal.y});
  }
  for (unsigned i = 1; i < steps; ++i) {
    const double t = double(i) / steps;
    const double bulge = p.kind == Kind::tank ? p.amplitude : 0;
    const double r = p.radius + bulge * std::pow(std::sin(pi * t), 2);
    const double dr = body > 0 ? bulge * pi * std::sin(2 * pi * t) / (2 * body) : 0;
    const auto normal = unit({1, -dr, 0});
    profile.push_back({r, (2 * t - 1) * body, normal.x, normal.y});
  }
  for (unsigned i = 0; i <= steps; ++i) {
    const double a = pi / 2 * i / steps;
    const auto normal = unit({std::cos(a) / p.radius, std::sin(a) / cap_height, 0});
    profile.push_back({p.radius * std::cos(a), body + cap_height * std::sin(a), normal.x, normal.y});
  }
  revolve(builder, profile, unsigned(p.segments));
}

}  // namespace

bool build_revolution(Builder& builder, const core::Parametric3DIntent& p) {
  if (p.kind == Kind::sphere || p.kind == Kind::ellipsoid || p.kind == Kind::dome) {
    spherical(builder, p);
    return true;
  }
  if (p.kind == Kind::capsule || p.kind == Kind::tank) {
    capsule(builder, p);
    return true;
  }
  std::vector<Point2> outline;
  const double radius = p.radius;
  const double height = p.kind == Kind::disc ? p.thickness / 2 : p.height / 2;
  const double inner = std::min(p.inner_radius, radius * .95);
  bool axis_z = false;
  switch (p.kind) {
    case Kind::cylinder:
      outline = {{0, -height}, {radius, -height}, {radius, height}, {0, height}};
      break;
    case Kind::cone:
      outline = {{0, -height}, {p.top_radius, -height}, {radius, height}, {0, height}};
      if (p.top_radius == 0) outline.erase(outline.begin());
      break;
    case Kind::tube:
    case Kind::disc:
      outline = {{inner, -height}, {radius, -height}, {radius, height}, {inner, height}};
      axis_z = p.kind == Kind::disc;
      break;
    case Kind::spool: {
      outline.push_back({0, -height});
      const unsigned steps = std::max(12u, unsigned(p.segments));
      for (unsigned i = 0; i <= steps; ++i) {
        const double t = double(i) / steps;
        outline.push_back({inner + (radius - inner) * std::pow(std::cos(pi * t), 2), (2 * t - 1) * height});
      }
      outline.push_back({0, height});
      break;
    }
    default: return false;
  }
  const auto profile = rounded_profile(outline, p.bevel_radius, unsigned(p.bevel_segments), p.edges, true);
  revolve(builder, profile, unsigned(p.segments), p.start_angle, p.sweep_angle, {1, 1, 1}, {}, axis_z);
  return true;
}

}  // namespace vecto::solid::parametric
