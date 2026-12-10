#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {

constexpr double kKappa = 0.5522847498307936;

Point apply_transform(Point point, const TransformIntent& transform) noexcept {
  if (transform.animation_space || transform.affine || !transform.prefixes.empty())
    return transform_point(affine_from(transform), point);
  const double radians = transform.rotation * std::numbers::pi / 180.0;
  const double cosine = std::cos(radians), sine = std::sin(radians);
  const double x = (point.x - transform.origin.x) * transform.scale.x;
  const double y = (point.y - transform.origin.y) * transform.scale.y;
  return {transform.position.x + x * cosine - y * sine,
          transform.position.y + x * sine + y * cosine};
}

}  // namespace

CanonicalPath make_rounded_rectangle_path(double width, double height, double radius) {
  CanonicalPath path;
  if (!is_finite(width) || !is_finite(height) || !is_finite(radius) || width <= 0.0 ||
      height <= 0.0) {
    return path;
  }
  const double half_width = width * 0.5;
  const double half_height = height * 0.5;
  const double clamped = std::clamp(radius, 0.0, std::min(half_width, half_height));
  path.bounds = {-half_width, -half_height, width, height};
  auto point = [](double x, double y) { return Point{x, y}; };
  auto element = [&](PathVerb verb, Point first = {}, Point second = {}, Point third = {}) {
    path.elements.push_back({verb, {first, second, third}});
  };
  // Keep the closed-contour seam at the top-right. Trim End therefore begins
  // shortening the top edge as soon as it leaves 100%, rather than preserving
  // that whole edge until the range has traversed the other three sides.
  if (clamped == 0.0) {
    element(PathVerb::move, point(half_width, -half_height));
    element(PathVerb::line, point(half_width, half_height));
    element(PathVerb::line, point(-half_width, half_height));
    element(PathVerb::line, point(-half_width, -half_height));
    element(PathVerb::close);
    return path;
  }
  const double control = clamped * kKappa;
  element(PathVerb::move, point(half_width, -half_height + clamped));
  element(PathVerb::line, point(half_width, half_height - clamped));
  element(PathVerb::cubic, point(half_width, half_height - clamped + control),
          point(half_width - clamped + control, half_height),
          point(half_width - clamped, half_height));
  element(PathVerb::line, point(-half_width + clamped, half_height));
  element(PathVerb::cubic, point(-half_width + clamped - control, half_height),
          point(-half_width, half_height - clamped + control),
          point(-half_width, half_height - clamped));
  element(PathVerb::line, point(-half_width, -half_height + clamped));
  element(PathVerb::cubic, point(-half_width, -half_height + clamped - control),
          point(-half_width + clamped - control, -half_height),
          point(-half_width + clamped, -half_height));
  element(PathVerb::line, point(half_width - clamped, -half_height));
  element(PathVerb::cubic, point(half_width - clamped + control, -half_height),
          point(half_width, -half_height + clamped - control),
          point(half_width, -half_height + clamped));
  element(PathVerb::close);
  return path;
}

Rect transformed_bounds(Rect local, const TransformIntent& transform) noexcept {
  if (local.empty()) {
    return {};
  }
  const std::array<Point, 4> corners{{{local.x, local.y},
                                      {local.x + local.width, local.y},
                                      {local.x + local.width, local.y + local.height},
                                      {local.x, local.y + local.height}}};
  std::array<Point, 4> world{};
  for (std::size_t index = 0; index < corners.size(); ++index) {
    world[index] = apply_transform(corners[index], transform);
  }
  double left = world[0].x;
  double right = world[0].x;
  double top = world[0].y;
  double bottom = world[0].y;
  for (const auto& point : world) {
    left = std::min(left, point.x);
    right = std::max(right, point.x);
    top = std::min(top, point.y);
    bottom = std::max(bottom, point.y);
  }
  return {left, top, right - left, bottom - top};
}

Rect transformed_bounds(Rect local, AffineTransform transform) noexcept {
  if (local.empty()) return {};
  const std::array<Point, 4> corners{{{local.x, local.y},
      {local.x + local.width, local.y},
      {local.x + local.width, local.y + local.height},
      {local.x, local.y + local.height}}};
  const auto first = transform_point(transform, corners.front());
  double left = first.x, right = first.x, top = first.y, bottom = first.y;
  for (const auto& corner : corners) {
    const auto point = transform_point(transform, corner);
    left = std::min(left, point.x); right = std::max(right, point.x);
    top = std::min(top, point.y); bottom = std::max(bottom, point.y);
  }
  return {left, top, right - left, bottom - top};
}

std::optional<Point> inverse_transformed_point(Point world,
                                               const TransformIntent& transform) noexcept {
  if (transform.animation_space || transform.affine || !transform.prefixes.empty()) {
    const auto matrix = inverse(affine_from(transform));
    return matrix ? std::optional{transform_point(*matrix, world)} : std::nullopt;
  }
  if (std::abs(transform.scale.x) <= 1.0e-12 ||
      std::abs(transform.scale.y) <= 1.0e-12) return std::nullopt;
  const double radians = -transform.rotation * std::numbers::pi / 180.0;
  const double cosine = std::cos(radians);
  const double sine = std::sin(radians);
  const double x = world.x - transform.position.x;
  const double y = world.y - transform.position.y;
  return Point{(x * cosine - y * sine) / transform.scale.x + transform.origin.x,
               (x * sine + y * cosine) / transform.scale.y + transform.origin.y};
}

Rect transformed_bounds(Rect local, const TransformIntent& child,
                        const TransformIntent& parent) noexcept {
  if (local.empty()) return {};
  const std::array<Point, 4> corners{{{local.x, local.y},
                                      {local.x + local.width, local.y},
                                      {local.x + local.width, local.y + local.height},
                                      {local.x, local.y + local.height}}};
  std::array<Point, 4> world{};
  for (std::size_t index = 0; index < corners.size(); ++index) {
    world[index] = apply_transform(apply_transform(corners[index], child), parent);
    if (!is_finite(world[index].x) || !is_finite(world[index].y)) return {};
  }
  double left = world[0].x;
  double right = world[0].x;
  double top = world[0].y;
  double bottom = world[0].y;
  for (const auto& point : world) {
    left = std::min(left, point.x);
    right = std::max(right, point.x);
    top = std::min(top, point.y);
    bottom = std::max(bottom, point.y);
  }
  return {left, top, right - left, bottom - top};
}

Rect padded(Rect bounds, double amount) noexcept {
  if (bounds.empty()) return {};
  return {bounds.x - amount, bounds.y - amount, bounds.width + amount * 2.0,
          bounds.height + amount * 2.0};
}

Rect united(Rect left, Rect right) noexcept {
  if (left.empty()) {
    return right;
  }
  if (right.empty()) {
    return left;
  }
  const double x = std::min(left.x, right.x);
  const double y = std::min(left.y, right.y);
  const double right_edge = std::max(left.x + left.width, right.x + right.width);
  const double bottom = std::max(left.y + left.height, right.y + right.height);
  return {x, y, right_edge - x, bottom - y};
}

double area(Rect bounds) noexcept {
  return bounds.empty() ? 0.0 : bounds.width * bounds.height;
}

}  // namespace vecto::core
