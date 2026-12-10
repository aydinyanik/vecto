#include "skia_edge_smoothing.hpp"
#include "skia_playback_cache.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_coherence_diffusion.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_smaa.hpp"
#include "skia_optical_flow.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
sk_sp<SkRuntimeEffect> compile(const char* source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!result.effect) std::fprintf(stderr, "Edge Smoothing shader: %s\n", result.errorText.c_str());
  return result.effect;
}
// Only edge classification uses a display-like signal. Reconstruction retains
// signed/HDR premultiplied working colors, including transparent silhouettes.
constexpr char kEdges[] = R"(
uniform shader source;
uniform float threshold;
uniform int localContrast;
float4 signal(float2 p) {
    float4 c = source.eval(p);
    float3 straight = lightStraight(c, .00001);
    return float4(sign(straight) * pow(abs(straight), float3(1.0 / 2.2)) * lightWeight(c, .00001), c.a);
}
float delta(float4 a, float4 b) { float4 d = abs(a - b); return max(max(d.r, d.g), max(d.b, d.a)); }
half4 main(float2 p) {
    float4 c = signal(p);
    float2 d = float2(delta(c, signal(p - float2(1, 0))), delta(c, signal(p - float2(0, 1))));
    float2 e = step(float2(threshold), d);
    if (localContrast != 0 && e.x + e.y > 0.0) {
        float largest = max(d.x, d.y);
        largest = max(largest, delta(c, signal(p + float2(1, 0))));
        largest = max(largest, delta(c, signal(p + float2(0, 1))));
        largest = max(largest, delta(c, signal(p - float2(2, 0))));
        largest = max(largest, delta(c, signal(p - float2(0, 2))));
        e *= step(float2(largest), 2.0 * d);
    }
    return half4(e, 0, 1);
}
)";
// Analytic MLAA L/Z/U coverage. Integration across the middle pixel also handles
// odd-length stair steps. Anime mode resolves T junctions and rounds U patterns
// before applying its reconstruction width. This is independent of OLM's plugin.
constexpr char kMlaa[] = R"(
uniform shader edges;
uniform float smoothness;
uniform int anime;
uniform int searchSteps;
float2 E(float2 p) { return edges.eval(p).rg; }
float edge(float2 p, bool vertical) { float2 e = E(p); return vertical ? e.r : e.g; }
float2 crossing(float2 p, bool vertical) {
    return vertical ? float2(E(p - float2(1, 0)).g, E(p).g)
                    : float2(E(p - float2(0, 1)).r, E(p).r);
}
float coverage(float distance, float width) {
    float a = max(0.0, width - distance);
    float b = max(0.0, width - distance - 1.0);
    return (a * a - b * b) / (4.0 * width);
}
float2 weights(float2 p, bool vertical) {
    if (edge(p, vertical) == 0.0) return float2(0);
    float2 axis = vertical ? float2(0, 1) : float2(1, 0);
    float left = 0.0, right = 0.0;
    for (int i = 1; i <= 64; ++i) {
        if (i > searchSteps || edge(p - axis * float(i), vertical) == 0.0) break;
        left = float(i);
    }
    for (int i = 1; i <= 64; ++i) {
        if (i > searchSteps || edge(p + axis * float(i), vertical) == 0.0) break;
        right = float(i);
    }
    float2 a = left >= float(searchSteps) ? float2(0) : crossing(p - axis * left, vertical);
    float2 b = right >= float(searchSteps) ? float2(0) : crossing(p + axis * (right + 1.0), vertical);
    if (anime != 0) {
        // Resolve a T toward the opposite endpoint, retaining line connectivity.
        if (a.x * a.y > 0.0 && b.x + b.y > 0.0) a = b.yx;
        if (b.x * b.y > 0.0 && a.x + a.y > 0.0) b = a.yx;
        if (a.x * a.y > 0.0) a = float2(0);
        if (b.x * b.y > 0.0) b = float2(0);
    }
    float length = left + right + 1.0;
    bool both = a.x + a.y > 0.0 && b.x + b.y > 0.0;
    float width = length * (both ? .5 : 1.0) * smoothness;
    float wa = coverage(left, width), wb = coverage(right, width);
    bool uShape = dot(a, b) > 0.0;
    if (anime != 0 && uShape) { wa = 2.0 * wa * wa; wb = 2.0 * wb * wb; }
    // First channel blends the pixel below/right into its upper/left neighbor.
    return clamp(a.yx * wa + b.yx * wb, 0.0, .5);
}
half4 main(float2 p) { return half4(weights(p, false), weights(p, true)); }
)";
constexpr char kReconstruct[] = R"(
uniform shader source;
uniform shader weights;
uniform shader previous;
uniform shader previousWeights;
uniform shader flow;
uniform shader residual;
uniform float2 extent;
uniform float flowScale;
uniform float stability;
uniform float amount;
uniform float gamma;
uniform int smaa;
float4 currentWeights(float2 p) {
    float4 center = weights.eval(p);
    return float4(weights.eval(p + float2(1, 0)).a, weights.eval(p + float2(0, 1)).g, center.b, center.r);
}
float4 oldWeights(float2 p) {
    float4 center = previousWeights.eval(p);
    return float4(previousWeights.eval(p + float2(1, 0)).a, previousWeights.eval(p + float2(0, 1)).g, center.b, center.r);
}
float difference(float4 a, float4 b) {
    float4 d = abs(a - b);
    return max(max(d.r, d.g), max(d.b, d.a));
}
float correspondenceError(float2 p, float2 q) {
    float error = difference(source.eval(p), previous.eval(q));
    error = max(error, difference(source.eval(p + float2(1, 0)), previous.eval(q + float2(1, 0))));
    error = max(error, difference(source.eval(p - float2(1, 0)), previous.eval(q - float2(1, 0))));
    error = max(error, difference(source.eval(p + float2(0, 1)), previous.eval(q + float2(0, 1))));
    return max(error, difference(source.eval(p - float2(0, 1)), previous.eval(q - float2(0, 1))));
}
float4 domain(float4 c, float exponent) {
    // Zero-alpha light keeps its alpha; its brightest channel round-trips as the weight.
    float w = lightWeight(c, .00001);
    if (w <= 0.0) return c;
    float3 straight = c.rgb / w;
    return float4(sign(straight) * pow(abs(straight), float3(exponent)) * w, c.a);
}
half4 main(float2 p) {
    float4 original = source.eval(p);
    if (amount <= 0.0) return half4(original);
    float4 a = currentWeights(p);
    if (stability > 0.0 && residual.eval(float2(.5)).r < .08) {
        float2 back = flow.eval(p * flowScale).ba / flowScale;
        float2 moving = p + back;
        float2 forward = flow.eval(moving * flowScale).rg / flowScale;
        // Flat anime regions leave flow underconstrained. Prefer stationary
        // correspondence unless motion actually improves the source match.
        float2 q = p;
        float error = correspondenceError(p, p);
        if (all(greaterThanEqual(moving, float2(1.5))) && all(lessThan(moving, extent - 1.5)) && length(back + forward) < 1.0) {
            float movingError = correspondenceError(p, moving);
            if (movingError < error) { q = moving; error = movingError; }
        }
        if (all(greaterThanEqual(q, float2(1.5))) && all(lessThan(q, extent - 1.5))) {
            float4 lo = a, hi = a;
            for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
                float4 w = currentWeights(p + float2(x, y)); lo = min(lo, w); hi = max(hi, w);
            }
            // Stabilize coverage, never old colors: no trails from accumulated frames.
            a = mix(a, clamp(oldWeights(q), lo, hi), stability * .5 * (1.0 - smoothstep(.02, .12, error)));
        }
    }
    float4 result = original;
    if (smaa != 0) {
        bool horizontal = max(a.x, a.z) > max(a.y, a.w);
        float2 w = horizontal ? a.xz : a.yw;
        float sum = w.x + w.y;
        if (sum > .00001) {
            float2 axis = horizontal ? float2(1, 0) : float2(0, 1);
            result = (w.x * source.eval(p + axis * w.x) + w.y * source.eval(p - axis * w.y)) / sum;
        }
    } else {
        a /= max(1.0, dot(a, float4(1)));
        result = domain(original, 1.0 / gamma) * (1.0 - dot(a, float4(1)));
        result += a.x * domain(source.eval(p + float2(1, 0)), 1.0 / gamma);
        result += a.y * domain(source.eval(p + float2(0, 1)), 1.0 / gamma);
        result += a.z * domain(source.eval(p - float2(1, 0)), 1.0 / gamma);
        result += a.w * domain(source.eval(p - float2(0, 1)), 1.0 / gamma);
        result = domain(result, gamma);
    }
    return half4(mix(original, result, amount));
}
)";
// Pixel Size: one sample per source block (its centre texel), and the smoothed
// block corrections added back at full size so block interiors keep their detail.
constexpr char kCells[] = R"(
uniform shader source;
uniform float2 start;
uniform float block;
half4 main(float2 p) { return source.eval(floor(start + (floor(p) + .5) * block) + .5); }
)";
constexpr char kExpand[] = R"(
uniform shader source;
uniform shader cells;
uniform shader smoothed;
uniform float2 start;
uniform float block;
half4 main(float2 p) {
    float2 q = floor((p - start) / block) + .5;
    float4 result = source.eval(p) + smoothed.eval(q) - cells.eval(q);
    return half4(result.rgb, clamp(result.a, 0.0, 1.0));
}
)";
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
                                      SkSamplingOptions(SkFilterMode::kLinear)) : nullptr;
}
sk_sp<SkImage> render(SkSurface& target, const sk_sp<SkShader>& shader, int width,
                      int height, SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  SkPaint paint; paint.setShader(shader); paint.setBlendMode(SkBlendMode::kSrc);
  surface->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
sk_sp<SkImage> weights(SkSurface& target, const sk_sp<SkImage>& image,
    const core::EdgeSmoothingSettings& settings, core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  static const auto edges = compile((std::string(kLightAlphaSksl) + kEdges).c_str());
  static const auto mlaa = compile(kMlaa);
  if (!edges || !mlaa || !image) return nullptr;
  const bool smaa = settings.mode == core::EdgeSmoothingMode::smaa_1x;
  const bool anime = settings.mode == core::EdgeSmoothingMode::anime_mlaa;
  SkRuntimeShaderBuilder edge_builder(edges);
  edge_builder.child("source") = raw(image);
  edge_builder.uniform("threshold") = static_cast<float>(settings.threshold);
  edge_builder.uniform("localContrast") = smaa ? 1 : 0;
  auto edge_image = render(target, edge_builder.makeShader(), image->width(), image->height(), metrics);
  if (!edge_image) return nullptr;
  const int steps = quality == core::EvaluationQuality::interactive ? 8 :
                    quality == core::EvaluationQuality::preview ? 16 : 32;
  sk_sp<SkShader> shader;
  if (smaa) shader = smaa_weights_shader(edge_image, steps, steps / 2);
  else {
    SkRuntimeShaderBuilder builder(mlaa);
    builder.child("edges") = raw(edge_image);
    builder.uniform("anime") = anime ? 1 : 0;
    builder.uniform("smoothness") = anime ? static_cast<float>(settings.smoothness) : 1.0F;
    builder.uniform("searchSteps") = steps * 2;
    shader = builder.makeShader();
  }
  return render(target, shader, image->width(), image->height(), metrics);
}
// Spatial reconstruction, stabilized by the preceding frame's input when present.
sk_sp<SkShader> reconstruct(SkSurface& target, const core::EdgeSmoothingSettings& settings,
    core::EvaluationQuality quality, const sk_sp<SkImage>& input, const sk_sp<SkImage>& previous,
    SceneDrawMetrics& metrics) {
  auto current_weights = weights(target, input, settings, quality, metrics);
  if (!current_weights) return nullptr;
  sk_sp<SkImage> previous_weights;
  std::optional<FlowField> flow;
  if (previous) {
    previous_weights = weights(target, previous, settings, quality, metrics);
    if (previous_weights) {
      FlowSettings config; config.max_width = 512;
      flow = dis_flow_estimator().estimate(*target.getCanvas(), previous, input, config, metrics);
    }
  }
  static const auto program = compile((std::string(kLightAlphaSksl) + kReconstruct).c_str());
  if (!program) return nullptr;
  SkRuntimeShaderBuilder builder(program);
  builder.child("source") = raw(input); builder.child("weights") = raw(current_weights);
  builder.child("previous") = raw(previous ? previous : input);
  builder.child("previousWeights") = raw(previous_weights ? previous_weights : current_weights);
  builder.child("flow") = raw(flow ? flow->flow : input);
  builder.child("residual") = raw(flow ? flow->residual : input);
  builder.uniform("extent") = SkV2{static_cast<float>(input->width()), static_cast<float>(input->height())};
  builder.uniform("flowScale") = flow ? flow->scale : 1.0F;
  builder.uniform("stability") = flow ? static_cast<float>(settings.temporal_stability) : 0.0F;
  builder.uniform("amount") = static_cast<float>(settings.amount);
  builder.uniform("gamma") = settings.mode == core::EdgeSmoothingMode::anime_mlaa ? static_cast<float>(settings.gamma) : 1.0F;
  builder.uniform("smaa") = settings.mode == core::EdgeSmoothingMode::smaa_1x ? 1 : 0;
  return builder.makeShader();
}
} // namespace
bool has_edge_smoothing(const core::DrawItem& item) {
  return std::any_of(item.style_program.begin(), item.style_program.end(), [](const auto& style) {
    return std::any_of(style.effects.begin(), style.effects.end(), [](const auto& effect) {
      return effect_is_active(effect) && effect.type == core::EffectType::edge_smoothing && effect.edge_smoothing.amount > 0;
    });
  });
}
EdgeSmoothingGrid edge_smoothing_grid(const core::DrawItem& item) {
  const auto& pixels = item.image_pixels;
  const auto& rect = item.local_bounds;
  if (!pixels || item.image_key.empty() || item.perspective_source_item || item.raster_warp ||
      item.filter_input || !(rect.width > 0) || !(rect.height > 0) || !pixels->width || !pixels->height) return {};
  // Non-uniform placement keeps the denser axis's pixels.
  return {std::max(pixels->width / rect.width, pixels->height / rect.height), rect.x, rect.y};
}
core::Rect anchored_raster_bounds(const core::DrawItem& item, core::Rect bounds, double scale) {
  const auto grid = has_edge_smoothing(item) ? edge_smoothing_grid(item) : EdgeSmoothingGrid{};
  const auto snap = [scale](double value, double origin, bool up) {
    const double texels = (value - origin) * scale;
    return origin + (up ? std::ceil(texels) : std::floor(texels)) / scale;
  };
  const double right = snap(bounds.x + bounds.width, grid.origin_x, true);
  const double bottom = snap(bounds.y + bounds.height, grid.origin_y, true);
  bounds.x = snap(bounds.x, grid.origin_x, false); bounds.y = snap(bounds.y, grid.origin_y, false);
  bounds.width = right - bounds.x; bounds.height = bottom - bounds.y;
  return bounds;
}
double edge_smoothing_raster_scale(const core::DrawItem& item, core::Rect bounds,
                                  core::EvaluationQuality quality, double fallback) {
  if (!has_edge_smoothing(item)) return fallback;
  const auto budget = quality == core::EvaluationQuality::interactive ? 1048576.0 :
                      quality == core::EvaluationQuality::preview ? 4194304.0 : 16777216.0;
  return std::min({edge_smoothing_grid(item).density, 4092.0 / std::max({1.0, bounds.width + 4, bounds.height + 4}),
                   std::sqrt(budget / std::max(1.0, (bounds.width + 4) * (bounds.height + 4)))});
}
sk_sp<SkShader> edge_smoothing_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics, EdgeSmoothingGrid grid) {
  const auto& settings = effect.edge_smoothing;
  if (!input || settings.amount <= 0) return raw(input);
  if (settings.mode == core::EdgeSmoothingMode::coherence_enhancing_diffusion)
    return coherence_diffusion_shader(target, settings, quality, input,
                                     scale / std::max(1.0e-6, grid.density), metrics);
  sk_sp<SkImage> previous;
  if (settings.temporal_stability > 0 && !effect.temporal_samples.empty()) {
    const auto& sample = effect.temporal_samples.front().source;
    if (sample.item) {
      auto surface = target.makeSurface(working_surface_info(input->width(), input->height()));
      if (surface) {
        ++metrics.effect_surface_allocations;
        auto* canvas = surface->getCanvas(); canvas->clear(SK_ColorTRANSPARENT);
        canvas->scale(static_cast<float>(scale), static_cast<float>(scale));
        canvas->translate(static_cast<float>(-bounds.x), static_cast<float>(-bounds.y));
        canvas->concat(sk_matrix(sample.to_owner));
        // A source of another time is not part of this frame: never retain it in the playback cache.
        const PlaybackRenderSuspend other_time;
        if (draw_live_effect_item(*canvas, *sample.item, quality, metrics, true, {}, {}, 0, true)) previous = surface->makeImageSnapshot();
      }
    }
  }
  const double block = settings.pixel_size * scale / std::max(1.0e-6, grid.density);
  if (block < 1.001) return reconstruct(target, settings, quality, input, previous, metrics);
  static const auto cells = compile(kCells);
  static const auto expand = compile(kExpand);
  if (!cells || !expand) return nullptr;
  // Blocks are anchored at the source grid origin, independent of padding and zoom.
  const auto phase = [&](double origin) {
    const double pixels = origin * scale;
    return static_cast<float>(pixels - block * std::ceil(pixels / block));
  };
  const SkV2 start{phase(grid.origin_x - bounds.x), phase(grid.origin_y - bounds.y)};
  const int width = std::max(1, static_cast<int>(std::ceil((input->width() - double(start.x)) / block)));
  const int height = std::max(1, static_cast<int>(std::ceil((input->height() - double(start.y)) / block)));
  const auto sample_cells = [&](const sk_sp<SkImage>& image) -> sk_sp<SkImage> {
    if (!image) return nullptr;
    SkRuntimeShaderBuilder builder(cells);
    builder.child("source") = raw(image);
    builder.uniform("start") = start; builder.uniform("block") = static_cast<float>(block);
    return render(target, builder.makeShader(), width, height, metrics);
  };
  const auto small = sample_cells(input);
  const auto smoothed = small ? render(target, reconstruct(target, settings, quality, small, sample_cells(previous), metrics),
                                       width, height, metrics) : nullptr;
  if (!smoothed) return nullptr;
  SkRuntimeShaderBuilder builder(expand);
  builder.child("source") = raw(input); builder.child("cells") = raw(small); builder.child("smoothed") = raw(smoothed);
  builder.uniform("start") = start; builder.uniform("block") = static_cast<float>(block);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
