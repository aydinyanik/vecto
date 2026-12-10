#include "skia_video_retime.hpp"
#include "skia_optical_flow.hpp"
#include "skia_flow_cache.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/playback_cache.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cmath>
#include <list>
#include <mutex>

namespace vecto::renderer::detail {
namespace {
FlowSettings flow_settings(const core::VideoRetimeDraw& retime, const sk_sp<SkImage>& a, float device_width) {
  // The viewport uses the authored tier too: a pair costs about a millisecond, and
  // matching tiers keep scrubbed frames identical to settled and exported ones.
  const int tier = static_cast<int>(retime.quality);
  FlowSettings settings;
  constexpr int kShift[] = {2, 1, 0}, kIterations[] = {4, 6, 10}, kRefineLevels[] = {0, 1, 2}, kRefineIterations[] = {0, 3, 5};
  settings.downscale_shift = kShift[tier];
  settings.search_iterations = kIterations[tier];
  settings.refine_levels = kRefineLevels[tier];
  settings.refine_iterations = kRefineIterations[tier];
  constexpr int kCoarsest[] = {96, 48, 24};
  settings.coarsest_extent = kCoarsest[static_cast<int>(retime.range)];
  // Quantized so slider drags reuse estimates at a useful granularity.
  settings.smoothness = std::round(std::clamp(retime.smoothness, 0.F, 1.F) * 20) / 20;
  // Never estimate finer than the clip appears on screen; resolved to a shift so
  // the cache key changes only at power-of-two zoom steps.
  while (device_width > 0 && settings.downscale_shift < 4 &&
         float(a->width() >> settings.downscale_shift) > std::max(device_width, 128.F) * 2) ++settings.downscale_shift;
  return settings;
}

// One fullscreen pass per output frame: bidirectional backward warp using the
// intermediate-flow approximation, forward/backward consistency occlusion
// weights, scene-cut fallback and shutter integration along the flow.
constexpr const char* kSynthesis = R"(
  uniform shader a; uniform shader b; uniform shader flow; uniform shader residual;
  uniform float t; uniform float scale; uniform float shutter; uniform float samples;
  uniform float mode; uniform float cut; uniform float tau;
  float4 flowAt(float2 p) { return float4(flow.eval(p * scale)) / scale; }
  // Exact backward warp at time tt: the A pixel x that reaches p satisfies
  // x + tt*F_ab(x) = p, the B pixel y satisfies y + (1-tt)*F_ba(y) = p. Fixed-point
  // iteration inverts the forward flows per pixel, so independently moving objects
  // and static backgrounds each sample their own motion (no double images).
  float4 synth(float2 p, float tt) {
    float2 pa = p - tt * flowAt(p).rg, pb = p - (1 - tt) * flowAt(p).ba;
    for (int i = 0; i < 6; ++i) { pa = p - tt * flowAt(pa).rg; pb = p - (1 - tt) * flowAt(pb).ba; }
    float2 fa = flowAt(pa).rg, fb = flowAt(pb).ba;
    // Non-convergence means p is not visible from that frame (disocclusion);
    // forward/backward disagreement marks occluded source pixels.
    float ra = length(pa + tt * fa - p), rb = length(pb + (1 - tt) * fb - p);
    float ca = length(fa + flowAt(pa + fa).ba), cb = length(fb + flowAt(pb + fb).rg);
    float wa = (1 - clamp(tt, 0, 1)) / (1 + .25 * ca * ca + ra * ra);
    float wb = clamp(tt, 0, 1) / (1 + .25 * cb * cb + rb * rb);
    float4 colorA = float4(a.eval(pa)), colorB = float4(b.eval(pb));
    float total = wa + wb;
    if (total < 1e-4) return mix(colorA, colorB, clamp(tt, 0, 1));
    return (wa * colorA + wb * colorB) / total;
  }
  half4 main(float2 p) {
    if (mode < .5) return half4(mix(float4(a.eval(p)), float4(b.eval(p)), t));
    // A hard cut: motion compensation barely lowers the luma residual.
    float2 r = float2(residual.eval(float2(.5)).rg);
    // Both: a large frame-to-frame change that motion compensation cannot explain.
    // Low-motion or noisy footage has a small change and never counts as a cut.
    if (cut > .5 && r.y > .04 && r.x > tau * r.y) return t < .5 ? a.eval(p) : b.eval(p);
    if (samples < 1.5) return half4(synth(p, t));
    float4 sum = float4(0);
    for (int i = 0; i < 32; ++i) {
      if (float(i) >= samples) break;
      sum += synth(p, t + shutter * ((float(i) + .5) / samples - .5));
    }
    return half4(sum / samples);
  }
)";
constexpr const char* kDebug = R"(
  uniform shader flow; uniform float scale; uniform float mode; uniform float cell; uniform float range;
  float4 flowAt(float2 p) { return float4(flow.eval(p * scale)) / scale; }
  half4 main(float2 p) {
    float4 f = flowAt(p);
    if (mode < 1.5) {
      float hue = atan(f.g, f.r) / 6.2831853;
      float3 rgb = clamp(abs(fract(hue + float3(0, 2. / 3., 1. / 3.)) * 6 - 3) - 1, 0, 1);
      return half4(half3(mix(float3(1), rgb, clamp(length(f.rg) / range, 0, 1)) * .85), .85);
    }
    if (mode < 2.5) {
      float2 c = (floor(p / cell) + .5) * cell, v = flowAt(c).rg;
      float2 d = p - c;
      float h = clamp(dot(d, v) / max(dot(v, v), 1e-4), 0, 1);
      float w = cell * .05;
      float a = max(1 - smoothstep(w, w + 1, length(d - v * h)), 1 - smoothstep(2 * w, 2 * w + 1, length(d - v)));
      return half4(half3(1, .85, .1) * half(a), half(a));
    }
    float error = length(f.rg + flowAt(p + f.rg).ba);
    float o = clamp(error * .5, 0, 1) * .8;
    return half4(half(o), 0, 0, half(o));
  }
)";
} // namespace

bool draw_retime_flow_debug(SkCanvas& canvas, const core::DrawItem& item, std::uint8_t mode, const SkMatrix& image_to_device,
    SceneDrawMetrics& metrics) {
  const auto& retime = item.video_retime;
  if (!mode || !retime || !retime->next || !item.image_pixels ||
      retime->interpolation != core::VideoInterpolation::optical_flow) return false;
  static const auto debug = SkRuntimeEffect::MakeForShader(SkString(kDebug)).effect;
  const auto a = resident_image(canvas, item.image_pixels, metrics);
  const auto b = resident_image(canvas, retime->next, metrics);
  if (!debug || !a || !b || a->dimensions() != b->dimensions()) return false;
  const float device_width = image_to_device.mapRect(SkRect::MakeIWH(a->width(), a->height())).width();
  const auto field = cached_flow(canvas, item, a, b, flow_settings(*retime, a, device_width), metrics);
  if (!field) return false;
  SkRuntimeShaderBuilder builder(debug);
  builder.child("flow") = field->flow->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
  builder.uniform("scale") = field->scale;
  builder.uniform("mode") = float(mode);
  // Arrow cells stay about 24 device pixels apart at any zoom.
  builder.uniform("cell") = std::max(4.F, 24.F * float(a->width()) / std::max(device_width, 1.F));
  builder.uniform("range") = std::max(4.F, .02F * std::hypot(float(a->width()), float(a->height())));
  SkPaint paint; paint.setShader(builder.makeShader());
  if (!paint.getShader()) return false;
  SkAutoCanvasRestore restore(&canvas, true);
  canvas.concat(image_to_device);
  canvas.drawRect(SkRect::MakeIWH(a->width(), a->height()), paint);
  ++metrics.draw_calls;
  return true;
}

sk_sp<SkImage> retimed_image(SkCanvas& canvas, const core::DrawItem& item, float device_width, SceneDrawMetrics& metrics) {
  const auto& retime = item.video_retime;
  if (!retime || !retime->next || !item.image_pixels) return {};
  static const auto synthesis = SkRuntimeEffect::MakeForShader(SkString(kSynthesis)).effect;
  if (!synthesis) return {};
  const auto a = resident_image(canvas, item.image_pixels, metrics);
  const auto b = resident_image(canvas, retime->next, metrics);
  if (!a || !b || a->dimensions() != b->dimensions()) return {};
  const bool flow_mode = retime->interpolation == core::VideoInterpolation::optical_flow;
  std::optional<FlowField> field;
  if (flow_mode) {
    field = cached_flow(canvas, item, a, b, flow_settings(*retime, a, device_width), metrics);
    if (!field) return {};
  }
  auto surface = canvas.makeSurface(working_surface_info(a->width(), a->height()));
  if (!surface) return {};
  const SkSamplingOptions linear(SkFilterMode::kLinear);
  SkRuntimeShaderBuilder builder(synthesis);
  builder.child("a") = a->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, linear);
  builder.child("b") = b->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, linear);
  builder.child("flow") = field ? field->flow->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, linear)
                                : SkShaders::Color(SK_ColorTRANSPARENT);
  builder.child("residual") = field ? field->residual->makeRawShader(SkSamplingOptions{})
                                    : SkShaders::Color(SK_ColorTRANSPARENT);
  builder.uniform("t") = retime->fraction;
  builder.uniform("scale") = field ? field->scale : 1.F;
  builder.uniform("shutter") = retime->shutter;
  builder.uniform("samples") = retime->shutter > 1e-3F ? float(std::clamp(retime->blur_samples, 2, 32)) : 1.F;
  builder.uniform("mode") = flow_mode ? 1.F : 0.F;
  builder.uniform("cut") = retime->cut_detect ? 1.F : 0.F;
  // Compensated/uncompensated residual ratio above which the pair is a hard cut.
  builder.uniform("tau") = .25F + .5F * std::clamp(retime->cut_threshold, 0.F, 1.F);
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(builder.makeShader());
  if (!paint.getShader()) return {};
  surface->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls; ++metrics.retime_syntheses;
  return surface->makeImageSnapshot();
}

void clear_retime_cache() noexcept { clear_flow_cache(); }
} // namespace vecto::renderer::detail
