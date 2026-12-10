#include "skia_fx_graph_merge.hpp"

#include "skia_blend_mode.hpp"

#include "vecto/core/evaluated_effect.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>

namespace vecto::renderer::detail {
namespace {

sk_sp<SkRuntimeEffect> make_runtime(const char* source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source));
  return result.effect;
}

// Normal: Front over Back by the Operator, then Blend and the channel toggles.
const sk_sp<SkRuntimeEffect>& normal_runtime() {
  static const auto runtime = make_runtime(R"(
    uniform shader back;
    uniform shader front;
    uniform int operation;
    uniform float additive;
    uniform float alphaGain;
    uniform float burnIn;
    uniform float gain;
    uniform float blend;
    uniform float4 channels;
    half4 main(float2 p) {
      half4 b = back.eval(p);
      half4 f = front.eval(p);
      half fa = f.a * alphaGain;
      half3 fc = f.rgb * gain;
      // Subtractive multiplies Front by its alpha again (a straight-alpha Front).
      fc = mix(fc * f.a, fc, additive);
      // Burn In keeps Back under Front without changing what Front adds.
      half hide = fa * (1 - burnIn);
      half x = 1;
      half y = 1 - hide;
      if (operation == 1) { x = b.a; y = 0; }
      else if (operation == 2) { x = 1 - b.a; y = 0; }
      else if (operation == 3) { x = b.a; y = 1 - hide; }
      else if (operation == 4) { x = 1 - b.a; y = 1 - hide; }
      else if (operation == 5) { x = 1 - b.a; y = 1; }
      else if (operation == 6) { x = 0; y = fa; }
      else if (operation == 7) { x = 0; y = 1 - fa; }
      half4 merged = half4(fc * x + b.rgb * y, min(fa * x + b.a * y, 1));
      merged = mix(b, merged, half(blend));
      return mix(b, merged, half4(channels));
    }
  )");
  return runtime;
}

// Front with Gain and Alpha Gain, for the other Apply Modes.
const sk_sp<SkRuntimeEffect>& gained_runtime() {
  static const auto runtime = make_runtime(R"(
    uniform shader front;
    uniform float alphaGain;
    uniform float gain;
    half4 main(float2 p) {
      half4 f = front.eval(p);
      return half4(f.rgb * gain, f.a) * alphaGain;
    }
  )");
  return runtime;
}

// Blend and the channel toggles after another Apply Mode drew into the result.
const sk_sp<SkRuntimeEffect>& mix_runtime() {
  static const auto runtime = make_runtime(R"(
    uniform shader back;
    uniform shader merged;
    uniform float blend;
    uniform float4 channels;
    half4 main(float2 p) {
      half4 b = back.eval(p);
      half4 m = mix(b, merged.eval(p), half(blend));
      return mix(b, m, half4(channels));
    }
  )");
  return runtime;
}

SkV4 channel_mask(const core::MergeSettings& merge) {
  return {merge.red ? 1.f : 0.f, merge.green ? 1.f : 0.f, merge.blue ? 1.f : 0.f, merge.alpha ? 1.f : 0.f};
}

}  // namespace

void draw_fx_graph_merge(SkSurface& current, const core::EvaluatedEffect& merge, sk_sp<SkShader> front) {
  if (!front) front = SkShaders::Color(SK_ColorTRANSPARENT);
  const auto& settings = merge.merge;
  const float blend = static_cast<float>(std::clamp(merge.opacity, 0.0, 1.0));
  const auto channels = channel_mask(settings);
  const auto back = current.makeImageSnapshot();
  if (!back) return;
  auto& canvas = *current.getCanvas();
  if (merge.blend_mode == core::BlendMode::normal) {
    const auto& runtime = normal_runtime();
    if (!runtime) return;
    SkRuntimeShaderBuilder builder(runtime);
    builder.child("back") = back->makeShader(SkSamplingOptions{});
    builder.child("front") = std::move(front);
    builder.uniform("operation") = static_cast<int>(settings.operation);
    builder.uniform("additive") = static_cast<float>(settings.subtractive_additive);
    builder.uniform("alphaGain") = static_cast<float>(settings.alpha_gain);
    builder.uniform("burnIn") = static_cast<float>(settings.burn_in);
    builder.uniform("gain") = static_cast<float>(settings.gain);
    builder.uniform("blend") = blend;
    builder.uniform("channels") = channels;
    SkPaint paint;
    paint.setShader(builder.makeShader());
    paint.setBlendMode(SkBlendMode::kSrc);
    canvas.drawPaint(paint);
    return;
  }
  const auto& gained = gained_runtime();
  if (!gained) return;
  SkRuntimeShaderBuilder prepared(gained);
  prepared.child("front") = std::move(front);
  prepared.uniform("alphaGain") = static_cast<float>(settings.alpha_gain);
  prepared.uniform("gain") = static_cast<float>(settings.gain);
  const bool all_channels = settings.red && settings.green && settings.blue && settings.alpha;
  SkPaint paint;
  paint.setShader(prepared.makeShader());
  apply_blend_mode(paint, merge.blend_mode);
  // Blend alone is the paint's opacity, as for every FX blend mode; channel toggles need Back.
  if (all_channels) paint.setAlphaf(blend);
  canvas.drawPaint(paint);
  if (all_channels) return;
  const auto& runtime = mix_runtime();
  if (!runtime) return;
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("back") = back->makeShader(SkSamplingOptions{});
  builder.child("merged") = current.makeImageSnapshot()->makeShader(SkSamplingOptions{});
  builder.uniform("blend") = blend;
  builder.uniform("channels") = channels;
  SkPaint mix;
  mix.setShader(builder.makeShader());
  mix.setBlendMode(SkBlendMode::kSrc);
  canvas.drawPaint(mix);
}

}  // namespace vecto::renderer::detail
