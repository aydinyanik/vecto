#include "skia_pattern_draw.hpp"
#include "skia_effect_wrap.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_render_caches.hpp"
#include "skia_image_draw.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer {
namespace {

// Wrapped neighbour content fills this many pixels around the cell, so linear
// filtering across a tile edge reads real neighbouring pixels: no seams.
constexpr int kHalo = 2;
constexpr double kMaxCellPixels = 2048.0 * 2048.0;
constexpr std::size_t kMaxCachedBytes = 96U * 1024U * 1024U;

struct CellEntry {
  std::weak_ptr<const core::EvaluatedPatternTile> tile;
  double scale{};
  std::uintptr_t backend{};
  bool preview_images{};
  bool full_precision{};
  sk_sp<SkImage> image;
};
struct CellCache { std::vector<CellEntry> entries; };

SkMatrix lattice_matrix(core::Point translation) {
  return SkMatrix::Translate(static_cast<float>(translation.x), static_cast<float>(translation.y));
}

// Draws every layer, bottom first, at each lattice translation meeting `area`
// (pattern-local). `prepare` installs that copy's matrix on the canvas.
template <class Prepare>
std::size_t draw_copies(SkCanvas& canvas, const core::EvaluatedPatternTile& tile, core::Rect area,
                        int width, int height, SceneDrawMetrics& metrics, Prepare&& prepare) {
  core::CanvasProjection projection; projection.scale = 1; projection.device_scale = 1;
  SceneDrawOverrides overrides; overrides.same_frame = true;
  // Members' FX that wrap read this tile as periodic (Wrap Edges).
  const detail::WrapAreaScope wrap(tile);
  std::size_t copies{};
  for (const auto& layer : tile.layers)
    core::for_each_pattern_translation(tile.basis, tile.content_bounds, area, [&](core::Point t) {
      canvas.save();
      prepare(canvas, lattice_matrix(t));
      const auto drawn = draw_evaluated_scene(canvas, *layer, std::uint32_t(width), std::uint32_t(height), {},
          width, height, 1, nullptr, nullptr, nullptr, false, &projection, &overrides);
      metrics.draw_calls += drawn.draw_calls;
      metrics.effect_surface_allocations += drawn.effect_surface_allocations;
      metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, drawn.largest_effect_surface_bytes);
      accumulate_quality_failures(metrics, drawn);
      canvas.restore();
      ++copies;
    });
  return copies;
}

sk_sp<SkImage> cell_image(SkCanvas& destination, const std::shared_ptr<const core::EvaluatedPatternTile>& tile,
                          double scale, SceneDrawMetrics& metrics) {
  const auto& t = *tile;
  const auto width = static_cast<int>(std::ceil(t.settings.width * scale)) + 2 * kHalo;
  const auto height = static_cast<int>(std::ceil(t.settings.height * scale)) + 2 * kHalo;
  const auto backend = detail::backend_identity(destination);
  auto& cache = detail::render_caches().get<CellCache>().entries;
  std::erase_if(cache, [](const CellEntry& entry) { return entry.tile.expired(); });
  for (const auto& entry : cache)
    if (entry.tile.lock() == tile && entry.scale == scale && entry.backend == backend &&
        entry.preview_images == detail::image_previews_allowed() &&
        entry.full_precision == full_precision_active()) return entry.image;
  // F32 under Full precision (Final output), so the cell keeps the outer target's precision.
  const auto info = working_surface_info(width, height);
  auto surface = destination.makeSurface(info);
  if (!surface) surface = SkSurfaces::Raster(info);
  if (!surface) {
    ++metrics.effect_surface_failures;
    return nullptr;
  }
  ++metrics.effect_surface_allocations;
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  const double sx = (width - 2.0 * kHalo) / t.settings.width, sy = (height - 2.0 * kHalo) / t.settings.height;
  const core::Rect area{-t.settings.width * .5 - kHalo / sx, -t.settings.height * .5 - kHalo / sy,
                        t.settings.width + 2 * kHalo / sx, t.settings.height + 2 * kHalo / sy};
  // Cell pixels: pattern-local [-W/2, W/2) maps to [halo, halo + W*scale).
  auto local_to_cell = SkMatrix::Translate(kHalo, kHalo);
  local_to_cell.preScale(static_cast<float>(sx), static_cast<float>(sy));
  local_to_cell.preTranslate(static_cast<float>(t.settings.width * .5), static_cast<float>(t.settings.height * .5));
  const auto world_to_local = detail::sk_matrix(core::inverse(t.pattern_to_world).value_or(core::AffineTransform{}));
  (void)draw_copies(canvas, t, area, width, height, metrics, [&](SkCanvas& target, const SkMatrix& lattice) {
    target.setMatrix(SkMatrix::Concat(SkMatrix::Concat(local_to_cell, lattice), world_to_local));
  });
  auto image = surface->makeImageSnapshot();
  if (!image) {
    ++metrics.effect_surface_failures;
    return nullptr;
  }
  const auto image_bytes = [](const SkImage& cached) {
    return std::size_t(cached.width()) * std::size_t(cached.height()) * std::size_t(cached.imageInfo().bytesPerPixel());
  };
  std::size_t bytes = image_bytes(*image);
  for (const auto& entry : cache) bytes += image_bytes(*entry.image);
  while (!cache.empty() && (cache.size() >= 16 || bytes > kMaxCachedBytes)) {
    bytes -= image_bytes(*cache.front().image);
    cache.erase(cache.begin());
  }
  cache.push_back({tile, scale, backend, detail::image_previews_allowed(), full_precision_active(), image});
  return image;
}

// `pattern_to_local` maps Pattern-local units into the drawing canvas's local space.
sk_sp<SkShader> lattice_shader(const core::EvaluatedPatternTile& tile, const sk_sp<SkImage>& cell,
                               const SkMatrix& pattern_to_local) {
  static const auto runtime = [] {
    const auto result = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader cell;
      uniform float2 size;   // cell size, pattern-local units
      uniform float2 shift;  // Brick row shift (x) or Half-drop column shift (y)
      uniform float2 scale;  // cell pixels per unit
      uniform float halo;
      half4 main(float2 p) {
        float2 q = p + size * 0.5;
        if (shift.y == 0) {
          float row = floor(q.y / size.y);
          q.x -= row * shift.x;
          q -= float2(floor(q.x / size.x), row) * size;
        } else {
          float column = floor(q.x / size.x);
          q.y -= column * shift.y;
          q -= float2(column, floor(q.y / size.y)) * size;
        }
        return cell.eval(q * scale + halo);
      }
    )"));
    if (!result.effect) std::fprintf(stderr, "Pattern lattice shader: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  if (!runtime || !cell) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("cell") = cell->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
  builder.uniform("size") = SkV2{float(tile.settings.width), float(tile.settings.height)};
  builder.uniform("shift") = SkV2{float(tile.basis.b.x), float(tile.basis.a.y)};
  builder.uniform("scale") = SkV2{float((cell->width() - 2.0 * kHalo) / tile.settings.width),
                                  float((cell->height() - 2.0 * kHalo) / tile.settings.height)};
  builder.uniform("halo") = float(kHalo);
  return builder.makeShader(&pattern_to_local);
}

}  // namespace

void draw_pattern_scope(SkCanvas& destination, const std::shared_ptr<const core::EvaluatedPatternTile>& pattern,
                        SceneDrawMetrics& metrics) {
  if (!pattern || pattern->region.size() < 3 || pattern->layers.empty() || pattern->content_bounds.empty()) return;
  const auto& tile = *pattern;
  SkPathBuilder outline;
  outline.moveTo(float(tile.region.front().x), float(tile.region.front().y));
  for (std::size_t i = 1; i < tile.region.size(); ++i) outline.lineTo(float(tile.region[i].x), float(tile.region[i].y));
  outline.close();
  const auto region = outline.detach();
  // Device pixels per pattern unit, rounded up to a power of two so zooming reuses
  // a sharp cell image; vectors are re-rendered, never upscaled.
  const auto local_to_device = SkMatrix::Concat(destination.getTotalMatrix(), detail::sk_matrix(tile.pattern_to_world));
  const double device = std::sqrt(std::abs(double(local_to_device.getScaleX()) * local_to_device.getScaleY() -
                                           double(local_to_device.getSkewX()) * local_to_device.getSkewY()));
  if (!std::isfinite(device) || device <= 0) return;
  const double scale = std::exp2(std::ceil(std::log2(std::max(device, 1.0 / 64.0))));
  const double pixels = (tile.settings.width * scale + 2 * kHalo) * (tile.settings.height * scale + 2 * kHalo);
  const auto inverse = core::inverse(tile.pattern_to_world);
  if (pixels > kMaxCellPixels && inverse) {
    // Deep zoom: few large copies are visible; draw them directly as vectors.
    SkRect clip;
    if (!destination.getLocalClipBounds(&clip)) return;
    const auto bounds = region.getBounds();
    if (!clip.intersect(bounds)) return;
    const auto area = core::transformed_bounds({clip.x(), clip.y(), clip.width(), clip.height()}, *inverse);
    const auto info = destination.imageInfo();
    destination.save();
    destination.clipPath(region, artwork_antialias());
    const auto to_world = detail::sk_matrix(tile.pattern_to_world), to_local = detail::sk_matrix(*inverse);
    (void)draw_copies(destination, tile, area, std::max(1, info.width()), std::max(1, info.height()), metrics,
        [&](SkCanvas& target, const SkMatrix& lattice) {
          target.concat(SkMatrix::Concat(SkMatrix::Concat(to_world, lattice), to_local));
        });
    destination.restore();
    return;
  }
  const auto cell = cell_image(destination, pattern, scale, metrics);
  const auto shader = lattice_shader(tile, cell, detail::sk_matrix(tile.pattern_to_world));
  if (!shader) return;
  SkPaint paint;
  paint.setAntiAlias(artwork_antialias());
  paint.setShader(shader);
  destination.drawPath(region, paint);
  ++metrics.draw_calls;
}

sk_sp<SkShader> pattern_material_shader(SkCanvas& canvas,
    const std::shared_ptr<const core::EvaluatedPatternTile>& tile, const core::FillMaterialIntent& material,
    const core::AffineTransform& item_world, SceneDrawMetrics& metrics) {
  if (!tile || tile->layers.empty() || tile->content_bounds.empty()) return nullptr;
  auto placement = SkMatrix::Translate(float(material.pattern_offset.x), float(material.pattern_offset.y));
  placement.preRotate(float(material.pattern_rotation));
  placement.preScale(float(material.pattern_scale), float(material.pattern_scale));
  // Canvas mapping anchors the tile in document space, independent of the object.
  if (material.pattern_mapping == core::PatternPaintMapping::canvas)
    if (const auto inverse = core::inverse(item_world)) placement = SkMatrix::Concat(detail::sk_matrix(*inverse), placement);
  const auto device = SkMatrix::Concat(canvas.getTotalMatrix(), placement);
  const double density = std::sqrt(std::abs(double(device.getScaleX()) * device.getScaleY() -
                                            double(device.getSkewX()) * device.getSkewY()));
  if (!std::isfinite(density) || density <= 0) return nullptr;
  // Paint keeps one bounded cell image; very deep zoom softens rather than allocating more.
  double scale = std::exp2(std::ceil(std::log2(std::max(density, 1.0 / 64.0))));
  while (scale > 1.0 / 64.0 &&
         (tile->settings.width * scale + 2 * kHalo) * (tile->settings.height * scale + 2 * kHalo) > kMaxCellPixels)
    scale *= 0.5;
  return lattice_shader(*tile, cell_image(canvas, tile, scale, metrics), placement);
}

}  // namespace vecto::renderer
