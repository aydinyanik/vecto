#include "skia_tone.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_keying.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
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
// Matte value into alpha: source alpha or premultiplied luminance, optionally inverted.
constexpr const char* kMatte = R"(
  uniform shader source; uniform int luminance; uniform int field; uniform int invert;
  half4 main(float2 p) {
    float4 c = float4(source.eval(p));
    float v = field != 0 ? c.r : luminance != 0 ? dot(c.rgb, float3(.2126, .7152, .0722)) : c.a;
    v = clamp(v, 0, 1);
    return half4(half(invert != 0 ? 1 - v : v));
  }
)";
constexpr const char* kTone = R"(
  uniform shader image; uniform shader matte; uniform shader amount; uniform shader hueShift;
  uniform shader saturation; uniform shader lightness; uniform shader protection; uniform shader depth;
  uniform shader angle;
  uniform int matteMode; uniform int highlight; uniform int replaceColor; uniform float3 color;
  uniform int pairs; uniform float3 bases[8]; uniform float3 shades[8]; uniform float tolerance;
  uniform int direction; uniform float2 lightPoint; uniform float softness;
  const float3 kLuma = float3(.2126, .7152, .0722);
  float3 encoded(float3 c) { return pow(max(c, float3(0)), float3(1 / 2.2)); }
  float3 rotateHue(float3 c, float degrees) {
    float a = radians(degrees), cs = cos(a), sn = sin(a);
    float y = dot(c, float3(.299, .587, .114)), i0 = dot(c, float3(.596, -.274, -.322)), q0 = dot(c, float3(.211, -.523, .312));
    float i = i0 * cs - q0 * sn, q = i0 * sn + q0 * cs;
    return float3(y + .956 * i + .621 * q, y - .272 * i - .647 * q, y - 1.106 * i + 1.703 * q);
  }
  float formShadow(float2 p, float alpha) {
    // Light reaches Depth into the artwork from the edges facing it; beyond is shade.
    float d = float(depth.eval(p).r);
    float2 toward = float2(0);
    if (direction == 1) {
      float a = radians(float(angle.eval(p).r));
      toward = float2(cos(a), -sin(a));
    } else if (length(lightPoint - p) > .00001) toward = normalize(lightPoint - p);
    float reach = d + softness * .5;
    if (reach <= 0) return 1;
    float level = alpha * .5, previous = 0, previousAlpha = alpha, leave = -1;
    for (int i = 1; i <= 24; ++i) {
      float s = reach * float(i) / 24;
      float a = float(image.eval(p + toward * s).a);
      if (leave < 0 && a < level)
        leave = previous + (s - previous) * clamp((previousAlpha - level) / max(previousAlpha - a, .0001), 0, 1);
      if (leave < 0) { previous = s; previousAlpha = a; }
    }
    if (leave < 0) return 1;
    return softness > 0 ? smoothstep(d - softness * .5, d + softness * .5, leave) : step(d, leave);
  }
  half4 main(float2 p) {
    float4 fg = float4(image.eval(p));
    float w = lightWeight(fg, .0001);
    if (w <= 0) return half4(fg);
    float m = matteMode == 0 ? float(matte.eval(p).a) : matteMode == 1 ? formShadow(p, fg.a) : 0;
    float k = clamp(m * float(amount.eval(p).r), 0, 1);
    float3 c = fg.rgb / w;
    float protect = float(protection.eval(p).r);
    if (protect > 0) k *= smoothstep(protect * .5, protect, dot(c, kLuma));
    if (k <= 0) return half4(fg);
    float3 shaded = replaceColor != 0 ? color : highlight != 0 ? c + color * (1 - clamp(c, 0, 1)) : c * color;
    shaded = rotateHue(shaded, float(hueShift.eval(p).r));
    float l = dot(shaded, kLuma);
    shaded = l + (shaded - l) * (1 + float(saturation.eval(p).r));
    float lift = float(lightness.eval(p).r);
    shaded = lift < 0 ? shaded * (1 + lift) : shaded + (1 - clamp(shaded, 0, 1)) * lift;
    shaded = max(shaded, float3(0));
    // Shade Map: matching paint colors take their designated shade exactly.
    float3 key = encoded(c);
    for (int i = 0; i < 8; ++i) {
      if (i < pairs) {
        float distance = length(key - encoded(bases[i]));
        shaded = mix(shaded, shades[i], 1 - smoothstep(tolerance * .5, max(tolerance, .0001), distance));
      }
    }
    return half4(half3(mix(c, shaded, k) * w), half(fg.a));
  }
)";
// Drawn or Field matte on a padded alpha plane, shaped by Expand and Softness.
sk_sp<SkImage> source_matte(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    const core::AffineTransform& owner_world, int width, int height, double pad, SceneDrawMetrics& metrics,
    const GraphSideImage& wired_matte) {
  static const auto runtime = make_runtime("Tone matte", kMatte);
  const auto& s = effect.tone;
  const bool field = std::ranges::any_of(effect.parameter_maps, [](const auto& map) { return map.property == "tone.matte"; });
  if (!runtime || (!field && !effect.tone_matte_scene && !wired_matte.wired)) return {};
  auto plane = target.makeSurface(working_surface_info(width, height));
  if (!plane) { ++metrics.effect_surface_failures; return {}; }
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, std::size_t(width) * height *working_surface_bytes_per_pixel());
  sk_sp<SkShader> source;
  if (wired_matte.wired) {
    // A matte wired in an FX Graph lies in the stage raster; the plane adds the padding.
    const auto to_plane = SkMatrix::Translate(float(pad), float(pad));
    source = wired_matte.image
        ? wired_matte.image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{}, &to_plane)
        : SkShaders::Color(SK_ColorTRANSPARENT);
  } else if (field) {
    source = effect_parameter(effect, "tone.matte", 0, bounds, scale)->makeWithLocalMatrix(SkMatrix::Translate(float(pad), float(pad)));
  } else {
    const auto world_to_owner = core::inverse(owner_world);
    if (!world_to_owner) return {};
    auto& canvas = *plane->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
    canvas.translate(float(pad), float(pad)); canvas.scale(float(scale), float(scale));
    canvas.translate(float(-bounds.x), float(-bounds.y)); canvas.concat(sk_matrix(*world_to_owner));
    core::CanvasProjection projection; projection.scale = 1; projection.device_scale = 1;
    const auto drawn = draw_evaluated_scene(canvas, *effect.tone_matte_scene, width, height, {}, width, height, 1,
        nullptr, nullptr, nullptr, false, &projection);
    metrics.gpu_readbacks += drawn.gpu_readbacks;
    accumulate_quality_failures(metrics, drawn);
    metrics.effect_surface_allocations += drawn.effect_surface_allocations; metrics.effect_stages += drawn.effect_stages;
    metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, drawn.largest_effect_surface_bytes);
    source = plane->makeImageSnapshot()->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  }
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("source") = source;
  builder.uniform("luminance") = int(s.channel == core::ToneMatteChannel::luminance);
  builder.uniform("field") = int(field);
  builder.uniform("invert") = int(s.invert_matte);
  auto matte = keying_matte(*plane, builder.makeShader(), metrics);
  if (!matte) return {};
  const double blur = s.softness * scale, grow = s.expand * scale;
  return blur > 0 || grow != 0 ? keying_filter(*plane, matte, blur, grow, metrics) : matte;
}
} // namespace

sk_sp<SkShader> tone_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    const core::AffineTransform& owner_world, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics,
    const GraphSideImage& wired_matte) {
  static const auto runtime = make_runtime("Tone", (std::string(kLightAlphaSksl) + kTone).c_str());
  if (!runtime || !input || scale <= 0) return {};
  const auto& s = effect.tone;
  const auto passthrough = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  int matte_mode = 2;
  sk_sp<SkShader> matte = SkShaders::Color(SK_ColorTRANSPARENT);
  if (s.matte == core::ToneMatte::source) {
    const double pad = std::ceil((s.softness * 1.5 + std::abs(s.expand) + 1) * scale);
    const auto image = source_matte(target, effect, bounds, scale, owner_world,
        input->width() + 2 * int(pad), input->height() + 2 * int(pad), pad, metrics, wired_matte);
    if (!image) return passthrough; // No matte: nothing to shade.
    const auto from_plane = SkMatrix::Translate(float(-pad), float(-pad));
    matte = image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear), &from_plane);
    matte_mode = 0;
  } else if (s.direction == core::ToneLightDirection::angle || effect.tone_light_point_local) {
    matte_mode = 1;
  }
  const auto parameter = [&](std::string_view name, double value, double multiplier = 1) {
    return effect_parameter(effect, name, value, bounds, scale, multiplier);
  };
  const auto point = effect.tone_light_point_local.value_or(core::Point{});
  const auto color = working_color(s.color);
  std::array<SkV3, core::kToneShadePairs> bases{}, shades{};
  for (std::size_t i = 0; i < core::kToneShadePairs; ++i) {
    const auto base = working_color(core::tone_pair_color(s, i, false)), shade = working_color(core::tone_pair_color(s, i, true));
    bases[i] = {base.fR, base.fG, base.fB}; shades[i] = {shade.fR, shade.fG, shade.fB};
  }
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("matte") = matte;
  builder.child("amount") = parameter("tone.amount", s.amount);
  builder.child("hueShift") = parameter("tone.hue_shift", s.hue_shift);
  builder.child("saturation") = parameter("tone.saturation", s.saturation);
  builder.child("lightness") = parameter("tone.lightness", s.lightness);
  builder.child("protection") = parameter("tone.line_protection", s.line_protection);
  builder.child("depth") = parameter("tone.depth", s.depth, scale);
  builder.child("angle") = parameter("tone.angle", s.angle);
  builder.uniform("matteMode") = matte_mode;
  builder.uniform("highlight") = int(s.mode == core::ToneMode::highlight);
  builder.uniform("replaceColor") = int(s.color_mode == core::ToneColorMode::replace);
  builder.uniform("color") = SkV3{color.fR, color.fG, color.fB};
  builder.uniform("pairs") = int(std::clamp<std::int32_t>(s.shade_pairs, 0, std::int32_t(core::kToneShadePairs)));
  builder.uniform("bases").set(bases.data(), int(bases.size()));
  builder.uniform("shades").set(shades.data(), int(shades.size()));
  builder.uniform("tolerance") = float(s.map_tolerance);
  builder.uniform("direction") = s.direction == core::ToneLightDirection::angle ? 1 : 2;
  builder.uniform("lightPoint") = SkV2{float((point.x - bounds.x) * scale), float((point.y - bounds.y) * scale)};
  builder.uniform("softness") = float(s.softness * scale);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
