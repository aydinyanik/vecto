#include "skia_coherence_diffusion.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/edge_smoothing.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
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
#include <utility>

namespace vecto::renderer::detail {
namespace {
sk_sp<SkRuntimeEffect> compile(const char* source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!result.effect) std::fprintf(stderr, "Coherence diffusion shader: %s\n", result.errorText.c_str());
  return result.effect;
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
                                     SkSamplingOptions(SkFilterMode::kLinear)) : nullptr;
}
sk_sp<SkImage> render(SkSurface& target, const sk_sp<SkShader>& shader,
    int width, int height, SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  SkPaint paint; paint.setShader(shader); paint.setBlendMode(SkBlendMode::kSrc);
  surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
constexpr char kGaussian[] = R"(
uniform shader source;
uniform float2 axis;
uniform float sigma;
uniform int tapLimit;
half4 main(float2 p) {
    float stride = max(1.0, 3.0 * sigma / float(tapLimit));
    float taps = ceil(3.0 * sigma / stride);
    float4 sum = float4(0); float total = 0.0;
    for (int i = -24; i <= 24; ++i) {
        if (abs(float(i)) > taps) continue;
        float offset = float(i) * stride;
        float weight = exp(-.5 * offset * offset / (sigma * sigma));
        sum += float4(source.eval(p + axis * offset)) * weight;
        total += weight;
    }
    return half4(sum / total);
}
)";
constexpr char kStructure[] = R"(
uniform shader source;
float4 signal(float2 p) {
    float4 c = source.eval(p);
    float3 rgb = lightStraight(c, .00001);
    // Bounded analysis, including coverage for dark transparent silhouettes.
    // Signed/HDR working colors themselves are diffused without this transform.
    return float4(rgb / (1.0 + abs(rgb)) * lightWeight(c, .00001), c.a);
}
half4 main(float2 p) {
    float4 a = signal(p + float2(-1,-1)), b = signal(p + float2(0,-1));
    float4 c = signal(p + float2(1,-1)), d = signal(p + float2(-1,0));
    float4 f = signal(p + float2(1,0)), g = signal(p + float2(-1,1));
    float4 h = signal(p + float2(0,1)), i = signal(p + float2(1,1));
    float4 dx = (c + 2.0*f + i - a - 2.0*d - g) * .125;
    float4 dy = (g + 2.0*h + i - a - 2.0*b - c) * .125;
    return half4(dot(dx,dx), dot(dy,dy), dot(dx,dy), 1);
}
)";
constexpr char kTensor[] = R"(
uniform shader structure;
uniform float coherence;
half4 main(float2 p) {
    float3 j = structure.eval(p).rgb;
    float gap = length(float2(j.x - j.y, 2.0 * j.z));
    // Relative eigenvalue separation is contrast-independent coherence.
    float aligned = gap / max(j.x + j.y, .000001);
    float along = exp(-coherence * coherence / max(aligned * aligned, .000001));
    float delta = .999 * along;
    float contrast = (j.x - j.y) / max(gap, .000001);
    // Weickert eigenvalues: .001 across, .001 + .999*exp(...) along
    // the edge. The integrated structure tensor guides the whole solve.
    return half4(.001 + .5 * delta * (1.0 - contrast),
                 .001 + .5 * delta * (1.0 + contrast),
                 -delta * j.z / max(gap, .000001), 1);
}
)";
constexpr char kDiffuse[] = R"(
uniform shader source;
uniform shader tensor;
uniform float stepSize;
half4 main(float2 p) {
    float4 c = source.eval(p);
    float4 e = source.eval(p + float2(1,0)), w = source.eval(p - float2(1,0));
    float4 s = source.eval(p + float2(0,1)), n = source.eval(p - float2(0,1));
    float4 se = source.eval(p + float2(1,1)), sw = source.eval(p + float2(-1,1));
    float4 ne = source.eval(p + float2(1,-1)), nw = source.eval(p + float2(-1,-1));
    float3 d = tensor.eval(p).rgb;
    float3 de = .5 * (d + tensor.eval(p + float2(1,0)).rgb);
    float3 dw = .5 * (d + tensor.eval(p - float2(1,0)).rgb);
    float3 ds = .5 * (d + tensor.eval(p + float2(0,1)).rgb);
    float3 dn = .5 * (d + tensor.eval(p - float2(0,1)).rgb);
    // Conservative face fluxes discretize div(D grad(u)), including the
    // off-diagonal tensor term, rather than merely blurring along an angle.
    float4 east = de.x * (e - c) + .25 * de.z * (se + s - ne - n);
    float4 west = dw.x * (c - w) + .25 * dw.z * (s + sw - n - nw);
    float4 south = ds.y * (s - c) + .25 * ds.z * (se + e - sw - w);
    float4 north = dn.y * (c - n) + .25 * dn.z * (e + ne - w - nw);
    float4 result = c + stepSize * (east - west + south - north);
    // A local extremum limiter prevents the cross derivative's signed stencil
    // from ringing or producing negative coverage; it does not clamp HDR RGB.
    float4 lo = min(c, min(min(e,w), min(s,n)));
    float4 hi = max(c, max(max(e,w), max(s,n)));
    lo = min(lo, min(min(se,sw), min(ne,nw)));
    hi = max(hi, max(max(se,sw), max(ne,nw)));
    result = clamp(result, lo, hi);
    // Zero-alpha light keeps diffusing; other pixels without coverage clear.
    return result.a > 0.0 || (c.a <= 0.0 && lightWeight(c) > 0.0) ? half4(result) : half4(0);
}
)";
constexpr char kBlend[] = R"(
uniform shader source;
uniform shader diffused;
uniform float amount;
half4 main(float2 p) { return half4(mix(float4(source.eval(p)), float4(diffused.eval(p)), amount)); }
)";
sk_sp<SkImage> gaussian(SkSurface& target, sk_sp<SkImage> input, double sigma,
    core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  if (!input || sigma < .05) return input;
  static const auto program = compile(kGaussian);
  if (!program) return nullptr;
  for (const SkV2 axis : {SkV2{1,0}, SkV2{0,1}}) {
    SkRuntimeShaderBuilder builder(program);
    builder.child("source") = raw(input); builder.uniform("axis") = axis;
    builder.uniform("sigma") = static_cast<float>(sigma);
    builder.uniform("tapLimit") = quality == core::EvaluationQuality::interactive ? 8 :
                                  quality == core::EvaluationQuality::preview ? 16 : 24;
    input = render(target, builder.makeShader(), input->width(), input->height(), metrics);
    if (!input) return nullptr;
  }
  return input;
}
} // namespace
sk_sp<SkShader> coherence_diffusion_shader(SkSurface& target, const core::EdgeSmoothingSettings& settings,
    core::EvaluationQuality quality, const sk_sp<SkImage>& input, double pixel_scale, SceneDrawMetrics& metrics) {
  if (!input || settings.amount <= 0 || settings.diffusion_time <= 0) return raw(input);
  static const auto structure = compile((std::string(kLightAlphaSksl) + kStructure).c_str()), tensor = compile(kTensor);
  static const auto diffuse = compile((std::string(kLightAlphaSksl) + kDiffuse).c_str()), blend = compile(kBlend);
  if (!structure || !tensor || !diffuse || !blend) return nullptr;
  // The shared Edge Smoothing raster is capped at native source density.
  pixel_scale = std::clamp(pixel_scale, .000001, 1.0);
  const int width = input->width(), height = input->height();
  sk_sp<SkImage> guide;
  {
    auto analysis = gaussian(target, input, settings.noise_scale * pixel_scale, quality, metrics);
    if (!analysis) return nullptr;
    SkRuntimeShaderBuilder builder(structure); builder.child("source") = raw(analysis);
    analysis = render(target, builder.makeShader(), width, height, metrics);
    analysis = gaussian(target, analysis, settings.integration_scale * pixel_scale, quality, metrics);
    if (!analysis) return nullptr;
    SkRuntimeShaderBuilder diffusion_tensor(tensor); diffusion_tensor.child("structure") = raw(analysis);
    diffusion_tensor.uniform("coherence") = static_cast<float>(settings.coherence);
    guide = render(target, diffusion_tensor.makeShader(), width, height, metrics);
  }
  if (!guide) return nullptr;
  // Bounded explicit steps (<= .2) of a unit-eigenvalue diffusion tensor.
  // Scaling time by pixel_scale^2 keeps the solve in source-pixel coordinates.
  const double time = settings.diffusion_time * pixel_scale * pixel_scale;
  const int steps = std::max(1, static_cast<int>(std::ceil(time / .2)));
  std::array<sk_sp<SkSurface>, 2> buffers;
  auto current = input;
  for (int i = 0; i < steps; ++i) {
    SkRuntimeShaderBuilder builder(diffuse);
    builder.child("source") = raw(current); builder.child("tensor") = raw(guide);
    builder.uniform("stepSize") = static_cast<float>(time / steps);
    auto& surface = buffers[static_cast<std::size_t>(i % 2)];
    if (!surface) {
      surface = target.makeSurface(working_surface_info(width, height));
      if (!surface) return nullptr;
      ++metrics.effect_surface_allocations;
    }
    auto shader = builder.makeShader();
    if (!shader) return nullptr;
    SkPaint paint; paint.setShader(std::move(shader)); paint.setBlendMode(SkBlendMode::kSrc);
    surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
    current = surface->makeImageSnapshot();
    if (!current) return nullptr;
  }
  SkRuntimeShaderBuilder builder(blend);
  builder.child("source") = raw(input); builder.child("diffused") = raw(current);
  builder.uniform("amount") = static_cast<float>(settings.amount);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
