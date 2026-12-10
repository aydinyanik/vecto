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


namespace vecto::renderer::detail::matte {
namespace {
// Guide colors: unpremultiplied linear light, where hair and background mix
// linearly (the color-line model's assumption). HDR values fold smoothly into
// [1, 2) so highlights neither clip nor dominate the windows.
constexpr auto guide_source = R"(
  uniform shader inputImage;
  half4 main(float2 p) {
    float4 c = float4(inputImage.eval(p));
    if (c.a <= 0.00001) return half4(0, 0, 0, 0.5);
    float3 v = max(c.rgb / c.a, float3(0));
    v = mix(v, 2.0 - 1.0 / max(v, float3(1)), step(1.0, v));
    return half4(half3(v), 0.5);
  }
)";
// Hint coverage from a Field map (.r) or a drawn capture (.a), as premultiplied gray.
constexpr auto reduce_guide_source = R"(
  uniform shader fine;
  half4 main(float2 p) {
    float2 b = 2.0 * p - 0.5;
    float3 s = float3(fine.eval(b).rgb) + float3(fine.eval(b + float2(1, 0)).rgb) +
               float3(fine.eval(b + float2(0, 1)).rgb) + float3(fine.eval(b + float2(1, 1)).rgb);
    return half4(half3(s * 0.25), 0.5);
  }
)";
// A coarse pixel is known when any child is and no child disagrees, so thin
// scribbles survive to the coarsest level and keep constraining the solve.
constexpr auto reduce_trimap_source = R"(
  uniform shader fine;
  half4 main(float2 p) {
    float2 b = 2.0 * p - 0.5;
    half2 s = max(max(fine.eval(b).rg, fine.eval(b + float2(1, 0)).rg),
                  max(fine.eval(b + float2(0, 1)).rg, fine.eval(b + float2(1, 1)).rg));
    return half4(s, 0, 1);
  }
)";
// One 3x3 color-line window (Levin et al.): alpha ~ a . (I - mu) + mean alpha,
// with a = (Sigma + eps)^-1 cov(I, alpha). Smoothness maps to eps on a log scale.
constexpr auto window_source = R"(
  float smoothEps(float s) { return exp2(mix(-19.93, -6.64, clamp(s, 0.0, 1.0))); }
  float3 solveWindow(float xx, float xy, float xz, float yy, float yz, float zz, float3 c, float e) {
    xx += e; yy += e; zz += e;
    float c00 = yy * zz - yz * yz, c01 = xz * yz - xy * zz, c02 = xy * yz - xz * yy;
    float c11 = xx * zz - xz * xz, c12 = xy * xz - xx * yz, c22 = xx * yy - xy * xy;
    float det = xx * c00 + xy * c01 + xz * c02;
    return float3(c00 * c.x + c01 * c.y + c02 * c.z, c01 * c.x + c11 * c.y + c12 * c.z,
                  c02 * c.x + c12 * c.y + c22 * c.z) / max(det, 1e-30);
  }
)";
// Over-relaxed Jacobi sweep of the matting Laplacian with known pixels fixed.
// The nine windows covering the pixel are rebuilt from 5x5 texels in registers,
// so no coefficient image (which would need float32 storage) is written.
// Alpha is stored as a half float with unbiased stochastic rounding: in weakly
// constrained regions each sweep's update is far below a half's step near 1
// (4.9e-4), so round-to-nearest would discard it and stall the solve.
constexpr auto iterate_source = R"(
  uniform shader state; uniform shader trimap; uniform shader smoothness; uniform float relax; uniform float seed;
  float roundHalf(float v, float2 p) {
    float q = exp2(floor(log2(max(v, 6.103515625e-5))) - 10.0);
    float r = fract(52.9829189 * fract(dot(p, float2(0.06711056, 0.00583715))) + seed);
    return floor(v / q + r) * q;
  }
  half4 main(float2 p) {
    float4 c = float4(state.eval(p));
    half2 t = trimap.eval(p).rg;
    if (t.r > 0.5 && t.g < 0.5) return half4(half3(c.rgb), 1);
    if (t.g > 0.5 && t.r < 0.5) return half4(half3(c.rgb), 0);
    float3 I[25]; float A[25];
    for (int y = 0; y < 5; ++y) for (int x = 0; x < 5; ++x) {
      float4 s = float4(state.eval(p + float2(float(x - 2), float(y - 2))));
      I[y * 5 + x] = s.rgb; A[y * 5 + x] = s.a;
    }
    float sum = 0;
    for (int wy = 0; wy < 3; ++wy) for (int wx = 0; wx < 3; ++wx) {
      float3 mu = float3(0); float pm = 0;
      for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) { mu += I[(wy + j) * 5 + wx + i]; pm += A[(wy + j) * 5 + wx + i]; }
      mu /= 9.0; pm /= 9.0;
      float3 cp = float3(0); float xx = 0, xy = 0, xz = 0, yy = 0, yz = 0, zz = 0;
      for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) {
        float3 d = I[(wy + j) * 5 + wx + i] - mu;
        cp += d * A[(wy + j) * 5 + wx + i];
        xx += d.x * d.x; xy += d.x * d.y; xz += d.x * d.z; yy += d.y * d.y; yz += d.y * d.z; zz += d.z * d.z;
      }
      float e = smoothEps(smoothness.eval(p + float2(float(wx - 1), float(wy - 1))).r);
      float3 a = solveWindow(xx / 9.0, xy / 9.0, xz / 9.0, yy / 9.0, yz / 9.0, zz / 9.0, cp / 9.0, e);
      sum += dot(a, c.rgb - mu) + pm;
    }
    return half4(half3(c.rgb), half(roundHalf(clamp(c.a + relax * (sum / 9.0 - c.a), 0.0, 1.0), p)));
  }
)";
// Guided upsampling: the four nearest coarse windows' linear models, applied
// to the fine guide colors and blended bilinearly, seed the finer solve.
constexpr auto upsample_source = R"(
  uniform shader coarse; uniform shader fine; uniform shader trimap; uniform shader smoothness;
  half4 main(float2 p) {
    float4 c = float4(fine.eval(p));
    half2 t = trimap.eval(p).rg;
    if (t.r > 0.5 && t.g < 0.5) return half4(half3(c.rgb), 1);
    if (t.g > 0.5 && t.r < 0.5) return half4(half3(c.rgb), 0);
    float2 u = p * 0.5 - 0.5; float2 k = floor(u); float2 f = u - k;
    float3 I[16]; float A[16];
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
      float4 s = float4(coarse.eval(k + float2(float(x) - 0.5, float(y) - 0.5)));
      I[y * 4 + x] = s.rgb; A[y * 4 + x] = s.a;
    }
    float v[4];
    for (int wy = 0; wy < 2; ++wy) for (int wx = 0; wx < 2; ++wx) {
      float3 mu = float3(0); float pm = 0;
      for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) { mu += I[(wy + j) * 4 + wx + i]; pm += A[(wy + j) * 4 + wx + i]; }
      mu /= 9.0; pm /= 9.0;
      float3 cp = float3(0); float xx = 0, xy = 0, xz = 0, yy = 0, yz = 0, zz = 0;
      for (int j = 0; j < 3; ++j) for (int i = 0; i < 3; ++i) {
        float3 d = I[(wy + j) * 4 + wx + i] - mu;
        cp += d * A[(wy + j) * 4 + wx + i];
        xx += d.x * d.x; xy += d.x * d.y; xz += d.x * d.z; yy += d.y * d.y; yz += d.y * d.z; zz += d.z * d.z;
      }
      float e = smoothEps(smoothness.eval(k + float2(float(wx) + 0.5, float(wy) + 0.5)).r);
      float3 a = solveWindow(xx / 9.0, xy / 9.0, xz / 9.0, yy / 9.0, yz / 9.0, zz / 9.0, cp / 9.0, e);
      v[wy * 2 + wx] = dot(a, c.rgb - mu) + pm;
    }
    float alpha = mix(mix(v[0], v[1], f.x), mix(v[2], v[3], f.x), f.y);
    return half4(half3(c.rgb), half(clamp(alpha, 0.0, 1.0)));
  }
)";
// Color estimates for Decontaminate: weight-premultiplied colors of clearly
// transparent (background) or clearly opaque (foreground) pixels, averaged down
// (push) and filled back up (pull).
constexpr auto background_seed_source = R"(
  uniform shader inputImage; uniform shader solved; uniform int foreground;
  half4 main(float2 p) {
    float4 c = float4(inputImage.eval(p));
    if (c.a <= 0.00001) return half4(0);
    // Only nearly transparent (or opaque) pixels; mixed rim colors would bias the estimate.
    float m = float(solved.eval(p).a);
    float w = clamp(foreground != 0 ? 10.0 * m - 9.0 : 1.0 - 10.0 * m, 0.0, 1.0); w *= w;
    return half4(half3(max(c.rgb / c.a, float3(0)) * w), half(w));
  }
)";
constexpr auto background_reduce_source = R"(
  uniform shader fine;
  half4 main(float2 p) {
    float2 b = 2.0 * p - 0.5;
    return half4((float4(fine.eval(b)) + float4(fine.eval(b + float2(1, 0))) +
                  float4(fine.eval(b + float2(0, 1))) + float4(fine.eval(b + float2(1, 1)))) * 0.25);
  }
)";
constexpr auto background_fill_source = R"(
  uniform shader level; uniform shader coarse;
  half4 main(float2 p) {
    float4 l = float4(level.eval(p));
    return half4(l + (1.0 - min(l.a, 1.0)) * float4(coarse.eval(p * 0.5)));
  }
)";
constexpr float kRelax = 1.8f;      // Jacobi over-relaxation; the scaled Laplacian's spectrum is within [0, 1].
constexpr int kCoarsestExtent = 24; // The coarsest level solves globally in few cheap passes.
} // namespace

sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Refine Matte: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}
// Solver images are read texel-exact; clamping repeats edge pixels, so border
// windows stay well posed.
sk_sp<SkShader> texels(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{}) : nullptr;
}
sk_sp<SkImage> render(SkSurface& target, int width, int height, const sk_sp<SkShader>& shader, SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) { ++metrics.effect_surface_failures; return nullptr; }
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, std::size_t(width) * height *working_surface_bytes_per_pixel());
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader);
  surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
Budget iterations(core::EvaluationQuality quality) {
  if (quality == core::EvaluationQuality::interactive) return {40, 6};
  if (quality == core::EvaluationQuality::preview) return {96, 12};
  return {160, 24};
}
sk_sp<SkShader> scaled(const sk_sp<SkShader>& shader, int level) {
  const float factor = float(1 << level);
  return shader->makeWithLocalMatrix(SkMatrix::Scale(1.f / factor, 1.f / factor));
}
std::vector<Level> pyramid(SkSurface& target, const sk_sp<SkImage>& input, sk_sp<SkImage> trimap, SceneDrawMetrics& metrics) {
  static const auto guide_runtime = compile(guide_source);
  static const auto reduce_guide_runtime = compile(reduce_guide_source);
  static const auto reduce_trimap_runtime = compile(reduce_trimap_source);
  if (!guide_runtime || !reduce_guide_runtime || !reduce_trimap_runtime || !input || !trimap) return {};
  const int width = input->width(), height = input->height();
  std::vector<Level> levels(1);
  levels[0].width = width; levels[0].height = height;
  SkRuntimeShaderBuilder guide(guide_runtime);
  guide.child("inputImage") = texels(input);
  levels[0].guide = render(target, width, height, guide.makeShader(), metrics);
  levels[0].trimap = std::move(trimap);
  if (!levels[0].guide) return {};
  while (std::max(levels.back().width, levels.back().height) > kCoarsestExtent && levels.size() < 14) {
    const auto& fine = levels.back();
    Level next{(fine.width + 1) / 2, (fine.height + 1) / 2, nullptr, nullptr};
    SkRuntimeShaderBuilder reduce_guide(reduce_guide_runtime); reduce_guide.child("fine") = texels(fine.guide);
    SkRuntimeShaderBuilder reduce_trimap(reduce_trimap_runtime); reduce_trimap.child("fine") = texels(fine.trimap);
    next.guide = render(target, next.width, next.height, reduce_guide.makeShader(), metrics);
    next.trimap = render(target, next.width, next.height, reduce_trimap.makeShader(), metrics);
    if (!next.guide || !next.trimap) return {};
    levels.push_back(std::move(next));
  }
  return levels;
}

sk_sp<SkImage> solve(SkSurface& target, const std::vector<Level>& levels, const sk_sp<SkShader>& smoothness, Budget budget,
    SceneDrawMetrics& metrics) {
  static const auto iterate_runtime = compile(std::string(window_source) + iterate_source);
  static const auto upsample_runtime = compile(std::string(window_source) + upsample_source);
  if (!iterate_runtime || !upsample_runtime || levels.empty() || !smoothness) return nullptr;
  const auto sweep = [&](const Level& level, int index, sk_sp<SkImage> state, int count) {
    const auto smooth = scaled(smoothness, index);
    for (int i = 0; i < count && state; ++i) {
      SkRuntimeShaderBuilder builder(iterate_runtime);
      builder.child("state") = texels(state); builder.child("trimap") = texels(level.trimap);
      builder.child("smoothness") = smooth; builder.uniform("relax") = kRelax;
      builder.uniform("seed") = float(std::fmod(i * 0.6180339887, 1.0));  // Golden-ratio offsets decorrelate sweeps.
      state = render(target, level.width, level.height, builder.makeShader(), metrics);
    }
    return state;
  };
  const int coarsest = int(levels.size()) - 1;
  auto solved = sweep(levels.back(), coarsest, levels.back().guide, budget.coarse);
  for (int index = coarsest - 1; index >= 0 && solved; --index) {
    const auto& level = levels[std::size_t(index)];
    SkRuntimeShaderBuilder builder(upsample_runtime);
    builder.child("coarse") = texels(solved); builder.child("fine") = texels(level.guide);
    builder.child("trimap") = texels(level.trimap); builder.child("smoothness") = scaled(smoothness, index + 1);
    solved = sweep(level, index, render(target, level.width, level.height, builder.makeShader(), metrics), budget.level);
  }
  return solved;
}

// Push-pull fill of clearly transparent pixels' colors over the whole image.
namespace {

sk_sp<SkImage> color_estimate(SkSurface& target, const std::vector<Level>& levels, const sk_sp<SkImage>& input,
                              const sk_sp<SkImage>& solved, bool foreground, SceneDrawMetrics& metrics) {
  static const auto seed_runtime = compile(background_seed_source);
  static const auto reduce_runtime = compile(background_reduce_source);
  static const auto fill_runtime = compile(background_fill_source);
  if (!seed_runtime || !reduce_runtime || !fill_runtime) return nullptr;
  std::vector<sk_sp<SkImage>> pushed(levels.size());
  SkRuntimeShaderBuilder seed(seed_runtime);
  seed.child("inputImage") = texels(input); seed.child("solved") = texels(solved);
  seed.uniform("foreground") = foreground ? 1 : 0;
  pushed[0] = render(target, levels[0].width, levels[0].height, seed.makeShader(), metrics);
  for (std::size_t i = 1; i < levels.size() && pushed[i - 1]; ++i) {
    SkRuntimeShaderBuilder reduce(reduce_runtime);
    // Outside the image carries no weight.
    reduce.child("fine") = pushed[i - 1]->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
    pushed[i] = render(target, levels[i].width, levels[i].height, reduce.makeShader(), metrics);
  }
  if (!pushed.back()) return nullptr;
  auto filled = pushed.back();
  for (std::size_t i = levels.size() - 1; i-- > 0;) {
    SkRuntimeShaderBuilder fill(fill_runtime);
    fill.child("level") = texels(pushed[i]);
    fill.child("coarse") = filled->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
    filled = render(target, levels[i].width, levels[i].height, fill.makeShader(), metrics);
    if (!filled) return nullptr;
  }
  return filled;
}

}  // namespace

sk_sp<SkImage> background_estimate(SkSurface& target, const std::vector<Level>& levels, const sk_sp<SkImage>& input,
                                   const sk_sp<SkImage>& solved, SceneDrawMetrics& metrics) {
  return color_estimate(target, levels, input, solved, false, metrics);
}

sk_sp<SkImage> foreground_estimate(SkSurface& target, const std::vector<Level>& levels, const sk_sp<SkImage>& input,
                                   const sk_sp<SkImage>& solved, SceneDrawMetrics& metrics) {
  return color_estimate(target, levels, input, solved, true, metrics);
}
} // namespace vecto::renderer::detail::matte
