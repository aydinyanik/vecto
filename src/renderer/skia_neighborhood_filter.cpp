#include "skia_scene_draw_internal.hpp"
#include "skia_light_alpha_sksl.hpp"

#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <numbers>
#include <string>

namespace vecto::renderer::detail {
namespace {
// Eight bounded programs: ordinary reductions and a median sorting network for
// each supported size. Kernels/weights are uniforms, never compiled per gesture.
sk_sp<SkRuntimeEffect> neighborhood_runtime(int size, bool median) {
  static std::mutex mutex;
  static std::array<sk_sp<SkRuntimeEffect>, 8> cache;
  const std::lock_guard lock(mutex);
  auto& cached = cache[static_cast<std::size_t>((size - 3) / 2 + (median ? 4 : 0))];
  if (cached) return cached;
  const int taps = size * size;
  std::string source = std::string(kLightAlphaSksl) + "uniform shader inputImage; uniform float4 taps[" + std::to_string(taps) + "];";
  source += R"(
    uniform int count;
    uniform int operation;
    uniform float divisor;
    uniform float normalizationOffset;
    uniform float weightSum;
    uniform float strength;
    uniform float gain;
    uniform float resultOffset;
    uniform int clampResult;
    float3 straight(float4 c) { return lightStraight(c, 0.000001); }
    void order(inout float4 a, inout float4 b) {
      float4 low = min(a, b); b = max(a, b); a = low;
    }
    half4 main(float2 p) {
      float4 original = float4(inputImage.eval(p));
      if (count == 0 || strength == 0) return half4(original);
      float4 result = float4(0);
  )";
  if (median) {
    int padded = 1;
    while (padded < taps) padded *= 2;
    source += "float4 values[" + std::to_string(padded) + "];";
    for (int i = 0; i < padded; ++i) {
      const auto index = std::to_string(i);
      source += "values[" + index + "] = ";
      if (i < taps) source += index + " < count ? float4(inputImage.eval(p + taps[" + index + "].xy)) : ";
      source += "float4(65504);";
    }
    // Constant-index bitonic network: O(n log² n), per-channel, no dynamic GPU
    // array indexing requirement and no CPU image readback. Even masks average
    // the two middle samples rather than biasing toward a brighter sample.
    for (int k = 2; k <= padded; k *= 2) for (int j = k / 2; j > 0; j /= 2)
      for (int i = 0; i < padded; ++i) {
        const int other = i ^ j;
        if (other <= i) continue;
        const int a = (i & k) == 0 ? i : other, b = (i & k) == 0 ? other : i;
        source += "order(values[" + std::to_string(a) + "], values[" + std::to_string(b) + "]);";
      }
    for (int i = 0; i < taps; ++i) {
      const auto index = std::to_string(i);
      source += "if (" + index + " == (count - 1) / 2) result += values[" + index + "] * 0.5;";
      source += "if (" + index + " == count / 2) result += values[" + index + "] * 0.5;";
    }
  } else {
    source += "float4 lowest = float4(65504), highest = float4(-65504), product = float4(1);";
    source += "for (int i = 0; i < " + std::to_string(taps) + "; ++i) {";
    source += R"(
      if (i < count) {
        float4 sample = float4(inputImage.eval(p + taps[i].xy));
        if (operation >= 5) sample = float4(straight(sample), sample.a);
        result += sample * taps[i].z;
        lowest = min(lowest, sample); highest = max(highest, sample);
        // F16 surfaces have finite range, including with Clamp Result disabled.
        product = clamp(product * sample, float4(-65504), float4(65504));
      }
    }
    if (operation == 0) {
      result.a = abs(weightSum) < 0.000001 ? original.a : result.a / weightSum;
    } else if (operation == 1) result /= float(count);
    else if (operation == 2) result = lowest;
    else if (operation == 3) result = highest;
    else {
      float3 rgb = result.rgb;
      if (operation == 5) rgb = highest.rgb - lowest.rgb;
      if (operation == 6 || operation == 7) rgb = straight(original) - result.rgb / float(count);
      if (operation == 7) rgb = abs(rgb);
      if (operation == 8) rgb = product.rgb;
      result = float4(rgb * lightWeight(original, 0.000001), original.a);
    }
    )";
  }
  source += R"(
    // Divisor and offsets shape color; coverage follows the spatial aggregate.
    result.rgb /= divisor;
    result.a = clamp(result.a, 0.0, 1.0);
    // Without coverage on either side, a zero-alpha light centre weights offsets and the clamp.
    float w = result.a > 0.0 || original.a > 0.0 ? result.a : lightWeight(original);
    result.rgb += normalizationOffset * w;
    result.rgb = result.rgb * gain + resultOffset * w;
    result = original + strength * (result - original);
    result.a = clamp(result.a, 0.0, 1.0);
    w = result.a > 0.0 || original.a > 0.0 ? result.a : lightWeight(original);
    if (w <= 0.0) return half4(0);
    if (clampResult != 0) result.rgb = clamp(result.rgb, float3(0), float3(w));
    return half4(clamp(result, float4(-65504), float4(65504)));
  })";
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!compiled.effect)
    std::fprintf(stderr, "Neighborhood Filter shader compilation failed: %s\n", compiled.errorText.c_str());
  cached = std::move(compiled.effect);
  return cached;
}
}  // namespace

sk_sp<SkShader> neighborhood_shader(const core::EvaluatedEffect& effect,
    double raster_scale, const sk_sp<SkImage>& input_image) {
  if (!input_image || effect.neighborhood.strength == 0) return nullptr;
  const auto& n = effect.neighborhood;
  const int size = core::neighborhood_width(n.size);
  const auto runtime = neighborhood_runtime(size, n.combine == core::NeighborhoodCombine::median);
  if (!runtime) return nullptr;
  std::array<float, core::kNeighborhoodCells * 4> taps{};
  int count{};
  double sum{};
  const auto angle = n.direction * std::numbers::pi / 180.;
  const double c = std::cos(angle) * n.distance * raster_scale;
  const double s = std::sin(angle) * n.distance * raster_scale;
  const bool weighted = n.combine == core::NeighborhoodCombine::weighted_sum;
  const bool difference = n.combine == core::NeighborhoodCombine::difference ||
                          n.combine == core::NeighborhoodCombine::absolute_difference;
  for (int y = -size / 2; y <= size / 2; ++y) for (int x = -size / 2; x <= size / 2; ++x) {
    const auto cell = core::neighborhood_cell(x, y);
    const double weight = weighted ? n.weights[cell] * ((x || y) ? n.depth : 1.) : 1.;
    if ((weighted && weight == 0) || (!weighted && !n.enabled[cell]) || (difference && !x && !y)) continue;
    const auto offset = static_cast<std::size_t>(count++) * 4;
    taps[offset] = static_cast<float>(c * x - s * y);
    taps[offset + 1] = static_cast<float>(s * x + c * y);
    taps[offset + 2] = static_cast<float>(weight);
    sum += weight;
  }
  double divisor = 1.;
  // A zero convolution is black (with source coverage); an empty mask bypasses.
  if (weighted && count == 0) count = 1;
  if (n.normalize == core::NeighborhoodNormalize::custom) divisor = n.divisor;
  else if (weighted && n.normalize == core::NeighborhoodNormalize::automatic && std::abs(sum) >= .000001)
    divisor = sum;
  SkRuntimeEffectBuilder builder(runtime);
  builder.uniform("taps").set(taps.data(), size * size * 4);
  builder.uniform("count") = count;
  if (n.combine != core::NeighborhoodCombine::median) {
    builder.uniform("operation") = static_cast<int>(n.combine);
    builder.uniform("weightSum") = static_cast<float>(sum);
  }
  builder.uniform("divisor") = static_cast<float>(divisor);
  builder.uniform("normalizationOffset") = static_cast<float>(n.normalize == core::NeighborhoodNormalize::custom ? n.offset : 0.);
  builder.uniform("strength") = static_cast<float>(n.strength);
  builder.uniform("gain") = static_cast<float>(n.gain);
  builder.uniform("resultOffset") = static_cast<float>(n.result_offset);
  builder.uniform("clampResult") = n.clamp ? 1 : 0;
  builder.child("inputImage") = input_image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  return builder.makeShader();
}
}  // namespace vecto::renderer::detail
