#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core {
namespace {
bool finite(Point p) noexcept { return std::isfinite(p.x) && std::isfinite(p.y); }
bool circular(const TrackingLens& l) noexcept { return l.aspect == 1 && l.skew == 0; }
// P / focal = [[a, s], [s, d]] (det 1).
struct Basis final { double a{1}, s{}, d{1}; };
Basis basis(const TrackingLens& l) noexcept {
  const double root = std::sqrt(1 + l.skew * l.skew), q = std::sqrt(std::max(l.aspect, 1e-12));
  return {q * root, l.skew, root / q};
}
// Normalised coordinates x = P^-1 (p - c) and back.
Point normalised(const TrackingLens& l, Point p) noexcept {
  const double dx = (p.x - l.center.x) / l.focal, dy = (p.y - l.center.y) / l.focal;
  if (circular(l)) return {dx, dy};
  const auto b = basis(l);
  return {b.d * dx - b.s * dy, -b.s * dx + b.a * dy};
}
Point denormalised(const TrackingLens& l, Point x) noexcept {
  if (circular(l)) return {l.center.x + l.focal * x.x, l.center.y + l.focal * x.y};
  const auto b = basis(l);
  return {l.center.x + l.focal * (b.a * x.x + b.s * x.y), l.center.y + l.focal * (b.s * x.x + b.d * x.y)};
}
} // namespace
bool tracking_lens_active(const TrackingLens& l) noexcept { return l.known && !lens_identity(l.model, l.terms()); }
double tracking_lens_ideal_limit(const TrackingLens& l) noexcept {
  return tracking_lens_active(l) ? lens_ideal_limit(l.model, l.terms()) : std::numeric_limits<double>::infinity();
}
bool valid_tracking_lens(const TrackingLens& l, double width, double height) noexcept {
  if (!std::isfinite(l.focal) || !finite(l.center) || !std::isfinite(l.aspect) || !std::isfinite(l.skew)) return false;
  if (!valid_lens_terms(l.model, l.terms())) return false;
  if (l.focal < kTrackingLensFocalMin || l.focal > kTrackingLensFocalMax || l.aspect < kTrackingLensAspectMin ||
      l.aspect > kTrackingLensAspectMax || std::abs(l.skew) > kTrackingLensSkewLimit) return false;
  if (!l.known) return true;
  if (!(width > 0) || !(height > 0) || l.center.x < -width || l.center.x > 2 * width || l.center.y < -height || l.center.y > 2 * height)
    return false;
  if (!tracking_lens_active(l)) return true;
  // Every frame corner must lie inside the invertible domain (with a 0.1 % margin).
  const auto terms = l.terms();
  const double limit = lens_ideal_limit(l.model, terms);
  for (const Point corner : {Point{0, 0}, Point{width, 0}, Point{width, height}, Point{0, height}}) {
    const auto raw = normalised(l, corner);
    const auto ideal = lens_undistort(l.model, terms, raw.x, raw.y, limit);
    if (!ideal || !(std::hypot((*ideal)[0], (*ideal)[1]) < .999 * limit)) return false;
  }
  return true;
}
TrackingLens default_tracking_lens(double width, double height) noexcept {
  TrackingLens lens;
  lens.known = true;
  lens.focal = std::clamp(std::max(width, height), kTrackingLensFocalMin, kTrackingLensFocalMax);
  lens.center = {width / 2, height / 2};
  return lens;
}
Point tracking_lens_distort(const TrackingLens& l, Point ideal) noexcept {
  if (!tracking_lens_active(l)) return ideal;
  const auto x = normalised(l, ideal);
  const auto d = lens_distort(l.model, l.terms(), x.x, x.y);
  return denormalised(l, {d[0], d[1]});
}
std::optional<Point> tracking_lens_undistort(const TrackingLens& l, Point raw) noexcept {
  if (!tracking_lens_active(l)) return raw;
  if (!finite(raw)) return std::nullopt;
  const auto n = normalised(l, raw);
  const auto x = lens_undistort(l.model, l.terms(), n.x, n.y);
  return x ? std::optional{denormalised(l, {(*x)[0], (*x)[1]})} : std::nullopt;
}
std::optional<TrackingLens> tracking_lens_through(const TrackingLens& lens, Point center, Point ex, Point ey) noexcept {
  // G = M M^T, P = sqrt(G) = (G + sqrt(det G) I) / sqrt(tr G + 2 sqrt(det G)).
  const double gxx = ex.x * ex.x + ey.x * ey.x, gxy = ex.x * ex.y + ey.x * ey.y, gyy = ex.y * ex.y + ey.y * ey.y;
  const double det = std::abs(ex.x * ey.y - ex.y * ey.x), root = det; // sqrt(det G) = |det M|
  const double norm = std::sqrt(gxx + gyy + 2 * root);
  if (!(det > 0) || !std::isfinite(norm) || !(norm > 0) || !finite(center)) return std::nullopt;
  const double pxx = (gxx + root) / norm, pxy = gxy / norm, pyy = (gyy + root) / norm;
  auto result = lens;
  result.center = center;
  result.focal = std::sqrt(det);
  result.aspect = pxx / pyy;
  result.skew = pxy / result.focal;
  // An (almost) similarity map stays circular exactly.
  if (std::abs(result.aspect - 1) < 1e-12 && std::abs(result.skew) < 1e-12) { result.aspect = 1; result.skew = 0; }
  if (!std::isfinite(result.focal) || !std::isfinite(result.aspect) || !std::isfinite(result.skew)) return std::nullopt;
  if (lens.p1 != 0 || lens.p2 != 0) {
    // The orthogonal factor W = P^-1 M (P symmetric, so P^-1 = adj(P) / det P): t = (p2, p1) becomes W t.
    const double ip = 1 / (pxx * pyy - pxy * pxy);
    const double w00 = ip * (pyy * ex.x - pxy * ex.y), w01 = ip * (pyy * ey.x - pxy * ey.y);
    const double w10 = ip * (-pxy * ex.x + pxx * ex.y), w11 = ip * (-pxy * ey.x + pxx * ey.y);
    const double tx = lens.p2, ty = lens.p1;
    result.p2 = w00 * tx + w01 * ty; result.p1 = w10 * tx + w11 * ty;
  }
  return result;
}
std::uint64_t tracking_lens_digest(const TrackingLens& l) noexcept {
  if (!tracking_lens_active(l)) return 0;
  ContentHasher hash;
  hash << std::string_view("tracking-lens-brown-k1k2") << l.focal << l.center.x << l.center.y << l.k1 << l.k2 << l.aspect << l.skew;
  // The TRACK-004 terms enter only when used, so a k1/k2 lens keeps its digest (and its results stay current).
  if (l.model != LensModelKind::brown_conrady || l.k3 != 0 || l.p1 != 0 || l.p2 != 0)
    hash << lens_model_id(l.model) << l.k3 << l.p1 << l.p2;
  const auto value = hash.finish().low;
  return value ? value : 1;
}
std::optional<SurfaceQuad> surface_ideal_quad(const SurfaceQuad& raw, const TrackingLens& lens) noexcept {
  if (!tracking_lens_active(lens)) return raw;
  SurfaceQuad ideal{};
  for (std::size_t i = 0; i < 4; ++i) {
    const auto mapped = tracking_lens_undistort(lens, raw[i]);
    if (!mapped) return std::nullopt;
    ideal[i] = *mapped;
  }
  return ideal;
}
std::optional<Point> surface_point(const SurfaceQuad& raw, Point uv, const TrackingLens& lens) noexcept {
  const auto ideal = surface_ideal_quad(raw, lens);
  const auto h = ideal ? surface_homography(*ideal) : std::nullopt;
  const auto mapped = h ? h->map(uv) : std::nullopt;
  return mapped ? std::optional{tracking_lens_distort(lens, *mapped)} : std::nullopt;
}
std::optional<Point> surface_uv(const SurfaceQuad& raw, Point source, const TrackingLens& lens) noexcept {
  if (!tracking_lens_active(lens)) return surface_uv(raw, source);
  const auto ideal = surface_ideal_quad(raw, lens);
  const auto point = tracking_lens_undistort(lens, source);
  return ideal && point ? surface_uv(*ideal, *point) : std::nullopt;
}
Point surface_centre(const SurfaceQuad& raw, const TrackingLens& lens) noexcept {
  if (!tracking_lens_active(lens)) return surface_centre(raw);
  const auto ideal = surface_ideal_quad(raw, lens);
  return ideal ? tracking_lens_distort(lens, surface_centre(*ideal)) : surface_centre(raw);
}
bool surface_quad_usable(const SurfaceQuad& raw, double width, double height, const TrackingLens& lens) noexcept {
  if (!tracking_lens_active(lens)) return surface_quad_usable(raw, width, height);
  if (!surface_quad_usable(raw, width, height)) return false;
  const auto ideal = surface_ideal_quad(raw, lens);
  // The ideal frame is larger or smaller than the raw one: check convexity and area there, not reach.
  return ideal && surface_quad_usable(*ideal, 3 * width, 3 * height) && surface_homography(*ideal).has_value();
}
std::vector<std::vector<Point>> surface_grid_curves(const SurfaceQuad& raw, int divisions, const TrackingLens& lens, int segments) {
  std::vector<std::vector<Point>> result;
  const auto ideal = surface_ideal_quad(raw, lens);
  const auto h = ideal ? surface_homography(*ideal) : std::nullopt;
  if (!h || divisions < 2) return result;
  const int steps = tracking_lens_active(lens) ? std::max(1, segments) : 1;
  for (int i = 1; i < divisions; ++i) {
    const double t = double(i) / divisions;
    for (int axis = 0; axis < 2; ++axis) {
      std::vector<Point> line;
      for (int s = 0; s <= steps; ++s) {
        const double v = double(s) / steps;
        if (const auto p = h->map(axis ? Point{v, t} : Point{t, v})) line.push_back(tracking_lens_distort(lens, *p));
      }
      if (line.size() >= 2) result.push_back(std::move(line));
    }
  }
  return result;
}
std::vector<Point> surface_polygon_source(const SurfaceQuad& raw, const std::vector<Point>& uv, const TrackingLens& lens, int segments) {
  if (!tracking_lens_active(lens)) return surface_polygon_source(raw, uv);
  std::vector<Point> result;
  const auto ideal = surface_ideal_quad(raw, lens);
  const auto h = ideal ? surface_homography(*ideal) : std::nullopt;
  if (!h || uv.empty()) return result;
  const int steps = std::max(1, segments);
  result.reserve(uv.size() * std::size_t(steps));
  for (std::size_t i = 0; i < uv.size(); ++i) {
    const auto a = uv[i], b = uv[(i + 1) % uv.size()];
    for (int s = 0; s < steps; ++s) {
      const double t = double(s) / steps;
      if (const auto p = h->map({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t})) result.push_back(tracking_lens_distort(lens, *p));
    }
  }
  return result;
}
} // namespace vecto::core
