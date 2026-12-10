#include "skia_simulation_flow.hpp"

#include "skia_scene_draw_internal.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"

#include <cmath>
#include <cstdio>

namespace vecto::renderer::detail {
namespace {

// The velocity formulas match core::simulation_flow_velocity.
constexpr auto kAdvect = R"(
  uniform shader stateImage;
  uniform shader flowField;
  uniform int useField;
  uniform int shape;
  uniform float strength;
  uniform float angle;
  uniform float2 center;
  uniform float reach;
  uniform float2 size;
  uniform float4 outside;
  uniform int wrap;
  float2 velocity(float2 p, float a) {
    float c = cos(a);
    float s = sin(a);
    if (shape == 0) return float2(c, s);
    float2 offset = p - center;
    float distance = length(offset);
    if (distance < 0.000001) return float2(0.0);
    float2 u = offset / distance;
    float2 d = u;
    float speed = 1.0;
    float limit = max(reach, 0.000001);
    if (shape == 2) {
      d = float2(-u.y, u.x);
      speed = distance / limit;
    } else if (shape == 3) {
      d = float2(-u.y - u.x, u.x - u.y) * 0.70710678;
    } else if (shape == 4) {
      d = float2(-u.y, u.x);
      float core = limit * 0.2;
      speed = distance < core ? distance / core : core / distance;
    }
    return float2(d.x * c - d.y * s, d.x * s + d.y * c) * speed;
  }
  float4 cell(float2 q) {
    if (wrap != 0) q = mod(q, size);
    if (q.x < 0.0 || q.y < 0.0 || q.x >= size.x || q.y >= size.y) return outside;
    return stateImage.eval(floor(q) + 0.5);
  }
  float4 weights(float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return 0.5 * float4(-t3 + 2.0 * t2 - t, 3.0 * t3 - 5.0 * t2 + 2.0,
        -3.0 * t3 + 4.0 * t2 + t, t3 - t2);
  }
  float4 main(float2 p) {
    float s = strength;
    float a = angle;
    if (useField != 0) {
      float4 f = flowField.eval(p);
      s = f.r;
      a = f.g;
    }
    float2 from = p - velocity(p, a) * s;
    // Catmull-Rom over the raw channels: decoding a pair is linear, so the sum decodes
    // to the interpolated values, which are then clamped and encoded again.
    float2 x = from - 0.5;
    float2 base = floor(x);
    float2 t = x - base;
    float4 wx = weights(t.x);
    float4 wy = weights(t.y);
    float4 sum = float4(0.0);
    for (int j = 0; j < 4; ++j) {
      float4 row = float4(0.0);
      for (int i = 0; i < 4; ++i) {
        row += wx[i] * cell(base + float2(float(i) - 1.0, float(j) - 1.0) + 0.5);
      }
      sum += wy[j] * row;
    }
    float2 value = clamp(float2(sum.r + sum.g / 1024.0, sum.b + sum.a / 1024.0), 0.0, 1.0);
    float2 hi = floor(value * 1024.0) / 1024.0;
    float2 lo = clamp((value - hi) * 1024.0, 0.0, 1.0);
    return float4(hi.x, lo.x, hi.y, lo.y);
  }
)";

const sk_sp<SkRuntimeEffect>& runtime() {
  static const sk_sp<SkRuntimeEffect> compiled = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(kAdvect));
    if (!result.effect) std::fprintf(stderr, "Simulation Flow: %s\n", result.errorText.c_str());
    return std::move(result.effect);
  }();
  return compiled;
}

} // namespace

bool simulation_flow_active(const SimulationFlow& flow) noexcept {
  return flow.field || std::abs(flow.cells_per_step) > 1e-9;
}

bool advect_simulation_state(SkSurface& target, const sk_sp<SkImage>& state, const SimulationFlow& flow,
    SceneDrawMetrics& metrics) {
  if (!runtime() || !state) return false;
  SkRuntimeEffectBuilder builder(runtime());
  builder.child("stateImage") = state->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  builder.child("flowField") = flow.field ? flow.field : SkShaders::Color(SK_ColorTRANSPARENT);
  builder.uniform("useField") = flow.field ? 1 : 0;
  builder.uniform("shape") = int(flow.shape);
  builder.uniform("strength") = float(flow.cells_per_step);
  builder.uniform("angle") = float(flow.angle);
  builder.uniform("center") = SkV2{float(flow.center_x), float(flow.center_y)};
  builder.uniform("reach") = float(flow.reach);
  builder.uniform("size") = SkV2{float(state->width()), float(state->height())};
  builder.uniform("outside") = SkV4{flow.outside[0], flow.outside[1], flow.outside[2], flow.outside[3]};
  builder.uniform("wrap") = flow.wrap ? 1 : 0;
  auto shader = builder.makeShader();
  if (!shader) return false;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(std::move(shader));
  target.getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return true;
}

} // namespace vecto::renderer::detail
