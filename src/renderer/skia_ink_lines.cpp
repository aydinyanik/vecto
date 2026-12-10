#include "skia_ink_lines.hpp"
#include "skia_refinement_yield.hpp"
#include "skia_playback_cache.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_flow_blur.hpp"
#include "skia_flow_cache.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_optical_flow.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_scene_draw.hpp"
#include "skia_temporal_raster_cache.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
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
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::renderer::detail {
namespace {
// Analysis passes store data in RGB with alpha 1 so premultiplied storage never
// rescales it. Linear-filtered reads sample smooth signals; the per-pixel stroke
// records (offsets, flags, angles) are always read with nearest sampling.
constexpr auto lab_source = R"(
  float3 oklab(float3 rgb) {
    rgb = max(rgb, 0);
    float l = pow(0.4122214708*rgb.r + 0.5363325363*rgb.g + 0.0514459929*rgb.b, 1./3.);
    float m = pow(0.2119034982*rgb.r + 0.6806995451*rgb.g + 0.1073969566*rgb.b, 1./3.);
    float s = pow(0.0883024619*rgb.r + 0.2817188376*rgb.g + 0.6299787005*rgb.b, 1./3.);
    return float3(0.2104542553*l + 0.7936177850*m - 0.0040720468*s,
                  1.9779984951*l - 2.4285922050*m + 0.4505937099*s,
                  0.0259040371*l + 0.7827717662*m - 0.8086757660*s);
  }
  float3 linearRgb(float3 lab) {
    float l = lab.x + 0.3963377774*lab.y + 0.2158037573*lab.z;
    float m = lab.x - 0.1055613458*lab.y - 0.0638541728*lab.z;
    float s = lab.x - 0.0894841775*lab.y - 1.2914855480*lab.z;
    l = l*l*l; m = m*m*m; s = s*s*s;
    return float3(4.0767416621*l - 3.3077115913*m + 0.2309699292*s,
                 -1.2684380046*l + 2.6097574011*m - 0.3413193965*s,
                 -0.0041960863*l - 0.7034186147*m + 1.7076147010*s);
  }
  float3 labOf(float4 c) { float w = lightWeight(c, 0.00001); return w > 0 ? oklab(c.rgb / w) : float3(0); }
  // Gradient axis of the smoothed color structure tensor (xx, yy, xy).
  float2 gradientAxis(float3 t) {
    if (t.x + t.y < 1e-12) return float2(1, 0);
    float a = 0.5 * atan(2*t.z, t.x - t.y);
    return float2(cos(a), sin(a));
  }
)";
// Edge-preserving bilateral smoothing in OKLab on a golden-angle disc, so lines
// follow shapes rather than pores, grain or fabric texture.
constexpr auto simplify_source = R"(
  uniform shader image; uniform shader radiusMap; uniform float radiusScale; uniform int taps;
  float4 main(float2 p) {
    float4 c = image.eval(p);
    float r = max(0, radiusMap.eval(p).r) * radiusScale;
    if (r < 0.3) return c;
    float3 base = labOf(c);
    float4 sum = c; float total = 1;
    for (int i = 0; i < 40; ++i) {
      if (i >= taps) break;
      float u = (float(i) + 0.5) / float(taps);
      float angle = float(i) * 2.39996323;
      float4 s = image.eval(p + r * sqrt(u) * float2(cos(angle), sin(angle)));
      float3 d = labOf(s) - base; float da = s.a - c.a;
      float w = exp(-2*u - 90*dot(d, d) - 30*da*da);
      sum += s * w; total += w;
    }
    return sum / total;
  }
)";
// Edge step across the gradient axis: normalized-convolution means of each side,
// so a clean step of N OKLab units reads N at any Detail Size. Color edges only
// count where both sides are covered or lit; coverage steps are silhouettes.
constexpr auto edge_source = R"(
  uniform shader image; uniform shader guide; uniform shader sigmaMap; uniform shader colorMap;
  uniform float pixelScale;
  float4 main(float2 p) {
    float2 n = gradientAxis(guide.eval(p).rgb);
    float sigma = max(0.35, sigmaMap.eval(p).r * pixelScale);
    float span = 2.5 * sigma;
    float count = clamp(ceil(span), 1, 16), ds = span / count;
    float3 labP = float3(0), labM = float3(0);
    float wP = 0, wM = 0, aP = 0, aM = 0, total = 0;
    for (int i = 0; i < 16; ++i) {
      if (float(i) >= count) break;
      float x = (float(i) + 0.5) * ds;
      float w = exp(-0.5 * x*x / (sigma*sigma));
      float4 sp = image.eval(p + n*x), sm = image.eval(p - n*x);
      float lP = lightWeight(sp, 0.00001), lM = lightWeight(sm, 0.00001);
      labP += w * lP * labOf(sp); wP += w * lP; aP += w * sp.a;
      labM += w * lM * labOf(sm); wM += w * lM; aM += w * sm.a;
      total += w;
    }
    aP /= total; aM /= total;
    float3 d = wP > 1e-5 && wM > 1e-5 ? labP/wP - labM/wM : float3(0);
    float chroma = 1.5 * clamp(colorMap.eval(p).r, 0, 1);
    float colorEdge = sqrt(d.x*d.x + chroma*chroma*(d.y*d.y + d.z*d.z)) * min(wP, wM) / total;
    float alphaEdge = abs(aP - aM);
    // Point toward the darker side; for silhouettes, toward the outside.
    float toward = alphaEdge > colorEdge ? aM - aP : -d.x;
    float2 dark = toward >= 0 ? n : -n;
    return float4(colorEdge, alphaEdge, atan(dark.y, dark.x), 1);
  }
)";
// Integrate the edge response along the flow so strokes stay long and coherent.
constexpr auto coherent_source = R"(
  uniform shader edges; uniform shader nearestEdges; uniform shader guide; uniform shader lengthMap;
  uniform float pixelScale;
  float2 tangent(float2 p, float2 previous) {
    float2 n = gradientAxis(guide.eval(p).rgb);
    float2 t = float2(-n.y, n.x);
    return dot(t, previous) < 0 ? -t : t;
  }
  float4 main(float2 p) {
    float4 center = nearestEdges.eval(p);
    float sigma = max(0.5, lengthMap.eval(p).r * pixelScale);
    float span = 2 * sigma;
    float count = clamp(ceil(span), 1, 16), ds = span / count;
    float2 sum = center.rg, initial = tangent(p, float2(1, 0));
    float total = 1;
    for (int side = 0; side < 2; ++side) {
      float2 q = p, previous = side == 0 ? initial : -initial;
      for (int i = 0; i < 16; ++i) {
        if (float(i) >= count) break;
        float2 t = tangent(q + previous * (0.5*ds), previous);
        q += t * ds; previous = t;
        float x = (float(i) + 1) * ds;
        float w = exp(-0.5 * x*x / (sigma*sigma));
        sum += w * edges.eval(q).rg; total += w;
      }
    }
    return float4(sum / total, center.b, 1);
  }
)";
// Thin to a one-pixel centerline across the dark-side axis with a parabolic
// sub-pixel offset. r: offset along the axis, g: strength (0 = no centerline),
// b: silhouette share of the strength.
constexpr auto centerline_source = R"(
  uniform shader coherent; uniform shader nearestCoherent; uniform shader thresholdMap;
  float strength(float2 p) { float4 c = coherent.eval(p); return c.r + c.g; }
  float4 main(float2 p) {
    float4 c = nearestCoherent.eval(p);
    float e = c.r + c.g;
    float low = 0.5 * max(0.001, thresholdMap.eval(p).r);
    if (e < low) return float4(0, 0, 0, 1);
    float2 n = float2(cos(c.b), sin(c.b));
    float ep = strength(p + n), em = strength(p - n);
    if (e < ep || e <= em) return float4(0, 0, 0, 1);
    float curvature = em - 2*e + ep;
    float offset = curvature < -1e-6 ? clamp(0.5 * (em - ep) / curvature, -0.5, 0.5) : 0;
    return float4(offset, e, c.g / max(e, 1e-6), 1);
  }
)";
// Follow each centerline pixel along its stroke in both directions. Hysteresis
// keeps weak pixels joined to a strong stroke, short strokes are dropped and the
// distance to the nearer end tapers the width; closed loops have no ends.
// Output r: width factor (0 = none).
constexpr auto trace_source = R"(
  uniform shader centers; uniform shader angles; uniform shader thresholdMap; uniform shader minimumMap;
  uniform shader taperMap; uniform shader variationMap; uniform shader silhouetteMap;
  uniform float pixelScale; uniform float stepLength;
  float2 pixel(float2 q) { return floor(q) + 0.5; }
  float2 axis(float2 c) { float a = angles.eval(c).b; return float2(cos(a), sin(a)); }
  float4 main(float2 p) {
    float4 self = centers.eval(p);
    if (self.g <= 0) return float4(0, 0, 0, 1);
    float threshold = max(0.001, thresholdMap.eval(p).r);
    float minimum = max(0, minimumMap.eval(p).r) * pixelScale;
    float taper = max(0, taperMap.eval(p).r) * pixelScale;
    float reach = max(minimum, taper);
    float2 n0 = axis(p), start = p + self.r * n0;
    float peak = self.g, end0 = 0, end1 = 0, loop = -1;
    for (int side = 0; side < 2; ++side) {
      float2 q = start, n = n0;
      float2 dir = side == 0 ? float2(-n0.y, n0.x) : float2(n0.y, -n0.x);
      float traveled = 0;
      for (int i = 0; i < 96; ++i) {
        if (traveled >= reach) break;
        float best = 0; float2 found = q;
        for (int k = 0; k < 6; ++k) {
          // Straight ahead, then either side, then the same one pixel further to bridge gaps.
          float ahead = k < 3 ? stepLength : 2 * stepLength;
          int lane = k < 3 ? k : k - 3;
          float across = lane == 0 ? 0 : lane == 1 ? 0.75 : -0.75;
          if (k == 3 && best > 0) break;
          float2 c = pixel(q + dir * ahead + n * across);
          if (all(equal(c, pixel(q)))) continue;
          float4 record = centers.eval(c);
          if (record.g > best) { best = record.g; found = c; }
        }
        if (best <= 0) break;
        float2 nextAxis = axis(found);
        float2 next = found + centers.eval(found).r * nextAxis;
        float2 delta = next - q;
        float moved = length(delta);
        if (moved < 0.01) break;
        float2 t = float2(-nextAxis.y, nextAxis.x);
        dir = dot(t, delta) < 0 ? -t : t;
        n = nextAxis; q = next; traveled += moved; peak = max(peak, best);
        if (traveled > 2 && length(q - start) < 1) { loop = traveled; break; }
      }
      if (loop >= 0) break;
      if (side == 0) end0 = traveled; else end1 = traveled;
    }
    bool longEnough = loop >= 0 ? loop + 1 >= minimum : end0 >= reach || end1 >= reach || end0 + end1 + 1 >= minimum;
    if (peak < threshold || !longEnough) return float4(0, 0, 0, 1);
    float variation = clamp(variationMap.eval(p).r, 0, 1);
    float weight = mix(1, clamp((self.g - 0.5*threshold) / (2*threshold), 0.2, 1), variation);
    if (taper > 0 && loop < 0) {
      float u = clamp(min(end0, end1) / taper, 0, 1);
      weight *= 0.12 + 0.88 * (1 - (1-u)*(1-u));
    }
    weight *= mix(1, max(0, silhouetteMap.eval(p).r), self.b);
    return float4(weight, 0, 0, 1);
  }
)";
// Stroke seeds: sub-pixel center offset (rg) and stroke radius in pixels (b).
constexpr auto seed_source = R"(
  uniform shader centers; uniform shader angles; uniform shader weights; uniform shader widthMap;
  uniform float pixelScale;
  float4 main(float2 p) {
    float w = weights.eval(p).r;
    if (w <= 0) return float4(0, 0, 0, 1);
    float a = angles.eval(p).b;
    float2 offset = centers.eval(p).r * float2(cos(a), sin(a));
    return float4(offset, 0.5 * max(0, widthMap.eval(p).r) * pixelScale * w, 1);
  }
)";
// Jump flooding toward the seed whose stroke most covers each pixel. Records are
// integer offsets to the seed pixel (rg) and whether one was found (b).
constexpr auto flood_source = R"(
  uniform shader flood; uniform shader seeds; uniform float jump; uniform int initial;
  float4 main(float2 p) {
    if (initial != 0) return float4(0, 0, seeds.eval(p).b > 0 ? 1 : 0, 1);
    float best = 1e9; float2 chosen = float2(0); float found = 0;
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
      float2 q = p + float2(float(x), float(y)) * jump;
      float4 record = flood.eval(q);
      if (record.b <= 0) continue;
      float2 seedPixel = q + record.rg;
      float4 seed = seeds.eval(seedPixel);
      float score = length(p - seedPixel - seed.rg) - seed.b;
      if (score < best) { best = score; chosen = seedPixel - p; found = 1; }
    }
    return float4(chosen, found, 1);
  }
)";
// Temporal Stability: every frame of a window of up to three frames on each side
// draws its strokes alone, and a per-pixel weighted median of their motion-matched
// coverage keeps strokes that persist while dropping or restoring those that
// flicker. Chained adjacent-frame flows match the frames; a round-trip mismatch or
// uncovered content ends a chain. The current stroke wins whenever it is a median,
// so stable strokes are never resampled.
constexpr int kTemporalReach = core::kInkLinesTemporalReach;
std::string consensus_source() {
  std::string text = R"(
  uniform shader strokes0; uniform shader stabilityMap; uniform shader cuts;
  uniform float flowScale; uniform float2 extent; uniform float reach;
  bool inside(float2 q) { return all(greaterThan(q, float2(.5))) && all(lessThan(q, extent - .5)); }
  // A hard cut: a large change that motion compensation barely lowers.
  bool cut(float cell) { float4 r = cuts.eval(float2(cell + .5, .5)); return r.g > .04 && r.r > .5 * r.g; }
)";
  // Pair flows hold (earlier->later, later->earlier); each hop is checked by the other.
  for (const char side : {'L', 'R'})
    for (int step = 1; step <= kTemporalReach; ++step) {
      const auto name = std::string(1, side) + std::to_string(step);
      const bool later = side == 'R';
      text += "uniform shader strokes" + name + "; uniform shader flow" + name + "; uniform int has" + name + ";\n";
      const auto cell = std::to_string((later ? kTemporalReach : 0) + step - 1);
      text += "float2 hop" + name + "(float2 q) {\n"
          "  if (has" + name + " == 0 || !inside(q) || cut(" + cell + ".0)) return float2(-1e4);\n"
          "  float2 d = flow" + name + ".eval(q*flowScale)." + (later ? "rg" : "ba") + " / flowScale, n = q + d;\n"
          "  float2 r = flow" + name + ".eval(n*flowScale)." + (later ? "ba" : "rg") + " / flowScale;\n"
          "  return inside(n) && length(d + r) < 1.5 ? n : float2(-1e4);\n}\n";
    }
  text += R"(
  half4 main(float2 p) {
    float span = reach * clamp(stabilityMap.eval(p).r, 0, 1);
    float4 c[7]; float w[7];
    c[0] = strokes0.eval(p); w[0] = 1;
    float2 q;
)";
  for (const char side : {'L', 'R'}) {
    text += "    q = p;\n";
    for (int step = 1; step <= kTemporalReach; ++step) {
      const auto name = std::string(1, side) + std::to_string(step);
      const auto slot = std::to_string(side == 'L' ? step : kTemporalReach + step);
      text += "    q = hop" + name + "(q);\n"
          "    w[" + slot + "] = inside(q) ? clamp(span - " + std::to_string(step) + ".0 + 1, 0, 1) : 0;\n"
          "    c[" + slot + "] = w[" + slot + "] > 0 ? strokes" + name + ".eval(q) : float4(0);\n";
    }
  }
  text += R"(
    float total = 0;
    for (int i = 0; i < 7; ++i) total += w[i];
    for (int i = 0; i < 7; ++i) {
      if (w[i] <= 0) continue;
      float below = 0, above = 0;
      for (int j = 0; j < 7; ++j) {
        if (c[j].a < c[i].a) below += w[j];
        else if (c[j].a > c[i].a) above += w[j];
      }
      if (below <= .5 * total && above <= .5 * total) return half4(c[i]);
    }
    return half4(c[0]);
  }
)";
  return text;
}
constexpr auto ink_source = R"(
  uniform shader source; uniform shader simplified; uniform shader flood; uniform shader seeds;
  uniform shader angles; uniform shader shadowMap; uniform shader darkenMap;
  uniform float4 lineColor; uniform int colorMode; uniform int linesOnly;
  float4 main(float2 p) {
    float4 original = source.eval(p);
    float4 base = linesOnly != 0 ? float4(0) : original;
    float4 record = flood.eval(p);
    if (record.b <= 0) return base;
    float2 seedPixel = p + record.rg;
    float4 seed = seeds.eval(seedPixel);
    float r = seed.b;
    if (r <= 0) return base;
    float a = angles.eval(seedPixel).b;
    float2 n = float2(cos(a), sin(a)), t = float2(-n.y, n.x);
    float shadow = clamp(shadowMap.eval(seedPixel).r, 0, 1);
    // Light side keeps the radius; the dark side grows by up to one radius.
    float2 center = seedPixel + seed.rg + n * (0.5 * shadow * r);
    float radius = r * (1 + 0.5 * shadow);
    float2 v = p - center;
    float d = length(float2(dot(v, n), max(0, abs(dot(v, t)) - 0.75)));
    float coverage = clamp(radius + 0.5 - d, 0, 1) * clamp(2 * radius, 0, 1);
    if (coverage <= 0) return base;
    float4 ink = lineColor;
    if (colorMode == 1) {
      float4 dark = simplified.eval(seedPixel + seed.rg + n * (r * (1 + shadow) + 1.5));
      float4 light = simplified.eval(seedPixel + seed.rg - n * (r + 1.5));
      float3 lab = labOf(dark.a > 0.5 ? dark : light);
      lab.x *= 1 - clamp(darkenMap.eval(seedPixel).r, 0, 1);
      ink = float4(max(linearRgb(lab), 0) * lineColor.a, lineColor.a);
    }
    return ink * coverage + base * (1 - ink.a * coverage);
  }
)";
sk_sp<SkRuntimeEffect> compile(std::string_view body) {
  auto result = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + lab_source + std::string(body)).c_str()));
  if (!result.effect) std::fprintf(stderr, "Ink Lines: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}
sk_sp<SkShader> linear(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear)) : nullptr;
}
sk_sp<SkShader> nearest(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kNearest)) : nullptr;
}
sk_sp<SkImage> render(SkSurface& target, const sk_sp<SkImage>& like, const sk_sp<SkShader>& shader, SceneDrawMetrics& metrics) {
  if (!shader) return nullptr;
  auto surface = target.makeSurface(working_surface_info(like->width(), like->height()));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  // A Final refinement draws the pass in bands that yield to input (skia_refinement_yield.hpp).
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader);
  draw_paint_in_bands(*surface->getCanvas(), paint, like->width(), like->height(), "ink_lines.pass");
  ++metrics.draw_calls;
  return surface->makeImageSnapshot();
}
// The largest value a Field-driven parameter can reach, for loop and pass bounds.
double support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  for (const auto& map : effect.parameter_maps)
    if (map.property == property) base = std::max({base, map.support, map.support_maximum});
  return base;
}
struct Programs final {
  sk_sp<SkRuntimeEffect> simplify = compile(simplify_source), edge = compile(edge_source),
      coherent = compile(coherent_source), consensus = compile(consensus_source()),
      centerline = compile(centerline_source), trace = compile(trace_source), seed = compile(seed_source),
      flood = compile(flood_source), ink = compile(ink_source);
  [[nodiscard]] bool valid() const noexcept {
    return simplify && edge && coherent && consensus && centerline && trace && seed && flood && ink;
  }
};
const Programs& programs() { static const Programs result; return result; }
// 1. Simplify: two bilateral passes, the second at half radius.
sk_sp<SkImage> simplify(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  const auto& settings = effect.ink_lines;
  auto simplified = input;
  if (support(effect, "ink_lines.simplify", settings.simplify) > 0) {
    const auto radius = effect_parameter(effect, "ink_lines.simplify", settings.simplify, bounds, scale);
    if (!radius) return nullptr;
    const int taps = quality == core::EvaluationQuality::interactive ? 14 : quality == core::EvaluationQuality::preview ? 24 : 36;
    for (const float fraction : {1.f, .5f}) {
      SkRuntimeShaderBuilder builder(programs().simplify);
      builder.child("image") = linear(simplified); builder.child("radiusMap") = radius;
      builder.uniform("radiusScale") = fraction * float(scale); builder.uniform("taps") = taps;
      simplified = render(target, input, builder.makeShader(), metrics);
      if (!simplified) return nullptr;
    }
  }
  return simplified;
}
// Steps 2-4: the coherent edge strength of the simplified image (rg: color and
// silhouette strength, b: dark-side axis angle).
sk_sp<SkImage> edge_strength(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& simplified, SceneDrawMetrics& metrics) {
  const auto& run = programs();
  const auto& settings = effect.ink_lines;
  const auto parameter = [&](std::string_view property, double base) {
    return effect_parameter(effect, property, base, bounds, scale);
  };
  const float pixel_scale = float(scale);
  const auto& input = simplified;
  // 2. Edge direction from the shared smoothed structure tensor.
  const auto guide = image_flow_guide(target, effect, bounds, scale, quality, simplified, metrics,
      "ink_lines.coherence", settings.coherence);
  const auto sigma = parameter("ink_lines.detail_size", settings.detail_size);
  const auto color_edges = parameter("ink_lines.color_edges", settings.color_edges);
  const auto coherence = parameter("ink_lines.coherence", settings.coherence);
  if (!guide || !sigma || !color_edges || !coherence) return nullptr;
  // 3. Edge step across the flow, then 4. integrated along it.
  SkRuntimeShaderBuilder edge(run.edge);
  edge.child("image") = linear(simplified); edge.child("guide") = linear(guide);
  edge.child("sigmaMap") = sigma; edge.child("colorMap") = color_edges; edge.uniform("pixelScale") = pixel_scale;
  const auto edges = render(target, input, edge.makeShader(), metrics);
  if (!edges) return nullptr;
  SkRuntimeShaderBuilder coherent(run.coherent);
  coherent.child("edges") = linear(edges); coherent.child("nearestEdges") = nearest(edges);
  coherent.child("guide") = linear(guide); coherent.child("lengthMap") = coherence;
  coherent.uniform("pixelScale") = pixel_scale;
  return render(target, input, coherent.makeShader(), metrics);
}
// A neighbouring frame's input, rasterized exactly like the current one.
sk_sp<SkImage> history_input(SkSurface& target, const core::EvaluatedTemporalSample& neighbour, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!neighbour.source.item) return nullptr;
  auto surface = target.makeSurface(working_surface_info(input->width(), input->height()));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  const auto& sample = neighbour.source;
  auto& canvas = *surface->getCanvas(); canvas.clear(SK_ColorTRANSPARENT);
  canvas.scale(float(scale), float(scale)); canvas.translate(float(-bounds.x), float(-bounds.y));
  canvas.concat(sk_matrix(sample.to_owner));
  // A source of another time is not part of this frame: never retain it in the playback cache.
  const PlaybackRenderSuspend other_time;
  if (!draw_live_effect_item(canvas, *sample.item, quality, metrics, true)) return nullptr;
  return surface->makeImageSnapshot();
}
} // namespace

namespace {
// Steps 1-8 for one frame: the strokes over the source, or alone.
sk_sp<SkShader> frame_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input, bool lines_only, SceneDrawMetrics& metrics) {
  const auto& run = programs();
  const auto& settings = effect.ink_lines;
  const auto parameter = [&](std::string_view property, double base) {
    return effect_parameter(effect, property, base, bounds, scale);
  };
  const float pixel_scale = float(scale);
  const auto simplified = simplify(target, effect, bounds, scale, quality, input, metrics);
  const auto threshold = parameter("ink_lines.threshold", settings.threshold);
  if (!simplified || !threshold) return nullptr;
  auto smooth = edge_strength(target, effect, bounds, scale, quality, simplified, metrics);
  if (!smooth) return nullptr;
  // 5. One-pixel centerline.
  SkRuntimeShaderBuilder centerline(run.centerline);
  centerline.child("coherent") = linear(smooth); centerline.child("nearestCoherent") = nearest(smooth);
  centerline.child("thresholdMap") = threshold;
  const auto centers = render(target, input, centerline.makeShader(), metrics);
  if (!centers) return nullptr;
  // 6. Linked strokes: hysteresis, minimum length, taper and weight.
  SkRuntimeShaderBuilder trace(run.trace);
  trace.child("centers") = nearest(centers); trace.child("angles") = nearest(smooth);
  trace.child("thresholdMap") = threshold;
  constexpr std::array<std::pair<const char*, std::string_view>, 4> stroke_maps{{
      {"minimumMap", "ink_lines.min_length"}, {"taperMap", "ink_lines.taper"},
      {"variationMap", "ink_lines.weight_variation"}, {"silhouetteMap", "ink_lines.silhouette"}}};
  for (const auto& [name, property] : stroke_maps) {
    const auto& spec = *std::ranges::find(core::kInkLinesParameters, property, &core::InkLinesParameter::property);
    auto child = parameter(property, settings.*spec.member);
    if (!child) return nullptr;
    trace.child(name) = std::move(child);
  }
  const double reach = std::max(support(effect, "ink_lines.min_length", settings.min_length),
      support(effect, "ink_lines.taper", settings.taper)) * scale;
  trace.uniform("pixelScale") = pixel_scale; trace.uniform("stepLength") = float(std::max(1.0, reach / 96));
  const auto weights = render(target, input, trace.makeShader(), metrics);
  if (!weights) return nullptr;
  // 7. Stroke seeds and jump flooding out to the widest stroke.
  const auto width = parameter("ink_lines.width", settings.width);
  if (!width) return nullptr;
  SkRuntimeShaderBuilder seed(run.seed);
  seed.child("centers") = nearest(centers); seed.child("angles") = nearest(smooth);
  seed.child("weights") = nearest(weights); seed.child("widthMap") = width; seed.uniform("pixelScale") = pixel_scale;
  const auto seeds = render(target, input, seed.makeShader(), metrics);
  if (!seeds) return nullptr;
  const double widest = core::ink_lines_reach(settings, support(effect, "ink_lines.width", settings.width)) * scale + 1;
  int first_jump = 1;
  while (first_jump * 2 <= std::min(widest, 512.0)) first_jump *= 2;
  // Seed the records, halve the jump down to one pixel, then a final unit pass
  // corrects the few pixels jump flooding assigns to a farther seed.
  std::vector<int> jumps{0};
  for (int jump = first_jump; jump >= 1; jump /= 2) jumps.push_back(jump);
  jumps.push_back(1);
  sk_sp<SkImage> flood;
  for (const int jump : jumps) {
    SkRuntimeShaderBuilder builder(run.flood);
    builder.child("seeds") = nearest(seeds);
    builder.child("flood") = flood ? nearest(flood) : SkShaders::Color(SK_ColorTRANSPARENT);
    builder.uniform("initial") = jump == 0 ? 1 : 0; builder.uniform("jump") = float(jump);
    flood = render(target, input, builder.makeShader(), metrics);
    if (!flood) return nullptr;
  }
  // 8. Draw the strokes over the source, or alone.
  const auto shadow = parameter("ink_lines.shadow_weight", settings.shadow_weight);
  const auto darken = parameter("ink_lines.darken", settings.darken);
  if (!shadow || !darken) return nullptr;
  SkRuntimeShaderBuilder ink(run.ink);
  ink.child("source") = nearest(input); ink.child("simplified") = linear(simplified);
  ink.child("flood") = nearest(flood); ink.child("seeds") = nearest(seeds); ink.child("angles") = nearest(smooth);
  ink.child("shadowMap") = shadow; ink.child("darkenMap") = darken;
  const auto color = working_color(settings.color);
  const std::array line{color.fR * color.fA, color.fG * color.fA, color.fB * color.fA, color.fA};
  ink.uniform("lineColor").set(line.data(), 4);
  ink.uniform("colorMode") = static_cast<int>(settings.color_source);
  ink.uniform("linesOnly") = lines_only ? 1 : 0;
  return ink.makeShader();
}
// The raster domain and placement of one captured frame. Frames match in the
// retained caches by this and by their complete evaluated input.
std::string domain_identity(core::Rect bounds, double scale, core::EvaluationQuality quality,
    const core::AffineTransform& to_owner) {
  std::ostringstream key; key << std::setprecision(17) << static_cast<int>(quality) << '/'
      << working_surface_bytes_per_pixel() << '/' << bounds.x << '/' << bounds.y << '/' << bounds.width << '/'
      << bounds.height << '/' << scale << '/' << to_owner.a << '/' << to_owner.b << '/' << to_owner.c << '/'
      << to_owner.d << '/' << to_owner.tx << '/' << to_owner.ty;
  return key.str();
}
// Every setting that changes the strokes of a frame. Field-driven settings are
// sampled at the current frame, so their strokes are never retained.
std::string strokes_identity(const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    core::EvaluationQuality quality, const core::AffineTransform& to_owner) {
  if (std::ranges::any_of(effect.parameter_maps, [](const auto& map) {
        return map.property != "ink_lines.temporal_stability"; })) return {};
  const auto& settings = effect.ink_lines;
  std::ostringstream key; key << std::setprecision(17) << "ink-lines/" << domain_identity(bounds, scale, quality, to_owner);
  for (const auto& field : core::kInkLinesParameters)
    if (field.property != "ink_lines.temporal_stability") key << '/' << settings.*field.member;
  const auto color = working_color(settings.color);
  key << '/' << static_cast<int>(settings.color_source) << '/' << color.fR << '/' << color.fG << '/' << color.fB << '/' << color.fA;
  return key.str();
}
struct WindowFrame final {
  const core::EvaluatedTemporalSample* sample{};
  sk_sp<SkImage> input, strokes;
};
// Temporal Stability (see consensus_source).
sk_sp<SkShader> temporal_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  const auto& run = programs();
  std::array<WindowFrame, 2 * kTemporalReach + 1> frames; // indexed by offset + reach
  for (const auto& sample : effect.temporal_samples) {
    const double offset = sample.frame - effect.temporal_frame;
    const auto k = std::lround(offset);
    if (!sample.source.item || std::abs(offset - double(k)) > 1e-6 || std::abs(k) > kTemporalReach) continue;
    frames[std::size_t(k + kTemporalReach)].sample = &sample;
  }
  // The current frame's own capture keeps its strokes reusable as a neighbour later.
  auto& current = frames[kTemporalReach];
  if (!current.sample) current.input = input;
  const auto frame_input = [&](WindowFrame& frame) {
    if (!frame.input) frame.input = history_input(target, *frame.sample, bounds, scale, quality, input, metrics);
    return frame.input;
  };
  const auto strokes = [&](WindowFrame& frame) {
    if (frame.strokes) return frame.strokes;
    const auto identity = frame.sample ? strokes_identity(effect, bounds, scale, quality, frame.sample->source.to_owner) : std::string{};
    if (const auto hit = find_temporal_rasters(*target.getCanvas(), identity, frame.sample ? frame.sample->source.item : nullptr))
      return frame.strokes = hit->front();
    const auto source = frame.sample ? frame_input(frame) : frame.input;
    if (!source) return frame.strokes;
    frame.strokes = render(target, input, frame_shader(target, effect, bounds, scale, quality, source, true, metrics), metrics);
    if (frame.strokes && !identity.empty())
      store_temporal_rasters(*target.getCanvas(), identity, frame.sample->source.item, {frame.strokes});
    return frame.strokes;
  };
  if (!strokes(current)) return nullptr;
  // Adjacent pairs, earlier first so the estimate never depends on the order of use.
  FlowSettings flow_settings; flow_settings.max_width = 512;
  const auto pair_flow = [&](std::size_t earlier) -> std::optional<FlowField> {
    auto& a = frames[earlier]; auto& b = frames[earlier + 1];
    if (!(a.sample || a.input) || !(b.sample || b.input)) return {};
    std::string identity;
    if (a.sample && b.sample) {
      identity = "ink-lines-flow/" + domain_identity(bounds, scale, quality, a.sample->source.to_owner) + '/' +
          domain_identity(bounds, scale, quality, b.sample->source.to_owner);
      if (auto found = find_evaluated_flow(*target.getCanvas(), identity, a.sample->source.item, b.sample->source.item, flow_settings, metrics))
        return found;
    }
    const auto ia = a.sample ? frame_input(a) : a.input, ib = b.sample ? frame_input(b) : b.input;
    if (!ia || !ib) return {};
    if (identity.empty()) return dis_flow_estimator().estimate(*target.getCanvas(), ia, ib, flow_settings, metrics);
    return cached_evaluated_flow(*target.getCanvas(), identity, a.sample->source.item, b.sample->source.item, ia, ib, flow_settings, metrics);
  };
  const auto stability = effect_parameter(effect, "ink_lines.temporal_stability", effect.ink_lines.temporal_stability, bounds, scale);
  auto cut_surface = target.makeSurface(working_surface_info(2 * kTemporalReach, 1));
  if (!stability || !cut_surface) return nullptr;
  ++metrics.effect_surface_allocations;
  cut_surface->getCanvas()->clear(SK_ColorTRANSPARENT);
  SkRuntimeShaderBuilder builder(run.consensus);
  builder.child("strokes0") = nearest(current.strokes); builder.child("stabilityMap") = stability;
  float flow_scale = 1;
  for (const char side : {'L', 'R'}) {
    bool chained = true;
    for (int step = 1; step <= kTemporalReach; ++step) {
      const auto name = std::string(1, side) + std::to_string(step);
      const auto index = std::size_t(kTemporalReach + (side == 'L' ? -step : step));
      auto& frame = frames[index];
      std::optional<FlowField> flow;
      sk_sp<SkImage> neighbour;
      if (chained && frame.sample) {
        flow = pair_flow(side == 'L' ? index : index - 1);
        neighbour = flow ? strokes(frame) : nullptr;
      }
      chained = chained && flow && neighbour;
      builder.uniform("has" + name) = chained ? 1 : 0;
      builder.child("strokes" + name) = chained ? linear(neighbour) : SkShaders::Color(SK_ColorTRANSPARENT);
      builder.child("flow" + name) = chained ? linear(flow->flow) : SkShaders::Color(SK_ColorTRANSPARENT);
      if (!chained) continue;
      flow_scale = flow->scale;
      // Each pair's 1x1 residual lands in one cell: no CPU readback decides a cut.
      SkPaint copy; copy.setBlendMode(SkBlendMode::kSrc);
      const int cell = (side == 'L' ? 0 : kTemporalReach) + step - 1;
      cut_surface->getCanvas()->drawImageRect(flow->residual, SkRect::MakeXYWH(float(cell), 0, 1, 1),
          SkSamplingOptions(SkFilterMode::kNearest), &copy);
      ++metrics.draw_calls;
    }
  }
  builder.child("cuts") = nearest(cut_surface->makeImageSnapshot());
  builder.uniform("flowScale") = flow_scale;
  builder.uniform("extent") = SkV2{float(input->width()), float(input->height())};
  builder.uniform("reach") = float(kTemporalReach);
  const auto agreed = render(target, input, builder.makeShader(), metrics);
  if (!agreed) return nullptr;
  if (effect.ink_lines.lines_only) return nearest(agreed);
  return SkShaders::Blend(SkBlendMode::kSrcOver, nearest(input), nearest(agreed));
}
} // namespace

sk_sp<SkShader> ink_lines_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!input || !programs().valid()) return nullptr;
  const auto& settings = effect.ink_lines;
  // A still image, or Temporal Stability off, draws exactly one frame.
  const bool temporal = support(effect, "ink_lines.temporal_stability", settings.temporal_stability) > 0 &&
      std::ranges::any_of(effect.temporal_samples, [&](const auto& sample) { return sample.frame != effect.temporal_frame; });
  return temporal ? temporal_shader(target, effect, bounds, scale, quality, input, metrics)
                  : frame_shader(target, effect, bounds, scale, quality, input, settings.lines_only, metrics);
}
} // namespace vecto::renderer::detail
