#include "skia_sdf_blend.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_sdf_blend_color.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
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

// GPU-only smooth union of separately drawn objects. Each object's signed
// distance comes from a bounded jump flood over its boundary; every pixel keeps
// the three nearest objects' distances and interior colors; the final pass
// (skia_sdf_blend_color) applies the modifier's smooth minimum and mixes colors.
// Distances, offsets and object ids are data planes, never read back to the CPU.
namespace vecto::renderer::detail {
namespace {
constexpr float kFar = 60000.0F; // Within F16 range; marks "no object".

sk_sp<SkRuntimeEffect> compile_shader(const char* source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!result.effect) std::fprintf(stderr, "SDF Blend: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image, bool linear = false) {
  return image ? image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
      linear ? SkSamplingOptions(SkFilterMode::kLinear) : SkSamplingOptions{}) : nullptr;
}
sk_sp<SkSurface> surface(SkSurface& target, int width, int height, SceneDrawMetrics& metrics) {
  auto result = target.makeSurface(working_surface_info(width, height));
  if (result) ++metrics.effect_surface_allocations;
  return result;
}
bool fill(SkSurface* destination, sk_sp<SkShader> shader, SceneDrawMetrics& metrics) {
  if (!destination || !shader) return false;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(std::move(shader));
  destination->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  return true;
}
sk_sp<SkImage> render(SkSurface& target, int width, int height, sk_sp<SkShader> shader, SceneDrawMetrics& metrics) {
  auto result = surface(target, width, height, metrics);
  return fill(result.get(), std::move(shader), metrics) ? result->makeImageSnapshot() : nullptr;
}

// Seeds hold the offset from the pixel to its nearest subpixel boundary crossing.
// b = valid + 2 * inside; an object's boundary is its half-coverage contour,
// relative to the local peak so translucent fills keep their full silhouette.
constexpr char kExactSeed[] = R"(
  uniform shader source;
  float cov(float2 p) { return float(source.eval(p).a); }
  float4 main(float2 p) {
    float a = cov(p);
    float peak = max(a, max(max(cov(p+float2(1,0)), cov(p-float2(1,0))), max(cov(p+float2(0,1)), cov(p-float2(0,1)))));
    peak = max(peak, max(max(cov(p+float2(2,0)), cov(p-float2(2,0))), max(cov(p+float2(0,2)), cov(p-float2(0,2)))));
    if (peak < .0001) return float4(0,0,0,1);
    float np = a / peak; float ip = step(.5, np);
    float best = 1e9; float2 offset = float2(0);
    for (int i = 0; i < 4; ++i) {
      float2 d = i == 0 ? float2(1,0) : i == 1 ? float2(-1,0) : i == 2 ? float2(0,1) : float2(0,-1);
      float nq = cov(p + d) / peak;
      if (step(.5, nq) != ip) {
        float t = clamp((np - .5) / (np - nq), 0, 1);
        if (t * t < best) { best = t * t; offset = d * t; }
      }
    }
    return float4(offset, (best < 1e8 ? 1 : 0) + 2 * ip, 1);
  }
)";
constexpr char kExactFlood[] = R"(
  uniform shader seeds; uniform float jump; uniform float2 extent;
  float4 main(float2 p) {
    float4 own = seeds.eval(p);
    float inside = step(1.5, own.b);
    float2 best = own.rg; float d = own.b - 2 * inside > .5 ? dot(best, best) : 1e20;
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
      float2 q = p + float2(x, y) * jump;
      if ((x == 0 && y == 0) || q.x < 0 || q.y < 0 || q.x >= extent.x || q.y >= extent.y) continue;
      float4 c = seeds.eval(q);
      if (c.b - 2 * step(1.5, c.b) < .5) continue;
      float2 o = c.rg + (q - p); float l = dot(o, o);
      if (l < d) { d = l; best = o; }
    }
    return float4(best, (d < 1e19 ? 1 : 0) + 2 * inside, 1);
  }
)";
// Per pixel the planes keep the three nearest objects: state = their signed
// distances (pixels), color1..3 = their premultiplied interior colors. Only three
// are kept, so the result does not depend on the order objects are processed.
constexpr char kSlotCommon[] = R"(
  void insert(float d, float4 c, inout float4 s, inout float4 c1, inout float4 c2, inout float4 c3) {
    if (d >= s.b) return;
    if (d < s.r) { s.b = s.g; c3 = c2; s.g = s.r; c2 = c1; s.r = d; c1 = c; }
    else if (d < s.g) { s.b = s.g; c3 = c2; s.g = d; c2 = c; }
    else { s.b = d; c3 = c; }
  }
  // The most opaque sample inside the boundary point b. The coverage gradient
  // gives the inward direction; `hint` covers flat or symmetric edges. Samples
  // start 1.5 px in so bilinear taps never mix in the color across a shared edge.
  float4 interiorColor(float2 b, float2 hint) {
    float2 g = float2(SOURCE.eval(b + float2(1,0)).a - SOURCE.eval(b - float2(1,0)).a,
                      SOURCE.eval(b + float2(0,1)).a - SOURCE.eval(b - float2(0,1)).a);
    float2 dir = length(g) > .01 ? normalize(g) : hint;
    float4 best = SOURCE.eval(b + dir * 1.5);
    for (int i = 1; i <= 2; ++i) {
      float4 c = SOURCE.eval(b + dir * (1.5 + float(i)));
      if (c.a > best.a + .001) best = c;
    }
    return best;
  }
  float4 objectColor(float2 p, float2 offset, float inside) {
    float len = length(offset);
    if (inside > .5 && len >= 1.5) return SOURCE.eval(p);
    float2 hint = len > .0001 ? offset / len * (inside > .5 ? -1 : 1) : float2(0);
    return interiorColor(p + offset, hint);
  }
  float4 pick(int target, float4 s, float4 c1, float4 c2, float4 c3) {
    return target == 0 ? s : target == 1 ? c1 : target == 2 ? c2 : c3;
  }
)";
// Adds one object's signed distance and interior color to the planes.
constexpr char kExactMerge[] = R"(
  float4 main(float2 p) {
    float2 g = p + origin;
    float4 s = state.eval(g); float4 c1 = color1.eval(g), c2 = color2.eval(g), c3 = color3.eval(g);
    float4 f = flood.eval(p);
    float inside = step(1.5, f.b); float valid = step(.5, f.b - 2 * inside);
    if (valid > .5 || inside > .5) {
      float d = valid > .5 ? length(f.rg) : 60000;
      if (inside > .5) d = -d;
      insert(d, valid > .5 ? objectColor(p, f.rg, inside) : source.eval(p), s, c1, c2, c3);
    }
    return pick(target, s, c1, c2, c3);
  }
)";
// Fast mode: one ID image. The topmost object owns each pixel it covers by at
// least half of the lower object's coverage.
constexpr char kIdBlender[] = R"(
  uniform float id;
  half4 main(half4 src, half4 dst) {
    return src.a > .0001 && src.a >= .5 * dst.g ? half4(half(id), src.a, 0, 1) : dst;
  }
)";
// The three nearest boundaries with distinct object ids, so colors blend across
// three-way joins without a seam where the second-nearest object changes. The
// pixel's own object is always preferred, so its interior distance is never
// displaced. Planes: (offset A, offset B), (offset C, id A, id B), (id C, own id).
constexpr char kFastCommon[] = R"(
  void offer(float id, float2 o, float own, inout float3 ids, inout float4 ab, inout float2 c, inout float3 keys) {
    if (id < .5) return;
    // Own-object keys map into [-1, 0), below every other key, without losing
    // the precision a large constant offset would cost.
    float k = abs(id - own) < .5 ? -1 / (1 + dot(o, o)) : dot(o, o);
    if (abs(id - ids.x) < .5) { if (k < keys.x) { ab.xy = o; keys.x = k; } return; }
    if (abs(id - ids.y) < .5) {
      if (k >= keys.y) return;
      ab.zw = o; keys.y = k;
    } else if (abs(id - ids.z) < .5) {
      if (k >= keys.z) return;
      c = o; keys.z = k;
    } else {
      if (k >= keys.z) return;
      ids.z = id; c = o; keys.z = k;
    }
    if (keys.z < keys.y) { float2 t = ab.zw; ab.zw = c; c = t; ids.yz = ids.zy; keys.yz = keys.zy; }
    if (keys.y < keys.x) { ab = ab.zwxy; ids.xy = ids.yx; keys.xy = keys.yx; }
  }
  float4 pack(int target, float3 ids, float4 ab, float2 c, float own) {
    return target == 0 ? ab : target == 1 ? float4(c, ids.xy) : float4(ids.z, own, 0, 1);
  }
)";
constexpr char kFastSeed[] = R"(
  uniform shader ids; uniform int target;
  float4 main(float2 p) {
    float4 own = ids.eval(p);
    float peak = own.g;
    for (int i = 0; i < 8; ++i) {
      float r = i < 4 ? 1 : 2; int j = i < 4 ? i : i - 4;
      float2 d = j == 0 ? float2(r,0) : j == 1 ? float2(-r,0) : j == 2 ? float2(0,r) : float2(0,-r);
      peak = max(peak, ids.eval(p + d).g);
    }
    float idp = floor(own.r + .5);
    float np = peak > .0001 ? own.g / peak : 0;
    float lp = np >= .5 ? idp : 0;
    float3 slots = float3(0); float4 ab = float4(0); float2 c = float2(0); float3 keys = float3(1e20);
    for (int i = 0; i < 4; ++i) {
      float2 d = i == 0 ? float2(1,0) : i == 1 ? float2(-1,0) : i == 2 ? float2(0,1) : float2(0,-1);
      float4 other = ids.eval(p + d);
      float idq = floor(other.r + .5); float nq = peak > .0001 ? other.g / peak : 0;
      float lq = nq >= .5 ? idq : 0;
      if (abs(lp - lq) < .5) continue;
      for (int s = 0; s < 2; ++s) {
        float x = s == 0 ? lp : lq;
        if (x < .5) continue;
        float a = abs(idp - x) < .5 ? np : 0, b = abs(idq - x) < .5 ? nq : 0;
        float t = lp > .5 && lq > .5 ? .5 : clamp((a - .5) / (a - b), 0, 1);
        offer(x, d * t, lp, slots, ab, c, keys);
      }
    }
    return pack(target, slots, ab, c, lp);
  }
)";
constexpr char kFastFlood[] = R"(
  uniform shader plane0; uniform shader plane1; uniform shader plane2;
  uniform float jump; uniform float2 extent; uniform int target;
  float4 main(float2 p) {
    float own = plane2.eval(p).g;
    float3 slots = float3(0); float4 ab = float4(0); float2 c = float2(0); float3 keys = float3(1e20);
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
      float2 q = p + float2(x, y) * jump;
      if (q.x < 0 || q.y < 0 || q.x >= extent.x || q.y >= extent.y) continue;
      float4 a = plane0.eval(q); float4 b = plane1.eval(q); float2 shift = q - p;
      offer(b.z, a.xy + shift, own, slots, ab, c, keys);
      offer(b.w, a.zw + shift, own, slots, ab, c, keys);
      offer(plane2.eval(q).r, b.xy + shift, own, slots, ab, c, keys);
    }
    return pack(target, slots, ab, c, own);
  }
)";
constexpr char kFastResolve[] = R"(
  float4 main(float2 p) {
    float4 a = plane0.eval(p); float4 b = plane1.eval(p); float4 c = plane2.eval(p);
    float4 s = float4(60000); float4 c1 = float4(0), c2 = float4(0), c3 = float4(0);
    for (int i = 0; i < 3; ++i) {
      float id = i == 0 ? b.z : i == 1 ? b.w : c.r;
      float2 off = i == 0 ? a.xy : i == 1 ? a.zw : b.xy;
      if (id < .5) continue;
      float inside = abs(id - c.g) < .5 ? 1 : 0;
      float len = length(off);
      insert(inside > .5 ? -len : len, objectColor(p, off, inside), s, c1, c2, c3);
    }
    return pick(target, s, c1, c2, c3);
  }
)";
constexpr char kFill[] = "uniform float4 value; float4 main(float2 p) { return value; }";
std::string fast_source(const char* main) { return std::string(kFastCommon) + main; }

double parameter_maximum(const core::EvaluatedEffect& effect, std::string_view property, double value) {
  for (const auto& map : effect.parameter_maps)
    if (map.property == property) value = std::max(map.support, map.support_maximum);
  return value;
}

// Calls `step` for each halving jump; a step swaps its ping-pong planes and
// must not retain their snapshots, or the next write copies the plane.
// `refine` repeats the two finest jumps (JFA+2), which repairs most of the
// second-nearest misses a single descending pass leaves behind.
template <typename Step>
bool jump_flood(int width, int height, Step&& step, bool refine = false) {
  int jump = 1;
  while (jump < std::max(width, height)) jump *= 2;
  for (jump /= 2; jump >= 1; jump /= 2) if (!step(float(jump))) return false;
  return !refine || (step(2.0F) && step(1.0F));
}

sk_sp<SkImage> exact_flood(SkSurface& target, const sk_sp<SkImage>& source, SceneDrawMetrics& metrics) {
  static const auto seed_runtime = compile_shader(kExactSeed);
  static const auto flood_runtime = compile_shader(kExactFlood);
  if (!seed_runtime || !flood_runtime) return nullptr;
  const int width = source->width(), height = source->height();
  SkRuntimeShaderBuilder seed(seed_runtime);
  seed.child("source") = raw(source);
  auto first = surface(target, width, height, metrics), second = surface(target, width, height, metrics);
  if (!fill(first.get(), seed.makeShader(), metrics) || !second) return nullptr;
  const bool flooded = jump_flood(width, height, [&](float jump) {
    SkRuntimeShaderBuilder flood(flood_runtime);
    flood.uniform("jump") = jump;
    flood.uniform("extent") = SkV2{float(width), float(height)};
    flood.child("seeds") = raw(first->makeImageSnapshot());
    if (!fill(second.get(), flood.makeShader(), metrics)) return false;
    std::swap(first, second);
    return true;
  });
  return flooded ? first->makeImageSnapshot() : nullptr;
}

struct Planes final { std::array<sk_sp<SkSurface>, 4> planes; }; // state, color1..3
std::string slot_source(const std::string& uniforms, const char* source, const char* main) {
  std::string common = kSlotCommon;
  for (std::size_t at; (at = common.find("SOURCE")) != std::string::npos;) common.replace(at, 6, source);
  return uniforms + common + main;
}

bool merge_exact(SkSurface& target, Planes& planes, const SkIRect& rect, const sk_sp<SkImage>& source,
    const sk_sp<SkImage>& flood, SceneDrawMetrics& metrics) {
  static const auto runtime = compile_shader(slot_source(
      "uniform shader state; uniform shader color1; uniform shader color2; uniform shader color3;\n"
      "uniform shader flood; uniform shader source; uniform float2 origin; uniform int target;\n",
      "source", kExactMerge).c_str());
  if (!runtime) return false;
  std::array<sk_sp<SkImage>, 4> merged;
  {
    // Snapshots are released before the write-back so the planes are not copied.
    std::array<sk_sp<SkImage>, 4> current;
    for (std::size_t i = 0; i < 4; ++i) current[i] = planes.planes[i]->makeImageSnapshot();
    for (int plane = 0; plane < 4; ++plane) {
      SkRuntimeShaderBuilder builder(runtime);
      builder.child("state") = raw(current[0]); builder.child("color1") = raw(current[1]);
      builder.child("color2") = raw(current[2]); builder.child("color3") = raw(current[3]);
      builder.child("flood") = raw(flood); builder.child("source") = raw(source, true);
      builder.uniform("origin") = SkV2{float(rect.x()), float(rect.y())};
      builder.uniform("target") = plane;
      merged[plane] = render(target, rect.width(), rect.height(), builder.makeShader(), metrics);
      if (!merged[plane]) return false;
    }
  }
  SkPaint copy; copy.setBlendMode(SkBlendMode::kSrc);
  for (std::size_t i = 0; i < 4; ++i) {
    planes.planes[i]->getCanvas()->drawImage(merged[i], float(rect.x()), float(rect.y()), SkSamplingOptions{}, &copy);
    ++metrics.draw_calls;
  }
  return true;
}

template <typename Draw>
bool resolve_fast(SkSurface& target, Planes& planes, const std::vector<SkIRect>& rects, Draw&& draw,
    SceneDrawMetrics& metrics) {
  static const auto blender_runtime = [] {
    auto result = SkRuntimeEffect::MakeForBlender(SkString(kIdBlender));
    if (!result.effect) std::fprintf(stderr, "SDF Blend: %s\n", result.errorText.c_str());
    return std::move(result.effect);
  }();
  static const auto seed_runtime = compile_shader(fast_source(kFastSeed).c_str());
  static const auto flood_runtime = compile_shader(fast_source(kFastFlood).c_str());
  static const auto resolve_runtime = compile_shader(slot_source(
      "uniform shader plane0; uniform shader plane1; uniform shader plane2; uniform shader colors; uniform int target;\n",
      "colors", kFastResolve).c_str());
  if (!blender_runtime || !seed_runtime || !flood_runtime || !resolve_runtime) return false;
  const int width = planes.planes[0]->width(), height = planes.planes[0]->height();
  auto ids = surface(target, width, height, metrics), colors = surface(target, width, height, metrics);
  if (!ids || !colors) return false;
  ids->getCanvas()->clear(SK_ColorTRANSPARENT); colors->getCanvas()->clear(SK_ColorTRANSPARENT);
  for (std::size_t index = 0; index < rects.size(); ++index) {
    if (rects[index].isEmpty()) continue;
    draw(*colors->getCanvas(), index);
    SkRuntimeBlendBuilder builder(blender_runtime);
    builder.uniform("id") = float(1 + index % 2047); // Exact F16 integers.
    SkPaint layer; layer.setBlender(builder.makeBlender());
    auto& canvas = *ids->getCanvas();
    const auto bounds = SkRect::Make(rects[index]);
    canvas.saveLayer(&bounds, &layer);
    draw(canvas, index);
    canvas.restore();
    metrics.draw_calls += 2;
  }
  const auto id_image = ids->makeImageSnapshot();
  // Three data planes, each ping-ponged between two surfaces.
  std::array<std::array<sk_sp<SkSurface>, 2>, 3> flood;
  for (auto& pair : flood) for (auto& plane : pair)
    if (!(plane = surface(target, width, height, metrics))) return false;
  for (int plane = 0; plane < 3; ++plane) {
    SkRuntimeShaderBuilder seed(seed_runtime);
    seed.child("ids") = raw(id_image); seed.uniform("target") = plane;
    if (!fill(flood[plane][0].get(), seed.makeShader(), metrics)) return false;
  }
  const auto snapshots = [&] {
    return std::array{flood[0][0]->makeImageSnapshot(), flood[1][0]->makeImageSnapshot(), flood[2][0]->makeImageSnapshot()};
  };
  const auto bind_planes = [](SkRuntimeShaderBuilder& builder, const std::array<sk_sp<SkImage>, 3>& images) {
    builder.child("plane0") = raw(images[0]); builder.child("plane1") = raw(images[1]); builder.child("plane2") = raw(images[2]);
  };
  const bool flooded = jump_flood(width, height, [&](float jump) {
    const auto images = snapshots();
    for (int plane = 0; plane < 3; ++plane) {
      SkRuntimeShaderBuilder step(flood_runtime);
      bind_planes(step, images);
      step.uniform("jump") = jump; step.uniform("extent") = SkV2{float(width), float(height)};
      step.uniform("target") = plane;
      if (!fill(flood[plane][1].get(), step.makeShader(), metrics)) return false;
    }
    for (auto& pair : flood) std::swap(pair[0], pair[1]);
    return true;
  }, true);
  if (!flooded) return false;
  const auto images = snapshots();
  const auto color_image = colors->makeImageSnapshot();
  for (int plane = 0; plane < 4; ++plane) {
    SkRuntimeShaderBuilder resolve(resolve_runtime);
    bind_planes(resolve, images);
    resolve.child("colors") = raw(color_image, true);
    resolve.uniform("target") = plane;
    if (!fill(planes.planes[plane].get(), resolve.makeShader(), metrics)) return false;
  }
  return true;
}
} // namespace

bool draw_sdf_blend_effect(SkSurface& next, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, const sk_sp<SkImage>& input,
    const EffectScopeSources* sources, SceneDrawMetrics& metrics) {
  if (!input) return false;
  auto& output = *next.getCanvas();
  const auto pass_through = [&] { output.drawImage(input, 0, 0); ++metrics.draw_calls; return true; };
  if (!sources || !sources->draw || sources->bounds.size() < 2) return pass_through();
  const int width = next.width(), height = next.height();
  const double smoothing = std::max(0.0, parameter_maximum(effect, "sdf_blend.distance", effect.sdf_blend.distance)) *
      std::clamp(parameter_maximum(effect, "sdf_blend.strength", effect.sdf_blend.strength), 0.0, 1.0) * scale;
  // Coverage reaches 1.25 x smoothing; color weights have decayed below 0.1% by 2 x.
  const int reach = static_cast<int>(std::ceil(std::min(2.0 * smoothing, 8192.0))) + 3;
  std::vector<SkIRect> rects;
  std::size_t visible{};
  for (const auto& b : sources->bounds) {
    auto rect = SkRect::MakeXYWH(float((b.x - bounds.x) * scale), float((b.y - bounds.y) * scale),
        float(b.width * scale), float(b.height * scale)).roundOut().makeOutset(reach, reach);
    if (!rect.intersect(SkIRect::MakeWH(width, height))) rect.setEmpty();
    visible += !rect.isEmpty();
    rects.push_back(rect);
  }
  if (visible < 2) return pass_through();
  SdfBlendCompositeInputs inputs;
  inputs.distance = effect_parameter(effect, "sdf_blend.distance", effect.sdf_blend.distance, bounds, scale, scale);
  inputs.strength = effect_parameter(effect, "sdf_blend.strength", effect.sdf_blend.strength, bounds, scale);
  inputs.color_blend = effect_parameter(effect, "sdf_blend.color_blend", effect.sdf_blend.color_blend, bounds, scale);
  if (!inputs.distance || !inputs.strength || !inputs.color_blend) return false;
  // Draws object `index` with the effect raster mapping, shifted to a sub-rect origin.
  const auto draw_object = [&](SkCanvas& canvas, std::size_t index, SkIPoint origin) {
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.translate(float(-origin.x()), float(-origin.y()));
    canvas.scale(float(scale), float(scale));
    canvas.translate(float(-bounds.x), float(-bounds.y));
    sources->draw(canvas, index);
  };
  static const auto fill_runtime = compile_shader(kFill);
  if (!fill_runtime) return false;
  Planes planes;
  for (auto& plane : planes.planes) if (!(plane = surface(next, width, height, metrics))) return false;
  SkRuntimeShaderBuilder empty(fill_runtime);
  empty.uniform("value") = SkV4{kFar, kFar, kFar, 1};
  if (!fill(planes.planes[0].get(), empty.makeShader(), metrics)) return false;
  for (std::size_t i = 1; i < 4; ++i) planes.planes[i]->getCanvas()->clear(SK_ColorTRANSPARENT);
  if (effect.sdf_blend.mode == core::SdfBlendMode::exact) {
    for (std::size_t index = 0; index < rects.size(); ++index) {
      const auto& rect = rects[index];
      if (rect.isEmpty()) continue;
      auto object = surface(next, rect.width(), rect.height(), metrics);
      if (!object) return false;
      object->getCanvas()->clear(SK_ColorTRANSPARENT);
      draw_object(*object->getCanvas(), index, rect.topLeft());
      const auto source = object->makeImageSnapshot();
      const auto flood = exact_flood(next, source, metrics);
      if (!flood || !merge_exact(next, planes, rect, source, flood, metrics)) return false;
    }
  } else {
    const auto unshifted = [&](SkCanvas& canvas, std::size_t index) { draw_object(canvas, index, {}); };
    if (!resolve_fast(next, planes, rects, unshifted, metrics)) return false;
  }
  inputs.state = raw(planes.planes[0]->makeImageSnapshot());
  inputs.color1 = raw(planes.planes[1]->makeImageSnapshot());
  inputs.color2 = raw(planes.planes[2]->makeImageSnapshot());
  inputs.color3 = raw(planes.planes[3]->makeImageSnapshot());
  auto composite = sdf_blend_composite_shader(effect.sdf_blend.color_space, effect.sdf_blend.overlap, inputs);
  if (!composite) return false;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(std::move(composite));
  output.drawPaint(paint); ++metrics.draw_calls;
  return true;
}
} // namespace vecto::renderer::detail
