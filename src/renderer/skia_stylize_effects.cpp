#include "skia_scene_draw_internal.hpp"
#include "skia_chromatic_aberration.hpp"

#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>
#include <utility>

namespace vecto::renderer::detail {

sk_sp<SkShader> pixelate_shader(
    const core::EvaluatedEffect& effect, core::Rect effect_bounds,
    core::Rect source_bounds, double raster_scale,
    const sk_sp<SkImage>& input_image) {
  if (!input_image || effect.pixelate_size < 1.0) return nullptr;
  static const sk_sp<SkRuntimeEffect> runtime = [] {
    static constexpr char source[] = R"(
      uniform shader inputImage;
      uniform float2 gridOrigin;
      uniform float pixelSize;

      half4 main(float2 p) {
        float size = max(pixelSize, 1.0);
        float2 cell = floor((p - gridOrigin) / size);
        float2 samplePoint = gridOrigin + (cell + float2(0.5)) * size;
        return inputImage.eval(samplePoint);
      }
    )";
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
    if (!compiled.effect)
      std::fprintf(stderr, "Pixelate shader compilation failed: %s\n",
                   compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime) return nullptr;

  const std::array<float, 2> grid_origin{
      static_cast<float>((source_bounds.x - effect_bounds.x) * raster_scale),
      static_cast<float>((source_bounds.y - effect_bounds.y) * raster_scale)};
  SkRuntimeEffectBuilder builder(runtime);
  builder.uniform("gridOrigin").set(
      grid_origin.data(), static_cast<int>(grid_origin.size()));
  builder.uniform("pixelSize") = static_cast<float>(
      std::min(effect.pixelate_size, 1000.0) * raster_scale);
  builder.child("inputImage") = input_image->makeShader(
      SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kNearest));
  return builder.makeShader();
}

sk_sp<SkShader> chromatic_aberration_shader(
    const core::EvaluatedEffect& effect, double raster_scale,
    const sk_sp<SkImage>& input_image, const sk_sp<SkShader>& backdrop) {
  if (!input_image || effect.chromatic_aberration_distance <= 0.0)
    return nullptr;
  static const sk_sp<SkRuntimeEffect> runtime = [] {
    const std::string source = std::string(kChromaticAberrationSkSL) + R"(
      uniform shader inputImage;
      uniform float2 channelOffset;

      half4 main(float2 p) {
        half4 firstSample = inputImage.eval(p + channelOffset);
        half4 centerSample = inputImage.eval(p);
        half4 secondSample = inputImage.eval(p - channelOffset);
        return composite_channels(p, firstSample, centerSample, secondSample);
      }
    )";
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
    if (!compiled.effect)
      std::fprintf(stderr, "Chromatic Aberration shader compilation failed: %s\n",
                   compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime) return nullptr;

  const double radians = effect.chromatic_aberration_angle *
      std::numbers::pi / 180.0;
  const double distance = std::min(
      effect.chromatic_aberration_distance, 1.0e6) * raster_scale;
  const std::array<float, 2> offset{
      static_cast<float>(std::cos(radians) * distance),
      static_cast<float>(std::sin(radians) * distance)};
  SkRuntimeEffectBuilder builder(runtime);
  bind_chromatic_aberration(builder, effect, backdrop);
  builder.uniform("channelOffset").set(
      offset.data(), static_cast<int>(offset.size()));
  builder.child("inputImage") = input_image->makeShader(
      SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  return builder.makeShader();
}

}  // namespace vecto::renderer::detail
