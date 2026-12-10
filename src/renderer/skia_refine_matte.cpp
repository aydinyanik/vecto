#include "skia_refine_matte.hpp"
#include "skia_matte_solver.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace vecto::renderer::detail {
namespace {
// The shared Field-driven blur pyramid sizes a per-pixel Edge Band.
#include "skia_effect_blur_sampling.inc"
using namespace matte;
bool mapped(const core::EvaluatedEffect& effect, std::string_view property) {
  return std::ranges::any_of(effect.parameter_maps, [property](const auto& map) { return map.property == property; });
}
double support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  for (const auto& map : effect.parameter_maps) if (map.property == property) return map.support;
  return base;
}
constexpr auto coverage_source = R"(
  uniform shader hint; uniform int field; uniform int luminance; uniform int invert;
  half4 main(float2 p) {
    float4 s = float4(hint.eval(p));
    float coverage=clamp(field != 0 ? s.r : luminance != 0 ? dot(s.rgb,float3(.2126,.7152,.0722)) : s.a,0.0,1.0);
    return half4(invert!=0 ? 1.0-coverage : coverage);
  }
)";
constexpr auto band_source = R"(
  uniform shader sigma; uniform int taps;
  half4 main(float2 p) { return variable_gaussian(p, max(0.0, sigma.eval(p).r), taps); }
)";
// Trimap flags (r: foreground, g: background). Rough Outline (mode 0) keeps
// only pixels beyond half the Edge Band from the blurred outline: Keep's, or in
// segmented Scribbles (mode 2) the segmentation's, which also leaves the pixels
// it marks uncertain (about 0.5) unknown and keeps Keep strokes foreground.
// Unsegmented Scribbles (mode 1) know only the strokes. Remove and fully
// transparent input always win.
constexpr auto trimap_source = R"(
  uniform shader inputImage; uniform shader keep; uniform shader keepBlur; uniform shader remove;
  uniform shader outline; uniform int mode;
  half4 main(float2 p) {
    float fg = 0.0, bg = 0.0;
    if (mode == 1) {
      fg = keep.eval(p).a >= 0.5 ? 1.0 : 0.0;
    } else {
      float k = keepBlur.eval(p).a;
      fg = k >= 0.98 ? 1.0 : 0.0; bg = k <= 0.02 ? 1.0 : 0.0;
      if (mode == 2) {
        float s = outline.eval(p).a;
        if (s > 0.02 && s < 0.98) { fg = 0.0; bg = 0.0; }
        if (keep.eval(p).a >= 0.5) { fg = 1.0; bg = 0.0; }
      }
    }
    if (remove.eval(p).a >= 0.5 || inputImage.eval(p).a <= 0.001) { fg = 0.0; bg = 1.0; }
    return half4(half(fg), half(bg), 0, 1);
  }
)";
// Final alpha is the solved matte times the incoming coverage. Decontaminate
// replaces the observed edge color I with I - (1 - alpha) B, the premultiplied
// foreground the compositing equation leaves once the background is removed.
constexpr auto composite_source = R"(
  uniform shader inputImage; uniform shader solved; uniform shader trimap; uniform shader background;
  uniform shader decontaminate; uniform int view; uniform int unmix;
  half4 main(float2 p) {
    float4 o = float4(inputImage.eval(p));
    if (view == 2) {
      half2 t = trimap.eval(p).rg;
      half v = t.r > 0.5 && t.g < 0.5 ? 1.0 : t.g > 0.5 && t.r < 0.5 ? 0.0 : 0.214;
      return half4(v, v, v, 1);
    }
    float m = clamp(float(solved.eval(p).a), 0.0, 1.0);
    if (view == 1) { float a = m * o.a; return half4(half(a), half(a), half(a), 1); }
    if (o.a <= 0.00001) return half4(0);
    float3 c = max(o.rgb / o.a, float3(0));
    float3 rgb = c * m;
    if (unmix != 0) {
      float4 b = float4(background.eval(p));
      if (b.a > 0.000001) {
        float3 unmixed = clamp(c - (1.0 - m) * b.rgb / b.a, float3(0), float3(m * max(1.0, max(c.r, max(c.g, c.b)))));
        rgb = mix(rgb, unmixed, clamp(decontaminate.eval(p).r, 0.0, 1.0));
      }
    }
    return half4(half3(rgb * o.a), half(m * o.a));
  }
)";
// Blurring the outline by sigma = band / 4.11 places the 2% and 98% levels
// half an Edge Band outside and inside it.
sk_sp<SkImage> band_blur(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    core::EvaluationQuality quality, const sk_sp<SkImage>& keep, SceneDrawMetrics& metrics) {
  constexpr double kSigmaPerBand = 1.0 / 4.108;
  const auto& settings = effect.refine_matte;
  if (!mapped(effect, "refine_matte.edge_band")) {
    const double sigma = settings.edge_band * scale * kSigmaPerBand;
    if (sigma < 0.05) return keep;
    auto surface = target.makeSurface(working_surface_info(keep->width(), keep->height()));
    if (!surface) { ++metrics.effect_surface_failures; return nullptr; }
    ++metrics.effect_surface_allocations;
    const float s = float(std::min(sigma, 1.0e5));
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setImageFilter(SkImageFilters::Blur(s, s, SkTileMode::kClamp, nullptr));
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    surface->getCanvas()->drawImage(keep, 0, 0, SkSamplingOptions{}, &paint); ++metrics.draw_calls;
    return surface->makeImageSnapshot();
  }
  static const auto runtime = compile(field_blur_sampling_source() + band_source);
  const int taps = quality == core::EvaluationQuality::interactive ? 8 : quality == core::EvaluationQuality::preview ? 12 : 16;
  const double maximum = support(effect, "refine_matte.edge_band", settings.edge_band) * scale * kSigmaPerBand;
  const auto pyramid = field_blur_pyramid(target, keep, maximum, taps, metrics);
  auto sigma = effect_parameter(effect, "refine_matte.edge_band", settings.edge_band, bounds, scale, scale * kSigmaPerBand);
  if (!runtime || !pyramid || !sigma) return nullptr;
  SkRuntimeShaderBuilder builder(runtime);
  pyramid->bind(builder);
  builder.child("sigma") = std::move(sigma); builder.uniform("taps") = taps;
  return render(target, keep->width(), keep->height(), builder.makeShader(), metrics);
}
} // namespace

sk_sp<SkImage> refine_matte_hint_coverage(SkSurface& target, const core::EvaluatedEffect& effect, std::string_view map,
    const std::shared_ptr<const core::EvaluatedScene>& scene, core::Rect bounds, double scale,
    const core::AffineTransform& owner_world, int width, int height, SceneDrawMetrics& metrics) {
  static const auto runtime = compile(coverage_source);
  if (!runtime) return nullptr;
  sk_sp<SkShader> source;
  const bool field = mapped(effect, map);
  if (field) {
    source = effect_parameter(effect, map, 0, bounds, scale);
  } else if (scene) {
    const auto world_to_owner = core::inverse(owner_world);
    if (!world_to_owner) return nullptr;
    auto plane = target.makeSurface(working_surface_info(width, height));
    if (!plane) { ++metrics.effect_surface_failures; return nullptr; }
    ++metrics.effect_surface_allocations;
    auto& canvas = *plane->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
    canvas.scale(float(scale), float(scale));
    canvas.translate(float(-bounds.x), float(-bounds.y)); canvas.concat(sk_matrix(*world_to_owner));
    core::CanvasProjection projection; projection.scale = 1; projection.device_scale = 1;
    const auto drawn = draw_evaluated_scene(canvas, *scene, width, height, {}, width, height, 1,
        nullptr, nullptr, nullptr, false, &projection);
    metrics.gpu_readbacks += drawn.gpu_readbacks;
    accumulate_quality_failures(metrics, drawn);
    metrics.effect_surface_allocations += drawn.effect_surface_allocations; metrics.effect_stages += drawn.effect_stages;
    metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, drawn.largest_effect_surface_bytes);
    source = texels(plane->makeImageSnapshot());
  }
  if (!source) return nullptr;
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("hint") = std::move(source); builder.uniform("field") = field ? 1 : 0;
  const bool keep = map == core::kRefineMatteKeepMap;
  builder.uniform("luminance") = int(keep ? effect.refine_matte.keep_luminance : effect.refine_matte.remove_luminance);
  builder.uniform("invert") = int(keep ? effect.refine_matte.invert_keep : effect.refine_matte.invert_remove);
  return render(target, width, height, builder.makeShader(), metrics);
}
sk_sp<SkShader> refine_matte_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    core::EvaluationQuality quality, const core::AffineTransform& owner_world, const sk_sp<SkImage>& input,
    SceneDrawMetrics& metrics) {
  if (!input || scale <= 0) return nullptr;
  const auto passthrough = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  const bool has_keep = effect.refine_matte_keep_scene || mapped(effect, core::kRefineMatteKeepMap);
  if (!has_keep) return passthrough;  // Evaluation reports the missing Keep hint.
  static const auto trimap_runtime = compile(trimap_source);
  static const auto composite_runtime = compile(composite_source);
  if (!trimap_runtime || !composite_runtime) return nullptr;
  const auto& settings = effect.refine_matte;
  const int width = input->width(), height = input->height();
  const auto keep = refine_matte_hint_coverage(target, effect, core::kRefineMatteKeepMap, effect.refine_matte_keep_scene, bounds, scale,
      owner_world, width, height, metrics);
  if (!keep) return nullptr;
  const bool removing = effect.refine_matte_remove_scene || mapped(effect, core::kRefineMatteRemoveMap);
  const auto remove = removing ? refine_matte_hint_coverage(target, effect, core::kRefineMatteRemoveMap, effect.refine_matte_remove_scene,
      bounds, scale, owner_world, width, height, metrics) : nullptr;
  if (removing && !remove) return nullptr;
  const bool scribbles = settings.hints == core::RefineMatteHints::scribbles;
  const bool segmented = scribbles && mapped(effect, core::kRefineMatteSegmentationMap);
  const auto outline = segmented ? refine_matte_hint_coverage(target, effect, core::kRefineMatteSegmentationMap, nullptr,
      bounds, scale, owner_world, width, height, metrics) : keep;
  if (!outline) return nullptr;
  const auto keep_blur = scribbles && !segmented ? keep : band_blur(target, effect, bounds, scale, quality, outline, metrics);
  if (!keep_blur) return nullptr;
  SkRuntimeShaderBuilder trimap(trimap_runtime);
  trimap.child("inputImage") = texels(input); trimap.child("keep") = texels(keep); trimap.child("keepBlur") = texels(keep_blur);
  trimap.child("remove") = remove ? texels(remove) : SkShaders::Color(SK_ColorTRANSPARENT);
  trimap.child("outline") = texels(outline);
  trimap.uniform("mode") = segmented ? 2 : scribbles ? 1 : 0;
  auto levels = pyramid(target, input, render(target, width, height, trimap.makeShader(), metrics), metrics);
  if (levels.empty()) return nullptr;

  const auto smoothness = effect_parameter(effect, "refine_matte.smoothness", settings.smoothness, bounds, scale);
  if (!smoothness) return nullptr;
  const auto solved = solve(target, levels, smoothness, iterations(quality), metrics);
  if (!solved) return nullptr;

  const bool unmix = settings.view == core::RefineMatteView::final &&
      (settings.decontaminate > 0 || mapped(effect, "refine_matte.decontaminate"));
  const auto background = unmix ? background_estimate(target, levels, input, solved, metrics) : nullptr;
  if (unmix && !background) return nullptr;
  auto decontaminate = effect_parameter(effect, "refine_matte.decontaminate", settings.decontaminate, bounds, scale);
  if (!decontaminate) return nullptr;
  SkRuntimeShaderBuilder composite(composite_runtime);
  composite.child("inputImage") = passthrough; composite.child("solved") = texels(solved);
  composite.child("trimap") = texels(levels[0].trimap);
  composite.child("background") = background ? texels(background) : SkShaders::Color(SK_ColorTRANSPARENT);
  composite.child("decontaminate") = std::move(decontaminate);
  composite.uniform("view") = int(settings.view); composite.uniform("unmix") = unmix ? 1 : 0;
  return composite.makeShader();
}
} // namespace vecto::renderer::detail
