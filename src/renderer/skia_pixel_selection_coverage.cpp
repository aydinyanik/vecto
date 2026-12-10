#include "skia_pixel_selection_coverage.hpp"
#include "skia_render_caches.hpp"
#include "vecto/core/document_algorithms.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrRecordingContext.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace vecto::renderer {
namespace {
using core::PixelSelectionDisplay;

SkRuntimeEffect* coverage_effect() {
  // Coverage is the source's alpha, or for Quick Mask tiles the luminance of
  // its premultiplied color (white selects, black and transparency do not).
  static const auto effect = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader source; uniform int luminance; uniform int mode;
    half3 spectrum(half c) {
      return c < 0.25 ? mix(half3(0.0, 0.0, 1.0), half3(0.0, 1.0, 1.0), c * 4.0)
          : c < 0.5 ? mix(half3(0.0, 1.0, 1.0), half3(0.0, 1.0, 0.0), c * 4.0 - 1.0)
          : c < 0.75 ? mix(half3(0.0, 1.0, 0.0), half3(1.0, 1.0, 0.0), c * 4.0 - 2.0)
          : mix(half3(1.0, 1.0, 0.0), half3(1.0, 0.0, 0.0), c * 4.0 - 3.0);
    }
    half4 main(float2 p) {
      half4 s = source.eval(p);
      half c = clamp(luminance != 0 ? dot(s.rgb, half3(0.2126, 0.7152, 0.0722)) : s.a, 0.0, 1.0);
      if (mode == 1) return half4(0.0, 0.0, 0.0, c);
      if (mode == 2) return half4(c, c, c, 1.0);
      return half4(spectrum(c), 1.0);
    }
  )")).effect;
  return effect.get();
}

// Marching ants from the coverage itself: a pixel inside the selection whose
// neighbor one device pixel away (ux/uy, in mask pixels) lies outside is on the
// outline. Diagonal stripes in device space march as the phase advances. The
// cost is per screen pixel, whatever the outline's complexity.
SkRuntimeEffect* ants_effect() {
  static const auto effect = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader mask; uniform float2 ux; uniform float2 uy;
    uniform float3 device_x; uniform float3 device_y; uniform float phase; uniform float period;
    float inside(float2 q) { return mask.eval(q).a >= 0.5 ? 1.0 : 0.0; }
    half4 main(float2 p) {
      if (inside(p) == 0.0) return half4(0.0);
      float outside = 4.0 - inside(p + ux) - inside(p - ux) - inside(p + uy) - inside(p - uy);
      if (outside == 0.0) return half4(0.0);
      float2 device = float2(dot(device_x, float3(p, 1.0)), dot(device_y, float3(p, 1.0)));
      float stripe = mod(floor((device.x + device.y + phase) / period), 2.0);
      return half4(half3(stripe), 1.0);
    }
  )")).effect;
  return effect.get();
}

struct MaskImageCache {
  core::PixelMask mask;  // held, so a new mask never reuses its identity
  sk_sp<SkImage> image;
  int factor{1};         // mask pixels per image pixel
};

struct MaskImage final {
  sk_sp<SkImage> image;
  int factor{1};
};

struct TileImage {
  std::weak_ptr<const core::PaintTile> tile;
  sk_sp<SkImage> image;
};
using TileImageCache = std::unordered_map<const core::PaintTile*, TileImage>;

// The mask as an A8 image. It shares the mask's coverage (masks are immutable)
// unless it exceeds the GPU's texture size, which averages it down by `factor`.
MaskImage mask_image(const core::PixelMask& mask, int max_texture) {
  auto& cache = detail::render_caches().get<MaskImageCache>();
  if (cache.mask.identity() != mask.identity() || !cache.image) {
    const auto bounds = mask.bounds();
    const int longest = std::max(bounds.width, bounds.height);
    const int factor = max_texture > 0 && longest > max_texture ? (longest + max_texture - 1) / max_texture : 1;
    sk_sp<SkImage> image;
    if (factor == 1) {
      const SkPixmap pixels(SkImageInfo::MakeA8(bounds.width, bounds.height), mask.coverage().data(),
                            std::size_t(bounds.width));
      auto* held = new core::PixelMask(mask);
      image = SkImages::RasterFromPixmap(pixels, [](const void*, void* context) {
        delete static_cast<core::PixelMask*>(context);
      }, held);
    } else {
      const int width = (bounds.width + factor - 1) / factor, height = (bounds.height + factor - 1) / factor;
      std::vector<std::uint8_t> averaged(std::size_t(width) * std::size_t(height));
      const auto coverage = mask.coverage();
      for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
          unsigned sum = 0, count = 0;
          for (int sy = y * factor; sy < std::min(bounds.height, (y + 1) * factor); ++sy) {
            for (int sx = x * factor; sx < std::min(bounds.width, (x + 1) * factor); ++sx) {
              sum += coverage[std::size_t(sy) * std::size_t(bounds.width) + std::size_t(sx)];
              ++count;
            }
          }
          averaged[std::size_t(y) * std::size_t(width) + std::size_t(x)] = std::uint8_t(sum / std::max(1U, count));
        }
      }
      image = SkImages::RasterFromPixmapCopy(SkPixmap(SkImageInfo::MakeA8(width, height), averaged.data(), std::size_t(width)));
    }
    cache = {mask, std::move(image), factor};
  }
  return {cache.image, cache.factor};
}

int max_texture_size(const SkCanvas& canvas) {
  auto* context = canvas.recordingContext();
  return context ? context->maxTextureSize() : 0;
}

core::AffineTransform world_to_physical_of(const core::CanvasProjection& projection) {
  const auto origin = projection.world_to_physical({0, 0}), x = projection.world_to_physical({1, 0}),
             y = projection.world_to_physical({0, 1});
  return {x.x - origin.x, x.y - origin.y, y.x - origin.x, y.y - origin.y, origin.x, origin.y};
}

// Straight 8-bit tiles, sampled without color conversion as their encoded values.
sk_sp<SkImage> tile_image(TileImageCache& previous, TileImageCache& next, const std::shared_ptr<const core::PaintTile>& tile) {
  auto& slot = next[tile.get()];
  if (const auto found = previous.find(tile.get()); found != previous.end() && found->second.tile.lock() == tile)
    slot = std::move(found->second);
  if (slot.image) return slot.image;
  slot = {tile, {}};
  if (tile->format() != core::PaintPixelFormat::rgba8) return {};
  const auto info = SkImageInfo::Make(core::kPaintTileSize, core::kPaintTileSize, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType);
  slot.image = SkImages::RasterFromPixmapCopy(SkPixmap(info, tile->bytes().data(), std::size_t(core::kPaintTileSize) * 4));
  return slot.image;
}
}  // namespace

void draw_pixel_selection_coverage(SkCanvas& canvas, const core::CanvasProjection& projection,
                                   const CanvasOverlay& overlay) {
  const auto display = overlay.pixel_selection_display;
  if (display == PixelSelectionDisplay::marching_ants) return;
  auto* effect = coverage_effect();
  if (!effect) return;
  const auto to_physical = core::compose(world_to_physical_of(projection), overlay.pixel_selection_to_world);
  const int mode = display == PixelSelectionDisplay::overlay ? 1 : display == PixelSelectionDisplay::greyscale ? 2 : 3;
  // Magnified pixels stay crisp, like the layer's own pixels.
  const bool magnified = std::sqrt(std::abs(to_physical.a * to_physical.d - to_physical.b * to_physical.c)) >= 1.0;
  const SkSamplingOptions sampling(magnified ? SkFilterMode::kNearest : SkFilterMode::kLinear);

  const auto draw = [&](const sk_sp<SkImage>& image, int left, int top, bool luminance, int factor = 1) {
    if (!image) return;
    SkRuntimeShaderBuilder builder(sk_ref_sp(effect));
    builder.child("source") = image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, sampling);
    builder.uniform("luminance") = luminance ? 1 : 0;
    builder.uniform("mode") = mode;
    SkPaint paint;
    paint.setShader(builder.makeShader());
    // Overlay erases its tint where pixels are selected.
    paint.setBlendMode(mode == 1 ? SkBlendMode::kDstOut : SkBlendMode::kSrcOver);
    const auto& m = to_physical;
    canvas.save();
    canvas.concat(SkMatrix::MakeAll(float(m.a), float(m.c), float(m.tx), float(m.b), float(m.d), float(m.ty), 0, 0, 1));
    canvas.translate(float(left), float(top));
    canvas.scale(float(factor), float(factor));
    canvas.drawRect(SkRect::MakeWH(float(image->width()), float(image->height())), paint);
    canvas.restore();
  };

  if (mode == 1) canvas.saveLayer(nullptr, nullptr);
  SkPaint base;
  base.setColor4f(mode == 1 ? SkColor4f{1, 0, 0, .5F} : mode == 2 ? SkColor4f{0, 0, 0, 1} : SkColor4f{0, 0, 1, 1}, nullptr);
  canvas.drawPaint(base);
  if (overlay.pixel_selection_tiles) {
    // Only the tiles shown now stay cached; a repainted tile is a new tile.
    auto& cache = detail::render_caches().get<TileImageCache>();
    TileImageCache next;
    for (const auto& [key, tile] : *overlay.pixel_selection_tiles)
      if (tile) draw(tile_image(cache, next, tile), key.x * core::kPaintTileSize, key.y * core::kPaintTileSize, true);
    cache = std::move(next);
  } else if (!overlay.pixel_selection_mask.empty()) {
    const auto bounds = overlay.pixel_selection_mask.bounds();
    const auto image = mask_image(overlay.pixel_selection_mask, max_texture_size(canvas));
    draw(image.image, bounds.x, bounds.y, false, image.factor);
  }
  if (mode == 1) canvas.restore();
}

void draw_pixel_selection_ants(SkCanvas& canvas, const core::CanvasProjection& projection, const CanvasOverlay& overlay,
                               double device_scale) {
  const auto& mask = overlay.pixel_selection_outline;
  auto* effect = ants_effect();
  if (mask.empty() || !effect) return;
  const auto image = mask_image(mask, max_texture_size(canvas));
  if (!image.image) return;
  const auto bounds = mask.bounds();
  // Image pixels to device pixels.
  auto m = core::compose(world_to_physical_of(projection), overlay.pixel_selection_to_world);
  m = core::compose(m, core::AffineTransform{double(image.factor), 0, 0, double(image.factor), double(bounds.x), double(bounds.y)});
  const auto inverse = core::inverse(m);
  if (!inverse) return;
  // One device pixel (two on a 2x display) in image pixels.
  const double step = std::max(1.0, std::round(device_scale));
  SkRuntimeShaderBuilder builder(sk_ref_sp(effect));
  builder.child("mask") = image.image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
                                                  SkSamplingOptions(SkFilterMode::kNearest));
  builder.uniform("ux") = SkV2{float(inverse->a * step), float(inverse->b * step)};
  builder.uniform("uy") = SkV2{float(inverse->c * step), float(inverse->d * step)};
  builder.uniform("device_x") = SkV3{float(m.a), float(m.c), float(m.tx)};
  builder.uniform("device_y") = SkV3{float(m.b), float(m.d), float(m.ty)};
  builder.uniform("phase") = overlay.pixel_selection_dash_phase * float(device_scale);
  builder.uniform("period") = float(4 * device_scale);
  SkPaint paint;
  paint.setShader(builder.makeShader());
  canvas.save();
  canvas.concat(SkMatrix::MakeAll(float(m.a), float(m.c), float(m.tx), float(m.b), float(m.d), float(m.ty), 0, 0, 1));
  canvas.drawRect(SkRect::MakeWH(float(image.image->width()), float(image.image->height())), paint);
  canvas.restore();
}
}  // namespace vecto::renderer
