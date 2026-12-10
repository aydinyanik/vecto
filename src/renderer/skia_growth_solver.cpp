#include "skia_growth_solver.hpp"

#include "skia_bevel_distance.hpp"
#include "skia_image_draw.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/evaluated_growth.hpp"
#include "vecto/core/image_intent.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/GrRecordingContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <list>

namespace vecto::renderer::detail {
namespace {

constexpr int kMaximumDimension = 8192;
constexpr double kMaximumTexels = 3840.0 * 2160.0 * 2.0;
constexpr std::size_t kRetainedMaps = 4;
constexpr int kInteractivePassBudget = 256;
constexpr int kFinalPassChunk = 128;
constexpr double kInteractiveResolveDetail = 0.25;
// The front moves about half a texel per pass; a few more settle its last values.
constexpr double kPassesPerTexel = 2.0;
constexpr int kSettlePasses = 8;
// The gate stays this many texels ahead of the clock. Values at the gate have not converged,
// so this keeps every value the clock can read settled, whichever route reached that time.
constexpr double kGateLeadTexels = 4.0;
// Portable F16 targets keep arrival time split: T = (r + g) * kUnitsPerCoarse, a = reached.
constexpr float kUnitsPerCoarse = 64.f;
// The slowest a ring can run, as a share of full speed.
constexpr double kSlowestRing = 0.06;
// Ring Walk solves at half Resolution while rings keep this many texels, so that a preview and
// its export share one map. With fewer texels, rough edges can hide a collision.
constexpr double kWalkRingTexels = 12.0;
constexpr double kWalkDetail = 0.5;
// Door test radius, as a share of a ring's width, and the smallest that still works.
constexpr double kWalkDoorRadius = 0.35;
constexpr double kWalkMinimumRadius = 3.0;
// Both sides must be earlier by this share of the radius. A single passing front scores at most
// 0.38. Measured on rough and smooth shapes, 0.40 to 0.70 all give the same walk.
constexpr float kWalkDoorThreshold = 0.55f;

sk_sp<SkRuntimeEffect> compile(const char* name, const char* source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!result.effect) std::fprintf(stderr, "Growth Field %s shader: %s\n", name, result.errorText.c_str());
  return result.effect;
}

const sk_sp<SkRuntimeEffect>& step_runtime() {
  // One Eikonal update per texel. Values only ever decrease toward the solution, and the
  // gate keeps work at the front: nothing later than this frame's clock is written.
  static const auto effect = compile("step", R"(
    uniform shader arrival; uniform shader slowness; uniform float gate; uniform float unit;
    float decode(float4 c) { return c.a > 0 ? (c.r + c.g) * unit : 1e9; }
    float4 main(float2 p) {
      float4 c = arrival.eval(p);
      float4 s = slowness.eval(p);
      if (s.a <= 0) return c;
      float a = min(decode(arrival.eval(p - float2(1, 0))), decode(arrival.eval(p + float2(1, 0))));
      float b = min(decode(arrival.eval(p - float2(0, 1))), decode(arrival.eval(p + float2(0, 1))));
      float low = min(a, b);
      if (low >= 1e9) return c;
      float high = max(a, b);
      float step = s.r;
      float t = high - low >= step ? low + step
          : .5 * (low + high + sqrt(max(0, 2 * step * step - (low - high) * (low - high))));
      if (t > gate || t >= decode(c)) return c;
      float coarse = floor(t / unit);
      return float4(coarse, t / unit - coarse, 0, 1);
    }
  )");
  return effect;
}

const sk_sp<SkRuntimeEffect>& walk_step_runtime() {
  // The Eikonal update with rings as walls. Arrival b holds a door: 0 for none, otherwise
  // 1 + (collision time - arrival) / unit. Slowness b holds the ring's parity, or 0.5 where no
  // wall applies. Every time here scales with the local slowness, so slow rings behave alike.
  static const auto effect = compile("ring walk", R"(
    uniform shader arrival; uniform shader slowness;
    uniform float gate, unit, radius, threshold, lead, spread, wall;
    float decode(float4 c) { return c.a > 0 ? (c.r + c.g) * unit : 1e9; }
    bool unwalled(float ring) { return abs(ring - .5) < .25; }
    // A neighbour's time as this ring sees it. Through a door the front continues as if it
    // left the collision point, so a door's width never starts extra fronts.
    float through(float2 q, float own, float step) {
      float4 c = arrival.eval(q);
      if (c.a <= 0) return 1e9;
      float t = (c.r + c.g) * unit;
      float4 s = slowness.eval(q);
      if (s.a <= 0 || unwalled(s.b) || unwalled(own) || abs(s.b - own) < .25) return t;
      if (c.b > 0) return t + 2 * (c.b - 1) * unit;
      return t + wall * (s.r + step) * .5;
    }
    // -1 for anything but this ring, 1e9 for this ring not reached yet.
    float probe(float2 q, float own) {
      float4 s = slowness.eval(q);
      if (s.a <= 0 || abs(s.b - own) > .25) return -1;
      return decode(arrival.eval(q));
    }
    // The collision time a door carries at q, -1 if q holds no door of this ring.
    float collisionAt(float2 q, float own) {
      float4 c = arrival.eval(q);
      if (c.b <= 0 || abs(slowness.eval(q).b - own) > .25) return -1;
      return (c.r + c.g + c.b - 1) * unit;
    }
    float earlier(float time, float limit) { return time >= 0 && time < limit ? 1 : 0; }
    float4 main(float2 p) {
      float4 c = arrival.eval(p);
      float4 s = slowness.eval(p);
      if (s.a <= 0) return c;
      float own = s.b;
      float current = decode(c);
      float collision = c.b > 0 ? current + (c.b - 1) * unit : -1;
      if (c.a > 0 && !unwalled(own)) {
        // A door spreads about a ring's width, so it reaches both walls whatever its shape.
        float around = max(max(collisionAt(p - float2(1, 0), own), collisionAt(p + float2(1, 0), own)),
            max(collisionAt(p - float2(0, 1), own), collisionAt(p + float2(0, 1), own)));
        if (around >= 0 && around - current <= spread * s.r) collision = max(collision, around);
        float age = gate - current;
        if (collision < 0 && age >= lead * s.r && age <= (lead + 6) * s.r) {
          // Earlier on two sides at least 135 degrees apart, and nothing here still waiting.
          // A single passing front cannot do this: what it passed spans about 90 degrees.
          float d = radius * .7071;
          float s0 = probe(p + float2(radius, 0), own), s1 = probe(p + float2(d, -d), own);
          float s2 = probe(p + float2(0, -radius), own), s3 = probe(p + float2(-d, -d), own);
          float s4 = probe(p + float2(-radius, 0), own), s5 = probe(p + float2(-d, d), own);
          float s6 = probe(p + float2(0, radius), own), s7 = probe(p + float2(d, d), own);
          float latest = max(max(max(s0, s1), max(s2, s3)), max(max(s4, s5), max(s6, s7)));
          if (latest < 1e9) {
            float limit = current - threshold * radius * s.r;
            float e0 = earlier(s0, limit), e1 = earlier(s1, limit);
            float e2 = earlier(s2, limit), e3 = earlier(s3, limit);
            float e4 = earlier(s4, limit), e5 = earlier(s5, limit);
            float e6 = earlier(s6, limit), e7 = earlier(s7, limit);
            float pairs = e0 * (e3 + e4 + e5) + e1 * (e4 + e5 + e6) + e2 * (e5 + e6 + e7) + e3 * (e6 + e7) + e4 * e7;
            if (pairs > 0) collision = current;
          }
        }
      }
      float step = s.r;
      float a = min(through(p - float2(1, 0), own, step), through(p + float2(1, 0), own, step));
      float b = min(through(p - float2(0, 1), own, step), through(p + float2(0, 1), own, step));
      float low = min(a, b);
      float result = current;
      if (low < 1e9) {
        float high = max(a, b);
        float t = high - low >= step ? low + step
            : .5 * (low + high + sqrt(max(0, 2 * step * step - (low - high) * (low - high))));
        if (t <= gate && t < current) result = t;
      }
      if (result >= 1e9) return c;
      float coarse = floor(result / unit);
      float door = collision >= 0 ? 1 + max(0, collision - result) / unit : 0;
      return float4(coarse, result / unit - coarse, door, 1);
    }
  )");
  return effect;
}

const sk_sp<SkRuntimeEffect>& threshold_runtime() {
  static const auto effect = compile("threshold", R"(
    uniform shader artwork; uniform float threshold;
    float4 main(float2 p) {
      float a = artwork.eval(p).a;
      float inside = smoothstep(threshold - .02, threshold + .02, a);
      return float4(inside);
    }
  )");
  return effect;
}

const sk_sp<SkRuntimeEffect>& edges_runtime() {
  // Coverage with detected edges removed: their boundaries become the ring contours.
  static const auto effect = compile("edges", R"(
    uniform shader smoothed; uniform shader inside; uniform float threshold; uniform float gain;
    float value(float2 p) {
      float4 c = smoothed.eval(p);
      return dot(c.rgb, float3(.2126, .7152, .0722)) + c.a;
    }
    float4 main(float2 p) {
      float a = inside.eval(p).a;
      if (a <= 0) return float4(0);
      float gx = value(p + float2(1, -1)) + 2 * value(p + float2(1, 0)) + value(p + float2(1, 1))
          - value(p + float2(-1, -1)) - 2 * value(p + float2(-1, 0)) - value(p + float2(-1, 1));
      float gy = value(p + float2(-1, 1)) + 2 * value(p + float2(0, 1)) + value(p + float2(1, 1))
          - value(p + float2(-1, -1)) - 2 * value(p + float2(0, -1)) - value(p + float2(1, -1));
      float edge = smoothstep(threshold * .9, threshold * 1.1, length(float2(gx, gy)) * .125 * gain);
      return float4(a * (1 - edge));
    }
  )");
  return effect;
}

const sk_sp<SkRuntimeEffect>& slowness_runtime() {
  // r: units of arrival time per texel. g: the speed map itself. b: ring parity for Ring Walk,
  // 0.5 where no wall applies. a: 0 for a wall.
  static const auto effect = compile("speed map", R"(
    uniform shader nearest; uniform shader inside; uniform shader rings; uniform shader bridge;
    uniform float seedScale; uniform float unitsPerTexel; uniform float width; uniform float count;
    uniform float softness; uniform float inset; uniform float influence; uniform float gap;
    uniform float walk; uniform float variation; uniform float ringSeed; uniform float slowest;
    float2 seedAt(float4 c) { return (c.rg * 512 + float2(c.b, (c.a - .5) * 2)) * 8; }
    float hash(float k) {
      float h = fract(k * .1031);
      h *= h + 33.33;
      h *= h + h;
      return fract(h);
    }
    float4 main(float2 p) {
      float4 nearestSeed = nearest.eval(p * seedScale);
      float ring = 1;
      float index = 0;
      if (nearestSeed.a > 0) {
        float d = length(seedAt(nearestSeed) - p * seedScale) / seedScale * unitsPerTexel;
        float x = (d - inset) / width;
        // Walls sit on whole rings; without them a ring is centered on its fast line.
        index = clamp(floor(walk > .5 ? x : x + .5), -1, count);
        if (x >= 0 && x <= count) {
          float wave = .5 + .5 * cos(6.2831853 * x);
          float half_ = max(.001, softness * .5);
          ring = smoothstep(.5 - half_, .5 + half_, wave);
        }
      }
      float own = mix(1, slowest, variation * hash(index + 3 + floor(ringSeed) * 37));
      float solid = inside.eval(p).a;
      float shaped = walk > .5 ? 1 : mix(1, .06 + .94 * ring, influence);
      float speed = solid >= .5 ? shaped * own : gap;
      bool bridged = bridge.eval(p).a >= .5;
      speed = max(speed, bridged ? 1 : 0);
      if (speed <= 0) return float4(0);
      float parity = mod(index, 2);
      // Ring Walk has no fast and slow lines, so the Speed Map tells its rings apart by shade.
      float shown = walk > .5 && parity > .5 ? speed * .6 : speed;
      float walled = solid >= .5 && !bridged ? parity : .5;
      return float4(unitsPerTexel / speed, shown, walk > .5 ? walled : 0, 1);
    }
  )");
  return effect;
}

const sk_sp<SkRuntimeEffect>& read_runtime() {
  // Bilinear over reached neighbours only, decoding first: the split encoding cannot be
  // filtered, and blending with an unreached neighbour would invent an arrival time.
  static const auto effect = compile("read", R"(
    uniform shader arrival; uniform shader slowness; uniform shader previous;
    uniform float3 rowX; uniform float3 rowY;
    uniform float unit, clockNow, trail, softness, push, stencil; uniform float4 toOwner;
    uniform int outputMode, channel, chained, finishStack;
    uniform int invertSignal, valueMode, blend, walk;
    uniform float low, high, strength, base, neutral, minimum, maximum, multiplier;
    float operation(float current, float operand) {
      if (blend == 0) return current + operand;
      if (blend == 1) return current - operand;
      if (blend == 2) return current * operand;
      if (blend == 3) return abs(operand) > 1e-12 ? current / operand : current;
      if (blend == 4) return min(current, operand);
      if (blend == 5) return max(current, operand);
      if (blend == 6) return abs(current - operand);
      if (blend == 7) return current + operand - 2 * current * operand;
      if (blend == 8) return operand;
      if (blend == 9) return (current + operand) * 0.5;
      return pow(current, operand);
    }
    // A reached value at or before the clock, else 1e9. Only these are read: the map may
    // hold later times or not, depending on how far it has been solved, and the image must
    // not depend on that.
    float timeAt(float2 q, float ring) {
      float2 texel = floor(q) + .5;
      if (walk != 0 && abs(slowness.eval(texel).b - ring) > .25) return 1e9;
      float4 c = arrival.eval(texel);
      if (c.a <= 0) return 1e9;
      float t = (c.r + c.g) * unit;
      return t <= clockNow ? t : 1e9;
    }
    // The direction the front travelled through q, in owner space; zero if unknown.
    float2 travel(float2 q, float t, float ring) {
      float right = timeAt(q + float2(stencil, 0), ring), left = timeAt(q - float2(stencil, 0), ring);
      float down = timeAt(q + float2(0, stencil), ring), up = timeAt(q - float2(0, stencil), ring);
      float gx = right < 1e9 && left < 1e9 ? (right - left) * .5 : right < 1e9 ? right - t : left < 1e9 ? t - left : 0;
      float gy = down < 1e9 && up < 1e9 ? (down - up) * .5 : down < 1e9 ? down - t : up < 1e9 ? t - up : 0;
      float2 d = float2(toOwner.x * gx + toOwner.z * gy, toOwner.y * gx + toOwner.w * gy);
      float size = length(d);
      return size > 1e-6 ? d / size : float2(0);
    }
    // The scalar outputs at one arrival time.
    float signalFrom(float age, float t) {
      if (outputMode == 0) return smoothstep(-softness - 1e-3, softness + 1e-3, age);
      if (age < 0) return 0;
      // Softness eases in behind the leading edge, as it does for Push. Age stays above zero
      // once reached, because zero means not reached yet.
      float ease = smoothstep(0, softness + 1e-3, age);
      if (outputMode == 1) return max(min(age / trail, 1) * ease, .001);
      if (outputMode == 2) return clamp(1 - age / trail, 0, 1) * ease;
      return clamp(t / trail, 0, 1);
    }
    float4 main(float2 p) {
      float2 q = float2(dot(rowX, float3(p, 1)), dot(rowY, float3(p, 1))) - .5;
      float2 cell = floor(q), f = q - cell;
      // A Vector2 layer's resting signal is no movement, wherever zero sits in its range.
      float s = channel != 2 && abs(high - low) > 0 ? clamp(-low / (high - low), 0, 1) : 0;
      if (outputMode == 4 && channel == 2) {
        float a = slowness.eval(cell + float2(.5, .5)).g, b = slowness.eval(cell + float2(1.5, .5)).g;
        float c = slowness.eval(cell + float2(.5, 1.5)).g, d = slowness.eval(cell + float2(1.5, 1.5)).g;
        s = mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
      } else if (walk != 0 && channel == 2 && outputMode != 5) {
        // Neighbouring rings hold unrelated times. Blend each texel's signal, not its time, or
        // a wall's edge would show a time neither ring has.
        float weight = 0, total = 0;
        for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x) {
          float2 corner = cell + float2(x, y) + .5;
          if (slowness.eval(corner).a <= 0) continue;
          float w = (x == 0 ? 1 - f.x : f.x) * (y == 0 ? 1 - f.y : f.y);
          weight += w;
          float4 c = arrival.eval(corner);
          if (c.a <= 0) continue;
          float t = (c.r + c.g) * unit;
          total += w * signalFrom(clockNow - t, t);
        }
        if (weight > 0) s = total / weight;
      } else {
        // Directions are measured inside the ring under this pixel.
        float ring = walk != 0 ? slowness.eval(cell + float2(f.x >= .5 ? 1.5 : .5, f.y >= .5 ? 1.5 : .5)).b : 0;
        float weight = 0, total = 0;
        for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x) {
          float2 corner = cell + float2(x, y) + .5;
          if (walk != 0 && abs(slowness.eval(corner).b - ring) > .25) continue;
          float4 c = arrival.eval(corner);
          if (c.a <= 0) continue;
          float w = (x == 0 ? 1 - f.x : f.x) * (y == 0 ? 1 - f.y : f.y);
          weight += w;
          total += w * (c.r + c.g) * unit;
        }
        if (weight > 0) {
          float t = total / weight;
          float age = clockNow - t;
          if (channel != 2 || outputMode == 5) {
            if (age >= 0) {
              float2 way = travel(q + .5, t, ring);
              if (channel != 2) {
                // Eases in over Softness so the front does not tear, then fades over the trail.
                float fade = smoothstep(0, softness + 1e-3, age) * clamp(1 - age / trail, 0, 1);
                float m = (channel == 0 ? way.x : way.y) * push * fade;
                s = abs(high - low) > 0 ? clamp((m - low) / (high - low), 0, 1) : 0;
              } else if (way != float2(0)) {
                s = (atan(way.y, way.x) / 3.14159265358979 + 1) * .5;
              }
            }
          }
          else s = signalFrom(age, t);
        }
      }
      if (invertSignal != 0) s = 1 - s;
      // The stack so far, as the Field layer program keeps it: x is the Value, y the Mask.
      float2 state = chained != 0 ? previous.eval(p).rg : float2(base, 1);
      if (valueMode != 0) state.x += strength * (operation(state.x, mix(low, high, s)) - state.x);
      else state.y += strength * (operation(state.y, s) - state.y);
      if (finishStack == 0) return float4(state, 0, 1);
      float result = neutral + (state.x - neutral) * clamp(state.y, 0, 1);
      return float4(clamp(result, minimum, maximum) * multiplier, 0, 0, 1);
    }
  )");
  return effect;
}

struct GrowthMap final {
  std::shared_ptr<const core::GrowthSolveInput> input;
  sk_sp<SkSurface> current, spare;
  sk_sp<SkImage> slowness;
  double texels_per_unit{1};
  double detail{1};
  core::Point origin;
  int width{}, height{};
  double solved_to{};
  int settle{};
  // Ring Walk: its state is purely a function of how many passes ran.
  long long walk_passes{};
  double door_radius{};
};

struct GrowthCache final {
  std::list<GrowthMap> maps;
};

GrowthMap* find_map(const core::GrowthSolveInput& input, double detail) {
  auto& maps = render_caches().get<GrowthCache>().maps;
  const auto found = std::ranges::find_if(maps, [&](const GrowthMap& map) {
    return map.input->key == input.key && map.input->image == input.image && map.detail >= detail;
  });
  if (found == maps.end()) return nullptr;
  maps.splice(maps.begin(), maps, found);
  return &maps.front();
}

sk_sp<SkSurface> data_surface(SkSurface& target, int width, int height, SkColorType type) {
  auto* context = target.recordingContext();
  if (!context) return {};
  return SkSurfaces::RenderTarget(context, skgpu::Budgeted::kYes,
      SkImageInfo::Make(width, height, type, kPremul_SkAlphaType, nullptr));
}

void concat_world(SkCanvas& canvas, const GrowthMap& map) {
  const auto scale = float(map.texels_per_unit);
  canvas.scale(scale, scale);
  canvas.translate(-float(map.origin.x), -float(map.origin.y));
}

void concat_affine(SkCanvas& canvas, const core::AffineTransform& m) {
  canvas.concat(SkMatrix::MakeAll(float(m.a), float(m.c), float(m.tx), float(m.b), float(m.d), float(m.ty), 0, 0, 1));
}

// Artwork coverage: filled regions, the source image, and sources as they render.
sk_sp<SkImage> draw_artwork(SkSurface& target, const GrowthMap& map, const sk_sp<SkImage>& image, SceneDrawMetrics& metrics) {
  const auto surface = data_surface(target, map.width, map.height, kRGBA_8888_SkColorType);
  if (!surface) return {};
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.save();
  concat_world(canvas, map);
  if (image) {
    canvas.save();
    concat_affine(canvas, map.input->image_to_world);
    const auto& b = map.input->image_bounds;
    canvas.drawImageRect(image, SkRect::MakeXYWH(float(b.x), float(b.y), float(b.width), float(b.height)),
        SkSamplingOptions(SkFilterMode::kLinear));
    canvas.restore();
  }
  SkPaint fill;
  fill.setAntiAlias(true);
  fill.setColor(SK_ColorWHITE);
  for (const auto& region : map.input->regions) canvas.drawPath(sk_path(*region), fill);
  bool complete = true;
  for (const auto& scene : map.input->source_scenes) {
    core::CanvasProjection projection;
    projection.scale = 1;
    projection.device_scale = 1;
    const auto drawn = draw_evaluated_scene(canvas, *scene, map.width, map.height, {}, map.width, map.height, 1,
        nullptr, nullptr, nullptr, false, &projection);
    metrics.gpu_readbacks += drawn.gpu_readbacks;
    accumulate_quality_failures(metrics, drawn);
    complete = complete && !drawn.effect_surface_failures && !drawn.image_surface_failures;
    metrics.effect_surface_allocations += drawn.effect_surface_allocations;
    metrics.effect_stages += drawn.effect_stages;
    metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, drawn.largest_effect_surface_bytes);
  }
  canvas.restore();
  // A source that failed to draw would freeze an incomplete map into the solve; retry instead.
  return complete ? surface->makeImageSnapshot() : nullptr;
}

sk_sp<SkImage> run_shader(SkSurface& target, const GrowthMap& map, sk_sp<SkShader> shader) {
  const auto surface = data_surface(target, map.width, map.height, kRGBA_8888_SkColorType);
  if (!surface || !shader) return {};
  SkPaint paint;
  paint.setShader(std::move(shader));
  paint.setBlendMode(SkBlendMode::kSrc);
  surface->getCanvas()->drawPaint(paint);
  return surface->makeImageSnapshot();
}

sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kNearest));
}

// What the rings measure from: the silhouette, or the silhouette minus detected edges.
sk_sp<SkImage> ring_outline(SkSurface& target, const GrowthMap& map, const sk_sp<SkImage>& artwork,
    const sk_sp<SkImage>& inside) {
  const auto& settings = map.input->settings;
  if (settings.outline != core::GrowthOutline::edges || (!map.input->image && map.input->source_scenes.empty())) return inside;
  const auto surface = data_surface(target, map.width, map.height, kRGBA_8888_SkColorType);
  if (!surface) return inside;
  const auto sigma = float(settings.smoothness * map.texels_per_unit);
  SkPaint blur;
  blur.setBlendMode(SkBlendMode::kSrc);
  if (sigma > 0) blur.setImageFilter(SkImageFilters::Blur(sigma, sigma, SkTileMode::kClamp, nullptr));
  surface->getCanvas()->drawImage(artwork, 0, 0, SkSamplingOptions{}, &blur);
  const auto smoothed = surface->makeImageSnapshot();
  SkRuntimeShaderBuilder builder(edges_runtime());
  builder.child("smoothed") = raw(smoothed);
  builder.child("inside") = raw(inside);
  builder.uniform("threshold") = float(settings.threshold);
  // Blurring a step spreads it over about 2.5 sigma, lowering its per-texel gradient. This
  // restores a full-contrast edge to 1, so Threshold means the same at any Smoothness.
  builder.uniform("gain") = 1 + 2.5066f * sigma;
  return run_shader(target, map, builder.makeShader());
}

sk_sp<SkImage> draw_bridges(SkSurface& target, const GrowthMap& map) {
  const auto surface = data_surface(target, map.width, map.height, kRGBA_8888_SkColorType);
  if (!surface) return {};
  auto& canvas = *surface->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  concat_world(canvas, map);
  SkPaint stroke;
  stroke.setAntiAlias(true);
  stroke.setColor(SK_ColorWHITE);
  stroke.setStyle(SkPaint::kStroke_Style);
  stroke.setStrokeCap(SkPaint::kRound_Cap);
  stroke.setStrokeWidth(float(std::max(map.input->settings.bridge_thickness, 1 / map.texels_per_unit)));
  for (const auto& bridge : map.input->bridges) canvas.drawPath(sk_path(*bridge), stroke);
  return surface->makeImageSnapshot();
}

void stamp_seeds(GrowthMap& map) {
  auto& canvas = *map.current->getCanvas();
  canvas.clear(SK_ColorTRANSPARENT);
  canvas.save();
  concat_world(canvas, map);
  SkPaint paint;
  paint.setAntiAlias(false);
  paint.setColor4f({0, 0, 0, 1}, nullptr);
  paint.setBlendMode(SkBlendMode::kSrc);
  // In Ring Walk a start point must stay inside one ring, or several would start at once.
  const auto& settings = map.input->settings;
  const double authored = settings.ring_walk ? std::min(settings.seed_radius, settings.ring_width / 4) : settings.seed_radius;
  const auto radius = float(std::max(authored, 1 / map.texels_per_unit));
  for (const auto& seed : map.input->seeds) canvas.drawCircle(float(seed.x), float(seed.y), radius, paint);
  canvas.restore();
}

bool build_map(SkSurface& target, GrowthMap& map, SceneDrawMetrics& metrics) {
  const auto& input = *map.input;
  const auto& settings = input.settings;
  double density = settings.resolution * map.detail;
  if (settings.ring_walk) density = std::max(density * kWalkDetail, std::min(density, kWalkRingTexels / settings.ring_width));
  const double margin = 2 / density;
  const double unit_width = input.world_bounds.width + margin * 2, unit_height = input.world_bounds.height + margin * 2;
  density = std::min(density, kMaximumDimension / std::max(unit_width, 1.0));
  density = std::min(density, kMaximumDimension / std::max(unit_height, 1.0));
  density = std::min(density, std::sqrt(kMaximumTexels / std::max(unit_width * unit_height, 1.0)));
  map.texels_per_unit = density;
  map.door_radius = std::max(kWalkMinimumRadius, std::floor(settings.ring_width * density * kWalkDoorRadius));
  map.origin = {input.world_bounds.x - margin, input.world_bounds.y - margin};
  map.width = std::max(1, int(std::ceil(unit_width * density)));
  map.height = std::max(1, int(std::ceil(unit_height * density)));
  map.current = data_surface(target, map.width, map.height, kRGBA_F16_SkColorType);
  map.spare = data_surface(target, map.width, map.height, kRGBA_F16_SkColorType);
  if (!map.current || !map.spare) return false;

  const auto image = input.image ? field_source_image(input.image) : sk_sp<SkImage>{};
  const auto artwork = draw_artwork(target, map, image, metrics);
  if (!artwork) return false;
  SkRuntimeShaderBuilder threshold(threshold_runtime());
  threshold.child("artwork") = raw(artwork);
  threshold.uniform("threshold") = float(settings.threshold);
  const auto inside = run_shader(target, map, threshold.makeShader());
  if (!inside) return false;
  const auto outline = ring_outline(target, map, artwork, inside);
  const auto bridges = draw_bridges(target, map);
  if (!outline || !bridges) return false;
  const auto distance = bevel_distance_image(target, outline, false, metrics);
  if (!distance.image) return false;

  const auto slowness = data_surface(target, map.width, map.height, kRGBA_F16_SkColorType);
  if (!slowness) return false;
  SkRuntimeShaderBuilder speed(slowness_runtime());
  speed.child("nearest") = raw(distance.image);
  speed.child("inside") = raw(inside);
  speed.child("rings") = SkShaders::Color(SK_ColorBLACK);
  speed.child("bridge") = raw(bridges);
  speed.uniform("seedScale") = distance.scale;
  speed.uniform("unitsPerTexel") = float(1 / density);
  speed.uniform("width") = float(settings.ring_width);
  speed.uniform("count") = float(settings.ring_count);
  speed.uniform("softness") = float(settings.ring_softness);
  speed.uniform("inset") = float(settings.edge_inset);
  speed.uniform("influence") = float(settings.ring_influence);
  speed.uniform("gap") = float(settings.gap_speed);
  speed.uniform("walk") = settings.ring_walk ? 1.f : 0.f;
  speed.uniform("variation") = float(settings.ring_speed_variation);
  speed.uniform("ringSeed") = float(settings.ring_speed_seed);
  speed.uniform("slowest") = float(kSlowestRing);
  SkPaint paint;
  paint.setShader(speed.makeShader());
  paint.setBlendMode(SkBlendMode::kSrc);
  slowness->getCanvas()->drawPaint(paint);
  map.slowness = slowness->makeImageSnapshot();
  stamp_seeds(map);
  return true;
}

void run_pass(GrowthMap& map, float gate) {
  auto snapshot = map.current->makeImageSnapshot();
  SkRuntimeShaderBuilder builder(step_runtime());
  builder.child("arrival") = raw(snapshot);
  builder.child("slowness") = raw(map.slowness);
  builder.uniform("gate") = gate;
  builder.uniform("unit") = kUnitsPerCoarse;
  SkPaint paint;
  paint.setShader(builder.makeShader());
  paint.setBlendMode(SkBlendMode::kSrc);
  map.spare->getCanvas()->drawPaint(paint);
  snapshot.reset();
  std::swap(map.current, map.spare);
}

// How long after a collision its door opens, in texels of a ring's slowness.
double door_lead_texels(const GrowthMap& map) {
  return 2 * map.door_radius + 8;
}

void run_walk_pass(GrowthMap& map, float gate) {
  const auto& input = *map.input;
  auto snapshot = map.current->makeImageSnapshot();
  SkRuntimeShaderBuilder builder(walk_step_runtime());
  builder.child("arrival") = raw(snapshot);
  builder.child("slowness") = raw(map.slowness);
  builder.uniform("gate") = gate;
  builder.uniform("unit") = kUnitsPerCoarse;
  builder.uniform("radius") = float(map.door_radius);
  builder.uniform("threshold") = kWalkDoorThreshold;
  builder.uniform("lead") = float(door_lead_texels(map));
  builder.uniform("spread") = float(input.settings.ring_width * map.texels_per_unit);
  // A door's front can reach the far side of the next ring about one ring's length after the
  // ring started, half in each ring. So the delay is the distance around the bounds, in texels,
  // charged at both rings' average slowness.
  const double size = 2 * (input.world_bounds.width + input.world_bounds.height);
  builder.uniform("wall") = float(input.settings.ring_wall_delay * size * map.texels_per_unit);
  SkPaint paint;
  paint.setShader(builder.makeShader());
  paint.setBlendMode(SkBlendMode::kSrc);
  map.spare->getCanvas()->drawPaint(paint);
  snapshot.reset();
  std::swap(map.current, map.spare);
}

// The gate moves every pass and never depends on the clock, so the map after N passes is the
// same whichever frames asked for them. Returns true when the map is valid through `clock`.
bool advance_walk(GrowthMap& map, double clock, double softness, bool finish, GrDirectContext* direct) {
  const double units_per_pass = 1 / (map.texels_per_unit * kPassesPerTexel);
  const auto& settings = map.input->settings;
  // A door opens this long after its collision, and only then does the next ring get written.
  const double slowest = 1 + (kSlowestRing - 1) * settings.ring_speed_variation;
  const double spread = settings.ring_width * map.texels_per_unit / 2;
  const double lead = (door_lead_texels(map) + spread) / (map.texels_per_unit * slowest) + kGateLeadTexels / map.texels_per_unit;
  const double target = clock + std::max(lead, softness);
  auto needed = (long long)(std::ceil(target / units_per_pass)) - map.walk_passes;
  long long budget = finish ? std::numeric_limits<long long>::max() : kInteractivePassBudget;
  while (needed > 0 && budget > 0) {
    const auto chunk = std::min({needed, budget, (long long)(kFinalPassChunk)});
    for (long long pass = 0; pass < chunk; ++pass) {
      ++map.walk_passes;
      run_walk_pass(map, float(double(map.walk_passes) * units_per_pass));
    }
    needed -= chunk;
    budget -= chunk;
    if (finish && direct) direct->flushAndSubmit(map.current.get());
  }
  return needed <= 0;
}

// Passes the front needs to cover `distance` document units; rounds up.
int passes_for(const GrowthMap& map, double distance) {
  const double requested = std::ceil(std::max(distance, 0.0) * map.texels_per_unit * kPassesPerTexel);
  if (!std::isfinite(requested)) return std::numeric_limits<int>::max();
  return static_cast<int>(std::clamp(requested, 0.0, double(std::numeric_limits<int>::max())));
}

// Returns true when the map is valid through `clock`.
bool advance_map(GrowthMap& map, double clock, double softness, bool finish, GrDirectContext* direct) {
  const auto budget = finish ? INT32_MAX : kInteractivePassBudget;
  // Reveal's soft edge reads ahead of the clock by Softness, so the map must hold that too.
  const double target = clock + std::max(kGateLeadTexels / map.texels_per_unit, softness);
  int spent = 0;
  while (spent < budget) {
    const int needed = passes_for(map, target - map.solved_to);
    if (needed <= 0) break;
    const int chunk = std::min({needed, budget - spent, kFinalPassChunk});
    // The gate moves every pass, as Ring Walk's does, so the map after N passes is the same
    // whichever frames asked for them: a jump solves what playing there would have. One gate
    // per chunk would let the front run ahead of slow rings and depend on the chunk size.
    // Tracked as a double: a float-rounded total would drift from the pass count.
    const double units_per_pass = 1 / (map.texels_per_unit * kPassesPerTexel);
    for (int pass = 0; pass < chunk; ++pass) {
      map.solved_to += units_per_pass;
      run_pass(map, float(map.solved_to));
    }
    map.settle = kSettlePasses;
    spent += chunk;
    // An export can owe thousands of passes: never record them all in one flush.
    if (finish && direct) direct->flushAndSubmit(map.current.get());
  }
  const auto gate = float(map.solved_to);
  for (; map.settle > 0 && spent < budget; --map.settle, ++spent) run_pass(map, gate);
  return map.solved_to >= target && map.settle == 0;
}

}  // namespace

namespace {
void prepare_growth_layer(SkSurface& target, const core::EvaluatedGrowthParameter& parameter,
    core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  const bool finish = quality == core::EvaluationQuality::final;
  const bool every_frame = parameter.input->settings.resolve_every_frame;
  // Re-solving per frame finishes each map and previews at reduced detail.
  const double detail = every_frame && !finish ? kInteractiveResolveDetail : 1.0;
  auto* map = find_map(*parameter.input, detail);
  if (!map) {
    auto& maps = render_caches().get<GrowthCache>().maps;
    GrowthMap created;
    created.input = parameter.input;
    created.detail = detail;
    if (!build_map(target, created, metrics)) {
      ++metrics.effect_surface_failures;
      return;
    }
    maps.push_front(std::move(created));
    while (maps.size() > kRetainedMaps) maps.pop_back();
    map = &maps.front();
  }
  auto* direct = GrAsDirectContext(target.recordingContext());
  const bool complete = parameter.input->settings.ring_walk
      ? advance_walk(*map, parameter.clock, parameter.softness, finish || every_frame, direct)
      : advance_map(*map, parameter.clock, parameter.softness, finish || every_frame, direct);
  if (!complete) {
    metrics.paint_refine_pending = true;
    ++metrics.provisional_effect_stages;
  }
}

sk_sp<SkShader> growth_layer_shader(const core::EvaluatedGrowthParameter& parameter,
    core::Rect bounds, double scale, double multiplier, bool finish_stack) {
  const auto& effect = read_runtime();
  if (!effect || !parameter.input || scale <= 0) return {};
  sk_sp<SkShader> previous;
  if (parameter.below) {
    previous = growth_layer_shader(*parameter.below, bounds, scale, 1, false);
    if (!previous) return {};
  }
  const auto* map = find_map(*parameter.input, 0.0);
  const auto signal = [&](SkRuntimeShaderBuilder& builder, sk_sp<SkShader> arrival, sk_sp<SkShader> slowness,
                          std::array<float, 3> row_x, std::array<float, 3> row_y) {
    builder.child("arrival") = std::move(arrival);
    builder.child("slowness") = std::move(slowness);
    builder.child("previous") = previous ? previous : SkShaders::Color(SK_ColorTRANSPARENT);
    builder.uniform("chained") = previous ? 1 : 0;
    builder.uniform("finishStack") = finish_stack ? 1 : 0;
    builder.uniform("rowX").set(row_x.data(), 3);
    builder.uniform("rowY").set(row_y.data(), 3);
    builder.uniform("unit") = kUnitsPerCoarse;
    builder.uniform("clockNow") = float(parameter.clock);
    builder.uniform("trail") = float(parameter.trail_length);
    builder.uniform("softness") = float(parameter.softness);
    builder.uniform("push") = float(parameter.push);
    builder.uniform("channel") = parameter.channel;
    builder.uniform("outputMode") = int(parameter.output);
    builder.uniform("invertSignal") = parameter.invert ? 1 : 0;
    builder.uniform("walk") = parameter.input->settings.ring_walk ? 1 : 0;
    builder.uniform("valueMode") = parameter.value ? 1 : 0;
    builder.uniform("blend") = int(parameter.blend);
    builder.uniform("low") = float(parameter.low);
    builder.uniform("high") = float(parameter.high);
    builder.uniform("strength") = float(parameter.strength);
    builder.uniform("base") = float(parameter.base);
    builder.uniform("neutral") = float(parameter.neutral);
    builder.uniform("minimum") = float(parameter.minimum);
    builder.uniform("maximum") = float(parameter.maximum);
    builder.uniform("multiplier") = float(multiplier);
  };
  SkRuntimeShaderBuilder builder(effect);
  if (!map) {
    signal(builder, SkShaders::Color(SK_ColorTRANSPARENT), SkShaders::Color(SK_ColorTRANSPARENT), {0, 0, 0}, {0, 0, 0});
    builder.uniform("stencil") = 1.f;
    builder.uniform("toOwner") = SkV4{1, 0, 0, 1};
    return builder.makeShader();
  }
  // FX raster pixel -> owner -> solve world -> map texel.
  const core::AffineTransform pixels{1 / scale, 0, 0, 1 / scale, bounds.x, bounds.y};
  const auto world = core::compose(parameter.owner_to_solve, pixels);
  const auto d = map->texels_per_unit;
  builder.uniform("stencil") = std::max(1.f, float(parameter.direction_smoothing * d));
  const auto& o = parameter.solve_to_owner;
  builder.uniform("toOwner") = SkV4{float(o.a), float(o.b), float(o.c), float(o.d)};
  signal(builder, raw(map->current->makeImageSnapshot()), raw(map->slowness),
      {float(world.a * d), float(world.c * d), float((world.tx - map->origin.x) * d)},
      {float(world.b * d), float(world.d * d), float((world.ty - map->origin.y) * d)});
  return builder.makeShader();
}
}  // namespace

void prepare_growth_parameters(SkSurface& target, const core::EvaluatedEffect& effect,
    core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  for (const auto& parameter_map : effect.parameter_maps) {
    if (!parameter_map.growth || !parameter_map.growth->input) continue;
    if (!step_runtime() || !walk_step_runtime() || !threshold_runtime() || !edges_runtime() || !slowness_runtime()) return;
    for (const auto* layer = parameter_map.growth.get(); layer; layer = layer->below.get())
      if (layer->input) prepare_growth_layer(target, *layer, quality, metrics);
  }
}

sk_sp<SkShader> growth_parameter_shader(const core::EvaluatedGrowthParameter& parameter,
    core::Rect bounds, double scale, double multiplier) {
  return growth_layer_shader(parameter, bounds, scale, multiplier, true);
}

}  // namespace vecto::renderer::detail
