#include "skia_thickness_material.hpp"
#include "skia_render_caches.hpp"
#include "skia_thickness_gpu.hpp"
#include "../evaluation/thickness_analysis.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/gpu/ganesh/GrRecordingContext.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>

namespace vecto::renderer::detail {
namespace {
// Preserve the previous maximum raster area while allowing wide output strips.
constexpr std::uint64_t kMaxPixels = 8192ULL * 8192;
// The low half holds the residual times 2048, keeping it a normal half.
constexpr float kLowScale = 2048.F;

// IEEE binary16, round to nearest even (values here are finite and in [0, 1]).
std::uint16_t half_bits(float value) {
  const auto bits = std::bit_cast<std::uint32_t>(value);
  const std::uint32_t sign = (bits >> 16) & 0x8000U;
  const int exponent = int((bits >> 23) & 0xffU) - 127 + 15;
  std::uint32_t mantissa = bits & 0x7fffffU;
  if (exponent >= 31) return std::uint16_t(sign | 0x7c00U);
  if (exponent <= 0) {
    if (exponent < -10) return std::uint16_t(sign);
    mantissa |= 0x800000U;
    const int shift = 14 - exponent;
    std::uint32_t half = mantissa >> shift;
    const std::uint32_t rest = mantissa & ((1U << shift) - 1), midpoint = 1U << (shift - 1);
    if (rest > midpoint || (rest == midpoint && (half & 1U))) ++half;
    return std::uint16_t(sign | half);
  }
  std::uint32_t half = sign | (std::uint32_t(exponent) << 10) | (mantissa >> 13);
  const std::uint32_t rest = mantissa & 0x1fffU;
  if (rest > 0x1000U || (rest == 0x1000U && (half & 1U))) ++half;
  return std::uint16_t(half);
}
float half_value(std::uint16_t half) {
  const std::uint32_t sign = std::uint32_t(half & 0x8000U) << 16, exponent = (half >> 10) & 0x1fU, mantissa = half & 0x3ffU;
  if (exponent == 0) { const float value = float(mantissa) * 0x1p-24F; return sign ? -value : value; }
  if (exponent == 31) return std::bit_cast<float>(sign | 0x7f800000U | (mantissa << 13));
  return std::bit_cast<float>(sign | ((exponent + 112) << 23) | (mantissa << 13));
}

sk_sp<SkImage> cpu_image(const core::ThicknessAnalysis& analysis, const core::thickness::Grid& grid, float scale) {
  const auto values = core::thickness::thickness_grid(analysis.medial(), grid);
  std::vector<std::uint16_t> pixels(values.size() * 2);
  for (std::size_t i = 0; i < values.size(); ++i) {
    const float normalized = values[i] / scale;
    const auto hi = half_bits(normalized);
    pixels[2 * i] = hi;
    pixels[2 * i + 1] = half_bits((normalized - half_value(hi)) * kLowScale);
  }
  const auto info = SkImageInfo::Make(int(grid.width), int(grid.height), kR16G16_float_SkColorType, kOpaque_SkAlphaType);
  return SkImages::RasterFromPixmapCopy(SkPixmap(info, pixels.data(), grid.width * 4));
}

struct Entry final {
  core::ContentFingerprint key;
  core::thickness::Grid grid;
  float scale{};
  GrRecordingContext* context{};
  std::uint64_t epoch{};
  sk_sp<SkImage> image;
};
struct Cache final { std::array<Entry, 8> entries; std::size_t next{}; };

bool same_grid(const core::thickness::Grid& a, const core::thickness::Grid& b) {
  return a.origin == b.origin && a.x_step == b.x_step && a.y_step == b.y_step && a.width == b.width &&
      a.height == b.height && a.extend_edges == b.extend_edges;
}
}  // namespace

ThicknessValues thickness_values_shader(const core::FillMaterialIntent& material, const core::DrawItem& item,
    const std::shared_ptr<const core::CanonicalPath>& self, const std::vector<core::EvaluatedSdfSource>& sources,
    SkCanvas& canvas) {
  // QR metric removes translation and rotation, keeping world distances under
  // nonuniform scale, shear and mirroring: moving or rotating reuses the build.
  const auto& w = item.world_matrix;
  const double x = std::hypot(w.a, w.b);
  if (x <= 1e-12) return {};
  const core::AffineTransform metric{x, 0, (w.a * w.c + w.b * w.d) / x, (w.a * w.d - w.b * w.c) / x, 0, 0};
  const auto metric_inverse = core::inverse(metric);
  if (!metric_inverse) return {};
  std::vector<std::shared_ptr<const core::CanonicalPath>> regions;
  if (!material.thickness_source && self) regions.push_back(core::transform_canonical_path(self, metric));
  for (const auto& source : sources)
    if (source.path && !source.occluder && material.thickness_source)
      regions.push_back(core::transform_canonical_path(source.path, core::compose(metric, source.source_to_local)));
  std::erase(regions, nullptr);
  if (regions.empty()) return {};
  // Pad clamps beyond the larger end, so disks may be capped there; Repeat and
  // Reflect band every thickness, so the cap is the regions' own size.
  double limit = core::thickness_radius_limit(material.thickness);
  if (material.extend != core::GradientExtendMode::pad) {
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (const auto& path : regions) {
      x0 = std::min(x0, path->bounds.x); y0 = std::min(y0, path->bounds.y);
      x1 = std::max(x1, path->bounds.x + path->bounds.width); y1 = std::max(y1, path->bounds.y + path->bounds.height);
    }
    limit = std::max(limit, 0.5 * std::hypot(x1 - x0, y1 - y0) * 1.01);
  }
  const auto analysis = core::ThicknessAnalysis::analyze(regions, limit);
  if (!analysis) return {};

  const SkMatrix ctm = canvas.getLocalToDeviceAs3x3();
  SkMatrix device_to_local;
  if (ctm.hasPerspective() || !ctm.invert(&device_to_local)) return {};
  // Device pixels covering the regions, clipped to what this draw can touch.
  const auto b = analysis->bounds();
  std::array<SkPoint, 4> corners;
  std::size_t index = 0;
  for (const core::Point corner : {core::Point{b.x, b.y}, core::Point{b.x + b.width, b.y},
                                   core::Point{b.x, b.y + b.height}, core::Point{b.x + b.width, b.y + b.height}}) {
    const auto local = core::transform_point(*metric_inverse, corner);
    corners[index++] = SkPoint::Make(float(local.x), float(local.y));
  }
  ctm.mapPoints(corners);
  SkRect device;
  device.setBounds(corners);
  SkIRect pixels = device.roundOut().makeOutset(2, 2);
  if (!pixels.intersect(canvas.getDeviceClipBounds())) return {};
  auto* context = canvas.recordingContext();
  if (std::uint64_t(pixels.width()) * std::uint64_t(pixels.height()) > kMaxPixels ||
      (context && (pixels.width() > context->maxTextureSize() || pixels.height() > context->maxTextureSize()))) {
    // Never publish a cropped field as complete; Final output rejects this fallback.
    return {{}, 0.F, true};
  }

  // Pixel (i, j) of the image is device pixel (left + i, top + j); its centre in
  // the metric frame is metric * device_to_local * (left + i + 0.5, top + j + 0.5).
  const core::AffineTransform to_local{device_to_local.getScaleX(), device_to_local.getSkewY(), device_to_local.getSkewX(),
                                       device_to_local.getScaleY(), device_to_local.getTranslateX(), device_to_local.getTranslateY()};
  const auto device_to_metric = core::compose(metric, to_local);
  core::thickness::Grid grid;
  grid.origin = core::transform_point(device_to_metric, {double(pixels.fLeft), double(pixels.fTop)});
  grid.x_step = {device_to_metric.a, device_to_metric.b};
  grid.y_step = {device_to_metric.c, device_to_metric.d};
  grid.width = std::size_t(pixels.width());
  grid.height = std::size_t(pixels.height());
  grid.extend_edges = true;
  const float scale = float(2 * analysis->radius_limit());

  const auto& compute = render_caches().get<ThicknessComputeSlot>().compute;
  const std::uint64_t epoch = compute && context ? compute->epoch() : 0;
  auto& cache = render_caches().get<Cache>();
  sk_sp<SkImage> image;
  for (const auto& entry : cache.entries)
    if (entry.image && entry.key == analysis->key() && entry.scale == scale && entry.context == context &&
        entry.epoch == epoch && same_grid(entry.grid, grid)) { image = entry.image; break; }
  if (!image) {
    if (compute && context) image = compute->image(analysis->edges(), analysis->radius_limit(), grid, scale);
    if (!image) image = cpu_image(*analysis, grid, scale);
    if (!image) return {{}, 0.F, true};
    auto& entry = cache.entries[cache.next];
    cache.next = (cache.next + 1) % cache.entries.size();
    entry = {analysis->key(), grid, scale, context, epoch, image};
  }
  const SkMatrix image_to_local = SkMatrix::Concat(device_to_local, SkMatrix::Translate(float(pixels.fLeft), float(pixels.fTop)));
  auto shader = image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kNearest),
                                     &image_to_local);
  if (!shader) return {{}, 0.F, true};
  return {std::move(shader), scale};
}

}  // namespace vecto::renderer::detail
