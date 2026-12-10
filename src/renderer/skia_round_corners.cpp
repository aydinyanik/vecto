#include "skia_round_corners.hpp"
#include "skia_bevel_distance.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_scene_draw.hpp"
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
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>

// Round Corners works on a padded "work" raster. Each rounding operation:
//   1. floods the edge of its set (the shape for Convex, the background for
//      Concave) to get the depth of every inside texel;
//   2. marks the deep set (depth >= radius) with antialiased coverage, and with
//      Keep Thin Parts also the ridge texels of parts thinner than the radius;
//   3. floods both sets. A texel is covered when it lies within the radius of the
//      deep set or within the inscribed disc of a ridge texel.
// Convex is an opening of the shape; Concave is an opening of the background,
// which closes the shape. The final pass keeps the input's own antialiased alpha
// where the shape is unchanged and takes colors from the nearest covered input.
namespace vecto::renderer::detail {
namespace {
// seedPos decodes the shared edge flood. Ridge seeds store their exact texel
// index in four exactly representable F16 parts; alpha >= .5 marks a seed.
constexpr std::string_view kSeedSource = R"(
  float2 seedPos(float4 s) { return (s.rg * 512 + float2(s.b, (s.a - .5) * 2)) * 8; }
  float2 ridgeTexel(float4 t) {
    return float2(floor(t.r * 256 + .5) * 64 + floor(t.g * 64 + .5),
                  floor(t.b * 256 + .5) * 64 + floor((t.a - .5) * 128 + .5)) + .5;
  }
)";
// Alpha relative to the local peak, so semi-transparent fills keep their outline.
// The peak looks two steps out, so the faint antialiased tip of a sharp point
// is measured against the solid body behind it rather than against itself.
constexpr std::string_view kCoverageSource = R"(
  uniform shader image;
  float alphaAt(float2 f) { return float(image.eval(f).a); }
  float coverageAt(float2 f, float step) {
    float a = alphaAt(f), peak = a;
    for (int ring = 1; ring <= 2; ++ring)
      for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) peak = max(peak, alphaAt(f + float2(x, y) * (step * float(ring))));
    return clamp(a / max(peak, .1), 0, 1);
  }
)";
constexpr std::string_view kMaskSource = R"(
  uniform float2 margin; uniform float invScale;
  half4 main(float2 p) {
    float m = coverageAt(p * invScale - margin, 2 * max(invScale, 1));
    return half4(clamp((m - .5) * 2 + .5, 0, 1));
  }
)";
// thin == 0 marks the deep set; thin == 1 marks the ridge texels of parts
// thinner than the radius. A ridge texel has the opposite edge about one depth
// beyond it (a stroke, unlike a body corner), and the part does not narrow
// along the ridge from converging sides (a spike or a wedge-shaped valley),
// though it may end or curve. Narrowing compares cross-section half-widths, so
// a tightly curved stroke is not mistaken for a spike. `thinnest` is the
// smallest kept depth relative to the radius: valleys fill gaps narrower than
// half the radius, so a dead-end sliver at a valley's tip cannot remain.
constexpr std::string_view kSetSource = R"(
  uniform shader seeds; uniform shader mask; uniform shader smoothMask; uniform shader radius;
  uniform float2 margin; uniform float invScale; uniform int thin; uniform float thinnest;
  // Exact depth at any point inside the set; zero outside.
  float depthAt(float2 q) {
    if (mask.eval(q).a < .5) return 0;
    float4 s = seeds.eval(q);
    return s.a > 0 ? length(seedPos(s) - q) : 1e9;
  }
  // The width of the part through q along `across`, measured to both walls.
  float widthAt(float2 q, float2 across, float reach) {
    if (smoothMask.eval(q).a < .5) return 0;
    float total = 0;
    for (int side = -1; side <= 1; side += 2) {
      float2 direction = across * float(side);
      if (smoothMask.eval(q + direction * reach).a >= .5) return 1e9;
      float low = 0, high = reach;
      for (int i = 0; i < 10; ++i) {
        float middle = (low + high) * .5;
        if (smoothMask.eval(q + direction * middle).a >= .5) low = middle;
        else high = middle;
      }
      total += (low + high) * .5;
    }
    return total;
  }
  half4 main(float2 p) {
    if (mask.eval(p).a < .5) return half4(0);
    float4 s = seeds.eval(p);
    float d = s.a > 0 ? length(seedPos(s) - p) : 1e9;
    float r = max(float(radius.eval(p * invScale - margin).r), .75);
    if (thin == 0) return half4(clamp(d - r + .5, 0, 1));
    if (d >= r + .5 || d < max(.75, r * thinnest)) return half4(0);
    float2 n = normalize(p - seedPos(s));
    if (depthAt(p + n * (d + 1.25)) > .75) return half4(0);
    // Sides converging faster than about 11 degrees make a spike, not a stroke.
    // Widths are measured along one fixed direction, so a curved stroke only
    // widens; a probe past the part's end is measured just inside that end.
    float reach = 4 * d + 4;
    float width = widthAt(p, n, reach);
    float2 u = float2(-n.y, n.x);
    for (int step = 1; step <= 3; ++step)
      for (int side = -1; side <= 1; side += 2) {
        float t = 1.5 * float(step);
        float2 along = u * float(side);
        if (smoothMask.eval(p + along * t).a < .5) {
          float low = 0, high = t;
          for (int i = 0; i < 8; ++i) {
            float middle = (low + high) * .5;
            if (smoothMask.eval(p + along * middle).a >= .5) low = middle;
            else high = middle;
          }
          t = max(low - .5, 0);
        }
        if (widthAt(p + along * t, n, reach) < width - max(.2 * t, .6)) return half4(0);
      }
    return half4(1);
  }
)";
// The signed cost of one operation at a work position: negative inside the
// rounded set. `@` is replaced by the operation prefix.
constexpr std::string_view kCostSource = R"(
  uniform shader @deepSeeds; uniform shader @deepMask; uniform shader @thinSeeds;
  uniform shader @edgeSeeds; uniform shader @radius; uniform int @thin;
  float @cost(float2 p) {
    float cost = 1e9;
    bool inside = @deepMask.eval(p).a >= .5;
    float4 s = @deepSeeds.eval(p);
    if (s.a > 0) {
      float2 e = seedPos(s);
      float d = length(e - p);
      float r = max(float(@radius.eval(e * invScale - margin).r), .75);
      cost = (inside ? -d : d) - r;
    } else if (inside) {
      cost = -1e9;
    }
    if (@thin != 0) {
      float4 t = @thinSeeds.eval(p);
      if (t.a >= .25) {
        // The ridge texel whose inscribed disc reaches furthest past p.
        float2 e = ridgeTexel(t);
        float4 q = @edgeSeeds.eval(e);
        float rho = q.a > 0 ? length(seedPos(q) - e) : 0;
        cost = min(cost, length(p - e) - rho);
      }
    }
    return cost;
  }
)";
// Ridge texels seed a power-distance flood: each texel keeps the ridge texel
// minimizing |p - e| - depth(e), so a wide disc wins over a nearer narrow one.
// A lone ridge texel is classification noise (a ridge is a line), so it seeds nothing.
constexpr std::string_view kRidgeSeedSource = R"(
  uniform shader ridges;
  half4 main(float2 p) {
    if (ridges.eval(p).a < .5) return half4(0);
    float neighbors = 0;
    for (int y = -1; y <= 1; ++y)
      for (int x = -1; x <= 1; ++x) neighbors += float(ridges.eval(p + float2(x, y)).a);
    if (neighbors < 1.5) return half4(0);
    float2 texel = floor(p), high = floor(texel / 64), low = texel - high * 64;
    return half4(high.x / 256, low.x / 64, high.y / 256, .5 + low.y / 128);
  }
)";
constexpr std::string_view kRidgeFloodSource = R"(
  uniform shader state; uniform shader edgeSeeds; uniform float jump; uniform float2 extent;
  float costOf(float2 p, float4 t) {
    if (t.a < .25) return 1e9;
    float2 e = ridgeTexel(t);
    float4 q = edgeSeeds.eval(e);
    return length(p - e) - (q.a > 0 ? length(seedPos(q) - e) : 0);
  }
  half4 main(float2 p) {
    float4 best = state.eval(p);
    float cost = costOf(p, best);
    for (int y = -1; y <= 1; ++y)
      for (int x = -1; x <= 1; ++x) {
        float2 q = p + float2(x, y) * jump;
        if (q.x < 0 || q.y < 0 || q.x >= extent.x || q.y >= extent.y) continue;
        float4 candidate = state.eval(q);
        float c = costOf(p, candidate);
        if (c < cost) {
          cost = c;
          best = candidate;
        }
      }
    return half4(best);
  }
)";
// The background left after Convex (or of the input shape alone).
constexpr std::string_view kComplementSource = R"(
  uniform shader mask; uniform int rounded;
  half4 main(float2 p) {
    float covered = float(mask.eval(p).a);
    if (rounded != 0) covered = min(covered, clamp(.5 - a_cost(p), 0, 1));
    return half4(1 - covered);
  }
)";
constexpr std::string_view kFinalSource = R"(
  uniform shader colorSeeds;
  uniform float workScale; uniform int convex; uniform int concave;
  half4 main(float2 p) {
    float2 w = (p + margin) * workScale;
    float4 src = image.eval(p);
    float m = coverageAt(p, 2);
    float covered = m;
    if (convex != 0) covered = min(covered, clamp(.5 - a_cost(w) * invScale, 0, 1));
    if (concave != 0) covered = max(covered, 1 - clamp(.5 - b_cost(w) * invScale, 0, 1));
    if (covered <= 0) return half4(0);
    float3 color = src.a > 0 ? src.rgb / src.a : float3(0);
    float plateau = src.a / max(m, 1e-4);
    if (m < .5) {
      // Outside the input: continue past its nearest edge into the covered color.
      float4 s = colorSeeds.eval(w);
      if (s.a > 0) {
        float2 edge = seedPos(s) * invScale - margin;
        float2 toward = edge - p;
        float2 f = edge + (length(toward) > 1e-4 ? normalize(toward) : float2(0)) * 1.5;
        float4 c = image.eval(f);
        if (c.a > 1e-4) {
          color = c.rgb / c.a;
          plateau = c.a / max(coverageAt(f, 2), .5);
        }
      }
    }
    plateau = clamp(plateau, 0, 1);
    return half4(half3(color * plateau * covered), half(plateau * covered));
  }
)";
std::string with_prefix(std::string_view source, std::string_view prefix) {
  std::string result;
  for (const char c : source) {
    if (c == '@') result += prefix;
    else result += c;
  }
  return result;
}
sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Round Corners: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}
sk_sp<SkShader> data(const sk_sp<SkImage>& image) {
  return image ? image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{}) : nullptr;
}
bool mapped(const core::EvaluatedEffect& effect, std::string_view property) {
  return std::ranges::any_of(effect.parameter_maps, [property](const auto& map) { return map.property == property; });
}
double support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  for (const auto& map : effect.parameter_maps)
    if (map.property == property) return std::max(map.support, 0.0);
  return std::max(base, 0.0);
}
// The work raster: the stage padded by `margin` stage pixels, at `scale` work
// pixels per stage pixel.
struct Work final {
  SkSurface* target{};
  int width{}, height{};
  float margin{}, scale{1};
  SceneDrawMetrics* metrics{};
  sk_sp<SkSurface> surface() const {
    auto result = target->makeSurface(working_info(width, height));
    if (!result) return nullptr;
    ++metrics->effect_surface_allocations;
    metrics->largest_effect_surface_bytes =
        std::max(metrics->largest_effect_surface_bytes, std::size_t(width) * std::size_t(height) * 8);
    return result;
  }
  void fill(SkSurface& destination, const sk_sp<SkShader>& shader) const {
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    paint.setShader(shader);
    destination.getCanvas()->drawPaint(paint);
    ++metrics->draw_calls;
  }
  sk_sp<SkImage> draw(const sk_sp<SkShader>& shader) const {
    if (!shader) return nullptr;
    auto destination = surface();
    if (!destination) return nullptr;
    fill(*destination, shader);
    return destination->makeImageSnapshot();
  }
  // Power-distance flood of the ridge texels in `ridges`, bounded to `range`.
  sk_sp<SkImage> ridge_flood(const sk_sp<SkImage>& ridges, const sk_sp<SkImage>& edge_seeds, double range) const;
  sk_sp<SkImage> flood(const sk_sp<SkImage>& mask, double range) const {
    if (!mask) return nullptr;
    return bevel_distance_image(*target, mask, false, *metrics, double(width) * height + 1, range).image;
  }
};
sk_sp<SkImage> Work::ridge_flood(const sk_sp<SkImage>& ridges, const sk_sp<SkImage>& edge_seeds,
    double range) const {
  static const auto seed_runtime = compile(std::string(kSeedSource) + std::string(kRidgeSeedSource));
  static const auto flood_runtime = compile(std::string(kSeedSource) + std::string(kRidgeFloodSource));
  if (!seed_runtime || !flood_runtime || !ridges || !edge_seeds) return nullptr;
  auto first = surface(), second = surface();
  if (!first || !second) return nullptr;
  SkRuntimeShaderBuilder seed(seed_runtime);
  seed.child("ridges") = data(ridges);
  fill(*first, seed.makeShader());
  int jump = 1;
  while (jump < range + 2) jump *= 2;
  for (; jump >= 1; jump /= 2) {
    SkRuntimeShaderBuilder flood(flood_runtime);
    flood.child("state") = data(first->makeImageSnapshot());
    flood.child("edgeSeeds") = data(edge_seeds);
    flood.uniform("jump") = float(jump);
    flood.uniform("extent") = SkV2{float(width), float(height)};
    fill(*second, flood.makeShader());
    std::swap(first, second);
  }
  return first->makeImageSnapshot();
}
// One rounding operation over the set whose coverage is `mask` (work pixels).
struct Operation final {
  sk_sp<SkImage> mask, edge_seeds, deep_mask, deep_seeds, thin_mask, thin_seeds;
  sk_sp<SkShader> radius;
  bool thin{};
  float thinnest{};  // Smallest kept thin depth as a fraction of the radius.
};
bool run(const Work& work, Operation& op, double radius_max) {
  static const auto set_runtime = compile(std::string(kSeedSource) + std::string(kSetSource));
  if (!set_runtime || !op.mask || !op.radius) return false;
  // Edge depth reaches far enough to color sharp valleys filled from their edges.
  op.edge_seeds = work.flood(op.mask, 8 * radius_max + 8);
  if (!op.edge_seeds) return false;
  const auto set = [&](int thin) {
    SkRuntimeShaderBuilder builder(set_runtime);
    builder.child("seeds") = data(op.edge_seeds);
    builder.child("mask") = data(op.mask);
    builder.child("smoothMask") = op.mask->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
        SkSamplingOptions(SkFilterMode::kLinear));
    builder.child("radius") = op.radius;
    builder.uniform("margin") = SkV2{work.margin, work.margin};
    builder.uniform("invScale") = 1 / work.scale;
    builder.uniform("thin") = thin;
    builder.uniform("thinnest") = op.thinnest;
    return work.draw(builder.makeShader());
  };
  op.deep_mask = set(0);
  op.deep_seeds = work.flood(op.deep_mask, radius_max + 2);
  if (!op.deep_seeds) return false;
  if (op.thin) {
    op.thin_mask = set(1);
    op.thin_seeds = work.ridge_flood(op.thin_mask, op.edge_seeds, radius_max + 2);
    if (!op.thin_seeds) return false;
  }
  return true;
}
void bind(SkRuntimeShaderBuilder& builder, std::string_view prefix, const Operation* op) {
  const auto empty = SkShaders::Color(SK_ColorTRANSPARENT);
  const auto child = [&](std::string_view name, const sk_sp<SkImage>& image) {
    builder.child(std::string(prefix) + std::string(name)) = op && image ? data(image) : empty;
  };
  child("deepSeeds", op ? op->deep_seeds : nullptr);
  child("deepMask", op ? op->deep_mask : nullptr);
  child("thinSeeds", op ? op->thin_seeds : nullptr);
  child("edgeSeeds", op ? op->edge_seeds : nullptr);
  builder.child(std::string(prefix) + "radius") = op && op->radius ? op->radius : empty;
  builder.uniform(std::string(prefix) + "thin") = op && op->thin ? 1 : 0;
}
double pixel_budget(core::EvaluationQuality quality) noexcept {
  switch (quality) {
    case core::EvaluationQuality::interactive: return 4.0 * 1024 * 1024;
    case core::EvaluationQuality::preview: return 8.0 * 1024 * 1024;
    case core::EvaluationQuality::final: break;
  }
  return 16.0 * 1024 * 1024;
}
} // namespace

sk_sp<SkShader> round_corners_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  if (!input) return nullptr;
  const auto& settings = effect.round_corners;
  constexpr std::string_view convex_id = "round_corners.convex_radius";
  constexpr std::string_view concave_id = "round_corners.concave_radius";
  const double convex_max = support(effect, convex_id, settings.convex_radius) * scale;
  const double concave_max = support(effect, concave_id, settings.concave_radius) * scale;
  const bool convex = convex_max > .05 && (settings.convex_radius > 0 || mapped(effect, convex_id));
  const bool concave = concave_max > .05 && (settings.concave_radius > 0 || mapped(effect, concave_id));
  const auto passthrough = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
  if (!convex && !concave) return passthrough;

  // A Concave pass treats everything outside the raster as background, which is
  // only true at least two radii away from the shape.
  const double margin = std::min(concave ? 2 * concave_max + 4 : 4.0, 1.0e5);
  const double padded_width = input->width() + 2 * std::ceil(margin);
  const double padded_height = input->height() + 2 * std::ceil(margin);
  const double work_scale = std::min(1.0, std::sqrt(pixel_budget(quality) / (padded_width * padded_height)));
  Work work{&target, std::max(1, int(std::ceil(padded_width * work_scale))),
      std::max(1, int(std::ceil(padded_height * work_scale))), float(std::ceil(margin)), float(work_scale), &metrics};

  static const auto mask_runtime = compile(std::string(kCoverageSource) + std::string(kMaskSource));
  static const auto complement_runtime = compile(std::string(kSeedSource) + "uniform float2 margin; uniform float invScale;" +
      with_prefix(kCostSource, "a_") + std::string(kComplementSource));
  static const auto final_runtime = compile(std::string(kSeedSource) + std::string(kCoverageSource) +
      "uniform float2 margin; uniform float invScale;" + with_prefix(kCostSource, "a_") +
      with_prefix(kCostSource, "b_") + std::string(kFinalSource));
  if (!mask_runtime || !complement_runtime || !final_runtime) return nullptr;
  const auto image = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));

  SkRuntimeShaderBuilder mask_builder(mask_runtime);
  mask_builder.child("image") = image;
  mask_builder.uniform("margin") = SkV2{work.margin, work.margin};
  mask_builder.uniform("invScale") = 1 / work.scale;
  const auto shape = work.draw(mask_builder.makeShader());
  if (!shape) return nullptr;

  Operation tips, valleys;
  if (convex) {
    tips.mask = shape;
    tips.thin = settings.keep_thin_parts;
    tips.radius = effect_parameter(effect, convex_id, settings.convex_radius, bounds, scale, scale * work_scale);
    if (!run(work, tips, convex_max * work_scale)) return nullptr;
  }
  if (concave) {
    SkRuntimeShaderBuilder builder(complement_runtime);
    bind(builder, "a_", convex ? &tips : nullptr);
    builder.child("mask") = data(shape);
    builder.uniform("rounded") = convex ? 1 : 0;
    builder.uniform("margin") = SkV2{work.margin, work.margin};
    builder.uniform("invScale") = 1 / work.scale;
    valleys.mask = work.draw(builder.makeShader());
    valleys.thin = settings.keep_thin_parts;
    valleys.thinnest = .25f;
    valleys.radius = effect_parameter(effect, concave_id, settings.concave_radius, bounds, scale, scale * work_scale);
    if (!run(work, valleys, concave_max * work_scale)) return nullptr;
  }

  SkRuntimeShaderBuilder builder(final_runtime);
  builder.child("image") = image;
  bind(builder, "a_", convex ? &tips : nullptr);
  bind(builder, "b_", concave ? &valleys : nullptr);
  builder.child("colorSeeds") = data(convex ? tips.edge_seeds : valleys.edge_seeds);
  builder.uniform("margin") = SkV2{work.margin, work.margin};
  builder.uniform("invScale") = 1 / work.scale;
  builder.uniform("workScale") = work.scale;
  builder.uniform("convex") = convex ? 1 : 0;
  builder.uniform("concave") = concave ? 1 : 0;
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
