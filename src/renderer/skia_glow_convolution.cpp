#include "skia_glow_convolution.hpp"

#include "skia_bevel_distance.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"

#include "include/core/SkBlender.h"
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
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::renderer::detail {
namespace {

// The halo is accumulated on a reduced grid of at most this many texels (8 MiB in
// F16); the sharp, sub-texel part of the kernel is added at full resolution.
constexpr double kGridBudget = 1024.0 * 1024.0;
// Kernel components narrower than this (in grid texels) are not blurred.
constexpr double kSmallestBlur = 0.75;
constexpr int kMaxComponents = 8;
constexpr int kMaxDownsampleTaps = 8;
// Wider blurs run on halved copies of the level.
constexpr double kMaxDirectSigma = 4.0;
// Edge halos combine as a p-norm: one edge keeps exp(-d/R) exactly, overlapping
// halos blend smoothly between Max (no added energy) and a plain sum.
constexpr double kEdgeCombinePower = 2.0;

// A Gaussian component of the kernel: its sigma as a fraction of Radius, and weight.
struct Component final {
  double sigma{};
  double weight{};
};

struct Kernel final {
  std::vector<Component> components;
  // The narrowest component; the blur ladder steps up from it by sqrt(2).
  double base{};
};

// Exponential Glow: a nonnegative minimax fit whose straight-edge response is
// exp(-distance / Radius) within 0.2% over eight decay lengths. Sigmas step by sqrt(2).
Kernel exponential_kernel() {
  constexpr std::array weights{0.049058, 0.0, 0.076057, 0.035828, 0.228747, 0.192490, 0.263120, 0.132081, 0.022618};
  Kernel kernel{.base = 0.2};
  for (std::size_t i = 0; i < weights.size(); ++i)
    if (weights[i] > 0) kernel.components.push_back({0.2 * std::pow(std::sqrt(2.0), double(i)), weights[i]});
  return kernel;
}

Kernel light_kernel(const core::EvaluatedEffect& effect) {
  if (effect.type == core::EffectType::bloom) {
    // A compact core and three successively broader halos, mixed by Halo Balance.
    const double balance = std::clamp(effect.bloom_balance, 0.0, 1.0);
    return {{{0.125, 1 - balance}, {0.25, balance / 3}, {0.5, balance / 3}, {1.0, balance / 3}}, 0.125};
  }
  if (effect.type == core::EffectType::halation) {
    // A broad halo less a narrow one isolates the fringe beside bright edges.
    return {{{0.25, -1.0}, {1.0, 1.0}}, 0.25};
  }
  return exponential_kernel();
}

int light_kind(const core::EvaluatedEffect& effect) {
  if (effect.type == core::EffectType::bloom) return 1;
  if (effect.type == core::EffectType::halation) return 2;
  return 0;
}

double spread_base(const core::EvaluatedEffect& effect) {
  return effect.type == core::EffectType::exponential_glow ? effect.spread_radius : 0.0;
}

// The authored range of a property, including a Field driving it.
std::pair<double, double> property_range(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  for (const auto& map : effect.parameter_maps)
    if (map.property == property) return {std::min(map.minimum, map.maximum), std::max(map.minimum, map.maximum)};
  return {base, base};
}

sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Glow convolution shader: %s\n", result.errorText.c_str());
  return result.effect;
}

// Splits each emitting pixel's components between the blur ladder levels around
// them (in log sigma) and the unblurred sharp part. Radius belongs to the emitter.
constexpr const char* kWeightSource = R"(
  uniform float compSigma[8]; uniform float compWeight[8];
  uniform float ladderBase; uniform float lowestLevel; uniform float lowestSigma;
  uniform int edgeEmission; uniform float combinePower;
  // An edge emits one unit per unit of length. The kernel's straight-edge profile
  // integrates to 2 * Radius, so scaling by it starts every edge's halo at full value.
  float emitterGain(float r) { return edgeEmission != 0 ? 2 * r : 1; }
  float levelWeight(float r, float level) {
    float w = 0;
    for (int j = 0; j < 8; ++j) {
      float s = compSigma[j] * r;
      if (s >= lowestSigma) w += compWeight[j] * max(1 - abs(2 * log2(s / ladderBase) - level), 0);
      else if (level == lowestLevel) w += compWeight[j] * s / lowestSigma;
    }
    return w * emitterGain(r);
  }
  float sharpWeight(float r) {
    float w = 0;
    for (int j = 0; j < 8; ++j) {
      float s = compSigma[j] * r;
      if (s < lowestSigma) w += compWeight[j] * (1 - s / lowestSigma);
    }
    return w * emitterGain(r);
  }
)";

// Spread grows the emitter by a constant-brightness core, measured from the
// emitting boundary with that boundary's Spread.
const sk_sp<SkRuntimeEffect>& spread_runtime() {
  static const auto runtime = compile(R"(
    uniform shader image; uniform shader seeds; uniform shader spread;
    uniform float gridScale; uniform float pixelScale;
    float2 position(float4 seed) { return (seed.rg * 512 + float2(seed.b, (seed.a - .5) * 2)) * 8; }
    float4 main(float2 p) {
      float4 own = image.eval(p);
      float4 seed = seeds.eval(p * gridScale);
      if (seed.a <= 0) return own;
      float2 edge = position(seed) / gridScale;
      float reach = clamp(max(spread.eval(edge).r * pixelScale, 0) - length(p - edge) + .5, 0, 1);
      if (reach <= 0) return own;
      float4 color = float4(0);
      for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
        float4 c = image.eval(edge + float2(x, y));
        if (c.a > color.a) color = c;
      }
      return max(own, color * reach);
    }
  )");
  return runtime;
}

// Exponential Glow emits from the silhouette's edges: the alpha gradient integrates
// to the edge's coverage across it, whatever the stroke or shape thickness. The edge
// carries the local straight color of the source.
const sk_sp<SkRuntimeEffect>& edge_runtime() {
  static const auto runtime = compile(R"(
    uniform shader source; uniform float gain;
    float4 main(float2 p) {
      float dx = source.eval(p + float2(.5, 0)).a - source.eval(p - float2(.5, 0)).a;
      float dy = source.eval(p + float2(0, .5)).a - source.eval(p - float2(0, .5)).a;
      float g = length(float2(dx, dy)) * gain;
      if (g <= 0) return float4(0);
      float4 sum = float4(0);
      for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) sum += source.eval(p + float2(x, y));
      return float4(sum.rgb / max(sum.a, .0001) * g, g);
    }
  )");
  return runtime;
}

const sk_sp<SkRuntimeEffect>& downsample_runtime() {
  static const auto runtime = compile(R"(
    uniform shader source; uniform float gridScale; uniform int taps;
    float4 main(float2 q) {
      float2 origin = q / gridScale;
      float4 sum = float4(0);
      for (int y = 0; y < 8; ++y) {
        if (y >= taps) break;
        for (int x = 0; x < 8; ++x) {
          if (x >= taps) break;
          sum += source.eval(origin + ((float2(x, y) + .5) / float(taps) - .5) / gridScale);
        }
      }
      return sum / float(taps * taps);
    }
  )");
  return runtime;
}

const sk_sp<SkRuntimeEffect>& level_runtime() {
  static const auto runtime = compile(std::string(kWeightSource) + R"(
    uniform shader emission; uniform shader radius;
    uniform float gridScale; uniform float pixelScale; uniform float level; uniform float polarity;
    float4 main(float2 q) {
      float r = max(radius.eval(q / gridScale).r * pixelScale, 0) / combinePower;
      float w = levelWeight(r, level) * polarity;
      return w > 0 ? emission.eval(q) * w : float4(0);
    }
  )");
  return runtime;
}

// Halving with a separable [1 3 3 1] / 8 filter, four bilinear taps: it keeps the light
// of thin edges at any phase and stays close to round, unlike a 2x2 box.
const sk_sp<SkRuntimeEffect>& halve_runtime() {
  static const auto runtime = compile(R"(
    uniform shader image;
    float4 main(float2 p) {
      float2 q = p * 2;
      return (image.eval(q + float2(-.75, -.75)) + image.eval(q + float2(.75, -.75)) +
              image.eval(q + float2(-.75, .75)) + image.eval(q + float2(.75, .75))) * .25;
    }
  )");
  return runtime;
}

// One axis of a Gaussian carried to five sigma, so its tail is never cut short.
const sk_sp<SkRuntimeEffect>& blur_runtime() {
  static const auto runtime = compile(R"(
    uniform shader image; uniform float2 direction; uniform float sigma; uniform int reach;
    float4 main(float2 p) {
      float4 sum = float4(0);
      float total = 0;
      for (int i = -20; i <= 20; ++i) {
        if (i < -reach || i > reach) continue;
        float w = exp(-.5 * float(i * i) / (sigma * sigma));
        sum += image.eval(p + direction * float(i)) * w;
        total += w;
      }
      return sum / total;
    }
  )");
  return runtime;
}

// Enlarges a reduced level with a cubic B-spline from four bilinear taps; Skia's
// cubic image sampling would clamp HDR color to alpha.
const sk_sp<SkRuntimeEffect>& enlarge_runtime() {
  static const auto runtime = compile(R"(
    uniform shader small; uniform float factor;
    float4 main(float2 p) {
      float2 q = p / factor - .5, i = floor(q), f = q - i;
      float2 w0 = (1 - f) * (1 - f) * (1 - f) / 6, w1 = (4 - 6 * f * f + 3 * f * f * f) / 6;
      float2 w2 = (1 + 3 * f + 3 * f * f - 3 * f * f * f) / 6, w3 = f * f * f / 6;
      float2 g0 = w0 + w1, g1 = w2 + w3;
      float2 h0 = i + .5 - 1 + w1 / g0, h1 = i + .5 + 1 + w3 / g1;
      return g0.x * g0.y * small.eval(float2(h0.x, h0.y)) + g1.x * g0.y * small.eval(float2(h1.x, h0.y)) +
             g0.x * g1.y * small.eval(float2(h0.x, h1.y)) + g1.x * g1.y * small.eval(float2(h1.x, h1.y));
    }
  )");
  return runtime;
}

const sk_sp<SkRuntimeEffect>& light_runtime() {
  static const auto runtime = compile(std::string(kLightAlphaSksl) + kWeightSource + R"(
    uniform shader positive; uniform shader negative; uniform shader emission; uniform shader fill;
    uniform shader original; uniform shader radius; uniform shader intensity;
    uniform float pixelScale; uniform int lightKind; uniform int colorMode;
    uniform float4 coreColor; uniform float4 outerColor;
    uniform float saturation; uniform float warmth; uniform float protection;
    uniform float gridScale; uniform int smoothGrid;
    // The grid halo, resampled with a cubic B-spline from four bilinear taps on a
    // reduced grid. Skia's cubic image sampling would clamp HDR color to alpha.
    float4 halo(float2 p) {
      if (smoothGrid == 0) return positive.eval(p * gridScale) - negative.eval(p * gridScale);
      float2 q = p * gridScale - .5, i = floor(q), f = q - i;
      float2 w0 = (1 - f) * (1 - f) * (1 - f) / 6, w1 = (4 - 6 * f * f + 3 * f * f * f) / 6;
      float2 w2 = (1 + 3 * f + 3 * f * f - 3 * f * f * f) / 6, w3 = f * f * f / 6;
      float2 g0 = w0 + w1, g1 = w2 + w3;
      float2 h0 = i + .5 - 1 + w1 / g0, h1 = i + .5 + 1 + w3 / g1;
      float4 sum = float4(0);
      sum += g0.x * g0.y * (positive.eval(float2(h0.x, h0.y)) - negative.eval(float2(h0.x, h0.y)));
      sum += g1.x * g0.y * (positive.eval(float2(h1.x, h0.y)) - negative.eval(float2(h1.x, h0.y)));
      sum += g0.x * g1.y * (positive.eval(float2(h0.x, h1.y)) - negative.eval(float2(h0.x, h1.y)));
      sum += g1.x * g1.y * (positive.eval(float2(h1.x, h1.y)) - negative.eval(float2(h1.x, h1.y)));
      return sum;
    }
    float4 main(float2 p) {
      float amount = max(intensity.eval(p).r, 0);
      if (amount <= 0) return float4(0);
      float r = max(radius.eval(p).r * pixelScale, 0) / combinePower;
      float4 light = halo(p) + emission.eval(p) * sharpWeight(r);
      float energy = 1;
      if (edgeEmission != 0) {
        // Edges add their light: coverage saturates at one, and the summed energy
        // beyond it stays as HDR radiance. The covered source keeps its own color.
        light = max(light, float4(0));
        if (light.a > 0) light *= pow(light.a, 1 / combinePower) / light.a;
        if (light.a > 1) { energy = light.a; light /= light.a; }
        float4 inside = fill.eval(p);
        if (inside.a > light.a * energy) { light = inside; energy = 1; }
      } else {
        // A straight edge receives half of its kernel; double it so the halo starts
        // at full emission. A fully covered neighborhood saturates at unit coverage.
        light = max(light * 2, float4(0));
        if (light.a > 1) light /= light.a;
      }
      if (light.a <= 0 && max(max(light.r, light.g), light.b) <= 0) return float4(0);
      float3 rgb = light.rgb / max(light.a, .0001);
      float alpha = light.a;
      if (lightKind == 0) {
        // Both colors have exponential tails; there is no fixed-width color band.
        float4 tint = mix(outerColor, coreColor, alpha);
        if (colorMode == 1) { rgb *= tint.rgb; alpha *= tint.a; }
        if (colorMode == 2) { rgb = tint.rgb; alpha *= tint.a; }
      } else {
        float luminance = max(dot(rgb, float3(.2126, .7152, .0722)), 0);
        rgb = max(mix(float3(luminance), rgb, saturation), float3(0));
        if (colorMode == 1) { rgb *= outerColor.rgb; alpha *= outerColor.a; }
        if (colorMode == 2) { rgb = outerColor.rgb * luminance; alpha *= outerColor.a; }
        if (lightKind == 2) rgb *= mix(float3(1, .42, .08), float3(1, .015, .002), warmth);
      }
      float4 result = float4(rgb * alpha * energy, alpha);
      // Radiance may exceed 1 in linear F16; coverage remains a valid alpha.
      if (lightKind == 2) {
        float luminance = max(dot(lightStraight(original.eval(p)), float3(.2126, .7152, .0722)), 0);
        result *= 1 - protection * clamp(luminance, 0, 1);
      }
      return float4(result.rgb * amount, result.a * min(amount, 1));
    }
  )");
  return runtime;
}

// The light adds onto the accumulator without the [0,1] clamp of kPlus.
const sk_sp<SkBlender>& add_blender() {
  static const auto blender = [] {
    auto result = SkRuntimeEffect::MakeForBlender(SkString(R"(
      half4 main(half4 src, half4 dst) { return src + dst; }
    )"));
    if (!result.effect) std::fprintf(stderr, "Glow accumulation blender: %s\n", result.errorText.c_str());
    return result.effect ? result.effect->makeBlender(nullptr) : nullptr;
  }();
  return blender;
}

struct Ladder final {
  double base{};  // Sigma of level 0 in effect-raster pixels.
  int lowest{};
  int highest{-1};
  double lowest_sigma{1e30};
  std::vector<int> levels;
};

// Blur levels sigma_n = base * sqrt(2)^n that receive weight from some emitter.
Ladder make_ladder(const Kernel& kernel, double r_min, double r_max, double grid_scale) {
  Ladder ladder;
  if (r_max <= 0) return ladder;
  double widest = kernel.base;
  for (const auto& c : kernel.components) widest = std::max(widest, c.sigma);
  ladder.base = kernel.base * r_max;
  const auto level_of = [&](double sigma) { return 2 * std::log2(sigma / ladder.base); };
  ladder.highest = int(std::lround(level_of(widest * r_max)));
  int lowest = int(std::ceil(level_of(kSmallestBlur / grid_scale) - 1e-9));
  if (r_min > 0) lowest = std::max(lowest, int(std::floor(level_of(kernel.base * r_min) + 1e-9)));
  ladder.lowest = lowest;
  if (lowest > ladder.highest) return ladder;
  const auto sigma = [&](double n) { return ladder.base * std::pow(2.0, n / 2); };
  ladder.lowest_sigma = sigma(lowest);
  for (int n = lowest; n <= ladder.highest; ++n) {
    bool active = false;
    for (const auto& c : kernel.components) {
      if (c.weight == 0) continue;
      const double low = c.sigma * r_min, high = c.sigma * r_max;
      if (n == lowest && low < ladder.lowest_sigma) active = true;
      if (high >= ladder.lowest_sigma && std::max(low, ladder.lowest_sigma) < sigma(n + 1) && high > sigma(n - 1))
        active = true;
    }
    if (active) ladder.levels.push_back(n);
  }
  return ladder;
}

void bind_weights(SkRuntimeShaderBuilder& builder, const Kernel& kernel, const Ladder& ladder, bool edges) {
  std::array<float, kMaxComponents> sigmas{}, weights{};
  for (std::size_t j = 0; j < kernel.components.size() && j < sigmas.size(); ++j) {
    sigmas[j] = float(kernel.components[j].sigma);
    weights[j] = float(kernel.components[j].weight);
  }
  builder.uniform("compSigma").set(sigmas.data(), kMaxComponents);
  builder.uniform("compWeight").set(weights.data(), kMaxComponents);
  builder.uniform("ladderBase") = float(std::max(ladder.base, 1e-6));
  builder.uniform("lowestLevel") = float(ladder.lowest);
  builder.uniform("lowestSigma") = float(ladder.lowest_sigma);
  builder.uniform("edgeEmission") = int(edges);
  builder.uniform("combinePower") = float(edges ? kEdgeCombinePower : 1.0);
}

sk_sp<SkSurface> grid_surface(SkSurface& target, int width, int height, SceneDrawMetrics& metrics) {
  auto surface = target.makeSurface(working_info(width, height));
  if (!surface) {
    ++metrics.effect_surface_failures;
    return nullptr;
  }
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes =
      std::max(metrics.largest_effect_surface_bytes, std::size_t(width) * std::size_t(height) * 8);
  return surface;
}

bool fill(SkSurface& surface, sk_sp<SkShader> shader, SceneDrawMetrics& metrics) {
  if (!shader) return false;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(std::move(shader));
  surface.getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  return true;
}

sk_sp<SkShader> texels(const sk_sp<SkImage>& image) {
  return image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
}

sk_sp<SkImage> render_image(SkSurface& target, int width, int height, sk_sp<SkShader> shader,
    SceneDrawMetrics& metrics) {
  auto surface = grid_surface(target, width, height, metrics);
  if (!surface || !fill(*surface, std::move(shader), metrics)) return nullptr;
  return surface->makeImageSnapshot();
}

// A Gaussian blur of `sigma` grid texels, returned as a grid-resolution shader.
// Wide blurs run on halved copies so each axis needs at most 41 taps.
sk_sp<SkShader> blurred_level(SkSurface& target, sk_sp<SkImage> image, double sigma, SceneDrawMetrics& metrics) {
  int factor = 1;
  while (sigma / factor > kMaxDirectSigma) {
    SkRuntimeShaderBuilder builder(halve_runtime());
    builder.child("image") = image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
        SkSamplingOptions(SkFilterMode::kLinear));
    image = render_image(target, (image->width() + 1) / 2, (image->height() + 1) / 2, builder.makeShader(), metrics);
    if (!image) return nullptr;
    factor *= 2;
  }
  // Halving adds (factor^2 - 1) / 4 of variance and the B-spline enlargement factor^2 / 3.
  const double spent = (factor * factor - 1) / 4.0 + factor * factor / 3.0;
  const double small = factor > 1
      ? std::sqrt(std::max(sigma * sigma - spent, 0.25 * factor * factor)) / factor
      : sigma;
  for (const SkV2 direction : {SkV2{1, 0}, SkV2{0, 1}}) {
    SkRuntimeShaderBuilder builder(blur_runtime());
    builder.child("image") = texels(image);
    builder.uniform("direction") = direction;
    builder.uniform("sigma") = float(small);
    builder.uniform("reach") = std::min(20, int(std::ceil(5 * small)));
    image = render_image(target, image->width(), image->height(), builder.makeShader(), metrics);
    if (!image) return nullptr;
  }
  if (factor == 1) return texels(image);
  SkRuntimeShaderBuilder builder(enlarge_runtime());
  builder.child("small") = image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  builder.uniform("factor") = float(factor);
  return builder.makeShader();
}

// The emitting light, optionally grown by Spread, as a full-resolution shader.
sk_sp<SkShader> emission_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, const sk_sp<SkImage>& input, bool spreads, SceneDrawMetrics& metrics) {
  auto image = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  if (!spreads) return image;
  const auto runtime = spread_runtime();
  const auto distance = bevel_distance_image(target, input, false, metrics, kGridBudget, 0.0, true);
  if (!runtime || !distance.image) return nullptr;
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("image") = image;
  builder.child("seeds") = distance.image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  builder.child("spread") = effect_parameter(effect, "spread_radius", spread_base(effect), bounds, scale);
  builder.uniform("gridScale") = distance.scale;
  builder.uniform("pixelScale") = float(scale);
  return builder.makeShader();
}

}  // namespace

sk_sp<SkShader> distance_light_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, const sk_sp<SkImage>& input, const sk_sp<SkImage>& original,
    SceneDrawMetrics& metrics) {
  if (!input || !original || !light_runtime() || !level_runtime() || !downsample_runtime() || !add_blender() ||
      !edge_runtime())
    return nullptr;
  const bool spreads = property_range(effect, "spread_radius", spread_base(effect)).second > 0;
  const auto source = emission_shader(target, effect, bounds, scale, input, spreads, metrics);
  if (!source) return nullptr;
  const bool edges = effect.type == core::EffectType::exponential_glow;
  sk_sp<SkShader> emission = source;
  if (edges) {
    SkRuntimeShaderBuilder builder(edge_runtime());
    builder.child("source") = source;
    builder.uniform("gain") = 1.f;
    emission = builder.makeShader();
    if (!emission) return nullptr;
  }
  const auto radius = effect_parameter(effect, "blur_radius", effect.blur_radius, bounds, scale);
  const Kernel kernel = light_kernel(effect);
  const auto [authored_min, authored_max] = property_range(effect, "blur_radius", effect.blur_radius);
  const double power = edges ? kEdgeCombinePower : 1.0;
  const double r_min = std::max(authored_min, 0.0) * scale / power, r_max = std::max(authored_max, 0.0) * scale / power;

  const double pixels = double(input->width()) * input->height();
  const float grid_scale = float(std::min(1.0, std::sqrt(kGridBudget / std::max(pixels, 1.0))));
  const int width = std::max(1, int(std::floor(input->width() * grid_scale)));
  const int height = std::max(1, int(std::floor(input->height() * grid_scale)));
  const Ladder ladder = make_ladder(kernel, r_min, r_max, grid_scale);
  const bool subtracts = std::ranges::any_of(kernel.components, [](const Component& c) { return c.weight < 0; });

  sk_sp<SkShader> positive = SkShaders::Color(SK_ColorTRANSPARENT), negative = positive;
  if (!ladder.levels.empty()) {
    // The source on the accumulation grid, box-filtered when the grid is reduced.
    // Edges are found on the grid itself: a box-filtered silhouette keeps one unit
    // of edge per unit of length at any phase, where a filtered 1 px edge would alias.
    sk_sp<SkImage> grid_source = input;
    if (grid_scale < 1 || spreads) {
      auto surface = grid_surface(target, width, height, metrics);
      if (!surface) return nullptr;
      SkRuntimeShaderBuilder builder(downsample_runtime());
      builder.child("source") = source;
      builder.uniform("gridScale") = grid_scale;
      builder.uniform("taps") = std::clamp(int(std::ceil(1 / grid_scale)), 1, kMaxDownsampleTaps);
      if (!fill(*surface, builder.makeShader(), metrics)) return nullptr;
      grid_source = surface->makeImageSnapshot();
    }
    sk_sp<SkShader> emission_grid =
        grid_source->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
    if (edges) {
      // Grid edges are measured in grid texels; the gain converts them to pixels.
      SkRuntimeShaderBuilder builder(edge_runtime());
      builder.child("source") = grid_source->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
          SkSamplingOptions(SkFilterMode::kLinear));
      builder.uniform("gain") = grid_scale;
      emission_grid = builder.makeShader();
      if (!emission_grid) return nullptr;
    }
    auto level_surface = grid_surface(target, width, height, metrics);
    auto plus = grid_surface(target, width, height, metrics);
    auto minus = subtracts ? grid_surface(target, width, height, metrics) : nullptr;
    if (!level_surface || !plus || (subtracts && !minus)) return nullptr;
    plus->getCanvas()->clear(SK_ColorTRANSPARENT);
    if (minus) minus->getCanvas()->clear(SK_ColorTRANSPARENT);
    for (const int level : ladder.levels) {
      const double sigma = ladder.base * std::pow(2.0, level / 2.0) * grid_scale;
      for (const float sign : {1.f, -1.f}) {
        if (sign < 0 && !minus) continue;
        SkRuntimeShaderBuilder builder(level_runtime());
        bind_weights(builder, kernel, ladder, edges);
        builder.child("emission") = emission_grid;
        builder.child("radius") = radius;
        builder.uniform("gridScale") = grid_scale;
        builder.uniform("pixelScale") = float(scale);
        builder.uniform("level") = float(level);
        builder.uniform("polarity") = sign;
        if (!fill(*level_surface, builder.makeShader(), metrics)) return nullptr;
        const auto light = blurred_level(target, level_surface->makeImageSnapshot(), sigma, metrics);
        if (!light) return nullptr;
        SkPaint paint;
        paint.setBlender(add_blender());
        paint.setShader(light);
        (sign > 0 ? plus : minus)->getCanvas()->drawPaint(paint);
        ++metrics.draw_calls;
      }
    }
    const SkSamplingOptions linear(SkFilterMode::kLinear);
    positive = plus->makeImageSnapshot()->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, linear);
    if (minus) negative = minus->makeImageSnapshot()->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, linear);
  }

  SkRuntimeShaderBuilder builder(light_runtime());
  bind_weights(builder, kernel, ladder, edges);
  builder.child("positive") = positive;
  builder.child("negative") = negative;
  builder.child("emission") = emission;
  builder.child("fill") = edges ? source : SkShaders::Color(SK_ColorTRANSPARENT);
  builder.child("original") = original->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("radius") = radius;
  builder.child("intensity") = effect_parameter(effect, "light_intensity", effect.light_intensity, bounds, scale);
  builder.uniform("pixelScale") = float(scale);
  builder.uniform("gridScale") = grid_scale;
  builder.uniform("smoothGrid") = int(grid_scale < 1);
  builder.uniform("lightKind") = light_kind(effect);
  builder.uniform("colorMode") = int(effect.light_color_mode);
  builder.uniform("coreColor") = working_color(effect.glow_core_color);
  builder.uniform("outerColor") = working_color(effect.shadow_color);
  builder.uniform("saturation") = float(effect.light_saturation);
  builder.uniform("warmth") = float(effect.halation_warmth);
  builder.uniform("protection") = float(effect.halation_protection);
  return builder.makeShader();
}

}  // namespace vecto::renderer::detail
