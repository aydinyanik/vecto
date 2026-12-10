#include "vecto/core/camera_lens.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {
std::optional<TrackingLens> camera_view_lens(const CameraView& view) noexcept {
  const auto& camera = view.lens;
  if (camera.projection != CameraProjection::perspective || lens_identity(camera.lens_model, camera.distortion())) return std::nullopt;
  const auto intrinsics = camera_intrinsics(view);
  // Square pixels: the native gate fit gives equal focal scales (fx = fy); their mean guards rounding.
  const double focal = std::sqrt(std::abs(intrinsics.fx * intrinsics.fy));
  if (!std::isfinite(focal) || !(focal > 0) || !std::isfinite(intrinsics.cx) || !std::isfinite(intrinsics.cy)) return std::nullopt;
  TrackingLens lens;
  lens.known = true;
  lens.focal = focal;
  lens.center = {intrinsics.cx, intrinsics.cy};
  lens.model = camera.lens_model;
  lens.set_terms(camera.distortion());
  return lens;
}

std::optional<TrackingLens> lens_through_affine(const TrackingLens& lens, const AffineTransform& m) noexcept {
  const auto linear = [&](double x, double y) { return Point{m.a * x + m.c * y, m.b * x + m.d * y}; };
  // The images of one focal length along each axis of the lens's own (circular or P-normalised) frame.
  Point ex = linear(lens.focal, 0), ey = linear(0, lens.focal);
  if (lens.aspect != 1 || lens.skew != 0) {
    const double root = std::sqrt(1 + lens.skew * lens.skew), q = std::sqrt(std::max(lens.aspect, 1e-12));
    const double a = q * root, s = lens.skew, d = root / q;
    ex = linear(lens.focal * a, lens.focal * s); ey = linear(lens.focal * s, lens.focal * d);
  }
  const Point center{m.a * lens.center.x + m.c * lens.center.y + m.tx, m.b * lens.center.x + m.d * lens.center.y + m.ty};
  return tracking_lens_through(lens, center, ex, ey);
}

double camera_lens_effect_norm(LensModelKind model) noexcept {
  // The adapter's 90-degree field of view: a = 45 degrees, tan a = 1.
  constexpr double a = std::numbers::pi / 4;
  return model == LensModelKind::fisheye_equidistant ? a : model == LensModelKind::fisheye_equisolid ? 2 * std::sin(a / 2) : 1.;
}

std::optional<CameraLensEffect> camera_lens_effect(const TrackingLens& lens) noexcept {
  if (lens.aspect != 1 || lens.skew != 0 || !std::isfinite(lens.focal) || !(lens.focal > 0)) return std::nullopt;
  CameraLensEffect result;
  auto& s = result.settings;
  const double n = camera_lens_effect_norm(lens.model);
  s.k1 = lens.k1 * n * n; s.k2 = lens.k2 * n * n * n * n; s.k3 = lens.k3 * n * n * n * n * n * n;
  s.p1 = lens.p1 * n; s.p2 = lens.p2 * n;
  s.center_x = 0; s.center_y = 0; s.lens_scale = 1;
  s.direction = LensDirection::distort; s.influence = 1;
  s.squeeze = 1; s.axis_angle = 0;
  s.model = lens_model_fisheye(lens.model) ? LensModel::fisheye : LensModel::polynomial;
  s.projection = lens.model == LensModelKind::fisheye_equisolid ? LensProjection::equisolid : LensProjection::equidistant;
  s.fov = 90; s.output_scale = n;
  s.max_expansion = 100; s.edge = RasterTransformEdge::transparent; s.bounds = LensBounds::expand;
  result.reference = {lens.center.x - lens.focal, lens.center.y - lens.focal, 2 * lens.focal, 2 * lens.focal};
  return result;
}

namespace {
// Keeps an ideal point inside the invertible domain (radially, at most its limit: the path tracer's rays
// reach it, ray_camera.hpp; the map is radially monotone up to it, so its image bounds the domain's).
Point inside_domain(const SpatialLens& l, Point ideal) noexcept {
  const auto& lens = l.lens;
  const double x = (ideal.x - lens.center.x) / lens.focal, y = (ideal.y - lens.center.y) / lens.focal, r = std::hypot(x, y);
  const double bound = l.ideal_limit;
  if (!(r > bound) || !std::isfinite(bound)) return ideal;
  return {lens.center.x + lens.focal * x * bound / r, lens.center.y + lens.focal * y * bound / r};
}
} // namespace
Point SpatialLens::distort(Point ideal) const noexcept { return tracking_lens_distort(lens, ideal); }
std::optional<Point> SpatialLens::undistort(Point raw) const noexcept {
  const double x = (raw.x - lens.center.x) / lens.focal, y = (raw.y - lens.center.y) / lens.focal;
  const auto ideal = lens_undistort(lens.model, lens.terms(), x, y, ideal_limit);
  return ideal ? std::optional{Point{lens.center.x + lens.focal * (*ideal)[0], lens.center.y + lens.focal * (*ideal)[1]}} : std::nullopt;
}
Rect SpatialLens::distorted_bounds(Rect r) const noexcept {
  if (r.empty()) return r;
  constexpr int kSamples = 32;
  double left = std::numeric_limits<double>::infinity(), top = left, right = -left, bottom = -left, bulge = 0;
  const auto image = [&](Point p) { return distort(inside_domain(*this, p)); };
  const auto add = [&](Point q) {
    if (!std::isfinite(q.x) || !std::isfinite(q.y)) return;
    left = std::min(left, q.x); right = std::max(right, q.x); top = std::min(top, q.y); bottom = std::max(bottom, q.y);
  };
  // The rectangle's boundary, sampled; each pair of neighbouring samples also measures how far the
  // curved image bulges past its chord (as camera_lens_plan measures the cards' preimage).
  const auto corner = [&](int side) {
    return side == 0 ? Point{r.x, r.y} : side == 1 ? Point{r.x + r.width, r.y} : side == 2 ? Point{r.x + r.width, r.y + r.height} : Point{r.x, r.y + r.height};
  };
  for (int side = 0; side < 4; ++side) {
    const auto from = corner(side), to = corner((side + 1) % 4);
    const auto at = [&](double t) { return Point{from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t}; };
    auto previous = image(from);
    add(previous);
    for (int i = 1; i <= kSamples; ++i) {
      const auto next = image(at(double(i) / kSamples)), mid = image(at((i - .5) / kSamples));
      add(next);
      const double d = std::hypot(mid.x - (previous.x + next.x) / 2, mid.y - (previous.y + next.y) / 2);
      if (std::isfinite(d)) bulge = std::max(bulge, d);
      previous = next;
    }
  }
  if (!(right >= left) || !(bottom >= top)) return {};
  // Between samples the image stays within twice the measured bulge of its chords, plus 1 px of rounding.
  const double margin = 1 + 2 * bulge;
  return {left - margin, top - margin, right - left + 2 * margin, bottom - top + 2 * margin};
}
std::shared_ptr<const SpatialLens> spatial_lens(const CameraView& view, const AffineTransform& board_to_world) {
  const auto lens = camera_view_lens(view);
  if (!lens) return nullptr;
  auto world = lens_through_affine(*lens, board_to_world);
  if (!world) return nullptr;
  // A similarity placement keeps the lens circular (rounding aside).
  if (std::abs(world->aspect - 1) > 1e-9 || std::abs(world->skew) > 1e-9) return nullptr;
  world->aspect = 1; world->skew = 0;
  auto result = std::make_shared<SpatialLens>();
  result->lens = *world;
  result->ideal_limit = lens_ideal_limit(world->model, world->terms());
  return result;
}
std::string camera_lens_diagnostic(const Document& doc, const Uuid& camera, const CameraIntent* drawn) {
  const auto* intent = drawn ? drawn : camera_of(doc, camera);
  const auto* board = intent ? doc.owning_artboard(camera) : nullptr;
  if (!board) return {};
  const CameraView view{*intent, {}, board->width, board->height};
  const auto lens = camera_view_lens(view);
  if (!lens) return {};
  std::string text;
  const auto add = [&](std::string_view line) { if (!text.empty()) text += " "; text += line; };
  if (!valid_tracking_lens(*lens, board->width, board->height))
    add("The distortion bends the frame's corners past the lens's range: 3D artwork there is not drawn. Reduce K1–K3.");
  if (!spatial_lens(view, affine_from(board->transform)))
    add("The artboard is scaled unevenly or skewed: 3D cards and particles on it are drawn without the lens distortion, "
        "while 3D Layers keep it, so a card and a 3D Layer at the same point are drawn apart.");
  return text;
}
} // namespace vecto::core
