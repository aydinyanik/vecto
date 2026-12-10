#include "skia_morphology_light.hpp"

#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/field_layer_evaluation.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::renderer::detail {
namespace {

constexpr std::string_view kThreshold = "morphology.highlight_threshold";
constexpr std::string_view kKnee = "morphology.highlight_knee";
constexpr std::string_view kFalloff = "morphology.falloff";
constexpr std::string_view kFringe = "morphology.fringe";

sk_sp<SkRuntimeEffect> program(const char* source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!result.effect) std::fprintf(stderr, "Morphology light shader: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}

sk_sp<SkShader> nearest(const sk_sp<SkImage>& image) {
  return image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kNearest));
}

sk_sp<SkShader> black() { return SkShaders::Color(SK_ColorBLACK); }

// A parameter shader read at reduced-resolution pixel p from full-resolution p*factor;
// lengths (signed Distance) also shrink by the factor.
sk_sp<SkShader> reduce_coordinates(const sk_sp<SkShader>& shader, float factor, bool length) {
  static const auto reduce = program(R"(
    uniform shader value;
    uniform float factor, divisor;
    float4 main(float2 p) {
      float4 sample = value.eval(p*factor);
      return float4(sample.r/divisor, sample.gba);
    }
  )");
  if (!shader || factor == 1 || !reduce) return shader;
  SkRuntimeEffectBuilder builder(reduce);
  builder.child("value") = shader;
  builder.uniform("factor") = factor;
  builder.uniform("divisor") = length ? factor : 1.f;
  return builder.makeShader();
}

// A reduced-resolution image read back at full resolution with linear filtering.
sk_sp<SkShader> upsampled(const sk_sp<SkImage>& image, float factor) {
  if (factor == 1) return nearest(image);
  const auto scale = SkMatrix::Scale(factor, factor);
  return image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear), &scale);
}

bool mapped(const core::EvaluatedEffect& effect, std::string_view property) {
  return std::ranges::any_of(effect.parameter_maps, [&](const auto& map) { return map.property == property; });
}

// The largest value a parameter takes over the raster (absolute for signed ones).
double largest(const core::EvaluatedEffect& effect, std::string_view property, double base, double high,
    bool absolute) {
  for (const auto& map : effect.parameter_maps) {
    if (map.property != property) continue;
    if (!map.pixels) return high;
    return absolute ? std::max(std::abs(map.minimum), std::abs(map.maximum)) : map.maximum;
  }
  return absolute ? std::abs(base) : base;
}

sk_sp<SkSurface> surface_like(SkSurface& target, const sk_sp<SkImage>& image, SceneDrawMetrics& metrics) {
  auto result = target.makeSurface(working_surface_info(image->width(), image->height()));
  if (!result) {
    ++metrics.effect_surface_failures;
    return nullptr;
  }
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
      std::size_t(image->width())*std::size_t(image->height())*8U);
  return result;
}

// Draws one shader over a surface the size of like and returns the snapshot.
sk_sp<SkImage> render(SkSurface& target, const sk_sp<SkImage>& like, sk_sp<SkShader> shader,
    SceneDrawMetrics& metrics) {
  if (!shader) {
    ++metrics.effect_surface_failures;
    return nullptr;
  }
  auto surface = surface_like(target, like, metrics);
  if (!surface) return nullptr;
  SkPaint paint;
  paint.setShader(std::move(shader));
  paint.setBlendMode(SkBlendMode::kSrc);
  surface->getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;
  auto result = surface->makeImageSnapshot();
  if (!result) ++metrics.effect_surface_failures;
  return result;
}

// Highlights: pixels below Threshold (straight linear luminance, percent of white)
// fade out over Knee.
sk_sp<SkImage> highlight_image(SkSurface& target, const sk_sp<SkImage>& input, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, SceneDrawMetrics& metrics) {
  static const auto highlights = program((std::string(kLightAlphaSksl) + R"(
    uniform shader image;
    uniform shader thresholdMap;
    uniform shader kneeMap;
    half4 main(float2 p) {
      float4 color = image.eval(p);
      float t = thresholdMap.eval(p).r*.01;
      float mask = 1;
      if (t > 0) {
        float luminance = dot(lightStraight(color), float3(.2126,.7152,.0722));
        float knee = kneeMap.eval(p).r*.01;
        // A hard step without Knee; otherwise a smooth ramp up to the threshold.
        // (smoothstep is undefined when its edges meet.)
        if (knee <= 0) {
          mask = luminance >= t ? 1 : 0;
        } else {
          float ramp = clamp((luminance-(t-knee))/knee, 0, 1);
          mask = ramp*ramp*(3-2*ramp);
        }
      }
      color *= mask;
      return half4(color);
    }
  )").c_str());
  const auto& m = effect.morphology;
  const auto threshold = effect_parameter(effect, kThreshold, m.highlight_threshold, bounds, scale);
  const auto knee = effect_parameter(effect, kKnee, m.highlight_knee, bounds, scale);
  if (!highlights || !threshold || !knee) {
    ++metrics.effect_surface_failures;
    return nullptr;
  }
  SkRuntimeEffectBuilder builder(highlights);
  builder.child("image") = nearest(input);
  builder.child("thresholdMap") = threshold;
  builder.child("kneeMap") = knee;
  return render(target, input, builder.makeShader(), metrics);
}

// Band responses of the Falloff Profile sampled at band centers (red), clamped to
// 0-1, and the largest response from each band outward (green). A profile that does
// not evaluate (empty) reads as the linear default, full light at the center.
sk_sp<SkImage> ring_responses(const std::vector<core::SplineProfilePoint>& profile, int rings) {
  std::vector<SkColor4f> pixels(static_cast<std::size_t>(rings));
  for (int band = 0; band < rings; ++band) {
    const double position = (double(band)+.5)/double(rings);
    const auto value = core::evaluate_spline_profile(profile, position);
    const auto response = float(std::clamp(value ? *value : 1-position, 0., 1.));
    pixels[std::size_t(band)] = {response, response, 0, 1};
  }
  float outward = 0;
  for (int band = rings-1; band >= 0; --band) {
    outward = std::max(outward, pixels[std::size_t(band)].fR);
    pixels[std::size_t(band)].fG = outward;
  }
  const auto info = SkImageInfo::Make(rings, 1, kRGBA_F32_SkColorType, kUnpremul_SkAlphaType);
  return SkImages::RasterFromPixmapCopy(SkPixmap(info, pixels.data(), std::size_t(rings)*sizeof(SkColor4f)));
}

sk_sp<SkImage> blur(SkSurface& target, const sk_sp<SkImage>& image, float sigma, SceneDrawMetrics& metrics) {
  auto surface = surface_like(target, image, metrics);
  if (!surface) return nullptr;
  surface->getCanvas()->clear(SK_ColorTRANSPARENT);
  SkPaint paint;
  paint.setImageFilter(SkImageFilters::Blur(sigma, sigma, SkTileMode::kDecal, nullptr));
  surface->getCanvas()->drawImage(image, 0, 0, SkSamplingOptions{}, &paint);
  ++metrics.draw_calls;
  auto result = surface->makeImageSnapshot();
  if (!result) ++metrics.effect_surface_failures;
  return result;
}

}  // namespace

bool morphology_light_active(const core::EvaluatedEffect& effect) {
  const auto& m = effect.morphology;
  return m.highlight_threshold > 0 || m.falloff > 0 || m.fringe != 0 ||
      mapped(effect, kThreshold) || mapped(effect, kFalloff) || mapped(effect, kFringe);
}

bool draw_morphology_light(SkSurface& output, const sk_sp<SkImage>& input, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, const sk_sp<SkShader>& distance, const NeighborhoodKernel& kernel,
    double minimum, double maximum, SceneDrawMetrics& metrics) {
  static const auto combine = program(R"(
    uniform shader image, light, softened, distanceMap, falloff;
    uniform float falloffMax;
    uniform int alphaOnly;
    half4 main(float2 p) {
      if (distanceMap.eval(p).r < 0) return half4(0);
      float4 color = image.eval(p), spread = light.eval(p);
      // Ring smoothing follows the local Falloff, so flat regions stay crisp.
      if (falloffMax > 0) spread = mix(spread, softened.eval(p), clamp(falloff.eval(p).r/falloffMax,0,1));
      if (alphaOnly != 0) return half4(spread.a > color.a ? spread : color);
      return half4(max(color, spread));
    }
  )");
  if (!input || !distance || !combine) return false;
  const auto& m = effect.morphology;
  output.getCanvas()->clear(SK_ColorTRANSPARENT);
  // Erosion and dilation results are transparent where the other applies, so
  // source-over sums them exactly; Plus would clamp HDR light to white.
  const auto add = [&](const sk_sp<SkImage>& image) {
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrcOver);
    output.getCanvas()->drawImage(image, 0, 0, SkSamplingOptions{}, &paint);
    ++metrics.draw_calls;
  };
  if (minimum < 0) {
    auto erosion = kernel;
    erosion.erode = true;
    MorphologyPyramid pyramid;
    if (!build_morphology_pyramid(output, input, true, m.alpha_only, pyramid, metrics)) return false;
    const auto image = query_morphology_neighborhood(output, pyramid, input, distance, erosion, metrics);
    if (!image) return false;
    add(image);
  }
  if (maximum < 0) return true;

  auto dilation = kernel;
  dilation.erode = false;
  const bool highlights = m.highlight_threshold > 0 || mapped(effect, kThreshold);
  const auto source = highlights ? highlight_image(output, input, effect, bounds, scale, metrics) : input;
  MorphologyPyramid pyramid;
  if (!source || !build_morphology_pyramid(output, source, false, m.alpha_only, pyramid, metrics)) return false;

  const double falloff_max = std::clamp(largest(effect, kFalloff, m.falloff, 100, false), 0., 100.);
  const bool fringe = !m.alpha_only && largest(effect, kFringe, m.fringe, 50, true) > 0;
  // Bands about eight raster pixels apart, between four and eight of them. Each band
  // edge is a boundary the traversal must resolve, so fewer bands keep blocks whole;
  // at least four keep disc centers near full light.
  const double radius = std::max(maximum, 0.)*scale;
  const int rings = falloff_max > 0 ? int(std::clamp(std::ceil(radius/8), 4., 8.)) : 1;
  if (rings == 1 && !fringe) {
    const auto image = query_morphology_neighborhood(output, pyramid, input, distance, dilation, metrics);
    if (!image) return false;
    add(image);
    return true;
  }

  const auto falloff = falloff_max > 0 ? effect_parameter(effect, kFalloff, m.falloff, bounds, scale) : nullptr;
  const auto fringe_map = fringe ? effect_parameter(effect, kFringe, m.fringe, bounds, scale) : nullptr;
  if ((falloff_max > 0 && !falloff) || (fringe && !fringe_map)) return false;
  // Ring terraces blend into a continuous falloff: sigma is half the ring spacing.
  // Falloff light is computed from a max-reduced pyramid level (a one-pixel light
  // survives the reduction) whose pixel stays within that blur, then upsampled.
  const double sigma = falloff_max > 0 ? .5*radius/rings : 0;
  int level = 0;
  while (level < 3 && level < pyramid.last && double(2 << level) <= sigma) ++level;
  const float factor = float(1 << level);
  MorphologyPyramid reduced;
  for (int index = level; index <= pyramid.last; ++index) reduced.levels[std::size_t(index-level)] = pyramid.levels[std::size_t(index)];
  reduced.last = pyramid.last-level;
  auto empty_surface = surface_like(output, reduced.levels[0], metrics);
  if (!empty_surface) return false;
  empty_surface->getCanvas()->clear(SK_ColorTRANSPARENT);
  const auto empty = empty_surface->makeImageSnapshot();
  if (!empty) return false;

  // One banded traversal spreads the light alone (no input start value): every
  // footprint sample is weighted by its ring band, per channel with Fringe.
  dilation.rings = ring_responses(m.profile, rings);
  dilation.falloff = reduce_coordinates(falloff, factor, false);
  dilation.fringe = reduce_coordinates(fringe_map, factor, false);
  dilation.angle = reduce_coordinates(dilation.angle, factor, false);
  dilation.aspect = reduce_coordinates(dilation.aspect, factor, false);
  if (!dilation.rings) return false;
  const auto light = query_morphology_neighborhood(output, reduced, empty, reduce_coordinates(distance, factor, true),
      dilation, metrics);
  if (!light) return false;
  const auto softened = falloff_max > 0 ? blur(output, light, float(sigma)/factor, metrics) : light;
  if (!softened) return false;

  SkRuntimeEffectBuilder builder(combine);
  builder.child("image") = nearest(input);
  builder.child("light") = upsampled(light, factor);
  builder.child("softened") = upsampled(softened, factor);
  builder.child("distanceMap") = distance;
  builder.child("falloff") = falloff ? falloff : black();
  builder.uniform("falloffMax") = float(falloff_max);
  builder.uniform("alphaOnly") = int(m.alpha_only);
  const auto result = render(output, input, builder.makeShader(), metrics);
  if (!result) return false;
  add(result);
  return true;
}

}  // namespace vecto::renderer::detail
