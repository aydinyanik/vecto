#include "skia_procedural_texture.hpp"

#include "skia_adapter_conversions.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_scene_draw_internal.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace vecto::renderer::detail {
namespace {
#include "skia_color_adjustment_math.inc"

sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Procedural texture: %s\n", result.errorText.c_str());
  return result.effect;
}

// Frame coordinates always describe the whole incoming stage, including when the
// raster is a cropped viewport. Repeat/Mirror wrap that stage, never the viewport.
constexpr auto kFrame = R"(
  uniform float2 origin;
  uniform float2 frame;
  uniform int edge;
  float2 mapPoint(float2 p) {
    float2 q = (p - origin) / frame;
    if (edge == 2) q = fract(q);
    else if (edge == 3) q = 1 - abs(mod(q, 2) - 1);
    if (edge != 0) q = clamp(q * frame, float2(.5), max(float2(.5), frame - .5)) / frame;
    return origin + q * frame;
  }
  bool outside(float2 p) {
    return any(lessThan(p, origin)) || any(greaterThanEqual(p, origin + frame));
  }
)";

struct SlopeCacheKey final {
  std::uint32_t source{};
  std::uintptr_t backend{};
  int width{}, height{};
  core::Rect frame;
  core::RasterTransformEdge edge{};
  friend bool operator==(const SlopeCacheKey&, const SlopeCacheKey&) = default;
};

struct SlopeCacheEntry final {
  SlopeCacheKey key;
  sk_sp<SkImage> image;
  std::size_t bytes{};
};

struct SlopeCache final {
  std::vector<SlopeCacheEntry> entries;
  std::size_t bytes{};
};

void bind_frame(SkRuntimeEffectBuilder& builder, core::Rect frame, core::RasterTransformEdge edge) {
  builder.uniform("origin") = SkV2{float(frame.x), float(frame.y)};
  builder.uniform("frame") = SkV2{float(frame.width), float(frame.height)};
  builder.uniform("edge") = int(edge);
}

sk_sp<SkImage> slope_image(SkSurface& target, const sk_sp<SkShader>& source,
    const SlopeCacheKey& key, SceneDrawMetrics& metrics) {
  auto& cache = render_caches().get<SlopeCache>();
  for (const auto& entry : cache.entries) {
    if (entry.key == key) return entry.image;
  }
  static const auto runtime = compile(std::string(kFrame) + R"(
    uniform shader source;
    float height(float2 p) {
      if (edge == 0 && outside(p)) return 0;
      float4 color = source.eval(mapPoint(p));
      return color.a > 0 ? dot(clamp(color.rgb / color.a, 0, 1), float3(.2126, .7152, .0722)) : 0;
    }
    half4 main(float2 p) {
      // Derivatives in normalized stage coordinates keep the path independent
      // of raster resolution. Cap its speed, not its direction, at one.
      float2 slope = float2(height(p + float2(1, 0)) - height(p - float2(1, 0)),
                            height(p + float2(0, 1)) - height(p - float2(0, 1))) * frame * .5;
      slope /= max(1, length(slope));
      return half4(slope, 0, 1);
    }
  )");
  if (!runtime) return {};
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("source") = source;
  bind_frame(builder, key.frame, key.edge);
  auto shader = builder.makeShader();
  if (!shader) return {};
  const auto info = SkImageInfo::Make(key.width, key.height, kRGBA_F16_SkColorType, kPremul_SkAlphaType);
  auto surface = target.makeSurface(info);
  if (!surface) return {};
  ++metrics.effect_surface_allocations;
  const auto bytes = info.computeMinByteSize();
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, bytes);
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(std::move(shader));
  surface->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  auto image = surface->makeImageSnapshot();
  if (!image) return {};
  // Reuse slopes during intensity/mode/Field edits. Context-owned, bounded, and
  // released by the existing renderer memory-pressure/cache-clear path.
  constexpr std::size_t budget = 32U * 1024 * 1024;
  if (bytes <= budget) {
    while (!cache.entries.empty() && (cache.entries.size() >= 4 || cache.bytes + bytes > budget)) {
      cache.bytes -= cache.entries.front().bytes;
      cache.entries.erase(cache.entries.begin());
    }
    cache.entries.push_back({key, image, bytes});
    cache.bytes += bytes;
  }
  return image;
}

sk_sp<SkShader> slope_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect frame, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, const sk_sp<SkImage>& source_image,
    const sk_sp<SkShader>& source, SceneDrawMetrics& metrics) {
  const auto& settings = effect.slope_blur;
  const auto original = input->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  const auto uniform = uniform_effect_parameter(effect, "slope_blur.intensity");
  const bool mapped = std::ranges::any_of(effect.parameter_maps, [](const auto& map) {
    return map.property == "slope_blur.intensity";
  });
  if ((!mapped && settings.intensity == 0) || (uniform && *uniform == 0)) return original;
  const SlopeCacheKey key{source_image->uniqueID(), backend_identity(*target.getCanvas()),
      input->width(), input->height(), frame, settings.edge};
  auto slopes = slope_image(target, source, key, metrics);
  if (!slopes) return {};
  static const auto runtime = compile(std::string(kFrame) + R"(
    uniform shader image;
    uniform shader slopes;
    uniform shader intensity;
    uniform int samples;
    uniform int mode;
    uniform float scale;
    float4 sampleImage(float2 p) {
      if (edge == 0 && outside(p)) return float4(0);
      return float4(image.eval(mapPoint(p)));
    }
    half4 main(float2 p) {
      if (outside(p)) return half4(0);
      float4 first = image.eval(p);
      float distance = max(0, intensity.eval(p).r) * scale;
      if (distance == 0) return half4(first);
      float2 q = p;
      float4 result = first;
      float selected = dot(first.rgb, float3(.2126, .7152, .0722));
      float step = distance / float(samples);
      for (int i = 0; i < 32; ++i) {
        if (i >= samples) break;
        q += float2(slopes.eval(mapPoint(q)).rg) * step;
        float4 next = sampleImage(q);
        if (mode == 0) result += next;
        else {
          float value = dot(next.rgb, float3(.2126, .7152, .0722));
          if ((mode == 1 && value < selected) || (mode == 2 && value > selected)) {
            result = next;
            selected = value;
          }
        }
      }
      return half4(mode == 0 ? result / float(samples + 1) : result);
    }
  )");
  if (!runtime) return {};
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = original;
  builder.child("slopes") = slopes->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear));
  auto intensity = effect_parameter(effect, "slope_blur.intensity", settings.intensity, bounds, scale);
  if (!intensity) return {};
  builder.child("intensity") = std::move(intensity);
  bind_frame(builder, frame, settings.edge);
  builder.uniform("samples") = quality == core::EvaluationQuality::interactive
      ? std::min(settings.samples, 8) : settings.samples;
  builder.uniform("mode") = int(settings.mode);
  builder.uniform("scale") = float(scale);
  return builder.makeShader();
}

sk_sp<SkShader> blend_shader(const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    const sk_sp<SkImage>& input, const sk_sp<SkShader>& source) {
  static const auto runtime = compile(std::string(kColorAdjustmentMath) + R"(
    uniform shader image;
    uniform shader source;
    uniform shader amount;
    uniform shader heightOffset;
    uniform shader softness;
    uniform shader baseStrength;
    uniform shader detailStrength;
    uniform int mode;
    uniform int operation;
    uniform float ySign;
    float3 straight(float4 c) { return c.a > 0 ? c.rgb / c.a : float3(0); }
    float3 unit(float3 n) { return dot(n, n) > 1e-12 ? normalize(n) : float3(0, 0, 1); }
    float3 normal(float3 c) {
      c = clamp(c, 0, 1);
      float3 n = float3(encode(c.r), encode(c.g), encode(c.b)) * 2 - 1;
      n.y *= ySign;
      return unit(n);
    }
    float overlay(float a, float b) { return a <= .5 ? 2*a*b : 1-2*(1-a)*(1-b); }
    float heightBlend(float a, float b, float width) {
      if (operation == 0) {
        float weight = width > 0 ? clamp(.5 + (b-a)/width, 0, 1) : (b >= a ? 1 : 0);
        return mix(a, b, weight);
      }
      if (operation == 1) return b;
      if (operation == 2) return max(a, b);
      if (operation == 3) return min(a, b);
      if (operation == 4) return a*b;
      if (operation == 5) return b > 0 ? min(a/b, 1) : (a > 0 ? 1 : 0);
      if (operation == 6) return min(a+b, 1);
      if (operation == 7) return max(a-b, 0);
      if (operation == 8) return b == 0 ? 1 : (a == 0 ? 0 : pow(a, b));
      if (operation == 9) return 1-(1-a)*(1-b);
      if (operation == 10) return overlay(a, b);
      if (operation == 11) {
        float d = a <= .25 ? ((16*a-12)*a+4)*a : sqrt(a);
        return b <= .5 ? a-(1-2*b)*a*(1-a) : a+(2*b-1)*(d-a);
      }
      if (operation == 12) return overlay(b, a);
      if (operation == 13) return abs(a-b);
      return a+b-2*a*b;
    }
    half4 main(float2 p) {
      float4 base = image.eval(p);
      float4 detail = source.eval(p);
      float weight = clamp(amount.eval(p).r, 0, 1) * clamp(detail.a, 0, 1);
      if (base.a <= 0 || weight == 0) return half4(base);
      float3 a = straight(base);
      float3 b = straight(detail);
      if (mode == 0) {
        float bottom = clamp(dot(a, float3(.2126, .7152, .0722)), 0, 1);
        float top = clamp(dot(b, float3(.2126, .7152, .0722)) + heightOffset.eval(p).r, 0, 1);
        float height = heightBlend(bottom, top, max(0, softness.eval(p).r));
        return half4(mix(a, float3(height), weight) * base.a, base.a);
      }
      float3 original = normal(a);
      float3 n1 = unit(original * float3(baseStrength.eval(p).rr, 1));
      float3 n2 = unit(normal(b) * float3(detailStrength.eval(p).rr, 1));
      // Reorient detail by the shortest rotation from the flat normal to n1.
      // Barré-Brisebois / Hill: https://blog.selfshadow.com/publications/blending-in-detail/
      float3 t = n1 + float3(0, 0, 1);
      float3 u = n2 * float3(-1, -1, 1);
      float3 combined = n1.z < -.999999 ? n2 * float3(1, -1, -1) : unit(t*dot(t, u) - u*t.z);
      float3 result = unit(mix(original, combined, weight));
      result.y *= ySign;
      float3 encoded = clamp(result*.5+.5, 0, 1);
      return half4(float3(decode(encoded.r), decode(encoded.g), decode(encoded.b)) * base.a, base.a);
    }
  )");
  if (!runtime) return {};
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = input->makeShader(SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("source") = source;
  constexpr std::array<const char*, 5> children{"amount", "heightOffset", "softness", "baseStrength", "detailStrength"};
  for (std::size_t i = 0; i < core::kTextureBlendParameters.size(); ++i) {
    const auto& parameter = core::kTextureBlendParameters[i];
    auto shader = effect_parameter(effect, parameter.property, effect.texture_blend.*parameter.member, bounds, scale);
    if (!shader) return {};
    builder.child(children[i]) = std::move(shader);
  }
  builder.uniform("mode") = int(effect.texture_blend.mode);
  builder.uniform("operation") = int(effect.texture_blend.operation);
  builder.uniform("ySign") = effect.texture_blend.convention == core::NormalMapConvention::opengl ? 1.f : -1.f;
  return builder.makeShader();
}
} // namespace

sk_sp<SkShader> procedural_texture_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, core::Rect source_bounds, double scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, SceneDrawMetrics& metrics, const sk_sp<SkImage>& linear_input,
    const GraphSideImage& wired_source) {
  if (!input) return {};
  const auto original = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  // A wired FX Graph Source lies in the input's raster, like the stack's own previous result.
  const bool wired = wired_source.wired;
  if (!wired && (effect.texture_source || effect.type == core::EffectType::texture_blend) && !effect.texture_scene) {
    return original;
  }
  if (!effect.texture_source_bounds.empty()) source_bounds = effect.texture_source_bounds;
  if (source_bounds.empty()) return original;
  const core::Rect frame{(source_bounds.x-bounds.x)*scale, (source_bounds.y-bounds.y)*scale,
      source_bounds.width*scale, source_bounds.height*scale};
  auto source_image = wired ? wired_source.image : linear_input ? linear_input : input;
  if (!source_image) {
    // A transparent wired Source: no slopes to follow, nothing to blend in.
    if (effect.type == core::EffectType::slope_blur) return original;
    return blend_shader(effect, bounds, scale, input, SkShaders::Color(SK_ColorTRANSPARENT));
  }
  auto source = source_image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  if (effect.texture_scene) {
    core::Rect extent;
    for (const auto& item : effect.texture_scene->items) extent = core::united(extent, item.visual_bounds);
    for (const auto& scope : effect.texture_scene->paint_scopes) extent = core::united(extent, scope.visual_bounds);
    if (extent.empty()) return original;
    source_image = surface_source_image(target, effect.texture_scene,
        {extent.x+extent.width*.5, extent.y+extent.height*.5}, {extent.width, extent.height}, quality, metrics);
    if (!source_image) return {};
    // Fit the explicit source pass into the incoming stage's full frame.
    SkMatrix mapping;
    mapping.setScaleTranslate(float(frame.width/source_image->width()), float(frame.height/source_image->height()),
        float(frame.x), float(frame.y));
    source = source_image->makeShader(SkTileMode::kClamp, SkTileMode::kClamp,
        SkSamplingOptions(SkFilterMode::kLinear), &mapping);
  }
  if (effect.type == core::EffectType::slope_blur) {
    return slope_shader(target, effect, bounds, frame, scale, quality, input, source_image, source, metrics);
  }
  return blend_shader(effect, bounds, scale, input, source);
}
} // namespace vecto::renderer::detail
