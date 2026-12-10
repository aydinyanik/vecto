#include "skia_lenia.hpp"

#include "skia_effect_parameter.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_lenia_crowding.hpp"
#include "skia_simulation_flow.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/lenia.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::renderer::detail {
namespace {

// A and U are stored as hi + lo / 1024 pairs (about 21 bits): F16 alone drifts from the
// CPU reference on long runs. All channels stay within [0, 1].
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
  uniform float2 cellOrigin;
  float3 straightOf(float4 c) {
    return c.a > 0.0001 ? c.rgb / c.a : float3(0.0);
  }
  // Seed weight: coverage for Shape, Soup and Creatures, darkness or lightness inside alpha
  // for the tones.
  float coverage(float4 c) {
    float alpha = clamp(c.a, 0.0, 1.0);
    if (seedMode <= 1 || seedMode == 4) return alpha;
    float luma = clamp(dot(straightOf(c), float3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
    float tone = pow(luma, 1.0 / 2.2);
    return alpha * (seedMode == 2 ? 1.0 - tone : tone);
  }
  // core::lenia_seed_noise: value noise at a third of the kernel radius on the owner-local lattice.
  float latticeHash(float2 cell, float variation) {
    return fract(sin(dot(cell + variation * float2(0.618034, 1.324718), float2(12.9898, 78.233))) * 43758.5453);
  }
  float seedNoise(float2 p, float variation) {
    float2 x = (floor(p) + cellOrigin) / SEED_PERIOD;
    float2 i = floor(x);
    float2 t = x - i;
    t = t * t * (3.0 - 2.0 * t);
    float a = latticeHash(i, variation);
    float b = latticeHash(i + float2(1.0, 0.0), variation);
    float c = latticeHash(i + float2(0.0, 1.0), variation);
    float d = latticeHash(i + float2(1.0, 1.0), variation);
    return mix(mix(a, b, t.x), mix(c, d, t.x), t.y);
  }
  float seedValue(float weight, float density, float variation, float2 p) {
    float n = seedNoise(p, variation);
    if (seedMode != 1) return clamp(weight * density * (0.75 + 0.5 * n), 0.0, 1.0);
    float alive = clamp((n - (1.0 - density)) / max(density, 0.001), 0.0, 1.0);
    return weight * alive;
  }
)";

// Frame start: carry the previous state onto this frame's grid, then seed where the source
// newly appears (everywhere on the first frame).
constexpr auto kInject = R"(
  uniform shader previousState;
  uniform shader previousSeed;
  uniform shader seedImage;
  uniform shader densityMap;
  uniform shader variationMap;
  uniform float2x2 basis;
  uniform float2 worldOffset;
  uniform float4 previousRect;
  uniform int previousSeeded;
  uniform int reset;
  // Creatures: one candidate blob per lattice cell of the owner-local cell grid, kept with
  // probability Seed Density when the artwork covers its centre. It sits inside its own
  // lattice cell, so a cell only checks one candidate.
  float creatureSeed(float2 p, float density, float variation) {
    float2 cell = floor(p) + 0.5 + cellOrigin;
    float spacing = CREATURE_SPACING * KERNEL_R.0;
    float2 lattice = floor(cell / spacing);
    if (latticeHash(lattice, variation + 0.31) >= density) return 0.0;
    float2 jitter = float2(latticeHash(lattice, variation + 0.47), latticeHash(lattice, variation + 0.73));
    float2 centre = (lattice + 0.25 + 0.5 * jitter) * spacing;
    if (coverage(seedImage.eval(centre - cellOrigin)) < 0.5) return 0.0;
    float angle = 6.2831853 * latticeHash(lattice, variation + 0.89);
    float2 d = cell - centre;
    float2 q = float2(d.x * cos(angle) + d.y * sin(angle), d.y * cos(angle) - d.x * sin(angle)) / KERNEL_R.0;
    float e = (q.x * q.x) / (CREATURE_LENGTH * CREATURE_LENGTH) + (q.y * q.y) / (CREATURE_WIDTH * CREATURE_WIDTH);
    if (e >= 1.0) return 0.0;
    return clamp(0.8 * (0.5 + seedNoise(p, variation)) * (1.0 - e), 0.0, 1.0);
  }
  float4 main(float2 p) {
    float2 world = basis * p + worldOffset;
    float density = clamp(densityMap.eval(world).r, 0.0, 1.0);
    float variation = floor(variationMap.eval(world).r + 0.5);
    if (seedMode == 4) {
      // Creatures are placed once, at the start; later frames carry the state.
      if (reset != 0) return encodePair(float2(creatureSeed(p, density, variation), 0.0));
      bool kept = p.x >= previousRect.x && p.y >= previousRect.y && p.x <= previousRect.z && p.y <= previousRect.w;
      return kept ? previousState.eval(p) : encodePair(float2(0.0));
    }
    float c = coverage(seedImage.eval(p));
    if (reset != 0) return encodePair(float2(seedValue(c, density, variation, p), 0.0));
    bool inside = p.x >= previousRect.x && p.y >= previousRect.y &&
        p.x <= previousRect.z && p.y <= previousRect.w;
    float2 v = inside ? decodePair(previousState.eval(p)) : float2(0.0);
    float before = inside ? (previousSeeded != 0 ? coverage(previousSeed.eval(p)) : c) : 0.0;
    float added = max(c - before, 0.0);
    v.x = max(v.x, seedValue(added, density, variation, p));
    return encodePair(v);
  }
)";

// Field-driven rule and terms, baked once per frame onto the grid.
constexpr auto kParameters = R"(
  uniform shader growthCenter;
  uniform shader growthWidth;
  uniform shader timeResolution;
  uniform shader ring1;
  uniform shader ring2;
  uniform shader ring3;
  uniform shader rings;
  uniform shader scaleMap;
  uniform shader habitat;
  uniform shader killMap;
  uniform shader inject;
  uniform shader evolutionMap;
  uniform shader speedMap;
  uniform shader flowStrength;
  uniform shader flowAngle;
  uniform shader crowdingMap;
  uniform shader crowdingRadiusMap;
  uniform float2x2 basis;
  uniform float2 worldOffset;
  uniform int stage;
  uniform int live;
  uniform float speedMax;
  uniform float baseScale;
  uniform float stepsDone;
  uniform float flowCells;  // cells per step for 1 unit per second
  float4 main(float2 p) {
    float2 world = basis * p + worldOffset;
    if (stage == 0) {
      return encodePair(float2(clamp(growthCenter.eval(world).r, 0.0, 1.0),
          clamp(growthWidth.eval(world).r, 0.001, 0.5)));
    }
    if (stage == 1) {
      float shrink = clamp(scaleMap.eval(world).r / max(baseScale, 0.001), 0.25, 1.0);
      return float4(clamp(habitat.eval(world).r, 0.0, 1.0), clamp(killMap.eval(world).r, 0.0, 1.0),
          clamp(inject.eval(world).r, 0.0, 1.0), shrink);
    }
    if (stage == 2) {
      float dt = 1.0 / clamp(timeResolution.eval(world).r, 1.0, 100.0);
      return float4(clamp(ring1.eval(world).r, 0.0, 1.0), clamp(ring2.eval(world).r, 0.0, 1.0),
          clamp(ring3.eval(world).r, 0.0, 1.0), dt);
    }
    if (stage == 3) {
      float count = clamp(floor(rings.eval(world).r + 0.5), 1.0, 3.0) / 4.0;
      if (live != 0) {
        float rate = clamp(speedMap.eval(world).r / max(speedMax, 0.001), 0.0, 1.0);
        return float4(count, rate, 0.0, 1.0);
      }
      float left = clamp(floor(evolutionMap.eval(world).r) - stepsDone, 0.0, 1000000.0) / 1048576.0;
      float hi = floor(left * 1024.0) / 1024.0;
      return float4(count, hi, clamp((left - hi) * 1024.0, 0.0, 1.0), 1.0);
    }
    if (stage == 5) return float4(max(crowdingMap.eval(world).r, 0.0), crowdingRadiusMap.eval(world).r, 0.0, 1.0);
    return float4(flowStrength.eval(world).r * flowCells, radians(flowAngle.eval(world).r), 0.0, 1.0);
  }
)";

// One Lenia step: U = K * A over the ring kernel (analytic per tap at the local radius,
// normalised from a table), growth G with the Habitat bias, clamp, the Inject floor, then Kill.
constexpr auto kStep = R"(
  uniform shader stateImage;
  uniform shader paramA;
  uniform shader paramB;
  uniform shader paramC;
  uniform shader paramD;
  uniform shader normTable;
  uniform shader fenceImage;
  uniform shader crowdImage;
  uniform int crowded;
  uniform int useMaps;
  uniform int fenced;
  uniform int live;
  uniform float2 rule;
  uniform float4 terms;
  uniform float4 ringTerms;
  uniform float ringCount;
  uniform float uniformNorm;
  uniform float remaining;
  uniform float stepIndex;
  uniform float stepBase;
  float shell(float r, float n, float3 b) {
    float band = r * n;
    float index = min(floor(band), n - 1.0);
    float x = band - index;
    if (x <= 0.0 || x >= 1.0) return 0.0;
    float h = index < 0.5 ? b.x : (index < 1.5 ? b.y : b.z);
    return h * exp(4.0 - 1.0 / (x * (1.0 - x)));
  }
  float tableSum(float n, float ring, float shrink) {
    float column = (shrink - 0.25) / 0.75 * 63.0 + 0.5;
    return normTable.eval(float2(column, (n - 1.0) * 3.0 + ring + 0.5)).r;
  }
  float4 main(float2 p) {
    float4 raw = stateImage.eval(p);
    float a = decodePair(raw).x;
    float mu = rule.x;
    float sigma = rule.y;
    float4 t = terms;
    float3 b = ringTerms.xyz;
    float dt = ringTerms.w;
    float n = ringCount;
    float norm = uniformNorm;
    float left = remaining;
    if (useMaps != 0) {
      float2 ms = decodePair(paramA.eval(p));
      mu = ms.x;
      sigma = max(ms.y, 0.001);
      t = paramB.eval(p);
      float4 c = paramC.eval(p);
      b = c.xyz;
      dt = c.w;
      float4 d = paramD.eval(p);
      n = floor(d.x * 4.0 + 0.5);
      if (live != 0) {
        // Live Speed Field: a cell at rate r advances on r of the steps, evenly spaced.
        float step = stepBase + stepIndex;
        if (floor((step + 1.0) * d.y) <= floor(step * d.y)) return raw;
      } else {
        left = floor((d.y + d.z / 1024.0) * 1048576.0 + 0.5);
      }
      float total = b.x * tableSum(n, 0.0, t.w) + b.y * tableSum(n, 1.0, t.w) + b.z * tableSum(n, 2.0, t.w);
      norm = total > 0.000001 ? 1.0 / total : 0.0;
    }
    if (live == 0 && stepIndex >= left) return raw;
    float radius = KERNEL_R.0 * t.w;
    float u = 0.0;
    for (int dy = -KERNEL_R; dy <= KERNEL_R; ++dy) {
      for (int dx = -KERNEL_R; dx <= KERNEL_R; ++dx) {
        float distance = length(float2(float(dx), float(dy)));
        if (distance >= KERNEL_R.0 || distance <= 0.0 || distance >= radius) continue;
        float w = shell(distance / radius, n, b);
        if (w > 0.0) u += w * decodePair(stateImage.eval(p + float2(float(dx), float(dy)))).x;
      }
    }
    u *= norm;
    float g = 2.0 * exp(-(u - mu) * (u - mu) / (2.0 * sigma * sigma)) - 1.0 - 2.0 * (1.0 - t.x);
    // Live Spread: creatures fade organically toward the limit, like a Habitat edge.
    if (fenced != 0) g -= 2.0 * (1.0 - fenceImage.eval(p).r);
    // Crowding: packed neighbourhoods hold back their own growth (never decay, so a crowded
    // start fades until it has room instead of dying at once).
    if (crowded != 0 && g > 0.0) g *= max(1.0 - crowdImage.eval(p).r, 0.0);
    // Inject holds at least its value; Kill then erases.
    float next = max(clamp(a + dt * g, 0.0, 1.0), t.z) * (1.0 - t.y);
    return encodePair(float2(next, clamp(u, 0.0, 1.0)));
  }
)";

// The kernel taps: every cell offset strictly inside the kernel radius.
struct KernelTap final {
  int dx, dy;
  double distance;
};

const std::vector<KernelTap>& kernel_taps() {
  static const std::vector<KernelTap> taps = [] {
    std::vector<KernelTap> result;
    constexpr int radius = core::kLeniaKernelRadius;
    for (int dy = -radius; dy <= radius; ++dy) {
      for (int dx = -radius; dx <= radius; ++dx) {
        const double distance = std::hypot(double(dx), double(dy));
        if (distance > 0 && distance < radius) result.push_back({dx, dy, distance});
      }
    }
    return result;
  }();
  return taps;
}

// The step when no Field reshapes the kernel: the same update with the normalised kernel
// weights precomputed per frame (four per uniform slot), the taps unrolled. Each tap is one
// fetch and one multiply-add instead of a distance, a division and an exponential. Fields on
// the rule, Habitat, Kill, Inject, Time Resolution and the limits still apply per cell.
std::string fast_step_source() {
  const auto& taps = kernel_taps();
  const std::size_t slots = (taps.size() + 3) / 4;
  std::string source = R"(
  uniform shader stateImage;
  uniform shader paramA;
  uniform shader paramB;
  uniform shader paramC;
  uniform shader paramD;
  uniform shader fenceImage;
  uniform shader crowdImage;
  uniform int crowded;
  uniform int useMaps;
  uniform int fenced;
  uniform int live;
  uniform float2 rule;
  uniform float4 terms;
  uniform float dt;
  uniform float remaining;
  uniform float stepIndex;
  uniform float stepBase;
  uniform float4 weights[)" + std::to_string(slots) + R"(];
  float mass(float2 q) {
    float4 s = stateImage.eval(q);
    return s.r + s.g / 1024.0;
  }
  float4 main(float2 p) {
    float4 raw = stateImage.eval(p);
    float mu = rule.x;
    float sigma = rule.y;
    float4 t = terms;
    float rate = dt;
    float left = remaining;
    if (useMaps != 0) {
      float2 ms = decodePair(paramA.eval(p));
      mu = ms.x;
      sigma = max(ms.y, 0.001);
      t = paramB.eval(p);
      rate = paramC.eval(p).w;
      float4 d = paramD.eval(p);
      if (live != 0) {
        // Live Speed Field: a cell at rate r advances on r of the steps, evenly spaced.
        float step = stepBase + stepIndex;
        if (floor((step + 1.0) * d.y) <= floor(step * d.y)) return raw;
      } else {
        left = floor((d.y + d.z / 1024.0) * 1048576.0 + 0.5);
      }
    }
    if (live == 0 && stepIndex >= left) return raw;
    float a = raw.r + raw.g / 1024.0;
    float u = 0.0;
)";
  const char* lanes[] = {"x", "y", "z", "w"};
  for (std::size_t index = 0; index < taps.size(); ++index) {
    source += "    u += weights[" + std::to_string(index / 4) + "]." + lanes[index % 4] + " * mass(p + float2(" +
        std::to_string(taps[index].dx) + ".0, " + std::to_string(taps[index].dy) + ".0));\n";
  }
  source += R"(
    float g = 2.0 * exp(-(u - mu) * (u - mu) / (2.0 * sigma * sigma)) - 1.0 - 2.0 * (1.0 - t.x);
    if (fenced != 0) g -= 2.0 * (1.0 - fenceImage.eval(p).r);
    // Crowding: packed neighbourhoods hold back their own growth (never decay, so a crowded
    // start fades until it has room instead of dying at once).
    if (crowded != 0 && g > 0.0) g *= max(1.0 - crowdImage.eval(p).r, 0.0);
    float next = max(clamp(a + rate * g, 0.0, 1.0), t.z) * (1.0 - t.y);
    return encodePair(float2(next, clamp(u, 0.0, 1.0)));
  }
)";
  return source;
}

// Source color travels with the mass: the source body stamps its color, an empty cell
// forgets it, and a newly reached cell takes the color of its neighbor with the most mass.
constexpr auto kPigment = R"(
  uniform shader pigmentImage;
  uniform shader stateImage;
  uniform shader seedImage;
  void consider(float2 p, inout float best, inout float4 color) {
    float4 candidate = pigmentImage.eval(p);
    if (candidate.a > 0.5) {
      float mass = decodePair(stateImage.eval(p)).x;
      if (mass > best) {
        best = mass;
        color = candidate;
      }
    }
  }
  float4 main(float2 p) {
    float mass = decodePair(stateImage.eval(p)).x;
    float4 source = seedImage.eval(p);
    if (coverage(source) >= 0.5 && mass > 0.02) return float4(straightOf(source), 1.0);
    if (mass < 0.02) return float4(0.0);
    float4 own = pigmentImage.eval(p);
    if (own.a > 0.5) return own;
    float best = -1.0;
    float4 color = float4(0.0);
    for (int y = -1; y <= 1; ++y) {
      for (int x = -1; x <= 1; ++x) {
        if (x != 0 || y != 0) consider(p + float2(float(x), float(y)), best, color);
      }
    }
    return color;
  }
)";

// Device-resolution output: a Catmull-Rom surface through the displayed value, remapped by
// Range and Gamma into the Color Map (or Source Colors), with Alpha From Value or Opaque.
constexpr auto kOutput = R"(
  uniform shader inputImage;
  uniform shader stateImage;
  uniform shader pigmentImage;
  uniform shader ramp;
  uniform shader growthCenter;
  uniform shader growthWidth;
  uniform shader rangeStart;
  uniform shader rangeEnd;
  uniform shader gammaMap;
  uniform float2x2 gridBasis;
  uniform float2 gridOffset;
  uniform int display;
  uniform int opaque;
  uniform int sourceColors;
  uniform int keepSource;
  float4 weights(float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return 0.5 * float4(-t3 + 2.0 * t2 - t, 3.0 * t3 - 5.0 * t2 + 2.0,
        -3.0 * t3 + 4.0 * t2 + t, t3 - t2);
  }
  float2 sampleState(float2 q) {
    float2 x = q - 0.5;
    float2 base = floor(x);
    float2 t = x - base;
    float4 wx = weights(t.x);
    float4 wy = weights(t.y);
    float2 value = float2(0.0);
    for (int j = 0; j < 4; ++j) {
      float2 row = float2(0.0);
      for (int i = 0; i < 4; ++i) {
        row += wx[i] * decodePair(stateImage.eval(base + float2(float(i) - 0.5, float(j) - 0.5)));
      }
      value += wy[j] * row;
    }
    return clamp(value, 0.0, 1.0);
  }
  float4 main(float2 p) {
    float4 source = inputImage.eval(p);
    float2 q = gridBasis * p + gridOffset;
    float2 au = sampleState(q);
    float value = au.x;
    float alpha = au.x;
    if (display == 1) {
      value = au.y;
      alpha = au.y;
    } else if (display == 2) {
      float mu = growthCenter.eval(p).r;
      float sigma = max(growthWidth.eval(p).r, 0.001);
      float g = 2.0 * exp(-(au.y - mu) * (au.y - mu) / (2.0 * sigma * sigma)) - 1.0;
      value = g * 0.5 + 0.5;
      // Where nothing is near, nothing grows or shrinks: transparent.
      alpha = clamp(au.y / max(mu, 0.001), 0.0, 1.0);
    }
    float start = rangeStart.eval(p).r;
    float end = rangeEnd.eval(p).r;
    float span = end - start;
    float t = abs(span) > 0.000001 ? clamp((value - start) / span, 0.0, 1.0) : step(start, value);
    t = pow(t, 1.0 / max(gammaMap.eval(p).r, 0.01));
    if (display != 2) alpha = t;
    float4 color;
    if (sourceColors != 0) {
      float4 pigment = pigmentImage.eval(q);
      color = float4(pigment.a > 0.0001 ? pigment.rgb / pigment.a : float3(0.0), 1.0);
    } else {
      color = ramp.eval(float2(0.5 + t * 1023.0, 0.5));
      color = float4(color.a > 0.0001 ? color.rgb / color.a : float3(0.0), color.a);
    }
    float a = clamp(color.a * (opaque != 0 ? 1.0 : alpha), 0.0, 1.0);
    float4 life = float4(color.rgb * a, a);
    return keepSource != 0 ? life + source * (1.0 - life.a) : life;
  }
)";

// The kernel radius and seed period are literals in the shaders (loop bounds must be constant).
void substitute(std::string& source, std::string_view token, const std::string& value) {
  for (auto at = source.find(token); at != std::string::npos; at = source.find(token, at + value.size())) {
    source.replace(at, token.size(), value);
  }
}

sk_sp<SkRuntimeEffect> compile(const std::string& body) {
  std::string source = std::string(kCommon) + body;
  substitute(source, "KERNEL_R", std::to_string(core::kLeniaKernelRadius));
  substitute(source, "SEED_PERIOD", std::to_string(core::kLeniaSeedPeriod));
  substitute(source, "CREATURE_SPACING", std::to_string(core::kLeniaCreatureSpacing));
  substitute(source, "CREATURE_LENGTH", std::to_string(core::kLeniaCreatureLength));
  substitute(source, "CREATURE_WIDTH", std::to_string(core::kLeniaCreatureWidth));
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Lenia: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}

struct Runtimes final {
  sk_sp<SkRuntimeEffect> inject = compile(kInject);
  sk_sp<SkRuntimeEffect> parameters = compile(kParameters);
  sk_sp<SkRuntimeEffect> step = compile(kStep);
  sk_sp<SkRuntimeEffect> fast_step = compile(fast_step_source());
  sk_sp<SkRuntimeEffect> pigment = compile(kPigment);
  sk_sp<SkRuntimeEffect> output = compile(kOutput);
  [[nodiscard]] bool ready() const {
    return inject && parameters && step && fast_step && pigment && output;
  }
};

const Runtimes& runtimes() {
  static const Runtimes compiled;
  return compiled;
}

// The convolution reads about 1800 cells per cell: a smaller cap than Reaction Diffusion.
constexpr double kMaximumCells = 1536.0 * 1024.0;
constexpr double kMaximumSide = 4096;
constexpr int kPigmentInterval = 8;
constexpr int kFlushInterval = 64;
constexpr int kDeadlineInterval = 8;

// Properties a Field may drive per cell during the steps (Speed only in Live).
constexpr std::array<std::string_view, 13> kStepProperties{
    "lenia.growth_center", "lenia.growth_width", "lenia.time_resolution", "lenia.ring_1", "lenia.ring_2",
    "lenia.ring_3", "lenia.rings", "lenia.scale", "lenia.habitat", "lenia.kill", "lenia.inject",
    "lenia.evolution", "lenia.speed"};

// Of those, the ones that reshape the kernel and need the analytic per-tap step.
constexpr std::array<std::string_view, 5> kKernelProperties{
    "lenia.scale", "lenia.ring_1", "lenia.ring_2", "lenia.ring_3", "lenia.rings"};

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

SkMatrix grid_mapping(const ReactionDiffusionState& from, const ReactionDiffusionState& to) {
  SkMatrix mapping;
  const double ratio = from.scale / to.scale;
  mapping.setScaleTranslate(float(1 / ratio), float(1 / ratio),
      float((from.bounds.x - to.bounds.x) * to.scale), float((from.bounds.y - to.bounds.y) * to.scale));
  return mapping;
}

void bind_seed(SkRuntimeEffectBuilder& builder, const core::LeniaSettings& settings, const ReactionDiffusionState& grid) {
  builder.uniform("seedMode") = int(settings.seed);
  builder.uniform("cellOrigin") = SkV2{float(std::round(grid.bounds.x * grid.scale)),
      float(std::round(grid.bounds.y * grid.scale))};
}

// Grid pixel -> owner-local -> world, where the Field maps are sampled.
void bind_world(SkRuntimeEffectBuilder& builder, const core::EvaluatedEffect::DatamoshFrame& step,
    const ReactionDiffusionState& grid) {
  const auto& w = step.organic_world;
  const double unit = 1 / grid.scale;
  builder.uniform("basis") = SkV4{float(w.a * unit), float(w.b * unit), float(w.c * unit), float(w.d * unit)};
  const double x = grid.bounds.x;
  const double y = grid.bounds.y;
  builder.uniform("worldOffset") = SkV2{float(w.a * x + w.c * y + w.tx), float(w.b * x + w.d * y + w.ty)};
}

// Per ring sums of the bump over a kernel shrunk to each of 64 ratios in [0.25, 1], one row
// per (rings, ring): a weighted sum with the ring heights normalises the kernel per cell.
const sk_sp<SkImage>& normalisation_table() {
  static const sk_sp<SkImage> table = [] {
    constexpr int columns = core::kLeniaNormalisationSamples;
    constexpr int rows = core::kLeniaMaximumRings * 3;
    std::vector<float> pixels(std::size_t(columns) * rows * 4, 0.0F);
    for (int rings = 1; rings <= core::kLeniaMaximumRings; ++rings) {
      for (int column = 0; column < columns; ++column) {
        const double ratio = core::kLeniaMinimumScaleRatio +
            (1.0 - core::kLeniaMinimumScaleRatio) * column / double(columns - 1);
        const auto sums = core::lenia_ring_sums(rings, ratio);
        for (int ring = 0; ring < 3; ++ring) {
          const auto index = (std::size_t((rings - 1) * 3 + ring) * columns + std::size_t(column)) * 4;
          pixels[index] = float(sums[std::size_t(ring)]);
          pixels[index + 3] = 1.0F;
        }
      }
    }
    const auto info = SkImageInfo::Make(columns, rows, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
    return SkImages::RasterFromPixmapCopy(SkPixmap(info, pixels.data(), std::size_t(columns) * 16U));
  }();
  return table;
}

std::array<double, 3> heights(const core::LeniaSettings& s) {
  return {s.ring_1, s.ring_2, s.ring_3};
}

double uniform_normalisation(const core::LeniaSettings& s, double shrink) {
  const auto sums = core::lenia_ring_sums(s.rings, shrink);
  const auto h = heights(s);
  double total = 0;
  for (int ring = 0; ring < s.rings; ++ring) total += h[std::size_t(ring)] * sums[std::size_t(ring)];
  return total > 1e-9 ? 1.0 / total : 0.0;
}

struct Baked final {
  sk_sp<SkImage> rule, terms, rings, limits, flow, crowding;
};

sk_sp<SkShader> field_or(const core::EvaluatedEffect& values, std::string_view property, double base) {
  return effect_parameter(values, property, base, {}, 1);
}

// Per-frame Field parameters on the grid. `steps`, `flow` and `crowding` say which groups any
// Field drives.
bool bake_parameters(SkSurface& destination, const core::EvaluatedEffect::DatamoshFrame& step,
    const ReactionDiffusionState& grid, double steps_done, double flow_cells_per_unit,
    const std::optional<ReactionDiffusionLiveSteps>& live, bool steps, bool flow, bool crowding,
    LeniaSurfaces& surfaces, Baked& baked, SceneDrawMetrics& metrics) {
  const auto& s = step.lenia;
  core::EvaluatedEffect values;
  values.parameter_maps = step.parameter_maps;
  SkRuntimeEffectBuilder builder(runtimes().parameters);
  builder.child("growthCenter") = field_or(values, "lenia.growth_center", s.growth_center);
  builder.child("growthWidth") = field_or(values, "lenia.growth_width", s.growth_width);
  builder.child("timeResolution") = field_or(values, "lenia.time_resolution", s.time_resolution);
  builder.child("ring1") = field_or(values, "lenia.ring_1", s.ring_1);
  builder.child("ring2") = field_or(values, "lenia.ring_2", s.ring_2);
  builder.child("ring3") = field_or(values, "lenia.ring_3", s.ring_3);
  builder.child("rings") = field_or(values, "lenia.rings", s.rings);
  builder.child("scaleMap") = field_or(values, "lenia.scale", s.scale);
  builder.child("habitat") = field_or(values, "lenia.habitat", s.habitat);
  builder.child("killMap") = field_or(values, "lenia.kill", s.kill);
  builder.child("inject") = field_or(values, "lenia.inject", s.inject);
  builder.child("evolutionMap") = field_or(values, "lenia.evolution", s.evolution);
  builder.child("speedMap") = field_or(values, "lenia.speed", s.speed);
  builder.child("flowStrength") = field_or(values, "lenia.flow_strength", s.flow_strength);
  builder.child("flowAngle") = field_or(values, "lenia.flow_angle", s.flow_angle);
  builder.child("crowdingMap") = field_or(values, "lenia.crowding", s.crowding);
  builder.child("crowdingRadiusMap") = field_or(values, "lenia.crowding_radius", s.crowding_radius);
  bind_world(builder, step, grid);
  builder.uniform("live") = live ? 1 : 0;
  builder.uniform("speedMax") = float(live ? live->speed_max : 1.0);
  builder.uniform("baseScale") = float(s.scale);
  builder.uniform("stepsDone") = float(steps_done);
  builder.uniform("flowCells") = float(flow_cells_per_unit);
  const int width = grid_width(grid);
  const int height = grid_height(grid);
  const auto bake = [&](int stage, sk_sp<SkImage>& image) {
    auto& target = surfaces.parameters[std::size_t(stage)];
    if (!surface(destination, target, width, height, metrics)) return false;
    builder.uniform("stage") = stage;
    if (!paint(*target, builder.makeShader(), metrics)) return false;
    image = target->makeImageSnapshot();
    return bool(image);
  };
  if (steps && (!bake(0, baked.rule) || !bake(1, baked.terms) || !bake(2, baked.rings) || !bake(3, baked.limits))) {
    return false;
  }
  if (flow && !bake(4, baked.flow)) return false;
  return !crowding || bake(5, baked.crowding);
}

void flush(SkSurface& destination) {
  if (auto* context = GrAsDirectContext(destination.recordingContext())) {
    context->flush();
    (void)context->submit(GrSyncCpu::kNo);
  }
}

} // namespace

bool plan_lenia(const core::EvaluatedEffect::DatamoshFrame& step, const ReactionDiffusionState* previous,
    ReactionDiffusionState& current) {
  const auto inverse = core::inverse(step.organic_world);
  if (!inverse) return false;
  // The evaluator already widened the world bounds by the possible growth.
  auto local = core::transformed_bounds(step.source.source.owner_bounds, *inverse);
  // Exact density: Scale is the creature radius, so the grid never coarsens to fit.
  const double scale = core::lenia_cells_per_unit(step.lenia.scale);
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
  if (step.lenia.wrap_edges) {
    // Wrap Edges: the grid is exactly the artwork's bounds on the lattice, a torus that
    // never grows.
    const double left = std::floor(local.x * scale);
    const double top = std::floor(local.y * scale);
    const double width = std::max(1.0, std::ceil((local.x + local.width) * scale) - left);
    const double height = std::max(1.0, std::ceil((local.y + local.height) * scale) - top);
    current.scale = scale;
    current.bounds = {left / scale, top / scale, width / scale, height / scale};
    return true;
  }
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
      // Keep everything grown so far, within the cell budget; the union stays lattice-aligned.
      auto united = core::united(old, needed);
      const double cells = std::sqrt(kMaximumCells);
      const double cells_wide = std::min({kMaximumSide, std::round(united.width * scale), cells * aspect});
      const double cells_high = std::min({kMaximumSide, std::round(united.height * scale), cells / aspect});
      united.width = std::max(cells_wide, needed.width * scale) / scale;
      united.height = std::max(cells_high, needed.height * scale) / scale;
      current.bounds = united;
    }
  }
  return true;
}

bool step_lenia(SkSurface& destination, const core::EvaluatedEffect::DatamoshFrame& step,
    ReactionDiffusionState& current, const ReactionDiffusionState* previous, LeniaSurfaces& surfaces,
    std::optional<std::chrono::steady_clock::time_point> deadline, SceneDrawMetrics& metrics,
    std::optional<ReactionDiffusionLiveSteps> live) {
  const auto& r = runtimes();
  if (!r.ready() || !current.source || !normalisation_table()) return false;
  const auto& s = step.lenia;
  const bool reset = !previous || !previous->state || !step.enabled;
  const int width = grid_width(current);
  const int height = grid_height(current);
  current.steps = reset ? 0 : previous->steps;
  current.partial = false;
  core::EvaluatedEffect values;
  values.parameter_maps = step.parameter_maps;
  // Frame start: carry the previous state onto this grid and seed new source areas.
  {
    SkRuntimeEffectBuilder inject(r.inject);
    bind_seed(inject, s, current);
    bind_world(inject, step, current);
    inject.child("seedImage") = nearest(current.source, SkTileMode::kDecal);
    inject.child("densityMap") = field_or(values, "lenia.seed_density", s.seed_density);
    inject.child("variationMap") = field_or(values, "lenia.seed_variation", s.seed_variation);
    inject.uniform("reset") = reset ? 1 : 0;
    if (reset) {
      inject.child("previousState") = SkShaders::Color(SK_ColorTRANSPARENT);
      inject.child("previousSeed") = SkShaders::Color(SK_ColorTRANSPARENT);
      inject.uniform("previousRect") = SkV4{0, 0, -1, -1};
      inject.uniform("previousSeeded") = 1;
    } else {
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
  std::size_t cursor = 1;
  // Pigment carries over from the previous grid, then follows the mass.
  SkRuntimeEffectBuilder pigment(r.pigment);
  bind_seed(pigment, s, current);
  pigment.child("seedImage") = nearest(current.source, SkTileMode::kDecal);
  std::size_t pigment_cursor{};
  sk_sp<SkImage> colors;
  const auto update_pigment = [&](sk_sp<SkShader> carried) {
    pigment.child("pigmentImage") = std::move(carried);
    pigment.child("stateImage") = nearest(state, SkTileMode::kDecal);
    auto& target = surfaces.pigment[pigment_cursor++ % 2];
    if (!surface(destination, target, width, height, metrics)) return false;
    colors.reset();
    const bool painted = paint(*target, pigment.makeShader(), metrics);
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
  const double target = std::floor(support(step.parameter_maps, "lenia.evolution", s.evolution));
  const int count = live ? std::max(live->count, 0) : int(std::clamp(target - current.steps, 0.0, 1e9));
  const auto& maps = step.parameter_maps;
  const bool step_maps = std::ranges::any_of(kStepProperties, [&](auto property) {
    if (live && property == "lenia.evolution") return false;
    if (!live && property == "lenia.speed") return false;
    return mapped(maps, property);
  });
  const bool flow_maps = mapped(maps, "lenia.flow_strength") || mapped(maps, "lenia.flow_angle");
  // Flow Strength is units per second: per step it moves Strength / Speed units.
  const double speed = live ? live->speed_max : std::max(s.speed, 1.0);
  const double flow_cells_per_unit = current.scale / std::max(speed, 1.0);
  const bool crowding_maps = mapped(maps, "lenia.crowding") || mapped(maps, "lenia.crowding_radius");
  Baked baked;
  if (count > 0 && (step_maps || flow_maps || crowding_maps) &&
      !bake_parameters(destination, step, current, current.steps, flow_cells_per_unit, live, step_maps, flow_maps,
          crowding_maps, surfaces, baked, metrics)) {
    return false;
  }
  LeniaCrowding crowding;
  crowding.strength = s.crowding;
  crowding.radius = s.crowding_radius;
  crowding.wrap = s.wrap_edges;
  if (baked.crowding) crowding.field = nearest(baked.crowding);
  const bool crowded = lenia_crowding_active(crowding);
  SimulationFlow flow;
  flow.shape = s.flow_shape;
  flow.cells_per_step = s.flow_strength * flow_cells_per_unit;
  flow.angle = s.flow_angle * 3.14159265358979323846 / 180.0;
  {
    const auto& source = step.organic_source_bounds;
    flow.center_x = (source.x + source.width / 2 - current.bounds.x) * current.scale;
    flow.center_y = (source.y + source.height / 2 - current.bounds.y) * current.scale;
    flow.reach = std::max(std::hypot(source.width, source.height) / 2 * current.scale, 1.0);
  }
  if (baked.flow) flow.field = nearest(baked.flow);
  flow.wrap = s.wrap_edges;
  const bool flowing = simulation_flow_active(flow);
  sk_sp<SkImage> fence;
  if (count > 0 && live && live->spread_cells > 0 && !s.wrap_edges) {
    fence = simulation_spread_fence(destination, current, live->spread_cells,
        std::max(double(core::kLeniaKernelRadius), 4.0), surfaces.fence, metrics);
    if (!fence) return false;
  }
  // Wrap Edges: the kernel reads across to the opposite side.
  const SkTileMode edges = s.wrap_edges ? SkTileMode::kRepeat : SkTileMode::kDecal;
  // Unless a Field reshapes the kernel, the fast step with precomputed weights.
  const bool kernel_maps = std::ranges::any_of(kKernelProperties, [&](auto property) { return mapped(maps, property); });
  const bool fast = !baked.rule || !kernel_maps;
  SkRuntimeEffectBuilder advance(fast ? r.fast_step : r.step);
  const auto map_or_clear = [](const sk_sp<SkImage>& image) {
    return image ? nearest(image) : SkShaders::Color(SK_ColorTRANSPARENT);
  };
  advance.child("paramA") = map_or_clear(baked.rule);
  advance.child("paramB") = map_or_clear(baked.terms);
  advance.child("paramC") = map_or_clear(baked.rings);
  advance.child("paramD") = map_or_clear(baked.limits);
  advance.uniform("useMaps") = baked.rule ? 1 : 0;
  advance.uniform("stepBase") = float(std::fmod(current.steps, 65536.0));
  if (fast) {
    const auto& taps = kernel_taps();
    const double norm = uniform_normalisation(s, 1.0);
    std::vector<float> weights((taps.size() + 3) / 4 * 4, 0.0F);
    for (std::size_t index = 0; index < taps.size(); ++index) {
      weights[index] = float(core::lenia_kernel_shell(taps[index].distance / core::kLeniaKernelRadius, s.rings,
          heights(s)) * norm);
    }
    advance.uniform("weights").set(weights.data(), int(weights.size()));
    advance.uniform("dt") = float(1.0 / std::max(s.time_resolution, 1.0));
  } else {
    advance.child("normTable") = linear(normalisation_table());
    advance.uniform("ringTerms") = SkV4{float(s.ring_1), float(s.ring_2), float(s.ring_3),
        float(1.0 / std::max(s.time_resolution, 1.0))};
    advance.uniform("ringCount") = float(std::clamp(s.rings, 1, core::kLeniaMaximumRings));
    advance.uniform("uniformNorm") = float(uniform_normalisation(s, 1.0));
  }
  advance.child("fenceImage") = fence ? nearest(fence) : SkShaders::Color(SK_ColorWHITE);
  advance.uniform("fenced") = fence ? 1 : 0;
  advance.child("crowdImage") = SkShaders::Color(SK_ColorTRANSPARENT);
  advance.uniform("crowded") = crowded ? 1 : 0;
  advance.uniform("live") = live ? 1 : 0;
  advance.uniform("rule") = SkV2{float(s.growth_center), float(std::max(s.growth_width, 0.001))};
  advance.uniform("terms") = SkV4{float(s.habitat), float(s.kill), float(s.inject), 1.0F};
  advance.uniform("remaining") = float(count);
  int done = 0;
  for (int index = 0; index < count; ++index) {
    advance.child("stateImage") = nearest(state, edges);
    if (crowded) {
      auto penalty = lenia_crowding_penalty(destination, state, crowding, surfaces.crowding, metrics);
      if (!penalty) return false;
      advance.child("crowdImage") = std::move(penalty);
    }
    advance.uniform("stepIndex") = float(index);
    auto& next = surfaces.state[cursor++ % 2];
    if (!surface(destination, next, width, height, metrics)) return false;
    state.reset();
    if (!paint(*next, advance.makeShader(), metrics)) return false;
    advance.child("stateImage") = nullptr;
    // Release the penalty so the next step redraws its surfaces without a copy.
    if (crowded) advance.child("crowdImage") = SkShaders::Color(SK_ColorTRANSPARENT);
    state = next->makeImageSnapshot();
    if (!state) return false;
    if (flowing) {
      auto& moved = surfaces.state[cursor++ % 2];
      if (!surface(destination, moved, width, height, metrics)) return false;
      auto from = std::move(state);
      if (!advect_simulation_state(*moved, from, flow, metrics)) return false;
      from.reset();
      state = moved->makeImageSnapshot();
      if (!state) return false;
    }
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

bool draw_lenia_output(SkSurface& destination, const core::EvaluatedEffect& effect, const sk_sp<SkImage>& input,
    core::Rect bounds, double raster_scale, const ReactionDiffusionState& grid, SceneDrawMetrics& metrics,
    bool owner_local) {
  const auto& r = runtimes();
  if (!r.ready() || !input || !grid.state || !grid.pigment) return false;
  const auto& s = effect.lenia;
  auto ramp = light_ramp_shader(effect.noise_texture.stops, effect.ramp_interpolation, effect.ramp_longest_hue_route);
  auto center = effect_parameter(effect, "lenia.growth_center", s.growth_center, bounds, raster_scale);
  auto width = effect_parameter(effect, "lenia.growth_width", s.growth_width, bounds, raster_scale);
  auto start = effect_parameter(effect, "lenia.range_start", s.range_start, bounds, raster_scale);
  auto end = effect_parameter(effect, "lenia.range_end", s.range_end, bounds, raster_scale);
  auto gamma = effect_parameter(effect, "lenia.gamma", s.gamma, bounds, raster_scale);
  if (!ramp || !center || !width || !start || !end || !gamma) return false;
  SkRuntimeEffectBuilder output(r.output);
  bind_seed(output, s, grid);
  output.child("inputImage") = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  output.child("stateImage") = nearest(grid.state, SkTileMode::kDecal);
  output.child("pigmentImage") = linear(grid.pigment, nullptr, SkTileMode::kDecal);
  output.child("ramp") = std::move(ramp);
  output.child("growthCenter") = std::move(center);
  output.child("growthWidth") = std::move(width);
  output.child("rangeStart") = std::move(start);
  output.child("rangeEnd") = std::move(end);
  output.child("gammaMap") = std::move(gamma);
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
  output.uniform("display") = int(s.display);
  output.uniform("opaque") = s.alpha == core::LeniaAlpha::opaque ? 1 : 0;
  output.uniform("sourceColors") = s.source_colors ? 1 : 0;
  output.uniform("keepSource") = s.keep_source ? 1 : 0;
  return paint(destination, output.makeShader(), metrics);
}

} // namespace vecto::renderer::detail
