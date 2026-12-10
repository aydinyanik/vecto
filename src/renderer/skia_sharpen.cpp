#include "skia_sharpen.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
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
#include <numbers>
#include <optional>
#include <string>

namespace vecto::renderer::detail {
namespace {
// The shared Field-driven blur pyramid (also used by Gaussian and Lens Blur).
#include "skia_effect_blur_sampling.inc"
sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Sharpen: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}
// Decal edges read as transparent; every consumer divides by the accumulated
// alpha, so kernels renormalize over covered pixels instead of darkening edges.
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear))
               : nullptr;
}
sk_sp<SkSurface> surface_like(SkSurface& target, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  auto surface = target.makeSurface(working_surface_info(input->width(), input->height()));
  if (surface) ++metrics.effect_surface_allocations;
  return surface;
}
sk_sp<SkImage> render(SkSurface& target, const sk_sp<SkImage>& like, const sk_sp<SkShader>& shader, SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  auto surface = surface_like(target, like, metrics);
  if (!surface) return nullptr;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader);
  surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
sk_sp<SkImage> gaussian(SkSurface& target, const sk_sp<SkImage>& input, double sigma,
    SceneDrawMetrics& metrics, bool clamp_edges = false) {
  if (sigma < 0.05) return input;
  auto surface = surface_like(target, input, metrics);
  if (!surface) return nullptr;
  const float s = float(std::min(sigma, 1.0e5));
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setImageFilter(SkImageFilters::Blur(s, s,
      clamp_edges ? SkTileMode::kClamp : SkTileMode::kDecal, nullptr));
  surface->getCanvas()->clear(SK_ColorTRANSPARENT);
  surface->getCanvas()->drawImage(input, 0, 0, SkSamplingOptions{}, &paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
bool mapped(const core::EvaluatedEffect& effect, std::string_view property) {
  return std::ranges::any_of(effect.parameter_maps, [property](const auto& map) { return map.property == property; });
}
double support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  for (const auto& map : effect.parameter_maps) if (map.property == property) return map.support;
  return base;
}
// Sharpening works on perceptually encoded tones (sign-mirrored sRGB transfer),
// so Threshold reads as display levels and highlights do not overshoot harder
// than shadows. Values stay premultiplied for the low-pass.
constexpr auto transfer_source = R"(
  float3 encodeTone(float3 v) {
    float3 a = abs(v);
    float3 e = mix(12.92 * a, 1.055 * pow(a, float3(1.0/2.4)) - 0.055, step(0.0031308, a));
    return sign(v) * e;
  }
  float3 decodeTone(float3 v) {
    float3 a = abs(v);
    float3 d = mix(a / 12.92, pow((a + 0.055) / 1.055, float3(2.4)), step(0.04045, a));
    return sign(v) * d;
  }
)";
constexpr auto encode_source = R"(
  uniform shader inputImage;
  float4 main(float2 p) {
    float4 c = float4(inputImage.eval(p));
    // Alpha carries the light weight, so zero-alpha light joins the low-pass.
    float w = lightWeight(c, 0.00001);
    return w > 0.0 ? float4(encodeTone(c.rgb / w) * w, w) : float4(0);
  }
)";
// Field-driven Gaussian: a per-pixel sigma over the shared prefiltered pyramid.
constexpr auto variable_gaussian_source = R"(
  uniform shader radius; uniform int taps;
  half4 main(float2 p) { return variable_gaussian(p, max(0.0, radius.eval(p).r), taps); }
)";
// Lens (disk) and Motion (line) low-passes: bounded taps per pixel, each reading
// the pyramid level whose texels span the tap spacing, so wide kernels do not
// alias and Field-driven radii and angles change smoothly.
constexpr auto kernel_source = R"(
  uniform shader radius; uniform shader angle; uniform int taps; uniform int disk;
  half4 main(float2 p) {
    float r = max(0.0, radius.eval(p).r);
    if (r < 0.001) return image.eval(p);
    float a = angle.eval(p).r;
    float2 direction = float2(cos(a), -sin(a));
    // A line needs no more taps than the pixels it crosses.
    int count = disk != 0 ? taps : int(clamp(ceil(2.0 * r) + 1.0, 2.0, float(taps)));
    float spacing = disk != 0 ? r * sqrt(3.14159265 / float(count)) : 2.0 * r / float(count - 1);
    float lod = min(log2(max(1.0, spacing)), float(blurLastLevel));
    int level = int(floor(lod)); float fraction = fract(lod);
    float4 sum = float4(0);
    for (int i = 0; i < 128; ++i) {
      if (i >= count) break;
      float t = (float(i) + 0.5) / float(count);
      float2 offset = disk != 0
          ? r * sqrt(t) * float2(cos(2.39996323 * float(i)), sin(2.39996323 * float(i)))
          : direction * r * (2.0 * t - 1.0);
      half4 s = blur_level(p + offset, level);
      if (fraction > 0.0) s = mix(s, blur_level(p + offset, level + 1), half(fraction));
      sum += float4(s);
    }
    return half4(sum / float(count));
  }
)";
// Richardson-Lucy in linear light. Images carry (u * a, a) for an unpremultiplied
// estimate u, so each PSF convolution divides by its convolved coverage and
// shape edges deconvolve against covered pixels only. Every PSF here is
// symmetric, so the correlation step reuses the same convolution.
constexpr auto rl_seed_source = R"(
  uniform shader inputImage;
  float4 main(float2 p) {
    float4 c = float4(inputImage.eval(p));
    float w = lightWeight(c, 0.00001);
    return w > 0.0 ? float4(max(c.rgb / w, float3(0)) * w, w) : float4(0);
  }
)";
// observed / (u * PSF), damped toward 1 where the two differ by less than the
// Reduce Noise level (damped Richardson-Lucy), so noise is not amplified.
constexpr auto rl_ratio_source = R"(
  uniform shader inputImage; uniform shader blurred; uniform shader reduceNoise;
  float4 main(float2 p) {
    float4 o = float4(inputImage.eval(p));
    float ow = lightWeight(o, 0.00001);
    if (ow <= 0.0) return float4(0);
    float3 observed = max(o.rgb / ow, float3(0));
    float4 b = float4(blurred.eval(p));
    float3 estimate = max(b.a > 0.00001 ? b.rgb / b.a : observed, float3(0.0001));
    float3 m = abs(encodeTone(observed) - encodeTone(estimate));
    float n = clamp(reduceNoise.eval(p).r, 0.0, 1.0) * 0.06;
    float3 w = m * m / (m * m + n * n + 1e-12);
    float3 ratio = 1.0 + (min(observed / estimate, float3(64)) - 1.0) * w;
    return float4(ratio * ow, ow);
  }
)";
// u <- u * (ratio * PSF). A pixel stops once its (Field) iteration count is
// reached; the fractional part blends the last update.
constexpr auto rl_update_source = R"(
  uniform shader estimate; uniform shader correction; uniform shader iterations;
  uniform float iteration; uniform float limit;
  float4 main(float2 p) {
    float4 u = float4(estimate.eval(p));
    if (u.a <= 0.00001) return float4(0);
    float4 k = float4(correction.eval(p));
    float3 value = u.rgb / u.a, factor = k.a > 0.00001 ? k.rgb / k.a : float3(1);
    float w = clamp(min(iterations.eval(p).r, limit) - iteration, 0.0, 1.0);
    return float4(mix(value, value * factor, w) * u.a, u.a);
  }
)";
constexpr auto combine_source = R"(
  uniform shader inputImage; uniform shader encodedImage; uniform shader lowImage; uniform shader radius;
  uniform shader amount; uniform shader threshold; uniform shader reduceNoise; uniform shader halo;
  uniform shader shadowFade; uniform shader highlightFade; uniform shader tonalWidth;
  uniform int smart; uniform int deconvolved; uniform int lumaOnly;
  const float3 kLuma = float3(0.2126, 0.7152, 0.0722);
  void widen(float2 p, inout float3 lo, inout float3 hi) {
    float4 q = float4(encodedImage.eval(p));
    if (q.a > 0.00001) { float3 c = q.rgb / q.a; lo = min(lo, c); hi = max(hi, c); }
  }
  float4 main(float2 p) {
    float4 o = float4(inputImage.eval(p));
    float ow = lightWeight(o, 0.00001);
    if (ow <= 0.0) return o;
    float3 e = encodeTone(o.rgb / ow);
    // Detail compares the stored encoded image with its low-pass, so both carry
    // the same half-float quantization.
    float4 q = float4(encodedImage.eval(p)), l = float4(lowImage.eval(p));
    float3 stored = q.a > 0.00001 ? q.rgb / q.a : e;
    // Unsharp detail is source minus low-pass; deconvolved detail is the
    // Richardson-Lucy estimate minus the source.
    float3 target = l.a > 0.00001 ? l.rgb / l.a : stored;
    float3 d = deconvolved != 0 ? target - stored : stored - target;
    float dl = dot(d, kLuma);
    if (lumaOnly != 0) d = float3(dl);
    float m = lumaOnly != 0 ? abs(dl) : max(max(abs(d.r), abs(d.g)), abs(d.b));
    // Half-float blur passes leave about two units of last-place noise in flat
    // areas; detail below that floor (a fraction of an 8-bit level) is not
    // sharpened, so flat fills stay flat at high Amounts.
    float floorLevel = 0.0015 * max(max(max(abs(stored.r), abs(stored.g)), abs(stored.b)), 0.25);
    float gain = max(0.0, amount.eval(p).r) * smoothstep(floorLevel, 2.0 * floorLevel, m);
    if (smart == 0) {
      // Differences below Threshold stay untouched; a short knee avoids seams.
      float t = clamp(threshold.eval(p).r, 0.0, 1.0);
      if (t > 0.0) gain *= smoothstep(t, t + max(t * 0.5, 1.0 / 255.0), m);
    } else {
      // Richardson-Lucy already damped noise in its ratio.
      float n = deconvolved != 0 ? 0.0 : clamp(reduceNoise.eval(p).r, 0.0, 1.0) * 0.06;
      gain *= m * m / (m * m + n * n + 1e-12);
      float w = max(clamp(tonalWidth.eval(p).r, 0.0, 1.0), 0.001);
      float tone = clamp(dot(e, kLuma), 0.0, 1.0);
      gain *= (1.0 - clamp(shadowFade.eval(p).r, 0.0, 1.0) * (1.0 - smoothstep(0.0, w, tone))) *
              (1.0 - clamp(highlightFade.eval(p).r, 0.0, 1.0) * smoothstep(1.0 - w, 1.0, tone));
    }
    // Undershoot never turns a non-negative tone negative; existing negative
    // (wide-gamut) and HDR values pass through.
    float3 s = max(e + gain * d, min(e, float3(0)));
    if (smart != 0) {
      float h = clamp(halo.eval(p).r, 0.0, 1.0);
      if (h > 0.0) {
        float reach = max(1.0, radius.eval(p).r);
        float3 lo = e, hi = e;
        for (int i = 0; i < 8; ++i) {
          float2 dir = float2(cos(0.785398 * float(i)), sin(0.785398 * float(i)));
          widen(p + dir, lo, hi); widen(p + dir * reach, lo, hi);
        }
        s = mix(s, clamp(s, lo, hi), h);
      }
    }
    return float4(decodeTone(s) * ow, o.a);
  }
)";
bool identity(const core::EvaluatedEffect& effect) {
  const auto zero = [&](double value, std::string_view property) { return value <= 0 && !mapped(effect, property); };
  return zero(effect.sharpen.radius, "sharpen.radius") || zero(effect.sharpen.amount, "sharpen.amount") ||
      (effect.sharpen.mode == core::SharpenMode::richardson_lucy && zero(effect.sharpen.iterations, "sharpen.iterations"));
}
// The low-pass whose loss the sharpen restores, in premultiplied encoded tones.
sk_sp<SkImage> low_pass(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    core::EvaluationQuality quality, const sk_sp<SkImage>& encoded, SceneDrawMetrics& metrics) {
  const auto& settings = effect.sharpen;
  const bool high_pass = effect.type == core::EffectType::high_pass;
  const auto radius_id = high_pass ? "blur_radius" : "sharpen.radius";
  const double radius_value = high_pass ? effect.blur_radius : settings.radius;
  const bool gaussian_kernel = high_pass || settings.mode == core::SharpenMode::unsharp_mask || settings.remove == core::SharpenRemove::gaussian;
  const bool field_radius = mapped(effect, radius_id);
  // A uniform Gaussian uses Skia's exact separable blur.
  if (gaussian_kernel && !field_radius) return gaussian(target, encoded, radius_value * scale, metrics);
  const double maximum = support(effect, radius_id, radius_value) * scale;
  auto radius = effect_parameter(effect, radius_id, radius_value, bounds, scale, scale);
  if (!radius) return nullptr;
  if (gaussian_kernel) {
    static const auto runtime = compile(field_blur_sampling_source() + variable_gaussian_source);
    const int taps = quality == core::EvaluationQuality::interactive ? 8 : quality == core::EvaluationQuality::preview ? 12 : 16;
    const auto pyramid = field_blur_pyramid(target, encoded, maximum, taps, metrics);
    if (!runtime || !pyramid) return nullptr;
    SkRuntimeShaderBuilder builder(runtime);
    pyramid->bind(builder); builder.child("radius") = std::move(radius); builder.uniform("taps") = taps;
    return render(target, encoded, builder.makeShader(), metrics);
  }
  static const auto runtime = compile(field_blur_sampling_source() + kernel_source);
  if (!runtime) return nullptr;
  const bool disk = settings.remove == core::SharpenRemove::lens;
  const int taps = quality == core::EvaluationQuality::interactive ? 24 : quality == core::EvaluationQuality::preview ? 48 : 96;
  // The widest tap spacing any pixel uses; the pyramid helper sizes levels for
  // a 3 * radius / taps footprint.
  const int count = disk ? taps : std::clamp(int(std::ceil(2 * maximum)) + 1, 2, taps);
  const double spacing = disk ? maximum * std::sqrt(std::numbers::pi / count) : 2 * maximum / (count - 1);
  const auto pyramid = field_blur_pyramid(target, encoded, spacing * taps / 3, taps, metrics);
  auto angle = effect_parameter(effect, "sharpen.angle", settings.angle, bounds, scale, std::numbers::pi / 180);
  if (!pyramid || !angle) return nullptr;
  SkRuntimeShaderBuilder builder(runtime);
  pyramid->bind(builder);
  builder.child("radius") = std::move(radius); builder.child("angle") = std::move(angle);
  builder.uniform("taps") = taps; builder.uniform("disk") = disk ? 1 : 0;
  return render(target, encoded, builder.makeShader(), metrics);
}
sk_sp<SkShader> parameter(const core::EvaluatedEffect& effect, std::string_view property, core::Rect bounds, double scale) {
  const auto& field = *std::ranges::find(core::kSharpenParameters, property, &core::SharpenParameter::property);
  return effect_parameter(effect, property, effect.sharpen.*field.member, bounds, scale);
}
// The Richardson-Lucy estimate, encoded and premultiplied like the low-pass.
sk_sp<SkImage> deconvolve(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    core::EvaluationQuality quality, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  static const auto seed_runtime = compile(std::string(kLightAlphaSksl) + rl_seed_source);
  static const auto ratio_runtime = compile(std::string(kLightAlphaSksl) + transfer_source + rl_ratio_source);
  static const auto update_runtime = compile(rl_update_source);
  static const auto encode_runtime = compile(std::string(kLightAlphaSksl) + transfer_source + encode_source);
  if (!seed_runtime || !ratio_runtime || !update_runtime || !encode_runtime) return nullptr;
  // Each iteration costs two PSF convolutions and two passes, so interactive
  // edits stop at 10; Preview and Final run every requested iteration.
  const double limit = quality == core::EvaluationQuality::interactive ? 10.0 : 100.0;
  const int count = int(std::ceil(std::clamp(support(effect, "sharpen.iterations", effect.sharpen.iterations), 0.0, limit)));
  SkRuntimeShaderBuilder seed(seed_runtime);
  seed.child("inputImage") = raw(input);
  auto estimate = render(target, input, seed.makeShader(), metrics);
  const auto noise = parameter(effect, "sharpen.reduce_noise", bounds, scale);
  const auto iterations = parameter(effect, "sharpen.iterations", bounds, scale);
  if (!estimate || !noise || !iterations) return nullptr;
  for (int step = 0; step < count; ++step) {
    const auto blurred = low_pass(target, effect, bounds, scale, quality, estimate, metrics);
    if (!blurred) return nullptr;
    SkRuntimeShaderBuilder ratio(ratio_runtime);
    ratio.child("inputImage") = raw(input); ratio.child("blurred") = raw(blurred); ratio.child("reduceNoise") = noise;
    const auto ratios = render(target, input, ratio.makeShader(), metrics);
    const auto correction = ratios ? low_pass(target, effect, bounds, scale, quality, ratios, metrics) : nullptr;
    if (!correction) return nullptr;
    SkRuntimeShaderBuilder update(update_runtime);
    update.child("estimate") = raw(estimate); update.child("correction") = raw(correction);
    update.child("iterations") = iterations;
    update.uniform("iteration") = float(step); update.uniform("limit") = float(limit);
    estimate = render(target, input, update.makeShader(), metrics);
    if (!estimate) return nullptr;
  }
  SkRuntimeShaderBuilder encode(encode_runtime);
  encode.child("inputImage") = raw(estimate);
  return render(target, input, encode.makeShader(), metrics);
}
} // namespace
sk_sp<SkShader> sharpen_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input,
    SceneDrawMetrics& metrics) {
  if (!input) return nullptr;
  if (identity(effect)) return raw(input);
  static const auto encode_runtime = compile(std::string(kLightAlphaSksl) + transfer_source + encode_source);
  static const auto combine_runtime = compile(std::string(kLightAlphaSksl) + transfer_source + combine_source);
  if (!encode_runtime || !combine_runtime) return nullptr;
  SkRuntimeShaderBuilder encode(encode_runtime);
  encode.child("inputImage") = raw(input);
  const auto encoded = render(target, input, encode.makeShader(), metrics);
  if (!encoded) return nullptr;
  const bool deconvolved = effect.sharpen.mode == core::SharpenMode::richardson_lucy;
  const auto low = deconvolved ? deconvolve(target, effect, bounds, scale, quality, input, metrics)
                               : low_pass(target, effect, bounds, scale, quality, encoded, metrics);
  auto radius = effect_parameter(effect, "sharpen.radius", effect.sharpen.radius, bounds, scale, scale);
  if (!low || !radius) return nullptr;
  SkRuntimeShaderBuilder builder(combine_runtime);
  builder.child("inputImage") = raw(input);
  builder.child("encodedImage") = raw(encoded);
  builder.child("lowImage") = raw(low);
  builder.child("radius") = std::move(radius);
  constexpr std::array<std::pair<const char*, std::string_view>, 7> children{{
      {"amount", "sharpen.amount"}, {"threshold", "sharpen.threshold"}, {"reduceNoise", "sharpen.reduce_noise"},
      {"halo", "sharpen.halo"}, {"shadowFade", "sharpen.shadow_fade"}, {"highlightFade", "sharpen.highlight_fade"},
      {"tonalWidth", "sharpen.tonal_width"}}};
  for (const auto& [name, property] : children) {
    auto child = parameter(effect, property, bounds, scale);
    if (!child) return nullptr;
    builder.child(name) = std::move(child);
  }
  builder.uniform("smart") = effect.sharpen.mode != core::SharpenMode::unsharp_mask ? 1 : 0;
  builder.uniform("deconvolved") = deconvolved ? 1 : 0;
  builder.uniform("lumaOnly") = effect.sharpen.luminance_only ? 1 : 0;
  return builder.makeShader();
}
sk_sp<SkShader> high_pass_threshold_shader(SkSurface& target,
    const sk_sp<SkImage>& mask, double radius, double threshold, SceneDrawMetrics& metrics) {
  static const auto runtime = compile(R"(
    uniform shader original;
    uniform shader low;
    uniform float cutoff;
    half4 main(float2 p) {
      float4 c = original.eval(p), b = low.eval(p);
      float value = c.a > .00001 ? c.r / c.a : 1;
      float blurred = b.a > .00001 ? b.r / b.a : value;
      float result = step(cutoff, .5 + value - blurred);
      return half4(result, result, result, 1);
    }
  )");
  if (!runtime || !mask) return nullptr;
  const auto low = gaussian(target, mask, radius, metrics, true);
  if (!low) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("original") = raw(mask);
  builder.child("low") = raw(low);
  builder.uniform("cutoff") = float(threshold);
  return builder.makeShader();
}

// High Pass shares the encoded, alpha-normalized low-pass with Sharpen.
sk_sp<SkShader> high_pass_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input,
    SceneDrawMetrics& metrics) {
  if (!input) return nullptr;
  static const auto encode_runtime = compile(std::string(kLightAlphaSksl) + transfer_source + encode_source);
  static const auto combine_runtime = compile(std::string(kLightAlphaSksl) + transfer_source + R"(
    uniform shader original; uniform shader encoded; uniform shader low;
    float4 main(float2 p) {
      float4 o = original.eval(p);
      float w = lightWeight(o, 0.00001);
      if (w <= 0.0) return o;
      float4 c = encoded.eval(p), b = low.eval(p);
      float3 source = c.rgb / w;
      float3 blurred = b.a > 0.00001 ? b.rgb / b.a : source;
      float3 detail = clamp(float3(0.5) + source - blurred, 0.0, 1.0);
      return float4(decodeTone(detail) * w, o.a);
    }
  )");
  if (!encode_runtime || !combine_runtime) return nullptr;
  SkRuntimeShaderBuilder encode(encode_runtime);
  encode.child("inputImage") = raw(input);
  const auto encoded = render(target, input, encode.makeShader(), metrics);
  if (!encoded) return nullptr;
  const auto low = low_pass(target, effect, bounds, scale, quality, encoded, metrics);
  if (!low) return nullptr;
  SkRuntimeShaderBuilder result(combine_runtime);
  result.child("original") = raw(input);
  result.child("encoded") = raw(encoded);
  result.child("low") = raw(low);
  return result.makeShader();
}
} // namespace vecto::renderer::detail
