#include "skia_light_wrap.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_bevel_distance.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_profile_lut.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/effect_backdrop.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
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
#include <string>

namespace vecto::renderer::detail {
namespace {
sk_sp<SkRuntimeEffect> make_runtime(const char* name, const char* source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!result.effect) std::fprintf(stderr, "%s shader: %s\n", name, result.errorText.c_str());
  return result.effect;
}
// Light is blurred before it wraps, so its grid follows quality and softness
// rather than the stage resolution. Pixel budgets bound the four level planes.
double light_pixel_budget(core::EvaluationQuality quality) noexcept {
  return quality == core::EvaluationQuality::final ? 2048.0 * 2048.0
      : quality == core::EvaluationQuality::preview ? 1024.0 * 1024.0 : 640.0 * 640.0;
}
std::pair<double, double> softness_range(const core::EvaluatedEffect& effect) {
  double low = effect.light_wrap.softness, high = low;
  for (const auto& map : effect.parameter_maps) if (map.property == "light_wrap.softness") {
    low = std::min({low, map.minimum, map.support_minimum});
    high = std::max({high, map.maximum, map.support_maximum});
  }
  return {std::max(0.0, low), std::max(0.0, high)};
}
// Emitters: light-domain backdrop, gated by luminance and, unless Full Backdrop,
// restricted to the visible area outside the artwork. Alpha carries that
// visibility so blurred light renormalizes to visible neighbours only.
constexpr const char* kEmitter = R"(
  uniform shader backdrop; uniform shader foreground;
  uniform float threshold; uniform float thresholdSoftness; uniform int fullBackdrop;
  float4 main(float2 q) {
    float4 bg = float4(backdrop.eval(q));
    float outside = fullBackdrop != 0 ? 1 : 1 - float(foreground.eval(q).a);
    float3 color = lightStraight(bg, .0001);
    float luma = dot(color, float3(.2126, .7152, .0722));
    float gate = 1;
    if (threshold > 0) {
      float spanHalf = thresholdSoftness * .5;
      gate = spanHalf > 0 ? smoothstep(threshold - spanHalf, threshold + spanHalf, luma) : step(threshold, luma);
    }
    return float4(bg.rgb * gate * outside, outside);
  }
)";
constexpr const char* kWrap = R"(
  uniform shader image; uniform shader seeds; uniform shader falloff;
  uniform shader light0; uniform shader light1; uniform shader light2; uniform shader light3;
  uniform shader width; uniform shader intensity; uniform shader softness; uniform shader saturation;
  uniform shader protection; uniform shader angle; uniform shader spread;
  uniform float4 radii; uniform int levels; uniform int bands; uniform int direction; uniform int fullBackdrop;
  uniform float2 lightPoint; uniform float3 tint; uniform float gridScale; uniform int solid; uniform int crescent;
  const float3 kLuma = float3(.2126, .7152, .0722);
  float curve(float t) { return float(falloff.eval(float2(.5 + clamp(t, 0, 1) * 1023, .5)).r); }
  float4 lightAt(float2 x, float r) {
    float4 c0 = float4(light0.eval(x));
    if (levels <= 1) return c0;
    float4 c1 = float4(light1.eval(x));
    if (levels == 2 || r <= radii.y) return mix(c0, c1, clamp((r - radii.x) / max(radii.y - radii.x, .0001), 0, 1));
    float4 c2 = float4(light2.eval(x));
    if (levels == 3 || r <= radii.z) return mix(c1, c2, clamp((r - radii.y) / max(radii.z - radii.y, .0001), 0, 1));
    return mix(c2, float4(light3.eval(x)), clamp((r - radii.z) / max(radii.w - radii.z, .0001), 0, 1));
  }
  half4 main(float2 p) {
    float4 fg = float4(image.eval(p));
    if (fg.a <= .0001) return half4(0);
    float w = float(width.eval(p).r), k = float(intensity.eval(p).r);
    if (w <= 0 || k <= 0) return half4(0);
    float2 toward = float2(0);
    if (direction == 1) {
      float a = radians(float(angle.eval(p).r));
      toward = float2(cos(a), -sin(a));
    }
    float2 edge; float t;
    if (crescent != 0) {
      // Offset rim: march toward the light until the artwork ends within Width.
      if (direction == 2) toward = length(lightPoint - p) > .00001 ? normalize(lightPoint - p) : float2(0);
      float level = float(fg.a) * .5, previous = 0, previousAlpha = float(fg.a), leave = -1;
      for (int i = 1; i <= 24; ++i) {
        float s = w * float(i) / 24;
        float a = float(image.eval(p + toward * s).a);
        if (leave < 0 && a < level)
          leave = previous + (s - previous) * clamp((previousAlpha - level) / max(previousAlpha - a, .0001), 0, 1);
        if (leave < 0) { previous = s; previousAlpha = a; }
      }
      if (leave < 0) return half4(0);
      edge = p + toward * leave; t = leave / w;
    } else {
      float4 seed = float4(seeds.eval(p));
      if (seed.a <= 0) return half4(0);
      edge = (seed.rg * 512 + float2(seed.b, (seed.a - .5) * 2)) * 8 / gridScale;
      t = length(p - edge) / w;
    }
    if (t >= 1) return half4(0);
    float f = curve(t);
    if (bands > 0) {
      // Hard cel steps over Width, each resolved across one pixel.
      float n = float(bands), band = floor(t * n), bandWidth = w / n;
      float inside = (t * n - band) * bandWidth;
      f = mix(curve(band / n), curve((band + 1) / n), smoothstep(bandWidth - 1, bandWidth, inside));
    }
    float facing = 1;
    if (direction != 0 && crescent == 0) {
      float2 normal = edge - p;
      if (length(normal) < .75) normal = -float2(float(image.eval(p + float2(1, 0)).a - image.eval(p - float2(1, 0)).a),
                                                float(image.eval(p + float2(0, 1)).a - image.eval(p - float2(0, 1)).a));
      float size = length(normal);
      normal = size > .00001 ? normal / size : float2(0);
      if (direction == 2) {
        float2 v = lightPoint - edge;
        toward = length(v) > .00001 ? normalize(v) : normal;
      }
      float s = radians(clamp(float(spread.eval(p).r), 0, 180));
      facing = s >= 3.1415 ? 1 : smoothstep(cos(min(s + .7853982, 3.1415927)), cos(s), dot(normal, toward));
    }
    float3 light = float3(1);
    if (solid == 0) {
      float4 c = lightAt(fullBackdrop != 0 ? p : edge, float(softness.eval(p).r));
      light = c.a > .0001 ? c.rgb / c.a : float3(0);
    }
    light = max(mix(float3(dot(light, kLuma)), light, float(saturation.eval(p).r)), 0) * tint;
    float protect = float(protection.eval(p).r);
    if (protect > 0) facing *= smoothstep(protect * .5, protect, dot(fg.rgb / fg.a, kLuma));
    float strength = k * f * facing;
    return half4(half3(light * strength * fg.a), half(min(strength, 1) * fg.a));
  }
)";
sk_sp<SkSurface> plane(SkSurface& target, int width, int height, SceneDrawMetrics& metrics) {
  auto result = target.makeSurface(working_surface_info(width, height));
  if (!result) return {};
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, std::size_t(width) * height *working_surface_bytes_per_pixel());
  result->getCanvas()->clear(SK_ColorTRANSPARENT);
  return result;
}

// Gathers image-source light into up to four blurred levels in the padded light domain.
// `object` renders the captured source object; otherwise `backdrop` (stage raster) is the light.
bool gather_light(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    core::EvaluationQuality quality, const core::AffineTransform& owner_world, const sk_sp<SkImage>& input,
    const sk_sp<SkShader>& backdrop, SceneDrawMetrics& metrics, std::array<sk_sp<SkShader>, 4>& light,
    std::array<float, 4>& radii, int& levels, bool object) {
  static const auto emitter_runtime = make_runtime("Light Wrap emitter", (std::string(kLightAlphaSksl) + kEmitter).c_str());
  if (!emitter_runtime) return false;
  const auto& s = effect.light_wrap;
  // Light domain: the stage raster padded by the gather margin, reduced for budget.
  const auto [soft_low, soft_high] = softness_range(effect);
  const auto sample = core::light_wrap_sampling_bounds(effect, bounds);
  const double pad = (bounds.x - sample.x) * scale;
  const double padded_w = input->width() + 2 * pad, padded_h = input->height() + 2 * pad;
  double light_scale = std::min(1.0, std::sqrt(light_pixel_budget(quality) / (padded_w * padded_h)));
  if (const double blur = soft_low * scale; blur > 8) light_scale = std::min(light_scale, std::max(.25, 8 / blur));
  const int lw = std::max(1, int(std::ceil(padded_w * light_scale))), lh = std::max(1, int(std::ceil(padded_h * light_scale)));
  // Light-domain texel q samples stage raster p = q / light_scale - pad.
  const auto to_light = SkMatrix::Scale(float(light_scale), float(light_scale)) * SkMatrix::Translate(float(pad), float(pad));

  sk_sp<SkShader> source = backdrop ? backdrop->makeWithLocalMatrix(to_light) : nullptr;
  if (object) {
    const auto world_to_owner = core::inverse(owner_world);
    auto surface = world_to_owner ? plane(target, lw, lh, metrics) : nullptr;
    if (!surface) return false;
    auto& canvas = *surface->getCanvas();
    canvas.scale(float(scale * light_scale), float(scale * light_scale));
    canvas.translate(float(-sample.x), float(-sample.y));
    canvas.concat(sk_matrix(*world_to_owner));
    core::CanvasProjection projection; projection.scale = 1; projection.device_scale = 1;
    const auto drawn = draw_evaluated_scene(canvas, *effect.light_wrap_scene, lw, lh, {}, lw, lh, 1,
        nullptr, nullptr, nullptr, false, &projection);
    metrics.gpu_readbacks += drawn.gpu_readbacks;
    accumulate_quality_failures(metrics, drawn);
    metrics.effect_surface_allocations += drawn.effect_surface_allocations; metrics.effect_stages += drawn.effect_stages;
    metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, drawn.largest_effect_surface_bytes);
    source = surface->makeImageSnapshot()->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  }
  auto emitter = plane(target, lw, lh, metrics);
  if (!emitter || !source) return false;
  {
    SkRuntimeShaderBuilder builder(emitter_runtime);
    builder.child("backdrop") = source;
    builder.child("foreground") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
        SkSamplingOptions(SkFilterMode::kLinear), &to_light);
    builder.uniform("threshold") = float(s.threshold);
    builder.uniform("thresholdSoftness") = float(s.threshold_softness);
    builder.uniform("fullBackdrop") = int(s.full_backdrop);
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(builder.makeShader());
    emitter->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  }
  const auto emitted = emitter->makeImageSnapshot();

  // Softness Fields choose between up to four blurred light levels per pixel.
  levels = soft_high - soft_low > .5 / scale ? 4 : 1;
  // Stage raster p samples light texel (p + pad) * light_scale.
  const auto from_light = SkMatrix::Translate(float(-pad), float(-pad)) * SkMatrix::Scale(float(1 / light_scale), float(1 / light_scale));
  for (int i = 0; i < levels; ++i) {
    const double radius = soft_low + (levels > 1 ? (soft_high - soft_low) * i / (levels - 1) : 0.0);
    radii[std::size_t(i)] = float(radius * scale);
    sk_sp<SkImage> level = emitted;
    if (const double sigma = radius * scale * light_scale * .5; sigma > .25) {
      auto blurred = plane(target, lw, lh, metrics);
      if (!blurred) return false;
      SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc);
      paint.setImageFilter(SkImageFilters::Blur(float(sigma), float(sigma), SkTileMode::kDecal, nullptr));
      blurred->getCanvas()->drawImage(emitted, 0, 0, SkSamplingOptions{}, &paint); ++metrics.draw_calls;
      level = blurred->makeImageSnapshot();
    }
    light[std::size_t(i)] = level->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
        SkSamplingOptions(SkFilterMode::kLinear), &from_light);
  }
  for (int i = levels; i < 4; ++i) { light[std::size_t(i)] = light[0]; radii[std::size_t(i)] = radii[0]; }
  return true;
}
}

sk_sp<SkShader> light_wrap_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const core::AffineTransform& owner_world,
    const sk_sp<SkImage>& input, const sk_sp<SkShader>& backdrop, SceneDrawMetrics& metrics,
    const GraphSideImage& wired_light) {
  static const auto wrap_runtime = make_runtime("Light Wrap", kWrap);
  const auto empty = SkShaders::Color(SK_ColorTRANSPARENT);
  if (!wrap_runtime || !input || scale <= 0) return {};
  const auto& s = effect.light_wrap;
  // A light wired in an FX Graph replaces the Source object; it lies in the stage raster
  // like the artwork behind.
  const bool wired = wired_light.wired && s.source == core::LightWrapSource::object;
  const bool object = s.source == core::LightWrapSource::object && !wired;
  const bool solid = s.source == core::LightWrapSource::solid_color;
  const auto light_source = !wired ? backdrop : wired_light.image
      ? wired_light.image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear))
      : nullptr;
  // A missing source or empty light leaves the artwork unchanged.
  if ((object && !effect.light_wrap_scene) || (!object && !solid && !light_source)) return empty;
  const bool toward = s.direction == core::LightWrapDirection::toward_point && effect.light_wrap_point_local;
  const int direction = s.direction == core::LightWrapDirection::angle ? 1 : toward ? 2 : 0;
  const bool crescent = s.shape == core::LightWrapShape::crescent && direction != 0;
  std::array<float, 4> radii{};
  std::array<sk_sp<SkShader>, 4> light{empty, empty, empty, empty};
  int levels = 1;
  if (!solid && !gather_light(target, effect, bounds, scale, quality, owner_world, input, light_source, metrics, light, radii,
                              levels, object))
    return {};
  // Crescent marches the input alpha toward the light and needs no distance field.
  const auto distance = crescent ? BevelDistanceImage{} : bevel_distance_image(target, input, false, metrics);
  const auto falloff = profile_lut_shader(s.falloff, [](double x) { return 1 - x; });
  if ((!crescent && !distance.image) || !falloff) return {};
  const auto to_grid = SkMatrix::Scale(1 / distance.scale, 1 / distance.scale);
  const auto point = toward ? *effect.light_wrap_point_local : core::Point{};
  const auto tint = working_color(s.tint);
  const auto parameter = [&](std::string_view name, double value, double multiplier = 1) {
    return effect_parameter(effect, name, value, bounds, scale, multiplier);
  };
  SkRuntimeShaderBuilder builder(wrap_runtime);
  builder.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("seeds") = crescent ? empty
      : distance.image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{}, &to_grid);
  builder.child("falloff") = falloff;
  builder.child("light0") = light[0]; builder.child("light1") = light[1];
  builder.child("light2") = light[2]; builder.child("light3") = light[3];
  builder.child("width") = parameter("light_wrap.width", s.width, scale);
  builder.child("intensity") = parameter("light_wrap.intensity", s.intensity);
  builder.child("softness") = parameter("light_wrap.softness", s.softness, scale);
  builder.child("saturation") = parameter("light_wrap.saturation", s.saturation);
  builder.child("protection") = parameter("light_wrap.line_protection", s.line_protection);
  builder.child("angle") = parameter("light_wrap.angle", s.angle);
  builder.child("spread") = parameter("light_wrap.spread", s.spread);
  builder.uniform("radii") = SkV4{radii[0], radii[1], radii[2], radii[3]};
  builder.uniform("levels") = levels;
  builder.uniform("bands") = int(std::clamp(s.bands, 0, core::kLightWrapMaxBands));
  builder.uniform("direction") = direction;
  builder.uniform("fullBackdrop") = int(s.full_backdrop);
  builder.uniform("lightPoint") = SkV2{float((point.x - bounds.x) * scale), float((point.y - bounds.y) * scale)};
  builder.uniform("tint") = SkV3{tint.fR, tint.fG, tint.fB};
  builder.uniform("gridScale") = distance.scale;
  builder.uniform("solid") = int(solid);
  builder.uniform("crescent") = int(crescent);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
