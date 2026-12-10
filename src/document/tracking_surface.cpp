#include "vecto/core/tracking_surface.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
// Corners may lie this many frame sizes beyond the frame (an off-frame screen corner).
constexpr double kCornerReach = 1;
bool finite(Point p) noexcept { return std::isfinite(p.x) && std::isfinite(p.y); }
bool valid_polygon(const std::vector<Point>& polygon, bool optional) noexcept {
  if (polygon.empty()) return optional;
  if (polygon.size() < 3 || polygon.size() > kSurfacePolygonLimit) return false;
  return std::ranges::all_of(polygon, [](Point p) {
    return finite(p) && std::abs(p.x) <= kSurfaceUvLimit && std::abs(p.y) <= kSurfaceUvLimit;
  });
}
} // namespace
std::vector<Point> default_surface_region() {
  constexpr double m = kSurfaceRegionMargin;
  return {{-m, -m}, {1 + m, -m}, {1 + m, 1 + m}, {-m, 1 + m}};
}
SurfaceTrackSettings default_surface_settings() { return {default_surface_region(), {}, SurfaceMotionModel::perspective}; }
bool valid_surface_settings(const SurfaceTrackSettings& value) noexcept {
  return valid_polygon(value.region, false) && valid_polygon(value.exclusion, true) &&
      static_cast<int>(value.model) <= static_cast<int>(SurfaceMotionModel::perspective);
}
std::optional<ProjectiveTransform> surface_homography(const SurfaceQuad& q) noexcept {
  if (!std::ranges::all_of(q, finite)) return std::nullopt;
  const double dx1 = q[1].x - q[2].x, dx2 = q[3].x - q[2].x, dx3 = q[0].x - q[1].x + q[2].x - q[3].x;
  const double dy1 = q[1].y - q[2].y, dy2 = q[3].y - q[2].y, dy3 = q[0].y - q[1].y + q[2].y - q[3].y;
  double g{}, h{};
  if (dx3 != 0 || dy3 != 0) {
    const double det = dx1 * dy2 - dx2 * dy1;
    if (!std::isfinite(det) || std::abs(det) < 1e-12) return std::nullopt;
    g = (dx3 * dy2 - dx2 * dy3) / det; h = (dx1 * dy3 - dx3 * dy1) / det;
  }
  ProjectiveTransform result{{q[1].x - q[0].x + g * q[1].x, q[3].x - q[0].x + h * q[3].x, q[0].x,
      q[1].y - q[0].y + g * q[1].y, q[3].y - q[0].y + h * q[3].y, q[0].y, g, h, 1}};
  if (!result.inverted()) return std::nullopt;
  return result;
}
std::optional<Point> surface_uv(const SurfaceQuad& quad, Point source) noexcept {
  const auto h = surface_homography(quad);
  const auto inverse = h ? h->inverted() : std::nullopt;
  return inverse ? inverse->map(source) : std::nullopt;
}
Point surface_centre(const SurfaceQuad& q) noexcept {
  // Intersection of the diagonals q0-q2 and q1-q3 (the image of UV (.5, .5)).
  const double ax = q[2].x - q[0].x, ay = q[2].y - q[0].y, bx = q[3].x - q[1].x, by = q[3].y - q[1].y;
  const double den = ax * by - ay * bx;
  if (std::abs(den) < 1e-12) return {(q[0].x + q[1].x + q[2].x + q[3].x) / 4, (q[0].y + q[1].y + q[2].y + q[3].y) / 4};
  const double t = ((q[1].x - q[0].x) * by - (q[1].y - q[0].y) * bx) / den;
  return {q[0].x + t * ax, q[0].y + t * ay};
}
bool surface_quad_usable(const SurfaceQuad& q, double width, double height) noexcept {
  if (!std::ranges::all_of(q, finite) || width <= 0 || height <= 0) return false;
  for (const auto& p : q)
    if (p.x < -kCornerReach * width || p.x > (1 + kCornerReach) * width || p.y < -kCornerReach * height || p.y > (1 + kCornerReach) * height)
      return false;
  double area{};
  for (std::size_t i = 0; i < 4; ++i) {
    const auto& a = q[i]; const auto& b = q[(i + 1) % 4]; const auto& c = q[(i + 2) % 4];
    const double cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
    if (!(cross > 0)) return false; // strictly convex and clockwise on screen
    area += a.x * b.y - b.x * a.y;
  }
  return std::abs(area) / 2 >= 16 && surface_homography(q).has_value();
}
SurfaceQuad clockwise_surface(const SurfaceQuad& q) noexcept {
  double area{};
  for (std::size_t i = 0; i < 4; ++i) area += q[i].x * q[(i + 1) % 4].y - q[(i + 1) % 4].x * q[i].y;
  return area < 0 ? SurfaceQuad{q[0], q[3], q[2], q[1]} : q;
}
std::vector<std::array<Point, 2>> surface_grid_lines(const SurfaceQuad& quad, int divisions) {
  std::vector<std::array<Point, 2>> result;
  const auto h = surface_homography(quad);
  if (!h || divisions < 2) return result;
  result.reserve(2 * std::size_t(divisions - 1));
  for (int i = 1; i < divisions; ++i) {
    const double t = double(i) / divisions;
    for (const auto& [a, b] : {std::pair{Point{t, 0}, Point{t, 1}}, std::pair{Point{0, t}, Point{1, t}}}) {
      const auto p = h->map(a), q = h->map(b);
      if (p && q) result.push_back({*p, *q});
    }
  }
  return result;
}
SurfaceQuad translated_surface(const SurfaceQuad& q, Point d) noexcept {
  return {Point{q[0].x + d.x, q[0].y + d.y}, Point{q[1].x + d.x, q[1].y + d.y}, Point{q[2].x + d.x, q[2].y + d.y},
      Point{q[3].x + d.x, q[3].y + d.y}};
}
std::vector<Point> surface_polygon_source(const SurfaceQuad& quad, const std::vector<Point>& uv) {
  std::vector<Point> result;
  const auto h = surface_homography(quad);
  if (!h) return result;
  result.reserve(uv.size());
  for (const auto& p : uv) if (const auto mapped = h->map(p)) result.push_back(*mapped);
  return result;
}
std::string_view surface_model_name(SurfaceMotionModel model) noexcept {
  switch (model) {
    case SurfaceMotionModel::translation: return "translation";
    case SurfaceMotionModel::similarity: return "similarity";
    case SurfaceMotionModel::affine: return "affine";
    case SurfaceMotionModel::perspective: break;
  }
  return "perspective";
}
std::optional<SurfaceMotionModel> surface_model_of_name(std::string_view name) noexcept {
  for (const auto model : {SurfaceMotionModel::translation, SurfaceMotionModel::similarity, SurfaceMotionModel::affine,
           SurfaceMotionModel::perspective})
    if (surface_model_name(model) == name) return model;
  return std::nullopt;
}
} // namespace vecto::core
