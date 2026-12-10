#include "skia_lens_aperture.hpp"

#include "skia_adapter_conversions.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {

// Aperture RGB is optical energy: transparent and opaque black both contribute
// zero. All capture, cell integration and normalization stay on the GPU.
struct LensApertureCacheEntry final {
  std::weak_ptr<const core::EvaluatedScene> scene;
  core::Point origin;
  double frame{}, rim{}, rim_width{};
  int taps{}, edge{};
  std::uintptr_t backend{};
  LensAperture images;
};
struct LensApertureCache : std::vector<LensApertureCacheEntry> {};
auto& lens_aperture_cache() { return render_caches().get<LensApertureCache>(); }

sk_sp<SkRuntimeEffect> compile_aperture_runtime(const char* source) {
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!compiled.effect) std::fprintf(stderr, "Lens aperture shader: %s\n", compiled.errorText.c_str());
  return std::move(compiled.effect);
}

sk_sp<SkImage> lens_reduce(SkSurface& factory, const sk_sp<SkImage>& image, SceneDrawMetrics& metrics) {
  const int edge = image->width() / 2;
  auto surface = factory.makeSurface(working_info(edge, edge));
  if (!surface) return {};
  ++metrics.effect_surface_allocations;
  // At half scale each destination center is precisely between four source
  // centers. Linear sampling is an exact 2x2 area mean, including empty cells.
  SkMatrix matrix;
  matrix.setScale(.5f, .5f);
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
                                       SkSamplingOptions(SkFilterMode::kLinear), &matrix));
  if (!paint.getShader()) return {};
  surface->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}

}  // namespace

std::optional<LensAperture> lens_aperture(SkSurface& factory, const core::EvaluatedEffect& effect, int taps,
                                          core::EvaluationQuality quality, SceneDrawMetrics& metrics,
                                          const sk_sp<SkImage>& wired) {
  const int edge = quality == core::EvaluationQuality::final ? 512 : 256;
  const auto backend = backend_identity(*factory.getCanvas());
  auto& cache = lens_aperture_cache();
  std::erase_if(cache, [](const auto& entry) { return entry.scene.expired(); });
  if (effect.lens_scene)
    for (const auto& entry : cache)
      if (entry.scene.lock() == effect.lens_scene && entry.origin == effect.lens_origin &&
          entry.frame == effect.lens.frame_size && entry.rim == effect.lens.rim &&
          entry.rim_width == effect.lens.rim_width && entry.taps == taps && entry.edge == edge &&
          entry.backend == backend)
        return entry.images;
  auto surface = factory.makeSurface(working_info(edge, edge));
  if (!surface) return {};
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes =
      std::max(metrics.largest_effect_surface_bytes, std::uint64_t(edge) * edge * sizeof(std::uint16_t) * 4);
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  bool complete = true;
  if (wired) {
    // Fitted into the aperture square, centered, aspect kept.
    const float fit = float(edge) / float(std::max(wired->width(), wired->height()));
    const float w = wired->width() * fit, h = wired->height() * fit;
    canvas.drawImageRect(wired, SkRect::MakeXYWH((edge - w) * .5f, (edge - h) * .5f, w, h),
                         SkSamplingOptions(SkFilterMode::kLinear));
    ++metrics.draw_calls;
  } else if (effect.lens_scene) {
    SkAutoCanvasRestore restore(&canvas, true);
    const double scale = edge / effect.lens.frame_size;
    canvas.translate(edge * .5f, edge * .5f);
    canvas.scale(float(scale), float(scale));
    canvas.translate(float(-effect.lens_origin.x), float(-effect.lens_origin.y));
    core::CanvasProjection projection;
    projection.scale = 1;
    projection.device_scale = 1;
    const auto captured = draw_evaluated_scene(canvas, *effect.lens_scene, edge, edge, {}, edge, edge, 1, nullptr,
                                               nullptr, nullptr, false, &projection);
    metrics.gpu_readbacks += captured.gpu_readbacks;
    accumulate_quality_failures(metrics, captured);
    complete = !has_transient_failures(captured);
    metrics.effect_surface_allocations += captured.effect_surface_allocations;
    metrics.effect_stages += captured.effect_stages;
    metrics.draw_calls += captured.draw_calls;
    metrics.largest_effect_surface_bytes =
        std::max(metrics.largest_effect_surface_bytes, captured.largest_effect_surface_bytes);
  } else {
    SkPaint white;
    white.setColor(SK_ColorWHITE);
    white.setAntiAlias(artwork_antialias());
    canvas.drawCircle(edge * .5f, edge * .5f, edge * .375f, white);
    ++metrics.draw_calls;
  }
  auto image = surface->makeImageSnapshot();
  if (!image) return {};
  // Clamp negative artwork light before averaging, never after the mean. Use
  // float accumulation later; native F16 captures preserve extended highlights.
  static const auto positive = compile_aperture_runtime(R"(
    uniform shader artwork;
    uniform float rim;
    uniform float rimWidth;
    float3 light(float2 p) { return max(float3(artwork.eval(p).rgb),float3(0)); }
    half4 main(float2 p) {
      float3 value = light(p);
      if (rim <= 0.0) return half4(value,1);
      // Inner contour of the actual RGB aperture, including holes and live CA.
      // Work at capture resolution BEFORE area integration preserves thin rims.
      float3 interior = value;
      interior = min(interior, light(p + float2(rimWidth,0)));
      interior = min(interior, light(p - float2(rimWidth,0)));
      interior = min(interior, light(p + float2(0,rimWidth)));
      interior = min(interior, light(p - float2(0,rimWidth)));
      float d = rimWidth * .70710678;
      interior = min(interior, light(p + float2(d,d)));
      interior = min(interior, light(p - float2(d,d)));
      interior = min(interior, light(p + float2(d,-d)));
      interior = min(interior, light(p + float2(-d,d)));
      return half4(max(value - min(rim,1.0) * interior,float3(0)),1);
    }
  )");
  if (!positive) return {};
  SkRuntimeEffectBuilder positive_builder(positive);
  positive_builder.child("artwork") = image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
                                                           SkSamplingOptions(SkFilterMode::kLinear));
  positive_builder.uniform("rim") = float(effect.lens.rim);
  // Above one, concentrate the same light into a thinner contour. Fractional
  // capture-texel offsets remain meaningful; never subtract negative energy.
  positive_builder.uniform("rimWidth") =
      float(edge * .01 * effect.lens.rim_width / std::max(1., effect.lens.rim));
  SkPaint energy;
  energy.setShader(positive_builder.makeShader());
  energy.setBlendMode(SkBlendMode::kSrc);
  if (!energy.getShader()) return {};
  canvas.drawPaint(energy);
  ++metrics.draw_calls;
  image = surface->makeImageSnapshot();
  LensAperture result;
  while (image && image->width() > 1) {
    if (image->width() == taps) result.weights = image;
    result.levels.push_back(image);
    image = lens_reduce(factory, image, metrics);
  }
  result.mean = image;
  if (!result.weights || !result.mean) return {};
  // Only integrated kernels survive capture: <=64x64 for blur, 128x128 for
  // the inspector preview. Eight entries remain below 1.1 MiB of F16 storage.
  if (!wired && effect.lens_scene && complete) {
    if (cache.size() >= 8) cache.erase(cache.begin());
    cache.push_back({effect.lens_scene, effect.lens_origin, effect.lens.frame_size, effect.lens.rim,
                     effect.lens.rim_width, taps, edge, backend, result});
  }
  return result;
}

void clear_lens_aperture_cache() noexcept {
  lens_aperture_cache().clear();
}

}  // namespace vecto::renderer::detail
