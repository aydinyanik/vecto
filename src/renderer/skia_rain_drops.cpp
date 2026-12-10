#include "skia_rain_drops.hpp"

#include "skia_effect_parameter.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"

#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkM44.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkMesh.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <vector>

namespace vecto::renderer::detail {
namespace {
// One field for all water. Each body adds a Gaussian to an untagged float surface:
//   weight * exp((radius^2 - r^2) / (2 * radius * softness))
// which is 1 on its circle, falls as exp(-distance / softness) just outside it, and has
// no cone at its center. The logarithm of the sum is an exponential smooth union of
// every body, independent of draw order, so bodies join with true fillets. Being a sum
// of smooth functions it has no creases at all, wherever and however bodies overlap.
// That is also what makes a trail one surface with its drop: Gaussians along a path
// add up to a Gaussian ridge, so a chain of bodies whose weight is spacing over
// (sqrt(2 pi) * sigma), with sigma^2 = radius * softness, has exactly the cross section
// of one body, ends in a round tip, and leaves no joints or segments to see.
//   r = sum / 64, g = gentle * height / 64, b = gentle / 64
// Height blends through `gentle`, a far softer, size-weighted version of the same
// falloff. With the sharp weights the height would switch abruptly at each circle's
// edge, and tiny beads would punch dark specks into the bodies they sit on.
// Alpha stays zero, so SrcOver is pure fixed-function addition. kPlus would clamp,
// which Ganesh does on float targets through one destination copy per draw: quads
// overlapping within a mesh would then read stale water and erase each other.
constexpr float kFadeDistance = 5.F;
constexpr float kTightestSoftness = .11F;
constexpr float kLoosestSoftness = .5F;
// Smaller water than this, in device pixels, is enlarged and lowered to stay stable.
constexpr float kSmallestDeviceRadius = .6F;
constexpr float kInvisibleDeviceRadius = .12F;
constexpr float kIrregularRadiusShare = .34F;
constexpr float kIrregularLimit = 4.F;
constexpr float kWobbleStrength = 1.6F;
constexpr float kRootTwoPi = 2.5066F;

#define VECTO_RAIN_WEIGHT_SKSL R"(
  float rainFade(float distance) {
    // Only the far tail fades, to end at the quad; nearer it must not weaken the union.
    float fade = clamp((5.0 - distance) / 2.5, 0.0, 1.0);
    return fade * fade * (3.0 - 2.0 * fade);
  })"

constexpr const char* kDropVertex = R"(
  Varyings main(const in Attributes a) {
    Varyings v;
    v.position = a.xy;
    v.world = a.xy;
    v.local = a.local;
    v.shape = a.shape;
    v.phase = a.phase;
    v.weight = a.weight;
    return v;
  })";

constexpr const char* kDropFragment = VECTO_RAIN_WEIGHT_SKSL R"(
  uniform float lookPass;
  float rainHash(float2 p) {
    float3 q = fract(float3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
  }
  float rainValueNoise(float2 p) {
    float2 cell = floor(p);
    float2 f = p - cell;
    f = f * f * (3.0 - 2.0 * f);
    float a = rainHash(cell);
    float b = rainHash(cell + float2(1, 0));
    float c = rainHash(cell + float2(0, 1));
    float d = rainHash(cell + float2(1, 1));
    return a + (b - a) * f.x + (c - a) * f.y + (a - b - c + d) * f.x * f.y;
  }
  float2 main(const in Varyings v, out half4 color) {
    float softness = v.shape.x;
    float height = v.shape.y;
    float wobble = v.shape.z;
    float roundness = v.shape.w;
    float radius = v.phase.z;
    float irregularity = v.phase.w;
    // The body's own squared radius: an exact ellipse while it rings, smooth at its center.
    float squared = dot(v.local, v.local);
    if (wobble != 0.0) {
      float along = dot(v.local, v.phase.xy);
      squared += 1.6 * wobble * (squared - 2.0 * along * along);
    }
    float scaled = (squared - 1.0) / (2.0 * softness);
    if (irregularity > 0.0) {
      // The contact line snags on the glass: the outline follows a pattern fixed to
      // the pane, so it changes as a drop travels without ever turning.
      float rough = rainValueNoise(v.world / 23.0) * 0.65 + rainValueNoise(v.world / 8.0) * 0.35 - 0.5;
      scaled += irregularity * min(0.34, 4.0 / radius) * rough * 2.0 / softness;
    }
    float fade = rainFade(scaled) * v.weight / 64.0;
    if (lookPass > 0.5) {
      float weight = exp(-scaled) * fade;
      color = half4(half(weight * softness), half(weight * roundness), 0.0, 0.0);
    } else {
      float gentle = exp(-scaled / 3.0) * fade * radius;
      color = half4(half(exp(-scaled) * fade), half(gentle * height), half(gentle), 0.0);
    }
    return v.position;
  })";

// The glass lookup, shared so the height and Fog Blur see one set of track edges.
#define VECTO_RAIN_GLASS_SKSL R"(
  float rainHash(float2 p) {
    float3 q = fract(float3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
  }
  float rainNoise(float2 p) {
    float2 cell = floor(p);
    float2 f = p - cell;
    f = f * f * (3.0 - 2.0 * f);
    float a = rainHash(cell);
    float b = rainHash(cell + float2(1, 0));
    float c = rainHash(cell + float2(0, 1));
    float d = rainHash(cell + float2(1, 1));
    return a + (b - a) * f.x + (c - a) * f.y + (a - b - c + d) * f.x * f.y;
  }
  // The contact line wanders, so track edges are never clean.
  float2 rainGlassPoint(float2 world, float2 origin, float cell) {
    float2 wander = float2(rainNoise(world / 29.0), rainNoise(world / 29.0 + 19.0)) +
        float2(rainNoise(world / 9.0 + 7.0), rainNoise(world / 9.0 + 53.0)) * 0.4 - 0.7;
    return (world + wander * 7.0 - origin) / cell;
  })"

// Fog Blur: the sharp artwork where tracks are wiped, the blurred artwork where it is fogged.
constexpr const char* kFrostedBackdrop = VECTO_RAIN_GLASS_SKSL R"(
  uniform shader sharp;
  uniform shader blurred;
  uniform shader glass;
  uniform shader condensationField;
  uniform shader fogBlurField;
  uniform float rasterScale;
  uniform float2 stageOrigin;
  uniform float2 glassOrigin;
  uniform float glassCell;
  uniform float fogBlur;
  half4 main(float2 p) {
    float2 world = p / rasterScale + stageOrigin;
    float fog = float(glass.eval(rainGlassPoint(world, glassOrigin, glassCell)).r);
    fog *= clamp(float(condensationField.eval(p).r), 0.0, 1.0);
    fog *= clamp(float(fogBlurField.eval(p).r) / fogBlur, 0.0, 1.0);
    return half4(mix(float4(sharp.eval(p)), float4(blurred.eval(p)), fog));
  })";

constexpr const char* kResolve = VECTO_RAIN_GLASS_SKSL R"(
  uniform shader water;
  uniform shader lookField;
  uniform shader coverage;
  uniform shader glass;
  uniform shader condensationField;
  uniform shader condensationSizeField;
  uniform float fixedFraction;
  uniform float fixedRoundness;
  uniform float rasterScale;
  uniform float2 stageOrigin;
  uniform float2 glassOrigin;
  uniform float glassCell;
  uniform float hasGlass;
  uniform float filmHeight;
  uniform float flatRadius;
  uniform float beadCell;

  // Fog: fine droplets fixed to the pane. Each has its own nucleation point, so where
  // a track was wiped they come back few and tiny, then grow until the fog closes.
  float fogDroplets(float2 world, float cell, float grown, float size, float seed) {
    float2 q = world / cell;
    q += (float2(rainNoise(world / (cell * 1.7)), rainNoise(world / (cell * 1.7) + 41.0)) - 0.5) * 0.45;
    float2 base = floor(q);
    float best = 0.0;
    for (int y = -1; y <= 1; ++y) {
      for (int x = -1; x <= 1; ++x) {
        float2 id = base + float2(float(x), float(y)) + seed;
        float nucleation = rainHash(id + 3.7);
        // Not every site holds a droplet, which leaves clear gaps between them.
        if (nucleation > 0.8) continue;
        float growth = clamp((grown - nucleation) / 0.25, 0.0, 1.0);
        if (growth <= 0.0) continue;
        float2 center = id - seed + float2(rainHash(id), rainHash(id + 17.3));
        // Most droplets are tiny and a few are larger, as condensation really is.
        float spread = rainHash(id + 7.1);
        float radius = (0.14 + 0.36 * spread * spread) * sqrt(growth) * size;
        float reach = length(q - center) / radius;
        if (reach >= 1.0) continue;
        float tall = filmHeight * (1.0 - exp(-radius * cell / flatRadius));
        best = max(best, tall * (1.0 - reach * reach));
      }
    }
    return best;
  }

  half4 main(float2 p) {
    float4 sum = float4(water.eval(p));
    float weight = sum.r * 64.0;
    float value = 0.0;
    if (weight > 1.0) {
      float fraction = fixedFraction;
      float roundness = fixedRoundness;
      if (fixedFraction < 0.0) {
        float4 look = float4(lookField.eval(p));
        fraction = look.r * 64.0 / weight;
        roundness = look.g * 64.0 / weight;
      }
      float height = sum.g / max(sum.b, 0.000001);
      // 1 - (r / radius)^2 for a lone body. Where bodies pile up it would pass 1, so the
      // top eases over toward a plateau, without a kink that refraction would show.
      float depth = max(2.0 * log(weight) * fraction, 0.0);
      if (depth > 0.75) depth = 1.0 - 0.25 * exp((0.75 - depth) / 0.25);
      depth /= 0.908;
      // A cap with a real contact angle: the rim has a finite slope, so refraction
      // stays a soft lens without a dark ring around a slit, or jagged thin edges.
      float exponent = mix(1.0, 0.5, roundness);
      float rim = pow(0.02, exponent);
      value = height * (pow(depth + 0.02, exponent) - rim) / (pow(1.02, exponent) - rim);
    }
    if (hasGlass > 0.5) {
      float2 world = p / rasterScale + stageOrigin;
      float4 state = float4(glass.eval(rainGlassPoint(world, glassOrigin, glassCell)));
      float film = state.g;
      if (film > 0.0) {
        // Old film pinches apart at its thin spots. The islands left behind stay at full
        // width and only lower near the end of Film Fade; they never shrink away.
        float pinch = 0.12 + 0.5 * smoothstep(0.03, 0.5, state.b);
        float thick = rainNoise(world / 17.0) * 0.7 + rainNoise(world / 6.0) * 0.3;
        float island = smoothstep(pinch - 0.2, pinch + 0.2, thick);
        // A wet track is very thin: it only just bends light, so it reads as clear glass.
        value = max(value, film * 0.05 * filmHeight * island * (1.0 - smoothstep(0.8, 1.0, state.b)));
      }
      float fog = state.r * clamp(float(condensationField.eval(p).r), 0.0, 1.0);
      if (fog > 0.0) {
        float size = float(condensationSizeField.eval(p).r) * 2.2 / beadCell;
        value = max(value, fogDroplets(world, beadCell, fog, size, 0.0));
        value = max(value, fogDroplets(world, beadCell * 0.52, fog, size, 91.0));
      }
    }
    float alpha = float(coverage.eval(p).a);
    return half4(half3(value * alpha), half(alpha));
  })";

struct DropVertex final {
  SkPoint position;
  SkPoint local;
  float shape[4];
  float phase[4];
  float weight;
};

sk_sp<SkMeshSpecification> drop_specification() {
  static const auto value = [] {
    using A = SkMeshSpecification::Attribute;
    using V = SkMeshSpecification::Varying;
    const A attributes[] = {
        {A::Type::kFloat2, offsetof(DropVertex, position), SkString("xy")},
        {A::Type::kFloat2, offsetof(DropVertex, local), SkString("local")},
        {A::Type::kFloat4, offsetof(DropVertex, shape), SkString("shape")},
        {A::Type::kFloat4, offsetof(DropVertex, phase), SkString("phase")},
        {A::Type::kFloat, offsetof(DropVertex, weight), SkString("weight")}};
    const V varyings[] = {
        {V::Type::kFloat2, SkString("world")},
        {V::Type::kFloat2, SkString("local")},
        {V::Type::kFloat4, SkString("shape")},
        {V::Type::kFloat4, SkString("phase")},
        {V::Type::kFloat, SkString("weight")}};
    auto result = SkMeshSpecification::Make(attributes, sizeof(DropVertex), varyings,
        SkString(kDropVertex), SkString(kDropFragment),
        SkColorSpace::MakeSRGB(), kPremul_SkAlphaType);
    if (!result.specification) {
      std::fprintf(stderr, "Rain Drops mesh specification: %s\n", result.error.c_str());
    }
    return result.specification;
  }();
  return value;
}

struct Bounds final {
  SkRect rect{1e30F, 1e30F, -1e30F, -1e30F};
  void add(SkPoint point) noexcept {
    rect.fLeft = std::min(rect.fLeft, point.fX);
    rect.fTop = std::min(rect.fTop, point.fY);
    rect.fRight = std::max(rect.fRight, point.fX);
    rect.fBottom = std::max(rect.fBottom, point.fY);
  }
};

bool draw_mesh(SkCanvas& canvas, const std::vector<DropVertex>& vertices, const SkRect& bounds, float look_pass) {
  if (vertices.empty()) return true;
  const auto specification = drop_specification();
  if (!specification) return false;
  auto buffer = SkMeshes::MakeVertexBuffer(vertices.data(), vertices.size() * sizeof(DropVertex));
  auto uniforms = SkData::MakeWithCopy(&look_pass, sizeof(look_pass));
  auto result = SkMesh::Make(specification, SkMesh::Mode::kTriangles, buffer, vertices.size(), 0,
      std::move(uniforms), {}, bounds);
  if (!result.mesh.isValid()) {
    std::fprintf(stderr, "Rain Drops mesh: %s\n", result.error.c_str());
    return false;
  }
  SkPaint paint;
  canvas.drawMesh(result.mesh, SkBlender::Mode(SkBlendMode::kDst), paint);
  return true;
}

[[nodiscard]] float softness_fraction(float neck) noexcept {
  return kTightestSoftness + (kLoosestSoftness - kTightestSoftness) * std::clamp(neck, 0.F, 1.F);
}

void add_drop(std::vector<DropVertex>& vertices, Bounds& bounds, const geometry::RainDropInstance& drop,
    double scale, const SkRect& visible) {
  float radius = drop.radius;
  float height = drop.height;
  const float device = float(scale) * radius;
  if (device < kInvisibleDeviceRadius) return;
  if (device < kSmallestDeviceRadius) {
    // Subpixel water keeps its volume: wider and proportionally lower.
    const float grow = kSmallestDeviceRadius / device;
    radius *= grow;
    height /= grow * grow;
  }
  const float softness = softness_fraction(drop.neck);
  const float rough = drop.irregularity * std::min(kIrregularRadiusShare, kIrregularLimit / radius);
  // Where the body's far tail reaches zero, in its own radii.
  const float local_extent = std::sqrt((1.F + 2.F * softness * kFadeDistance + 2.F * rough) /
      (1.F - kWobbleStrength * std::abs(drop.wobble)));
  const float extent = radius * local_extent;
  const SkRect box = SkRect::MakeLTRB(drop.x - extent, drop.y - extent, drop.x + extent, drop.y + extent);
  if (!SkRect::Intersects(box, visible)) return;
  const DropVertex base{{}, {},
      {softness, height, drop.wobble, drop.roundness},
      {drop.wobble_x, drop.wobble_y, radius, drop.irregularity},
      // A body in a chain weighs its share of the ridge, and never more than a lone drop.
      drop.spacing > 0.F ? std::min(1.F, drop.spacing / (kRootTwoPi * radius * std::sqrt(softness))) : 1.F};
  const auto corner = [&](float a, float b) {
    auto vertex = base;
    vertex.position = {drop.x + a * extent, drop.y + b * extent};
    vertex.local = {a * local_extent, b * local_extent};
    bounds.add(vertex.position);
    return vertex;
  };
  const auto a = corner(-1.F, -1.F);
  const auto b = corner(1.F, -1.F);
  const auto c = corner(-1.F, 1.F);
  const auto d = corner(1.F, 1.F);
  vertices.insert(vertices.end(), {a, b, c, c, b, d});
}

} // namespace

sk_sp<SkShader> rain_drops_frosted_backdrop(SkSurface& target, const sk_sp<SkShader>& backdrop,
    const core::EvaluatedEffect& rain, core::Rect bounds, double scale, SceneDrawMetrics& metrics) {
  const auto* water = rain.rain_drops_water.frame.get();
  const auto fog_blur = float(rain.rain_drops.fog_blur);
  const bool driven = std::ranges::any_of(rain.parameter_maps, [](const auto& map) {
    return map.property == "rain_drops.fog_blur";
  });
  if (!backdrop || !water || !water->glass.pixels || water->glass.columns <= 0 || water->glass.rows <= 0 ||
      (fog_blur <= 0.F && !driven)) {
    return backdrop;
  }
  static const auto runtime = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(kFrostedBackdrop));
    if (!result.effect) std::fprintf(stderr, "Rain Drops Fog Blur: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  if (!runtime) return backdrop;

  // A real Gaussian over the artwork behind, at reduced resolution when the radius allows it.
  const float device_radius = std::max(fog_blur, .5F) * float(scale);
  const float reduction = device_radius > 24.F ? 4.F : device_radius > 8.F ? 2.F : 1.F;
  const int width = std::max(1, int(std::ceil(float(target.width()) / reduction)));
  const int height = std::max(1, int(std::ceil(float(target.height()) / reduction)));
  auto surface = target.makeSurface(working_surface_info(width, height));
  if (!surface) return backdrop;
  ++metrics.effect_surface_allocations;
  const float sigma = device_radius * .5F / reduction;
  auto* canvas = surface->getCanvas();
  canvas->clear(SK_ColorTRANSPARENT);
  canvas->scale(1.F / reduction, 1.F / reduction);
  SkPaint paint;
  paint.setShader(backdrop);
  paint.setImageFilter(SkImageFilters::Blur(sigma * reduction, sigma * reduction, SkTileMode::kClamp, nullptr));
  canvas->drawPaint(paint);
  ++metrics.draw_calls;
  const auto blurred = surface->makeImageSnapshot()->makeShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear), SkMatrix::Scale(reduction, reduction));

  const auto glass_info = SkImageInfo::Make(water->glass.columns, water->glass.rows,
      kRGBA_8888_SkColorType, kOpaque_SkAlphaType);
  auto glass = SkImages::RasterFromData(glass_info,
      SkData::MakeWithCopy(water->glass.pixels->data(), water->glass.pixels->size()),
      std::size_t(water->glass.columns) * 4);
  auto condensation = effect_parameter(rain, "rain_drops.condensation", rain.rain_drops.condensation, bounds, scale);
  auto field = effect_parameter(rain, "rain_drops.fog_blur", rain.rain_drops.fog_blur, bounds, scale);
  if (!glass || !condensation || !field || !blurred) return backdrop;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("sharp") = backdrop;
  builder.child("blurred") = blurred;
  builder.child("glass") = glass->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("condensationField") = condensation;
  builder.child("fogBlurField") = field;
  builder.uniform("rasterScale") = float(scale);
  builder.uniform("stageOrigin") = SkV2{float(bounds.x), float(bounds.y)};
  builder.uniform("glassOrigin") = SkV2{float(water->domain.x), float(water->domain.y)};
  builder.uniform("glassCell") = water->glass.cell;
  builder.uniform("fogBlur") = std::max(fog_blur, .001F);
  auto shader = builder.makeShader();
  return shader ? shader : backdrop;
}

bool draw_rain_drops_stage(SkSurface& surface, const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  static const auto resolve = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(kResolve));
    if (!result.effect) std::fprintf(stderr, "Rain Drops resolve: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  if (!resolve) return false;
  auto* canvas = surface.getCanvas();
  const int width = surface.width();
  const int height = surface.height();
  const auto info = SkImageInfo::Make(width, height, kRGBA_F16_SkColorType, kPremul_SkAlphaType);

  // Always 16-bit float, whatever the working precision: the sums need its range.
  auto accumulation = surface.makeSurface(info);
  if (!accumulation) return false;
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, std::size_t(width) * height * 8);
  accumulation->getCanvas()->clear(SK_ColorTRANSPARENT);

  std::vector<DropVertex> bodies;
  Bounds mesh_bounds;
  const auto* water = effect.rain_drops_water.frame.get();
  if (water) {
    const SkRect visible = SkRect::MakeXYWH(float(bounds.x), float(bounds.y), float(bounds.width), float(bounds.height));
    bodies.reserve((water->drops.size() + water->trail.size()) * 6);
    for (const auto& drop : water->drops) add_drop(bodies, mesh_bounds, drop, scale, visible);
    for (const auto& piece : water->trail) add_drop(bodies, mesh_bounds, piece, scale, visible);
  }
  const auto draw_pass = [&](SkCanvas& target, float look_pass) {
    target.save();
    target.scale(float(scale), float(scale));
    target.translate(float(-bounds.x), float(-bounds.y));
    const bool ok = draw_mesh(target, bodies, mesh_bounds.rect, look_pass);
    target.restore();
    ++metrics.draw_calls;
    return ok;
  };
  if (!draw_pass(*accumulation->getCanvas(), 0.F)) return false;

  // These only change how the field resolves, so uniform values need no second pass.
  float fixed[2]{softness_fraction(.5F), 0.F};
  sk_sp<SkShader> look_field = SkShaders::Color(SK_ColorTRANSPARENT);
  if (water && water->look_varies) {
    auto look = surface.makeSurface(info);
    if (!look) return false;
    ++metrics.effect_surface_allocations;
    look->getCanvas()->clear(SK_ColorTRANSPARENT);
    if (!draw_pass(*look->getCanvas(), 1.F)) return false;
    look_field = look->makeImageSnapshot()->makeShader(SkSamplingOptions(SkFilterMode::kNearest));
    fixed[0] = -1.F;
  } else if (water && !water->drops.empty()) {
    fixed[0] = softness_fraction(water->drops.front().neck);
    fixed[1] = water->drops.front().roundness;
  } else if (water && !water->trail.empty()) {
    fixed[0] = softness_fraction(water->trail.front().neck);
    fixed[1] = water->trail.front().roundness;
  }

  const auto snapshot = accumulation->makeImageSnapshot();
  sk_sp<SkShader> coverage = input
      ? input->makeShader(SkSamplingOptions(SkFilterMode::kNearest))
      : SkShaders::Color(SK_ColorWHITE);

  // The glass's memory of water, a small texture rebuilt for this frame.
  sk_sp<SkShader> glass = SkShaders::Color(SK_ColorTRANSPARENT);
  const bool has_glass = water && water->glass.pixels && water->glass.columns > 0 && water->glass.rows > 0;
  if (has_glass) {
    const auto glass_info = SkImageInfo::Make(water->glass.columns, water->glass.rows,
        kRGBA_8888_SkColorType, kOpaque_SkAlphaType);
    auto image = SkImages::RasterFromData(glass_info,
        SkData::MakeWithCopy(water->glass.pixels->data(), water->glass.pixels->size()),
        std::size_t(water->glass.columns) * 4);
    if (!image) return false;
    glass = image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
  }
  auto condensation = effect_parameter(effect, "rain_drops.condensation", effect.rain_drops.condensation, bounds, scale);
  auto condensation_size = effect_parameter(effect, "rain_drops.condensation_size", effect.rain_drops.condensation_size, bounds, scale);
  if (!condensation || !condensation_size) return false;

  // Droplets stay fixed to the pane, so their lattice uses the base size only.
  // A Field on Condensation Size scales them without moving them.
  SkRuntimeEffectBuilder builder(resolve);
  builder.child("water") = snapshot->makeShader(SkSamplingOptions(SkFilterMode::kNearest));
  builder.child("lookField") = look_field;
  builder.child("coverage") = coverage;
  builder.child("glass") = glass;
  builder.child("condensationField") = condensation;
  builder.child("condensationSizeField") = condensation_size;
  builder.uniform("fixedFraction") = fixed[0];
  builder.uniform("fixedRoundness") = fixed[1];
  builder.uniform("rasterScale") = float(scale);
  builder.uniform("stageOrigin") = SkV2{float(bounds.x), float(bounds.y)};
  builder.uniform("glassOrigin") = has_glass ? SkV2{float(water->domain.x), float(water->domain.y)} : SkV2{0.F, 0.F};
  builder.uniform("glassCell") = has_glass ? water->glass.cell : 1.F;
  builder.uniform("hasGlass") = has_glass ? 1.F : 0.F;
  builder.uniform("filmHeight") = float(effect.rain_drops.height);
  builder.uniform("flatRadius") = 110.F + (7.F - 110.F) * float(effect.rain_drops.flatten);
  builder.uniform("beadCell") = float(std::max(effect.rain_drops.condensation_size, .5)) * 2.2F;
  auto shader = builder.makeShader();
  if (!shader) return false;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(std::move(shader));
  canvas->drawPaint(paint);
  ++metrics.draw_calls;
  return true;
}
} // namespace vecto::renderer::detail
