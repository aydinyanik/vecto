#include "skia_reaction_diffusion.hpp"

#include "skia_adapter_conversions.hpp"
#include "skia_bevel_distance.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_scene_draw_internal.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/reaction_diffusion.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {

// A and B change by about 1e-4 per step, below F16 resolution near 0.5. Each value
// is stored as hi + lo / 1024 in two F16 channels (about 21 bits), on every backend.
// All channels stay within [0, 1], so premultiplied handling never alters them.
constexpr auto kCommon = R"(
  float2 decodePair(float4 s) {
    return float2(s.r + s.g / 1024.0, s.b + s.a / 1024.0);
  }
  float4 encodePair(float2 value) {
    float2 v = clamp(value, 0.0, 1.0);
    float2 hi = floor(v * 1024.0) / 1024.0;
    float2 lo = clamp((v - hi) * 1024.0, 0.0, 1.0);
    return float4(hi.x, lo.x, hi.y, lo.y);
  }
  uniform int seedMode;
  // Seed weight: coverage for Shape, darkness or lightness inside alpha for the tones.
  float toneOf(float3 straight) {
    float luma = clamp(dot(straight, float3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
    return pow(luma, 1.0 / 2.2);
  }
  float3 straightOf(float4 c) {
    return c.a > 0.0001 ? c.rgb / c.a : float3(0.0);
  }
  float toneWeight(float3 straight) {
    if (seedMode == 0) return 1.0;
    float tone = toneOf(straight);
    return seedMode == 1 ? 1.0 - tone : tone;
  }
  float coverage(float4 c) {
    return clamp(c.a, 0.0, 1.0) * toneWeight(straightOf(c));
  }
  // Seed nuclei: value noise at half the pattern period, fixed to the owner-local
  // cell lattice so a growing grid keeps every seed. Per-cell noise would diffuse
  // away at once and leave the shape's own symmetry; nuclei break it up.
  uniform float2 cellOrigin;
  float latticeHash(float2 cell) {
    float3 q = fract(float3(cell.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
  }
  // Smooth value noise in [-0.5, 0.5] over lattice coordinates `x`.
  float valueNoise(float2 x) {
    float2 i = floor(x);
    float2 t = x - i;
    t = t * t * (3.0 - 2.0 * t);
    float a = latticeHash(i);
    float b = latticeHash(i + float2(1.0, 0.0));
    float c = latticeHash(i + float2(0.0, 1.0));
    float d = latticeHash(i + float2(1.0, 1.0));
    return mix(mix(a, b, t.x), mix(c, d, t.x), t.y) - 0.5;
  }
  float seedNoise(float2 p) {
    return valueNoise((floor(p) + cellOrigin) / 6.0);
  }
  float seededB(float c, float2 p) {
    return c * mix(0.08, 0.45, smoothstep(0.08, 0.16, seedNoise(p)));
  }
)";

// Frame start: carry the previous state onto this frame's grid, then seed where the
// source newly appears (everywhere on the first frame).
constexpr auto kInject = R"(
  uniform shader previousState;   // mapped onto this grid, linear
  uniform shader previousSeed;    // previous frame's capture, mapped onto this grid
  uniform shader seedImage;
  uniform float4 previousRect;    // previous grid in this grid's pixels
  uniform int previousSeeded;     // 0: a restored state (Freeze) that already holds its seeds
  uniform int reset;
  float4 main(float2 p) {
    float c = coverage(seedImage.eval(p));
    if (reset != 0) return encodePair(float2(1.0 - 0.5 * c, seededB(c, p)));
    bool inside = p.x >= previousRect.x && p.y >= previousRect.y &&
        p.x <= previousRect.z && p.y <= previousRect.w;
    float2 v = inside ? decodePair(previousState.eval(p)) : float2(1.0, 0.0);
    float before = inside ? (previousSeeded != 0 ? coverage(previousSeed.eval(p)) : c) : 0.0;
    float added = max(c - before, 0.0);
    v.x = min(v.x, 1.0 - 0.5 * added);
    v.y = max(v.y, seededB(added, p));
    return encodePair(v);
  }
)";

// Gray-Scott, one explicit step: dA = Da m lap(A) - AB^2 + f(1 - A),
// dB = Db m lap(B) + AB^2 - (k + f)B, with the 3x3 kernel (-1 center, .2 edges, .05 corners).
constexpr auto kStep = R"(
  uniform shader stateImage;
  uniform shader seedImage;
  uniform shader rateImage;
  uniform shader limitImage;
  uniform int useMaps;
  uniform float2 rates;
  uniform float diffusion;
  uniform float remaining;
  uniform float stepIndex;
  uniform float stepBase;
  uniform int live;
  uniform int keepSource;
  uniform float2 diffusionRates;
  uniform shader fenceImage;  // Live: the local clock rate, falling to 0 at Spread
  uniform int fenced;
  float2 at(float2 p) {
    return decodePair(stateImage.eval(p));
  }
  float4 main(float2 p) {
    float4 raw = stateImage.eval(p);
    float2 v = decodePair(raw);
    float2 fk = rates;
    float m = diffusion;
    float left = remaining;
    if (useMaps != 0) {
      fk = decodePair(rateImage.eval(p));
      float2 limit = decodePair(limitImage.eval(p));
      m = limit.x;
      if (live != 0) {
        // Live Speed Field: a cell at rate r advances on r of the steps, evenly spaced.
        float step = stepBase + stepIndex;
        if (floor((step + 1.0) * limit.y) <= floor(step * limit.y)) return raw;
      } else {
        left = floor(limit.y * 1048576.0 + 0.5);
      }
    }
    if (live == 0 && stepIndex >= left) return raw;
    float2 edges = at(p + float2(1.0, 0.0)) + at(p - float2(1.0, 0.0)) +
        at(p + float2(0.0, 1.0)) + at(p - float2(0.0, 1.0));
    float2 corners = at(p + float2(1.0, 1.0)) + at(p + float2(-1.0, 1.0)) +
        at(p + float2(1.0, -1.0)) + at(p + float2(-1.0, -1.0));
    float2 lap = -v + 0.2 * edges + 0.05 * corners;
    float reaction = v.x * v.y * v.y;
    // Near Spread the whole reaction slows to a stop: the front freezes where it is,
    // with no parameter edge for the pattern to line up along.
    float clock = fenced != 0 ? fenceImage.eval(p).r : 1.0;
    float a = v.x + clock * (m * diffusionRates.x * lap.x - reaction + fk.x * (1.0 - v.x));
    float b = v.y + clock * (m * diffusionRates.y * lap.y + reaction - (fk.y + fk.x) * v.y);
    if (keepSource != 0) {
      float c = coverage(seedImage.eval(p));
      a = min(a, 1.0 - 0.5 * c);
      b = max(b, seededB(c, p));
    }
    return encodePair(float2(a, b));
  }
)";

// Source color travels with the growth: the source body stamps its color, and an
// empty reached cell takes the color of its neighbor with the most B.
constexpr auto kPigment = R"(
  uniform shader pigmentImage;
  uniform shader stateImage;
  uniform shader seedImage;
  void consider(float2 p, inout float bestB, inout float4 bestColor) {
    float4 color = pigmentImage.eval(p);
    if (color.a > 0.5) {
      float b = decodePair(stateImage.eval(p)).y;
      if (b > bestB) {
        bestB = b;
        bestColor = color;
      }
    }
  }
  // The body color: an antialiased edge (partly covered, or gray for the tone seeds)
  // takes the most strongly seeding source pixel around it, never its own mixed color.
  float4 bodyColor(float2 p) {
    float best = -1.0;
    float4 color = float4(0.0);
    for (int y = -1; y <= 1; ++y) {
      for (int x = -1; x <= 1; ++x) {
        float4 candidate = seedImage.eval(p + float2(float(x), float(y)));
        float weight = coverage(candidate);
        if (weight > best) {
          best = weight;
          color = candidate;
        }
      }
    }
    return float4(straightOf(color), 1.0);
  }
  float4 main(float2 p) {
    float4 source = seedImage.eval(p);
    if (coverage(source) >= 0.5) return bodyColor(p);
    float4 own = pigmentImage.eval(p);
    if (own.a > 0.5) return own;
    if (decodePair(stateImage.eval(p)).y < 0.02) return float4(0.0);
    float bestB = -1.0;
    float4 bestColor = float4(0.0);
    consider(p + float2(1.0, 0.0), bestB, bestColor);
    consider(p - float2(1.0, 0.0), bestB, bestColor);
    consider(p + float2(0.0, 1.0), bestB, bestColor);
    consider(p - float2(0.0, 1.0), bestB, bestColor);
    consider(p + float2(1.0, 1.0), bestB, bestColor);
    consider(p + float2(-1.0, 1.0), bestB, bestColor);
    consider(p + float2(1.0, -1.0), bestB, bestColor);
    consider(p + float2(-1.0, -1.0), bestB, bestColor);
    return bestColor;
  }
)";

// Field-driven rates and limits, baked once per frame. Pattern Mix blends A and B
// along the pattern map so every in-between value is still a living pattern.
constexpr auto kParameters = R"(
  uniform shader feedA;
  uniform shader killA;
  uniform shader feedB;
  uniform shader killB;
  uniform shader mixMap;
  uniform shader scaleMap;
  uniform shader evolutionMap;
  uniform float2x2 basis;
  uniform float2 worldOffset;
  uniform int stage;
  uniform int live;
  uniform shader speedMap;
  uniform float speedMax;
  uniform float cellsPerUnit;
  uniform float cellsPerPeriod;
  uniform float stepsDone;
  uniform float2 feedRange;
  uniform float bandFeed[11];
  uniform float bandLeft[11];
  uniform float bandRight[11];
  float edge(float f, int side) {
    float previousFeed = bandFeed[0];
    float previousEdge = side == 0 ? bandLeft[0] : bandRight[0];
    if (f <= previousFeed) return previousEdge;
    for (int i = 1; i < 11; ++i) {
      float knot = bandFeed[i];
      float value = side == 0 ? bandLeft[i] : bandRight[i];
      if (f <= knot) return mix(previousEdge, value, (f - previousFeed) / (knot - previousFeed));
      previousFeed = knot;
      previousEdge = value;
    }
    return previousEdge;
  }
  float curve(float f) {
    return sqrt(max(f, 0.0)) * 0.5 - f;
  }
  float2 toMap(float2 fk) {
    float l = edge(fk.x, 0);
    float r = edge(fk.x, 1);
    return float2((fk.y - curve(fk.x) - l) / (r - l), (fk.x - feedRange.x) / (feedRange.y - feedRange.x));
  }
  float2 toRates(float2 point) {
    float f = feedRange.x + (feedRange.y - feedRange.x) * point.y;
    float l = edge(f, 0);
    float r = edge(f, 1);
    return float2(f, curve(f) + l + (r - l) * point.x);
  }
  float4 main(float2 p) {
    float2 world = basis * p + worldOffset;
    if (stage == 0) {
      float2 a = float2(feedA.eval(world).r, killA.eval(world).r);
      float2 b = float2(feedB.eval(world).r, killB.eval(world).r);
      float t = clamp(mixMap.eval(world).r, 0.0, 1.0);
      float2 fk = t <= 0.0 ? a : (t >= 1.0 ? b : toRates(mix(toMap(a), toMap(b), t)));
      return encodePair(fk);
    }
    float period = max(scaleMap.eval(world).r, 0.001) * cellsPerUnit / cellsPerPeriod;
    float m = clamp(period * period, 1.0 / 36.0, 1.0);
    if (live != 0) {
      float rate = clamp(speedMap.eval(world).r / max(speedMax, 0.001), 0.0, 1.0);
      return encodePair(float2(m, rate));
    }
    float left = clamp(floor(evolutionMap.eval(world).r) - stepsDone, 0.0, 1000000.0);
    return encodePair(float2(m, left / 1048576.0));
  }
)";

// Live Spread: the clock rate from each cell's distance to the source outline, with a
// slow wobble so the limit never reads as an offset copy of the outline.
constexpr auto kFence = R"(
  uniform shader seedsImage;
  uniform shader seedImage;
  uniform float seedScale;
  uniform float spreadCells;
  uniform float fadeCells;
  float4 main(float2 p) {
    float distance = 1000000.0;
    if (seedImage.eval(p).a > 0.5) {
      distance = 0.0;
    } else {
      float4 s = seedsImage.eval(p * seedScale);
      if (s.a > 0.0) distance = length((s.rg * 512.0 + float2(s.b, (s.a - 0.5) * 2.0)) * 8.0 / seedScale - p);
    }
    float wobble = valueNoise((p + cellOrigin) / (fadeCells * 4.0)) * fadeCells * 1.5;
    float rate = clamp((spreadCells - distance - wobble) / fadeCells, 0.0, 1.0);
    rate = rate * rate * (3.0 - 2.0 * rate);
    return float4(rate, rate, rate, 1.0);
  }
)";

// Tone seeds: the light color nearest each dark cell, filled by halving jumps.
constexpr auto kPaper = R"(
  uniform shader paperImage;
  uniform shader seedImage;
  uniform float jump;
  uniform int initial;
  float4 main(float2 p) {
    if (initial != 0) {
      float4 c = seedImage.eval(p);
      float3 straight = straightOf(c);
      return c.a > 0.5 && toneWeight(straight) < 0.5 ? float4(straight, 1.0) : float4(0.0);
    }
    float4 own = paperImage.eval(p);
    if (own.a > 0.5) return own;
    for (int y = -1; y <= 1; ++y) {
      for (int x = -1; x <= 1; ++x) {
        float4 candidate = paperImage.eval(p + float2(float(x), float(y)) * jump);
        if (candidate.a > 0.5) return candidate;
      }
    }
    return own;
  }
)";

// Device-resolution output: a Catmull-Rom surface through B with its analytic
// gradient, cut at the ink level with exactly one output pixel of antialiasing.
constexpr auto kOutput = R"(
  uniform shader inputImage;
  uniform shader stateImage;
  uniform shader pigmentImage;
  uniform shader paperImage;
  uniform float2x2 gridBasis;
  uniform float2 gridOffset;
  uniform float inkLevel;
  uniform int keepSource;
  uniform int usePaper;
  float4 weights(float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return 0.5 * float4(-t3 + 2.0 * t2 - t, 3.0 * t3 - 5.0 * t2 + 2.0,
        -3.0 * t3 + 4.0 * t2 + t, t3 - t2);
  }
  float4 slopes(float t) {
    float t2 = t * t;
    return 0.5 * float4(-3.0 * t2 + 4.0 * t - 1.0, 9.0 * t2 - 10.0 * t,
        -9.0 * t2 + 8.0 * t + 1.0, 3.0 * t2 - 2.0 * t);
  }
  float3 bSurface(float2 q) {
    float2 x = q - 0.5;
    float2 base = floor(x);
    float2 t = x - base;
    float4 wx = weights(t.x);
    float4 wy = weights(t.y);
    float4 dx = slopes(t.x);
    float4 dy = slopes(t.y);
    float value = 0.0;
    float gx = 0.0;
    float gy = 0.0;
    for (int j = 0; j < 4; ++j) {
      float row = 0.0;
      float rowSlope = 0.0;
      for (int i = 0; i < 4; ++i) {
        float b = decodePair(stateImage.eval(base + float2(float(i) - 0.5, float(j) - 0.5))).y;
        row += wx[i] * b;
        rowSlope += dx[i] * b;
      }
      value += wy[j] * row;
      gx += wy[j] * rowSlope;
      gy += dy[j] * row;
    }
    return float3(value, gx, gy);
  }
  float4 main(float2 p) {
    float4 source = inputImage.eval(p);
    float2 q = gridBasis * p + gridOffset;
    float3 b = bSurface(q);
    // The gradient in output pixels: transpose(gridBasis) * grid gradient.
    float slope = length(b.yz * gridBasis);
    float ink = slope > 0.000001 ? clamp(0.5 + (b.x - inkLevel) / slope, 0.0, 1.0) : step(inkLevel, b.x);
    float4 pigment = pigmentImage.eval(q);
    float3 color = pigment.a > 0.0001 ? pigment.rgb / pigment.a : float3(0.0);
    if (seedMode == 0) {
      float4 pattern = float4(color * ink, ink);
      return keepSource != 0 ? source + pattern * (1.0 - source.a) : pattern;
    }
    // Tone seeds stay inside the source alpha, which is kept exactly.
    float3 straight = straightOf(source);
    float3 paper = straight;
    if (usePaper != 0) {
      // Vacated ink, including its antialiased edge, becomes the nearest paper color.
      float4 fill = paperImage.eval(q);
      float3 nearest = fill.a > 0.0001 ? fill.rgb / fill.a : float3(1.0);
      paper = mix(straight, nearest, smoothstep(0.05, 0.5, toneWeight(straight)));
    }
    float3 rgb = mix(paper, color, ink);
    if (keepSource != 0) rgb = mix(rgb, straight, toneWeight(straight));
    return float4(rgb * source.a, source.a);
  }
)";

sk_sp<SkRuntimeEffect> compile(const char* body) {
  const std::string source = std::string(kCommon) + body;
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Reaction Diffusion: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}

struct Runtimes final {
  sk_sp<SkRuntimeEffect> inject = compile(kInject);
  sk_sp<SkRuntimeEffect> step = compile(kStep);
  sk_sp<SkRuntimeEffect> pigment = compile(kPigment);
  sk_sp<SkRuntimeEffect> parameters = compile(kParameters);
  sk_sp<SkRuntimeEffect> paper = compile(kPaper);
  sk_sp<SkRuntimeEffect> fence = compile(kFence);
  sk_sp<SkRuntimeEffect> output = compile(kOutput);
  [[nodiscard]] bool ready() const {
    return inject && step && pigment && parameters && paper && output && fence;
  }
};

const Runtimes& runtimes() {
  static const Runtimes compiled;
  return compiled;
}

// Three grid images (source, state, pigment) of a checkpoint fit 64 MiB.
constexpr double kMaximumCells = 64.0 * 1024.0 * 1024.0 / (8.0 * 3.0) - 64.0 * 1024.0;
constexpr double kMaximumSide = 4096;
constexpr double kMinimumCellsPerPeriod = 6;
constexpr int kPigmentInterval = 8;
constexpr int kFlushInterval = 128;
constexpr int kDeadlineInterval = 16;

constexpr std::array<std::string_view, 7> kMappedProperties{
    "reaction_diffusion.evolution", "reaction_diffusion.scale", "reaction_diffusion.mix",
    "reaction_diffusion.feed", "reaction_diffusion.kill", "reaction_diffusion.feed_b",
    "reaction_diffusion.kill_b"};

bool mapped(const std::vector<core::EvaluatedEffect::ParameterMap>& maps, std::string_view property) {
  return std::ranges::any_of(maps, [&](const auto& map) { return map.property == property; });
}

double support(const std::vector<core::EvaluatedEffect::ParameterMap>& maps, std::string_view property, double base) {
  double value = base;
  for (const auto& map : maps) {
    if (map.property == property) value = std::max(value, map.support);
  }
  return value;
}

sk_sp<SkShader> nearest(const sk_sp<SkImage>& image, SkTileMode tile = SkTileMode::kClamp) {
  return image ? image->makeRawShader(tile, tile, SkSamplingOptions{}) : nullptr;
}

sk_sp<SkShader> linear(const sk_sp<SkImage>& image, const SkMatrix* matrix = nullptr,
    SkTileMode tile = SkTileMode::kClamp) {
  return image ? image->makeRawShader(tile, tile, SkSamplingOptions(SkFilterMode::kLinear), matrix) : nullptr;
}

bool paint(SkSurface& target, sk_sp<SkShader> shader, SceneDrawMetrics& metrics) {
  if (!shader) return false;
  SkPaint brush;
  brush.setBlendMode(SkBlendMode::kSrc);
  brush.setShader(std::move(shader));
  target.getCanvas()->drawPaint(brush);
  ++metrics.draw_calls;
  return true;
}

bool surface(SkSurface& destination, sk_sp<SkSurface>& target, int width, int height, SceneDrawMetrics& metrics) {
  if (target && target->width() == width && target->height() == height) return true;
  target = destination.makeSurface(SkImageInfo::Make(width, height, kRGBA_F16_SkColorType, kPremul_SkAlphaType));
  if (!target) return false;
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
      std::size_t(width) * std::size_t(height) * 8U);
  return true;
}

int grid_width(const ReactionDiffusionState& grid) {
  return std::max(1, int(std::lround(grid.bounds.width * grid.scale)));
}

int grid_height(const ReactionDiffusionState& grid) {
  return std::max(1, int(std::lround(grid.bounds.height * grid.scale)));
}

// Previous grid pixels -> this grid's pixels.
SkMatrix grid_mapping(const ReactionDiffusionState& from, const ReactionDiffusionState& to) {
  SkMatrix mapping;
  const double ratio = from.scale / to.scale;
  mapping.setScaleTranslate(float(1 / ratio), float(1 / ratio),
      float((from.bounds.x - to.bounds.x) * to.scale), float((from.bounds.y - to.bounds.y) * to.scale));
  return mapping;
}

void bind_seed(SkRuntimeEffectBuilder& builder, const core::ReactionDiffusionSettings& settings,
    const ReactionDiffusionState& grid) {
  builder.uniform("seedMode") = int(settings.seed);
  builder.uniform("cellOrigin") = SkV2{float(std::round(grid.bounds.x * grid.scale)),
      float(std::round(grid.bounds.y * grid.scale))};
}

// Per-frame Field parameters on the grid; false when no Field drives this effect.
bool bake_parameters(SkSurface& destination, const core::EvaluatedEffect::DatamoshFrame& step,
    const ReactionDiffusionState& grid, double cells_per_period, double steps_done,
    const std::optional<ReactionDiffusionLiveSteps>& live,
    ReactionDiffusionSurfaces& surfaces, sk_sp<SkImage>& rates, sk_sp<SkImage>& limits,
    SceneDrawMetrics& metrics) {
  const auto& maps = step.parameter_maps;
  // Live ignores Evolution; Timeline ignores Speed.
  const bool any = std::ranges::any_of(kMappedProperties, [&](auto property) {
    return (!live || property != "reaction_diffusion.evolution") && mapped(maps, property);
  });
  if (!any && !(live && mapped(maps, "reaction_diffusion.speed"))) return false;
  const auto& s = step.reaction_diffusion;
  core::EvaluatedEffect values;
  values.parameter_maps = maps;
  const auto field = [&](std::string_view property, double base) {
    return effect_parameter(values, property, base, {}, 1);
  };
  SkRuntimeEffectBuilder builder(runtimes().parameters);
  builder.child("feedA") = field("reaction_diffusion.feed", s.feed);
  builder.child("killA") = field("reaction_diffusion.kill", s.kill);
  builder.child("feedB") = field("reaction_diffusion.feed_b", s.feed_b);
  builder.child("killB") = field("reaction_diffusion.kill_b", s.kill_b);
  builder.child("mixMap") = field("reaction_diffusion.mix", s.mix);
  builder.child("scaleMap") = field("reaction_diffusion.scale", s.scale);
  builder.child("evolutionMap") = field("reaction_diffusion.evolution", s.evolution);
  builder.child("speedMap") = field("reaction_diffusion.speed", s.speed);
  builder.uniform("live") = live ? 1 : 0;
  builder.uniform("speedMax") = float(live ? live->speed_max : 1.0);
  // Grid pixel -> owner-local -> world, where the Field maps are sampled.
  const auto& w = step.organic_world;
  const double unit = 1 / grid.scale;
  // float2x2 is column-major: world = basis * pixel.
  builder.uniform("basis") = SkV4{float(w.a * unit), float(w.b * unit), float(w.c * unit), float(w.d * unit)};
  const double x = grid.bounds.x;
  const double y = grid.bounds.y;
  builder.uniform("worldOffset") = SkV2{float(w.a * x + w.c * y + w.tx), float(w.b * x + w.d * y + w.ty)};
  builder.uniform("cellsPerUnit") = float(grid.scale);
  builder.uniform("cellsPerPeriod") = float(cells_per_period);
  builder.uniform("stepsDone") = float(steps_done);
  builder.uniform("feedRange") = SkV2{float(core::kReactionDiffusionMapFeedMinimum),
      float(core::kReactionDiffusionMapFeedMaximum)};
  std::array<float, core::kReactionDiffusionBandKnots> feed{}, left{}, right{};
  for (std::size_t index = 0; index < feed.size(); ++index) {
    feed[index] = float(core::kReactionDiffusionBandFeed[index]);
    left[index] = float(core::kReactionDiffusionBandLeft[index]);
    right[index] = float(core::kReactionDiffusionBandRight[index]);
  }
  builder.uniform("bandFeed").set(feed.data(), int(feed.size()));
  builder.uniform("bandLeft").set(left.data(), int(left.size()));
  builder.uniform("bandRight").set(right.data(), int(right.size()));
  const int width = grid_width(grid);
  const int height = grid_height(grid);
  for (int stage = 0; stage < 2; ++stage) {
    auto& target = surfaces.parameters[std::size_t(stage)];
    if (!surface(destination, target, width, height, metrics)) return false;
    builder.uniform("stage") = stage;
    if (!paint(*target, builder.makeShader(), metrics)) return false;
  }
  rates = surfaces.parameters[0]->makeImageSnapshot();
  limits = surfaces.parameters[1]->makeImageSnapshot();
  return rates && limits;
}

void flush(SkSurface& destination) {
  if (auto* context = GrAsDirectContext(destination.recordingContext())) {
    context->flush();
    (void)context->submit(GrSyncCpu::kNo);
  }
}

} // namespace

sk_sp<SkImage> simulation_spread_fence(SkSurface& destination, const ReactionDiffusionState& grid,
    double spread_cells, double fade_cells, sk_sp<SkSurface>& target, SceneDrawMetrics& metrics) {
  const auto& r = runtimes();
  if (!r.ready() || !grid.source) return nullptr;
  const int width = grid_width(grid);
  const int height = grid_height(grid);
  auto distance = bevel_distance_image(destination, grid.source, false, metrics, double(width) * height);
  SkRuntimeEffectBuilder builder(r.fence);
  builder.uniform("seedMode") = 0;
  builder.uniform("cellOrigin") = SkV2{float(std::round(grid.bounds.x * grid.scale)),
      float(std::round(grid.bounds.y * grid.scale))};
  builder.child("seedImage") = nearest(grid.source, SkTileMode::kDecal);
  builder.child("seedsImage") = distance.image
      ? distance.image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{})
      : SkShaders::Color(SK_ColorTRANSPARENT);
  builder.uniform("seedScale") = distance.scale;
  builder.uniform("spreadCells") = float(spread_cells);
  builder.uniform("fadeCells") = float(fade_cells);
  if (!surface(destination, target, width, height, metrics)) return nullptr;
  if (!paint(*target, builder.makeShader(), metrics)) return nullptr;
  return target->makeImageSnapshot();
}

std::size_t reaction_diffusion_state_bytes(const ReactionDiffusionState& state) {
  std::size_t bytes{};
  for (const auto* image : {&state.source, &state.state, &state.pigment}) {
    if (*image) bytes += std::size_t((*image)->width()) * std::size_t((*image)->height()) * 8U;
  }
  return bytes;
}

bool plan_reaction_diffusion(const core::EvaluatedEffect::DatamoshFrame& step,
    const ReactionDiffusionState* previous, ReactionDiffusionState& current) {
  const auto inverse = core::inverse(step.organic_world);
  if (!inverse) return false;
  // The evaluator already widened the world bounds by the possible growth.
  auto local = core::transformed_bounds(step.source.source.owner_bounds, *inverse);
  const double largest = support(step.parameter_maps, "reaction_diffusion.scale", step.reaction_diffusion.scale);
  // Quarter-octave densities: an animated Scale resamples the state rarely.
  double scale = core::kReactionDiffusionCellsPerPeriod / std::max(largest, 1e-3);
  scale = std::exp2(std::floor(4 * std::log2(scale)) / 4);
  const double minimum = kMinimumCellsPerPeriod / std::max(largest, 1e-3);
  while (local.width * local.height * scale * scale > kMaximumCells && scale * 0.8409 >= minimum) scale *= 0.8409;
  // Past the cell budget, keep the region around the source centre.
  const double side = std::min(kMaximumSide, std::sqrt(kMaximumCells)) / scale;
  const auto clip = [&](double& origin, double& extent, double limit) {
    if (extent <= limit) return;
    origin += (extent - limit) / 2;
    extent = limit;
  };
  const double aspect = std::sqrt(std::max(local.width, 1e-6) / std::max(local.height, 1e-6));
  clip(local.x, local.width, std::min(kMaximumSide / scale, side * aspect));
  clip(local.y, local.height, std::min(kMaximumSide / scale, side / aspect));
  // Align to the cell lattice in 64-cell blocks, so growth reallocates rarely.
  const double left = std::floor(local.x * scale) - 2;
  const double top = std::floor(local.y * scale) - 2;
  const double right = std::ceil((local.x + local.width) * scale) + 2;
  const double bottom = std::ceil((local.y + local.height) * scale) + 2;
  const double width = std::ceil((right - left) / 64) * 64;
  const double height = std::ceil((bottom - top) / 64) * 64;
  current.scale = scale;
  current.bounds = {left / scale, top / scale, width / scale, height / scale};
  if (previous && previous->scale == scale && previous->state) {
    const auto& old = previous->bounds;
    const auto& needed = current.bounds;
    if (needed.x >= old.x && needed.y >= old.y && needed.x + needed.width <= old.x + old.width &&
        needed.y + needed.height <= old.y + old.height) {
      current.bounds = old;
    } else {
      // Keep everything grown so far; the union stays lattice-aligned.
      auto united = core::united(old, needed);
      const double cells_wide = std::min(kMaximumSide, std::round(united.width * scale));
      const double cells_high = std::min(kMaximumSide, std::round(united.height * scale));
      united.width = cells_wide / scale;
      united.height = cells_high / scale;
      current.bounds = united;
    }
  }
  return true;
}

std::optional<core::AffineTransform> reaction_diffusion_capture_transform(
    const core::EvaluatedEffect::DatamoshFrame& step, const ReactionDiffusionState& current) {
  const auto inverse = core::inverse(step.organic_world);
  if (!inverse) return std::nullopt;
  const core::AffineTransform grid{current.scale, 0, 0, current.scale,
      -current.bounds.x * current.scale, -current.bounds.y * current.scale};
  return core::compose(grid, *inverse);
}

bool step_reaction_diffusion(SkSurface& destination, const core::EvaluatedEffect::DatamoshFrame& step,
    ReactionDiffusionState& current, const ReactionDiffusionState* previous, ReactionDiffusionSurfaces& surfaces,
    std::optional<std::chrono::steady_clock::time_point> deadline, SceneDrawMetrics& metrics,
    std::optional<ReactionDiffusionLiveSteps> live) {
  const auto& r = runtimes();
  if (!r.ready() || !current.source) return false;
  const auto& s = step.reaction_diffusion;
  const bool reset = !previous || !previous->state || !step.enabled;
  const int width = grid_width(current);
  const int height = grid_height(current);
  current.steps = reset ? 0 : previous->steps;
  current.partial = false;
  // Frame start: carry the previous state onto this grid and seed new source areas.
  {
    SkRuntimeEffectBuilder inject(r.inject);
    bind_seed(inject, s, current);
    inject.child("seedImage") = nearest(current.source, SkTileMode::kDecal);
    inject.uniform("reset") = reset ? 1 : 0;
    if (reset) {
      inject.child("previousState") = SkShaders::Color(SK_ColorTRANSPARENT);
      inject.child("previousSeed") = SkShaders::Color(SK_ColorTRANSPARENT);
      inject.uniform("previousRect") = SkV4{0, 0, -1, -1};
      inject.uniform("previousSeeded") = 1;
    } else {
      // The local matrix places previous grid pixels at their position on this grid.
      const auto mapping = grid_mapping(*previous, current);
      inject.child("previousState") = linear(previous->state, &mapping);
      inject.child("previousSeed") = previous->source
          ? linear(previous->source, &mapping, SkTileMode::kDecal) : SkShaders::Color(SK_ColorTRANSPARENT);
      inject.uniform("previousSeeded") = previous->source ? 1 : 0;
      const auto rect = mapping.mapRect(SkRect::MakeWH(float(previous->state->width()),
          float(previous->state->height())));
      inject.uniform("previousRect") = SkV4{rect.left(), rect.top(), rect.right(), rect.bottom()};
    }
    if (!surface(destination, surfaces.state[0], width, height, metrics)) return false;
    if (!paint(*surfaces.state[0], inject.makeShader(), metrics)) return false;
  }
  auto state = surfaces.state[0]->makeImageSnapshot();
  // Pigment carries over from the previous grid, then stamps this frame's source.
  SkRuntimeEffectBuilder pigment(r.pigment);
  bind_seed(pigment, s, current);
  pigment.child("seedImage") = nearest(current.source, SkTileMode::kDecal);
  std::size_t pigment_cursor{};
  sk_sp<SkImage> colors;
  const auto update_pigment = [&](sk_sp<SkShader> carried) {
    pigment.child("pigmentImage") = std::move(carried);
    pigment.child("stateImage") = nearest(state);
    auto& target = surfaces.pigment[pigment_cursor++ % 2];
    if (!surface(destination, target, width, height, metrics)) return false;
    colors.reset();
    const bool painted = paint(*target, pigment.makeShader(), metrics);
    // Release the inputs, so the next pass into either surface needs no copy.
    pigment.child("pigmentImage") = nullptr;
    pigment.child("stateImage") = nullptr;
    if (!painted) return false;
    colors = target->makeImageSnapshot();
    return bool(colors);
  };
  {
    sk_sp<SkShader> carried = SkShaders::Color(SK_ColorTRANSPARENT);
    if (!reset && previous->pigment) {
      const auto mapping = grid_mapping(*previous, current);
      carried = previous->pigment->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{}, &mapping);
    }
    if (!update_pigment(std::move(carried))) return false;
  }
  // This frame's target: Evolution, or its highest Field value (cells below it stop early).
  const double target = std::floor(support(step.parameter_maps, "reaction_diffusion.evolution", s.evolution));
  const int count = live ? std::max(live->count, 0) : int(std::clamp(target - current.steps, 0.0, 1e9));
  sk_sp<SkImage> rates, limits;
  const bool maps = count > 0 &&
      bake_parameters(destination, step, current, core::kReactionDiffusionCellsPerPeriod, current.steps,
          live, surfaces, rates, limits, metrics);
  SkRuntimeEffectBuilder advance(r.step);
  bind_seed(advance, s, current);
  advance.child("seedImage") = nearest(current.source, SkTileMode::kDecal);
  advance.child("rateImage") = maps ? nearest(rates) : SkShaders::Color(SK_ColorTRANSPARENT);
  advance.child("limitImage") = maps ? nearest(limits) : SkShaders::Color(SK_ColorTRANSPARENT);
  advance.uniform("useMaps") = maps ? 1 : 0;
  advance.uniform("rates") = SkV2{float(s.feed), float(s.kill)};
  if (!maps && s.mix > 0) {
    const auto mixed = core::reaction_diffusion_mixed_rates({s.feed, s.kill}, {s.feed_b, s.kill_b}, s.mix);
    advance.uniform("rates") = SkV2{float(mixed.feed), float(mixed.kill)};
  }
  const double ratio = s.scale * current.scale / core::kReactionDiffusionCellsPerPeriod;
  advance.uniform("diffusion") = float(std::clamp(ratio * ratio, 1.0 / 36.0, 1.0));
  advance.uniform("remaining") = float(count);
  advance.uniform("live") = live ? 1 : 0;
  sk_sp<SkImage> fence;
  if (count > 0 && live && live->spread_cells > 0 && s.seed == core::ReactionDiffusionSeed::shape) {
    fence = simulation_spread_fence(destination, current, live->spread_cells,
        std::max(s.scale * current.scale, 4.0), surfaces.fence, metrics);
    if (!fence) return false;
  }
  advance.child("fenceImage") = fence ? nearest(fence) : SkShaders::Color(SK_ColorWHITE);
  advance.uniform("fenced") = fence ? 1 : 0;
  advance.uniform("stepBase") = float(std::fmod(current.steps, 65536.0));
  advance.uniform("keepSource") = s.keep_source ? 1 : 0;
  advance.uniform("diffusionRates") = SkV2{float(core::kReactionDiffusionDiffusionA),
      float(core::kReactionDiffusionDiffusionB)};
  std::size_t cursor = 1;
  int done = 0;
  for (int index = 0; index < count; ++index) {
    advance.child("stateImage") = nearest(state);
    advance.uniform("stepIndex") = float(index);
    auto& next = surfaces.state[cursor++ % 2];
    if (!surface(destination, next, width, height, metrics)) return false;
    state.reset();
    if (!paint(*next, advance.makeShader(), metrics)) return false;
    advance.child("stateImage") = nullptr;
    state = next->makeImageSnapshot();

    if (!state) return false;
    current.steps += 1;
    done = index + 1;
    if (done % kPigmentInterval == 0 && !update_pigment(nearest(colors, SkTileMode::kDecal))) return false;
    if ((index + 1) % kFlushInterval == 0) flush(destination);
    if (deadline && (index + 1) % kDeadlineInterval == 0 && index + 1 < count &&
        std::chrono::steady_clock::now() >= *deadline) {
      current.partial = true;
      break;
    }
  }
  if (done % kPigmentInterval != 0 && !update_pigment(nearest(colors, SkTileMode::kDecal))) return false;
  current.state = state;
  current.pigment = colors;
  return current.state && current.pigment;
}

bool draw_reaction_diffusion_output(SkSurface& destination, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input, core::Rect bounds, double raster_scale, const ReactionDiffusionState& grid,
    SceneDrawMetrics& metrics, bool owner_local) {
  const auto& r = runtimes();
  if (!r.ready() || !input || !grid.state || !grid.pigment) return false;
  const auto& s = effect.reaction_diffusion;
  auto source = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  // Nothing has grown yet: the exact source.
  if (grid.steps <= 0) return paint(destination, std::move(source), metrics);
  sk_sp<SkImage> paper;
  const bool use_paper = s.seed != core::ReactionDiffusionSeed::shape && !s.keep_source && grid.source;
  if (use_paper) {
    const int width = grid.source->width();
    const int height = grid.source->height();
    std::array<sk_sp<SkSurface>, 2> fill;
    SkRuntimeEffectBuilder builder(r.paper);
    bind_seed(builder, s, grid);
    builder.child("seedImage") = nearest(grid.source, SkTileMode::kDecal);
    builder.child("paperImage") = SkShaders::Color(SK_ColorTRANSPARENT);
    builder.uniform("initial") = 1;
    builder.uniform("jump") = 1.0F;
    if (!surface(destination, fill[0], width, height, metrics)) return false;
    if (!paint(*fill[0], builder.makeShader(), metrics)) return false;
    paper = fill[0]->makeImageSnapshot();
    builder.uniform("initial") = 0;
    std::size_t cursor = 1;
    for (int jump = int(std::bit_ceil(unsigned(std::max(width, height)))) / 2; jump >= 1; jump /= 2) {
      builder.child("paperImage") = nearest(paper, SkTileMode::kDecal);
      builder.uniform("jump") = float(jump);
      auto& target = fill[cursor++ % 2];
      if (!surface(destination, target, width, height, metrics)) return false;
      paper.reset();
      if (!paint(*target, builder.makeShader(), metrics)) return false;
      builder.child("paperImage") = nullptr;
      paper = target->makeImageSnapshot();
      if (!paper) return false;
    }
  }
  SkRuntimeEffectBuilder output(r.output);
  bind_seed(output, s, grid);
  output.child("inputImage") = std::move(source);
  output.child("stateImage") = nearest(grid.state);
  output.child("pigmentImage") = linear(grid.pigment, nullptr, SkTileMode::kDecal);
  output.child("paperImage") = paper ? linear(paper, nullptr, SkTileMode::kClamp) : SkShaders::Color(SK_ColorWHITE);
  // FX pixel -> FX owner-local -> world (now) -> simulation owner frame -> grid pixel.
  const auto owner = effect.noise_object_mapping
      ? core::inverse(*effect.noise_object_mapping).value_or(effect.datamosh_world) : effect.datamosh_world;
  const auto to_grid = core::inverse(owner);
  if (!to_grid) return false;
  const auto a = owner_local ? core::AffineTransform{} : core::compose(*to_grid, effect.datamosh_world);
  const double k = grid.scale / raster_scale;
  output.uniform("gridBasis") = SkV4{float(a.a * k), float(a.b * k), float(a.c * k), float(a.d * k)};
  output.uniform("gridOffset") = SkV2{
      float((a.a * bounds.x + a.c * bounds.y + a.tx - grid.bounds.x) * grid.scale),
      float((a.b * bounds.x + a.d * bounds.y + a.ty - grid.bounds.y) * grid.scale)};
  output.uniform("inkLevel") = float(core::kReactionDiffusionInkLevel);
  output.uniform("keepSource") = s.keep_source ? 1 : 0;
  output.uniform("usePaper") = paper ? 1 : 0;
  return paint(destination, output.makeShader(), metrics);
}

} // namespace vecto::renderer::detail
