#include "skia_vignette.hpp"
#include "skia_bevel_distance.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathEffect.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkCornerPathEffect.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {
namespace {
constexpr const char* kVignette = R"(
  uniform shader image; uniform shader seeds; uniform shader mask;
  uniform shader radius; uniform shader offset; uniform shader bias; uniform shader innerRadius;
  uniform float2 origin; uniform float2 maskOrigin;
  uniform float scale; uniform float maskScale; uniform float gridScale;
  uniform float2 contourCenter; uniform float contourExtent;
  uniform float4 color; uniform int direction; uniform int invert;
  float distanceAt(float2 q) {
    float4 seed = seeds.eval(q * gridScale);
    if (seed.a <= 0) return 1e10;
    float2 edge = (seed.rg * 512 + float2(seed.b, (seed.a - .5) * 2)) * 8 / gridScale;
    float d = length(q - edge) / maskScale;
    return mask.eval(q).a >= .5 ? -d : d;
  }
  half4 main(float2 p) {
    float4 source = image.eval(p);
    float w = lightWeight(source);
    if (w <= 0) return half4(source);
    float2 q = (p / scale + origin - maskOrigin) * maskScale;
    float d = distanceAt(q);
    float r = max(float(radius.eval(p).r), 0);
    float o = float(offset.eval(p).r);
    // Normalize the interior using both distance from the center and distance
    // to the contour. Unlike an edge band this distributes shading through the
    // whole shape. The Gaussian tail never clamps to opaque color at its edge.
    float radial = length(p / scale + origin - contourCenter);
    float extent = max(radial - d, contourExtent * .1);
    float spread = max(extent * .5 + r, .0001);
    float start = direction == 0 ? 0 : direction == 1 ? extent : extent * .5;
    float position = max(0, extent + d - start + (direction == 0 ? o : -o));
    float inner = clamp(float(innerRadius.eval(p).r), 0, 1);
    // Keep the contour endpoint fixed while allocating a truly clear interior.
    // The Gaussian begins with zero slope at the finite inner boundary.
    float positionAfterInner = max(0, position - inner * extent) / max(1 - inner, .0001);
    float z = positionAfterInner / spread;
    float b = clamp(float(bias.eval(p).r), -1, 1);
    // Shape distance, not opacity: outward bias clears the interior while
    // steepening the tail beyond z=1, allowing genuinely black corners.
    // Inward bias widens the Gaussian without introducing a center cusp.
    float exponent = 2 * exp2(max(b, 0) * 4);
    float gain = exp2(max(-b, 0) * 5);
    float t = inner >= 1 ? 0 : 1 - exp(-.5 * gain * pow(z, exponent));
    if (invert != 0) t = 1 - t;
    return half4(mix(source.rgb, color.rgb * w, t * color.a), source.a);
  }
)";
}
sk_sp<SkShader> vignette_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!input || scale <= 0) return {};
  const auto passthrough = [&] { return input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{}); };
  if (!effect.vignette_contour || effect.vignette_contour->elements.empty()) return passthrough();
  static const auto runtime = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + kVignette).c_str()));
    if (!result.effect) std::fprintf(stderr, "Vignette shader: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  if (!runtime) return {};
  // Include the complete external contour, even when its edge is outside the
  // input. Downsample the mask to a fixed budget; never read its pixels back.
  const auto region = core::united(bounds, effect.vignette_contour->bounds);
  if (region.empty()) return passthrough();
  const double mask_scale = std::min({scale, 1020.0 / std::max(region.width, region.height),
      std::sqrt(1020.0 * 1020.0 / (region.width * region.height))});
  const double pad = 2 / mask_scale;
  const core::Rect mask_bounds{region.x - pad, region.y - pad, region.width + 2 * pad, region.height + 2 * pad};
  const int width = std::max(1, int(std::ceil(mask_bounds.width * mask_scale)));
  const int height = std::max(1, int(std::ceil(mask_bounds.height * mask_scale)));
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) return {};
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, std::size_t(width) * std::size_t(height) *working_surface_bytes_per_pixel());
  auto* canvas = surface->getCanvas(); canvas->clear(SK_ColorTRANSPARENT);
  canvas->scale(float(mask_scale), float(mask_scale)); canvas->translate(float(-mask_bounds.x), float(-mask_bounds.y));
  SkPaint paint; paint.setColor(SK_ColorWHITE); paint.setAntiAlias(artwork_antialias());
  if (effect.vignette.roundness > 0) paint.setPathEffect(SkCornerPathEffect::Make(float(effect.vignette.roundness)));
  canvas->drawPath(sk_path(*effect.vignette_contour), paint); ++metrics.draw_calls;
  const auto mask = surface->makeImageSnapshot();
  const auto distance = bevel_distance_image(target, mask, true, metrics);
  if (!distance.image) return {};
  const auto color = working_color(effect.vignette.color);
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("image") = passthrough();
  builder.child("mask") = mask->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("seeds") = distance.image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  builder.child("innerRadius") = effect_parameter(effect, "vignette.inner_radius", effect.vignette.inner_radius, bounds, scale);
  builder.child("radius") = effect_parameter(effect, "vignette.radius", effect.vignette.radius, bounds, scale);
  builder.child("offset") = effect_parameter(effect, "vignette.offset", effect.vignette.offset, bounds, scale);
  builder.child("bias") = effect_parameter(effect, "vignette.bias", effect.vignette.bias, bounds, scale);
  builder.uniform("origin") = SkV2{float(bounds.x), float(bounds.y)};
  builder.uniform("maskOrigin") = SkV2{float(mask_bounds.x), float(mask_bounds.y)};
  builder.uniform("scale") = float(scale); builder.uniform("maskScale") = float(mask_scale);
  builder.uniform("gridScale") = distance.scale;
  const auto contour_bounds = effect.vignette_contour->bounds;
  builder.uniform("contourCenter") = SkV2{float(contour_bounds.x + contour_bounds.width * .5),
      float(contour_bounds.y + contour_bounds.height * .5)};
  builder.uniform("contourExtent") = float(std::max(.0001, std::min(contour_bounds.width, contour_bounds.height) * .5));
  builder.uniform("color") = SkV4{color.fR, color.fG, color.fB, color.fA};
  builder.uniform("direction") = int(effect.vignette.direction); builder.uniform("invert") = int(effect.vignette.invert);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
