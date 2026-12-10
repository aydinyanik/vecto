#include "skia_camera_lens.hpp"
#include "skia_lens_distortion.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/lens_model.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::renderer::detail {
namespace {
constexpr double kMaximumLayerSide = 16384;
constexpr int kMaximumLevels = 4;
constexpr double kInfinity = std::numeric_limits<double>::infinity();
core::Rect intersect(core::Rect a, core::Rect b) noexcept {
  const double left = std::max(a.x, b.x), top = std::max(a.y, b.y);
  const double right = std::min(a.x + a.width, b.x + b.width), bottom = std::min(a.y + a.height, b.y + b.height);
  return right > left && bottom > top ? core::Rect{left, top, right - left, bottom - top} : core::Rect{};
}
core::Rect outset(core::Rect r, double by) noexcept { return {r.x - by, r.y - by, r.width + 2 * by, r.height + 2 * by}; }
bool inside(core::Rect r, core::Point p) noexcept { return p.x >= r.x && p.y >= r.y && p.x <= r.x + r.width && p.y <= r.y + r.height; }
struct Box final {
  double left{kInfinity}, top{kInfinity}, right{-kInfinity}, bottom{-kInfinity};
  void add(core::Point p) noexcept { left = std::min(left, p.x); right = std::max(right, p.x); top = std::min(top, p.y); bottom = std::max(bottom, p.y); }
  [[nodiscard]] bool empty() const noexcept { return !(right >= left) || !(bottom >= top); }
  [[nodiscard]] core::Rect rect() const noexcept { return {left, top, right - left, bottom - top}; }
};
// The points of a rectangle's boundary, `per_side` per side, clockwise from the top-left corner.
template <class F> void boundary(core::Rect r, int per_side, F&& visit) {
  const std::array<core::Point, 5> corner{{{r.x, r.y}, {r.x + r.width, r.y}, {r.x + r.width, r.y + r.height}, {r.x, r.y + r.height}, {r.x, r.y}}};
  for (std::size_t side = 0; side < 4; ++side)
    for (int i = 0; i < per_side; ++i) {
      const double t = double(i) / per_side;
      visit(core::Point{corner[side].x + (corner[side + 1].x - corner[side].x) * t, corner[side].y + (corner[side + 1].y - corner[side].y) * t});
    }
}
struct Normalised final { double x{}, y{}, r{}; };
Normalised normalised(const core::SpatialLens& l, core::Point p) noexcept {
  const double x = (p.x - l.lens.center.x) / l.lens.focal, y = (p.y - l.lens.center.y) / l.lens.focal;
  return {x, y, std::hypot(x, y)};
}
// Keeps an ideal point inside the drawn domain (radially, 0.999 of its limit).
core::Point inside_domain(const core::SpatialLens& l, core::Point ideal) noexcept {
  const auto n = normalised(l, ideal);
  const double bound = .999 * l.ideal_limit;
  if (!std::isfinite(bound) || !(n.r > bound)) return ideal;
  return {l.lens.center.x + l.lens.focal * n.x * bound / n.r, l.lens.center.y + l.lens.focal * n.y * bound / n.r};
}
// The ideal normalised radius of the domain's edge (none: the raw image is unbounded, no edge).
std::optional<double> edge_radius(const core::SpatialLens& l) noexcept {
  if (std::isfinite(l.ideal_limit)) return .999 * l.ideal_limit;
  const double reach = core::lens_raw_reach(l.lens.model, l.lens.terms());
  if (!std::isfinite(reach)) return std::nullopt;
  const auto ideal = core::lens_undistort(l.lens.model, l.lens.terms(), .999 * reach, 0, l.ideal_limit);
  return ideal && std::isfinite((*ideal)[0]) ? std::optional{std::abs((*ideal)[0])} : std::nullopt;
}
// The singular values of the lens's Jacobian at an ideal point (dimensionless: output pixels per ideal pixel).
std::array<double, 2> singular(const core::SpatialLens& l, core::Point ideal) noexcept {
  const auto n = normalised(l, ideal);
  const auto& j = core::lens_sample(l.lens.model, l.lens.terms(), n.x, n.y).jacobian;
  const double t = j[0] * j[0] + j[1] * j[1] + j[2] * j[2] + j[3] * j[3], d = j[0] * j[3] - j[1] * j[2];
  const double root = std::sqrt(std::max(0., t * t - 4 * d * d));
  return {std::sqrt(std::max(0., (t + root) / 2)), std::sqrt(std::max(0., (t - root) / 2))};
}
// The rectangle of device area <= `area` (sides <= `side`) inside `full` that contains `inner` and is
// centred on it (on `anchor` for the first level) as far as `full` allows.
core::Rect grow(core::Rect inner, core::Point anchor, core::Rect full, double area, double side) noexcept {
  double w = std::min({full.width, side, std::max(inner.width, std::sqrt(area * full.width / full.height))});
  double h = std::min({full.height, side, std::max(inner.height, area / w)});
  w = std::min({full.width, side, std::max(w, area / h)});
  const core::Point centre = inner.empty() ? anchor : core::Point{inner.x + inner.width / 2, inner.y + inner.height / 2};
  double x = std::clamp(centre.x - w / 2, full.x, full.x + full.width - w), y = std::clamp(centre.y - h / 2, full.y, full.y + full.height - h);
  if (!inner.empty()) {
    x = std::max(std::min(x, inner.x), inner.x + inner.width - w);
    y = std::max(std::min(y, inner.y), inner.y + inner.height - h);
  }
  return {x, y, w, h};
}
bool covers(core::Rect r, core::Rect full) noexcept {
  return r.x <= full.x + 1e-6 && r.y <= full.y + 1e-6 && r.x + r.width >= full.x + full.width - 1e-6 && r.y + r.height >= full.y + full.height - 1e-6;
}
} // namespace

double camera_lens_layer_budget(core::Rect clip) noexcept {
  return std::max(2 * std::max(0., clip.width) * std::max(0., clip.height), double(1 << 20));
}

static std::optional<CameraLensPlan> bounded_plan(const core::SpatialLens& lens, std::optional<core::Rect> ideal_device, core::Rect clip, double budget) {
  if ((ideal_device && ideal_device->empty()) || clip.empty() || !(lens.lens.focal > 0)) return std::nullopt;
  CameraLensPlan plan;
  plan.output = ideal_device ? intersect(outset(lens.distorted_bounds(*ideal_device), 1), clip) : clip;
  if (plan.output.empty()) return std::nullopt;
  // The ideal region the visible output samples: the preimage of the output's boundary inside the
  // domain, plus the preimage of the domain's edge inside the output (the map is a diffeomorphism on
  // the domain, so these bound it). Each pair of boundary samples also measures how far the curved
  // preimage bulges past its chord (margin below).
  Box box;
  double bulge = 0;
  bool beyond = false;
  std::optional<core::Point> previous;
  const auto add_raw = [&](core::Point raw) {
    const auto ideal = lens.undistort(raw);
    if (!ideal) { beyond = true; previous.reset(); return; }
    box.add(*ideal);
    previous = ideal;
  };
  core::Point last_raw{};
  boundary(plan.output, 48, [&](core::Point raw) {
    const auto before = previous;
    add_raw(raw);
    if (before && previous) {
      // The chord's midpoint against the preimage of the raw midpoint.
      if (const auto mid = lens.undistort({(raw.x + last_raw.x) / 2, (raw.y + last_raw.y) / 2}))
        bulge = std::max(bulge, std::hypot(mid->x - (before->x + previous->x) / 2, mid->y - (before->y + previous->y) / 2));
    }
    last_raw = raw;
  });
  if (beyond)
    if (const auto edge = edge_radius(lens)) {
      constexpr int kEdge = 256;
      for (int i = 0; i < kEdge; ++i) {
        const double a = 2 * std::numbers::pi * i / kEdge;
        const core::Point ideal{lens.lens.center.x + lens.lens.focal * *edge * std::cos(a), lens.lens.center.y + lens.lens.focal * *edge * std::sin(a)};
        if (inside(plan.output, lens.distort(ideal))) box.add(ideal);
      }
    }
  if (box.empty()) return std::nullopt;
  // Bilinear taps and the curvature between samples.
  auto full = outset(box.rect(), 2 + 2 * bulge);
  if (ideal_device) full = intersect(full, outset(*ideal_device, 2));
  if (std::isfinite(lens.ideal_limit)) {
    const double r = lens.ideal_limit * lens.lens.focal + 2;
    full = intersect(full, {lens.lens.center.x - r, lens.lens.center.y - r, 2 * r, 2 * r});
  }
  if (full.empty()) return std::nullopt;
  const auto pixels = [](core::Rect r, double s) { return std::size_t(std::ceil(r.width * s) * std::ceil(r.height * s)); };
  if (full.width * full.height <= budget && full.width <= kMaximumLayerSide && full.height <= kMaximumLayerSide) {
    plan.levels.push_back({full, 1, {}});
    plan.layer_pixels = pixels(full, 1);
    return plan;
  }
  // Nested levels around the principal point (where the compressing lenses that overflow need the most resolution).
  const core::Point anchor{std::clamp(lens.lens.center.x, full.x, full.x + full.width), std::clamp(lens.lens.center.y, full.y, full.y + full.height)};
  // Outer levels hold a quarter of the budget each: they only serve content the lens compresses.
  const double outer = budget / 4;
  const double fit = std::min({1., std::sqrt(outer / (full.width * full.height)), kMaximumLayerSide / full.width, kMaximumLayerSide / full.height});
  core::Rect inner{};
  double scale = 1, needed = 1;
  for (int level = 0; level < kMaximumLevels; ++level) {
    const bool last = level + 1 == kMaximumLevels || scale <= fit;
    auto rect = last ? full : grow(inner, anchor, full, (level == 0 ? budget : outer) / (scale * scale), kMaximumLayerSide / scale);
    if (last || covers(rect, full)) {
      // The last level always fits its budget (at the fitting resolution when the levels ran out).
      if (last) { scale = std::min(scale, fit); plan.reduced = scale < needed * .999; }
      plan.levels.push_back({full, std::min(1., scale), {}});
      plan.layer_pixels += pixels(full, plan.levels.back().scale);
      break;
    }
    // The resolution the lens needs just outside this level and the margin its taps reach inward.
    double next = 0, reach = 0;
    boundary(rect, 24, [&](core::Point ideal) {
      const auto s = singular(lens, inside_domain(lens, ideal));
      next = std::max(next, s[0]);
      if (s[1] > 0) reach = std::max(reach, .5 / s[1]);
    });
    const double margin = std::min(2 / scale + reach, .25 * std::min(rect.width, rect.height));
    // The output this level fills: its rectangle shrunk by the margin on sides inside `full` (a side
    // on full's edge reaches past it), redistorted.
    const double l = rect.x > full.x + 1e-6 ? rect.x + margin : rect.x - margin;
    const double t = rect.y > full.y + 1e-6 ? rect.y + margin : rect.y - margin;
    const double r = rect.x + rect.width < full.x + full.width - 1e-6 ? rect.x + rect.width - margin : rect.x + rect.width + margin;
    const double b = rect.y + rect.height < full.y + full.height - 1e-6 ? rect.y + rect.height - margin : rect.y + rect.height + margin;
    CameraLensLevel entry{rect, scale, {}};
    if (r > l && b > t) boundary({l, t, r - l, b - t}, 24, [&](core::Point ideal) { entry.region.push_back(lens.distort(inside_domain(lens, ideal))); });
    plan.layer_pixels += pixels(rect, scale);
    plan.levels.push_back(std::move(entry));
    inner = rect;
    needed = next;
    scale = std::max(fit, std::min(next, scale / 2));
  }
  return plan;
}

std::optional<CameraLensPlan> camera_lens_plan(const core::SpatialLens& lens, core::Rect ideal, core::Rect clip, double budget) {
  return bounded_plan(lens, ideal, clip, budget);
}
std::optional<CameraLensPlan> camera_lens_plan(const core::SpatialLens& lens, std::nullopt_t, core::Rect clip, double budget) {
  return bounded_plan(lens, std::nullopt, clip, budget);
}

namespace {
// The lens in the canvas's device pixels and the device rectangles of the content and the clip; none
// when the canvas matrix cannot carry the lens (perspective or anisotropic).
struct DeviceLens final { core::SpatialLens lens; core::Rect content, clip; };
std::optional<DeviceLens> device_lens(const SkCanvas& target, const core::SpatialLens& lens, core::Rect ideal_bounds) {
  const SkMatrix ctm = target.getTotalMatrix();
  if (ctm.hasPerspective()) return std::nullopt;
  const core::AffineTransform to_device{ctm.getScaleX(), ctm.getSkewY(), ctm.getSkewX(), ctm.getScaleY(), ctm.getTranslateX(),
                                        ctm.getTranslateY()};
  auto through = core::lens_through_affine(lens.lens, to_device);
  // The canvas keeps square pixels; float matrices round a rotation by ~1e-7.
  if (!through || std::abs(through->aspect - 1) > 1e-6 || std::abs(through->skew) > 1e-6) return std::nullopt;
  through->aspect = 1; through->skew = 0;
  const auto mapped = ctm.mapRect(SkRect::MakeXYWH(float(ideal_bounds.x), float(ideal_bounds.y), float(ideal_bounds.width),
                                                  float(ideal_bounds.height)));
  const auto clip = target.getDeviceClipBounds();
  // The domain is a normalised radius: rotations and uniform scales keep it (review m1: never re-walked).
  return DeviceLens{{*through, lens.ideal_limit}, {mapped.left(), mapped.top(), mapped.width(), mapped.height()},
                    {double(clip.left()), double(clip.top()), double(clip.width()), double(clip.height())}};
}
} // namespace

std::optional<SkIRect> camera_lens_source(const SkCanvas& target, const core::SpatialLens& lens, core::Rect ideal_bounds) {
  const auto device = device_lens(target, lens, ideal_bounds);
  const auto plan = device ? camera_lens_plan(device->lens, device->content, device->clip, camera_lens_layer_budget(device->clip)) : std::nullopt;
  if (!plan || plan->levels.size() != 1) return std::nullopt;
  const auto& r = plan->levels.front().source;
  return SkRect::MakeXYWH(float(r.x), float(r.y), float(r.width), float(r.height)).roundOut();
}

bool draw_through_camera_lens(SkCanvas& target, const core::SpatialLens& lens, core::Rect ideal_bounds,
    core::EvaluationQuality quality, const SkPaint* composite, const std::function<void(SkCanvas&)>& draw_ideal,
    SceneDrawMetrics& metrics) {
  const SkMatrix ctm = target.getTotalMatrix();
  const auto found = device_lens(target, lens, ideal_bounds);
  if (!found) return false;
  const auto& device = found->lens;
  const auto adapter = core::camera_lens_effect(device.lens);
  if (!adapter) return false;
  const auto plan = camera_lens_plan(device, found->content, found->clip, camera_lens_layer_budget(found->clip));
  if (!plan) return true; // nothing of it is visible
  // Render every level first: a failed allocation then draws nothing (the caller's fallback is whole).
  struct Layer final { SkIRect bounds; double scale; sk_sp<SkImage> image; };
  std::vector<Layer> layers;
  std::size_t bytes = 0;
  for (const auto& level : plan->levels) {
    const auto source = SkRect::MakeXYWH(float(level.source.x), float(level.source.y), float(level.source.width),
                                         float(level.source.height)).roundOut();
    const int width = std::max(1, int(std::ceil(source.width() * level.scale))), height = std::max(1, int(std::ceil(source.height() * level.scale)));
    auto surface = source.isEmpty() ? nullptr : target.makeSurface(working_surface_info(width, height));
    if (!surface) { ++metrics.effect_surface_failures; return false; }
    ++metrics.effect_surface_allocations; ++metrics.camera_lens_layers;
    bytes += std::size_t(width) * std::size_t(height) *working_surface_bytes_per_pixel();
    auto& canvas = *surface->getCanvas();
    canvas.clear(SK_ColorTRANSPARENT);
    canvas.scale(float(level.scale), float(level.scale));
    canvas.translate(float(-source.left()), float(-source.top()));
    canvas.concat(ctm);
    draw_ideal(canvas);
    auto image = surface->makeImageSnapshot();
    if (!image) return false;
    layers.push_back({source, level.scale, std::move(image)});
  }
  metrics.camera_lens_largest_bytes = std::max(metrics.camera_lens_largest_bytes, bytes);
  if (plan->reduced) ++metrics.camera_lens_reduced;
  const auto polygon = [](const std::vector<core::Point>& points) {
    SkPathBuilder path;
    for (std::size_t i = 0; i < points.size(); ++i) {
      if (i) path.lineTo(float(points[i].x), float(points[i].y)); else path.moveTo(float(points[i].x), float(points[i].y));
    }
    path.close();
    return path.detach();
  };
  const auto& out = plan->output;
  for (std::size_t i = 0; i < layers.size(); ++i) {
    const auto& layer = layers[i];
    // Device pixels relative to the layer's origin: the effect's bounds = the level's region.
    core::EvaluatedEffect effect;
    effect.type = core::EffectType::lens_distortion;
    effect.lens_distortion = adapter->settings;
    effect.lens_reference_bounds = adapter->reference;
    const core::Rect bounds{double(layer.bounds.left()), double(layer.bounds.top()), double(layer.bounds.width()), double(layer.bounds.height())};
    effect.lens_source_bounds = bounds;
    effect.lens_output_bounds = out;
    const auto shader = lens_distortion_shader(effect, bounds, bounds, 1, quality, layer.image, layer.scale);
    if (!shader) return i == 0 ? false : true;
    SkPaint paint = composite ? *composite : SkPaint{};
    paint.setShader(shader);
    SkAutoCanvasRestore restore(&target, true);
    target.resetMatrix();
    // Each output pixel from exactly one level: inside this level's region and outside every inner one
    // (pixel-centre, non-antialiased clips partition the output).
    if (!plan->levels[i].region.empty()) target.clipPath(polygon(plan->levels[i].region), SkClipOp::kIntersect, false);
    for (std::size_t inner = 0; inner < i; ++inner) target.clipPath(polygon(plan->levels[inner].region), SkClipOp::kDifference, false);
    target.translate(float(bounds.x), float(bounds.y));
    target.drawRect(SkRect::MakeXYWH(float(out.x - bounds.x), float(out.y - bounds.y), float(out.width), float(out.height)), paint);
  }
  return true;
}
} // namespace vecto::renderer::detail
