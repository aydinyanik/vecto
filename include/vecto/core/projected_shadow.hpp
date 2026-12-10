#pragma once
#include "vecto/core/appearance.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::core {
// All points and lengths are owner-local. This same projection drives evaluated
// bounds, GPU texture mapping and canvas widgets; it never changes source paths.
struct ProjectedShadowLayout final {
  Point light, anchor, origin, direction, side;
  double width{}, length{}, fan{1.0}, skew{}, spread_slope{}, base_sigma{}, separation{};
  Rect silhouette_source{};

  [[nodiscard]] Point at(double across, double distance) const noexcept {
    return {origin.x + direction.x * distance + side.x * across,
            origin.y + direction.y * distance + side.y * across};
  }
  [[nodiscard]] std::array<Point, 4> quad() const noexcept {
    if (!silhouette_source.empty()) {
      const auto far_end = at(0, length);
      const double x = silhouette_source.width * fan * .5, y = silhouette_source.height * fan * .5;
      return {{{far_end.x - x, far_end.y - y}, {far_end.x + x, far_end.y - y},
               {far_end.x + x, far_end.y + y}, {far_end.x - x, far_end.y + y}}};
    }
    return {at(-width * .5, 0), at(width * .5, 0),
            at(skew + width * fan * .5, length), at(skew - width * fan * .5, length)};
  }
  // Three Gaussian sigmas approximate the angular light's penumbra radius.
  [[nodiscard]] double sigma(double distance) const noexcept {
    return base_sigma + (separation + std::clamp(distance, 0.0, length)) * spread_slope / 3.0;
  }
  [[nodiscard]] Rect bounds() const noexcept {
    const auto points = quad();
    double left = points[0].x, right = left, top = points[0].y, bottom = top;
    for (const auto p : points) {
      left = std::min(left, p.x); right = std::max(right, p.x);
      top = std::min(top, p.y); bottom = std::max(bottom, p.y);
    }
    if (!silhouette_source.empty()) {
      left = std::min(left, origin.x - silhouette_source.width * .5);
      right = std::max(right, origin.x + silhouette_source.width * .5);
      top = std::min(top, origin.y - silhouette_source.height * .5);
      bottom = std::max(bottom, origin.y + silhouette_source.height * .5);
    }
    const double pad = 3.0 * sigma(length);
    return {left - pad, top - pad, right - left + 2 * pad, bottom - top + 2 * pad};
  }
};

template<class Effect>
[[nodiscard]] ProjectedShadowLayout projected_shadow_layout(const Effect& e, Rect source) noexcept {
  ProjectedShadowLayout out;
  out.anchor = {source.x + source.width * (e.projected_silhouette ? .5 : e.projected_anchor_x),
                source.y + source.height * (e.projected_silhouette ? .5 : e.projected_anchor_y)};
  const Point light{source.x + source.width * .5 + e.projected_light_x,
                    source.y + source.height * .5 + e.projected_light_y};
  out.origin = {out.anchor.x + e.shadow_offset.x, out.anchor.y + e.shadow_offset.y};
  Point direction{0, 1};
  switch (e.projected_edge) {
    case ProjectedShadowEdge::bottom: break;
    case ProjectedShadowEdge::top: direction = {0, -1}; break;
    case ProjectedShadowEdge::left: direction = {-1, 0}; break;
    case ProjectedShadowEdge::right: direction = {1, 0}; break;
  }
  const double dx = out.anchor.x - light.x, dy = out.anchor.y - light.y;
  const double light_distance = std::hypot(dx, dy);
  if (e.projected_silhouette) {
    direction = light_distance > 1e-7 ? Point{dx / light_distance, dy / light_distance} : Point{0, 1};
    out.silhouette_source = source;
  }
  const Point side{direction.y, -direction.x};
  const double distance = dx * direction.x + dy * direction.y;
  const bool horizontal = e.projected_edge == ProjectedShadowEdge::left ||
      e.projected_edge == ProjectedShadowEdge::right;
  out.width = e.projected_silhouette ? std::abs(side.x) * source.width + std::abs(side.y) * source.height :
      (horizontal ? source.height : source.width);
  out.length = e.projected_length;
  // Anchored rays deform only the far edge. Silhouette rays start at each input
  // pixel and follow the light's azimuth, optionally diverging with perspective.
  const double reach_ratio = std::min(15.0, out.length / std::max({distance, out.width * .05, 1.0}));
  if (!e.projected_silhouette)
    out.skew = std::clamp((dx * side.x + dy * side.y) * reach_ratio, -10000.0, 10000.0);
  if (e.projected_perspective) out.fan += reach_ratio;
  // Rotate the plane and its light together, preserving the projected shape.
  const double angle = e.projected_rotation * std::numbers::pi / 180.0;
  const double c = std::cos(angle), s = std::sin(angle);
  const auto rotate = [&](Point p) { return Point{c * p.x - s * p.y, s * p.x + c * p.y}; };
  out.direction = rotate(direction); out.side = rotate(side);
  if (e.projected_silhouette)
    out.width = std::abs(out.side.x) * source.width + std::abs(out.side.y) * source.height;
  const auto rotated_light = rotate({-dx, -dy});
  out.light = {out.anchor.x + rotated_light.x, out.anchor.y + rotated_light.y};
  out.spread_slope = std::tan(e.projected_spread_angle * std::numbers::pi / 360.0);
  out.base_sigma = std::min(e.blur_radius, 1.0e6 / 3.0);
  out.separation = e.projected_separation;
  return out;
}

// Source corners corresponding to near-left, near-right, far-right, far-left.
// Flip X/Y operate on the input raster, before projection, in its native axes.
template<class Effect>
[[nodiscard]] std::array<Point, 4> projected_shadow_source_quad(const Effect& e, Rect source) noexcept {
  std::array<Point, 4> uv;
  switch (e.projected_edge) {
    case ProjectedShadowEdge::bottom: uv = {{{0,1}, {1,1}, {1,0}, {0,0}}}; break;
    case ProjectedShadowEdge::top: uv = {{{1,0}, {0,0}, {0,1}, {1,1}}}; break;
    case ProjectedShadowEdge::left: uv = {{{0,0}, {0,1}, {1,1}, {1,0}}}; break;
    case ProjectedShadowEdge::right: uv = {{{1,1}, {1,0}, {0,0}, {0,1}}}; break;
  }
  for (auto& p : uv) {
    if (e.projected_flip_x) p.x = 1 - p.x;
    if (e.projected_flip_y) p.y = 1 - p.y;
    p = {source.x + source.width * p.x, source.y + source.height * p.y};
  }
  return uv;
}
}  // namespace vecto::core
