#include "skia_stroke_fx.hpp"
#include "skia_bevel_distance.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_pattern_draw.hpp"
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
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>

// Stroke FX works in two resolutions. A bounded "work" raster holds the input's
// silhouette (coverage relative to the local alpha plateau, so semi-transparent
// fills keep their outline) and a GPU jump flood of its subpixel edge, limited to
// the largest stroke size. The final pass runs at the stage resolution: it reads
// the signed edge distance, the per-pixel Size and the fill's Field-driven
// parameters, and returns the premultiplied stroke layer.
namespace vecto::renderer::detail {
namespace {
constexpr std::string_view kMaskSource = R"(
  uniform shader image; uniform float invScale;
  float alphaAt(float2 f) { return float(image.eval(f).a); }
  half4 main(float2 p) {
    float2 f = p * invScale;
    float step = max(invScale, 1);
    float a = alphaAt(f), peak = a;
    // The peak looks two steps out, so a faint antialiased tip is measured
    // against the solid body behind it rather than against itself.
    for (int ring = 1; ring <= 2; ++ring)
      for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) peak = max(peak, alphaAt(f + float2(x, y) * (step * float(ring))));
    float m = clamp(a / max(peak, .1), 0, 1);
    return half4(clamp((m - .5) * 2 + .5, 0, 1));
  }
)";

constexpr std::string_view kStrokeSource = R"(
  uniform shader seeds; uniform shader mask; uniform shader size;
  uniform shader gradientAngle; uniform shader gradientScale;
  uniform shader patternAngle; uniform shader patternScale;
  uniform shader ramp; uniform shader pattern;
  uniform float workScale; uniform float underlap; uniform float rasterScale;
  uniform int position; uniform int fill; uniform int style; uniform int reverse;
  uniform float4 color; uniform float2 origin; uniform float4 frame;

  float2 seedPos(float4 s) { return (s.rg * 512 + float2(s.b, (s.a - .5) * 2)) * 8; }

  // Ramp coordinate of the artwork-anchored gradient styles.
  float gradientT(float2 local, float2 p) {
    float2 center = frame.xy + frame.zw * .5;
    float angle = radians(gradientAngle.eval(p).r);
    float scale = max(gradientScale.eval(p).r, 1) / 100;
    float2 direction = float2(cos(angle), sin(angle));
    float2 v = local - center;
    float along = dot(v, direction);
    float across = dot(v, float2(-direction.y, direction.x));
    float halfLength = max(.5 * (abs(frame.z * direction.x) + abs(frame.w * direction.y)), .001) * scale;
    float radius = max(.5 * max(frame.z, frame.w), .001) * scale;
    if (style == 0) return along / (2 * halfLength) + .5;
    if (style == 1) return length(v) / radius;
    if (style == 2) return fract(atan(across, along) / 6.28318530718 + 1);
    if (style == 3) return abs(along) / halfLength;
    return (abs(along) + abs(across)) / radius;
  }

  half4 main(float2 p) {
    float stroke = max(size.eval(p).r, 0);
    if (stroke <= 0) return half4(0);
    float2 q = p * workScale;
    float4 seed = seeds.eval(q);
    float distance = seed.a > 0 ? length(seedPos(seed) - q) / workScale : 1e9;
    float signedDistance = mask.eval(q).a >= .5 ? -distance : distance;
    // The visible band; an Outside band also reaches under the input's own
    // antialiased edge, where the input drawn over it hides it.
    float low = position == 0 ? 0 : position == 1 ? -stroke : -stroke * .5;
    float high = low + stroke;
    float reach = position == 0 ? -underlap : low;
    float coverage = clamp(signedDistance - reach + .5, 0, 1) * clamp(high - signedDistance + .5, 0, 1) *
        clamp(stroke, 0, 1);
    if (coverage <= 0) return half4(0);

    float4 paint = color;
    float2 local = origin + p / rasterScale;
    if (fill == 1) {
      float t = style == 5 ? (signedDistance - low) / max(stroke, .001) : gradientT(local, p);
      t = clamp(reverse != 0 ? 1 - t : t, 0, 1);
      paint = float4(ramp.eval(float2(.5 + t * 1023, .5)));
    } else if (fill == 2) {
      float2 center = frame.xy + frame.zw * .5;
      float angle = -radians(patternAngle.eval(p).r);
      float scale = max(patternScale.eval(p).r, 1) / 100;
      float2 v = local - center;
      float2 u = float2(cos(angle) * v.x - sin(angle) * v.y, sin(angle) * v.x + cos(angle) * v.y) / scale + center;
      paint = float4(pattern.eval((u - origin) * rasterScale));
    }
    return half4(paint * coverage);
  }
)";

sk_sp<SkRuntimeEffect> compile(std::string_view source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.data(), source.size()));
  if (!result.effect) std::fprintf(stderr, "Stroke FX: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}

double support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  for (const auto& map : effect.parameter_maps)
    if (map.property == property) return std::max(map.support, 0.0);
  return std::max(base, 0.0);
}

double pixel_budget(core::EvaluationQuality quality) noexcept {
  switch (quality) {
    case core::EvaluationQuality::interactive: return 4.0 * 1024 * 1024;
    case core::EvaluationQuality::preview: return 8.0 * 1024 * 1024;
    case core::EvaluationQuality::final: break;
  }
  return 16.0 * 1024 * 1024;
}

// The Pattern fill in stage pixels, sharp enough for the largest Pattern Scale.
sk_sp<SkShader> pattern_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, SceneDrawMetrics& metrics) {
  if (!effect.stroke_pattern) return nullptr;
  const double magnify = support(effect, "stroke.pattern_scale", effect.stroke.pattern_scale) / 100;
  auto* canvas = target.getCanvas();
  canvas->save();
  canvas->setMatrix(SkMatrix::Scale(float(scale * std::max(magnify, .01)), float(scale * std::max(magnify, .01))));
  const core::FillMaterialIntent material;  // Identity placement: the stage pass places it per pixel.
  auto shader = pattern_material_shader(*canvas, effect.stroke_pattern, material, core::AffineTransform{}, metrics);
  canvas->restore();
  if (!shader) return nullptr;
  auto to_stage = SkMatrix::Scale(float(scale), float(scale));
  to_stage.preTranslate(float(-bounds.x), float(-bounds.y));
  return shader->makeWithLocalMatrix(to_stage);
}
} // namespace

bool stroke_fx_behind(const core::EvaluatedEffect& effect) noexcept {
  return effect.type == core::EffectType::stroke && effect.stroke.position == core::StrokeFxPosition::outside;
}

sk_sp<SkShader> stroke_fx_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    core::Rect source, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input,
    SceneDrawMetrics& metrics) {
  if (!input) return nullptr;
  const auto& settings = effect.stroke;
  const auto empty = SkShaders::Color(SK_ColorTRANSPARENT);
  const double size_max = support(effect, "stroke.size", settings.size) * scale;
  if (size_max <= .01) return empty;

  static const auto mask_runtime = compile(kMaskSource);
  static const auto stroke_runtime = compile(kStrokeSource);
  if (!mask_runtime || !stroke_runtime) return nullptr;
  const double stage_pixels = double(input->width()) * input->height();
  const double work_scale = std::min(1.0, std::sqrt(pixel_budget(quality) / std::max(stage_pixels, 1.0)));
  const int width = std::max(1, int(std::ceil(input->width() * work_scale)));
  const int height = std::max(1, int(std::ceil(input->height() * work_scale)));

  auto mask_surface = target.makeSurface(working_info(width, height));
  if (!mask_surface) return nullptr;
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes =
      std::max(metrics.largest_effect_surface_bytes, std::size_t(width) * std::size_t(height) * 8);
  SkRuntimeShaderBuilder mask_builder(mask_runtime);
  mask_builder.child("image") = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  mask_builder.uniform("invScale") = float(1 / work_scale);
  SkPaint mask_paint;
  mask_paint.setBlendMode(SkBlendMode::kSrc);
  mask_paint.setShader(mask_builder.makeShader());
  mask_surface->getCanvas()->drawPaint(mask_paint);
  ++metrics.draw_calls;
  const auto mask = mask_surface->makeImageSnapshot();

  // Outside strokes reach under the input's antialiased edge (and the coarser
  // work edge), where the input drawn over them hides the seam.
  const double underlap = 1.0 + 1.0 / work_scale;
  const double range = (size_max + underlap) * work_scale + 4;
  const auto seeds = bevel_distance_image(target, mask, false, metrics, double(width) * height + 1, range).image;
  if (!seeds) return nullptr;

  sk_sp<SkShader> ramp, pattern;
  if (settings.fill == core::StrokeFxFill::gradient)
    ramp = light_ramp_shader(effect.noise_texture.stops, effect.ramp_interpolation, effect.ramp_longest_hue_route);
  if (settings.fill == core::StrokeFxFill::pattern) {
    pattern = pattern_shader(target, effect, bounds, scale, metrics);
    if (!pattern) return empty;  // A missing Pattern draws no stroke.
  }
  const auto parameter = [&](std::string_view property, double base, double multiplier) {
    return effect_parameter(effect, property, base, bounds, scale, multiplier);
  };
  SkRuntimeShaderBuilder builder(stroke_runtime);
  builder.child("seeds") = seeds->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  builder.child("mask") = mask->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("size") = parameter("stroke.size", settings.size, scale);
  builder.child("gradientAngle") = parameter("stroke.gradient_angle", settings.gradient_angle, 1);
  builder.child("gradientScale") = parameter("stroke.gradient_scale", settings.gradient_scale, 1);
  builder.child("patternAngle") = parameter("stroke.pattern_angle", settings.pattern_angle, 1);
  builder.child("patternScale") = parameter("stroke.pattern_scale", settings.pattern_scale, 1);
  builder.child("ramp") = ramp ? ramp : empty;
  builder.child("pattern") = pattern ? pattern : empty;
  const auto color = working_color(settings.color);
  builder.uniform("color") = SkV4{color.fR * color.fA, color.fG * color.fA, color.fB * color.fA, color.fA};
  builder.uniform("workScale") = float(work_scale);
  builder.uniform("underlap") = float(underlap);
  builder.uniform("rasterScale") = float(scale);
  builder.uniform("position") = int(settings.position);
  builder.uniform("fill") = int(settings.fill);
  builder.uniform("style") = int(settings.gradient_style);
  builder.uniform("reverse") = settings.gradient_reverse ? 1 : 0;
  builder.uniform("origin") = SkV2{float(bounds.x), float(bounds.y)};
  builder.uniform("frame") = SkV4{float(source.x), float(source.y), float(source.width), float(source.height)};
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
