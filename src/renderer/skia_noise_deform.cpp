#include "skia_scene_draw_internal.hpp"
#include "skia_noise_mapping.hpp"
#include "skia_effect_parameter.hpp"

#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>
#include <string_view>
#include <utility>

namespace vecto::renderer::detail {
namespace {

std::array<float, 2> noise_seed_key(std::int32_t seed) noexcept {
  const auto avalanche = [](std::uint32_t value) {
    value = (value ^ (value >> 16U)) * 0x7feb352dU;
    value = (value ^ (value >> 15U)) * 0x846ca68bU;
    return value ^ (value >> 16U);
  };
  const auto raw = static_cast<std::uint32_t>(seed);
  return {static_cast<float>(avalanche(raw ^ 0x68bc21ebU) & 0x00ffffffU),
          static_cast<float>(avalanche(raw ^ 0x02e5be93U) & 0x00ffffffU)};
}

// Amount X/Y are spatial Field targets; without a mapped Field the shaders
// read the uniform amount and skip the per-pixel parameter lookups.
void bind_amount(SkRuntimeEffectBuilder& builder, const core::EvaluatedEffect& effect,
                 core::Rect bounds, double raster_scale) {
  const auto mapped = [&](std::string_view property) {
    return std::ranges::any_of(effect.parameter_maps,
        [&](const auto& map) { return map.property == property; });
  };
  const bool spatial = mapped("noise_deform_amount_x") || mapped("noise_deform_amount_y");
  builder.uniform("amount") = std::array<float, 2>{
      static_cast<float>(effect.noise_deform_amount.x * raster_scale),
      static_cast<float>(effect.noise_deform_amount.y * raster_scale)};
  builder.uniform("spatialAmount") = spatial ? 1.0F : 0.0F;
  sk_sp<SkShader> x, y;
  if (spatial) {
    x = effect_parameter(effect, "noise_deform_amount_x", effect.noise_deform_amount.x, bounds, raster_scale, raster_scale);
    y = effect_parameter(effect, "noise_deform_amount_y", effect.noise_deform_amount.y, bounds, raster_scale, raster_scale);
  }
  builder.child("amountX") = x ? std::move(x) : SkShaders::Color(SK_ColorBLACK);
  builder.child("amountY") = y ? std::move(y) : SkShaders::Color(SK_ColorBLACK);
}

sk_sp<SkShader> smooth_noise_deform_shader(
    const core::EvaluatedEffect& effect, core::AffineTransform map,
    core::Rect effect_bounds, double raster_scale, core::EvaluationQuality quality,
    const sk_sp<SkImage>& input_image) {
  static const sk_sp<SkRuntimeEffect> runtime = [] {
    static constexpr char source[] = R"(
      uniform shader inputImage;
      uniform float2 map0;
      uniform float2 map1;
      uniform float2 map2;
      uniform float2 seed;
      uniform float frequency;
      uniform float octaves;
      uniform float gain;
      uniform float contrast;
      uniform float2 amount;
      uniform shader amountX;
      uniform shader amountY;
      uniform float spatialAmount;
      uniform float2 domainOffset;

      float hashValue(int ix, int iy) {
        float2 keyedScale=float2(127.1,311.7)+
          fract(seed*0.000001)*float2(17.17,29.29);
        float coordinate=dot(float2(float(ix),float(iy)),keyedScale)+
          dot(seed,float2(0.000001,0.00000161803398875));
        return fract(sin(coordinate)*43758.5453123)*2.0-1.0;
      }
      float fadeValue(float z) { return z*z*z*(z*(z*6.0-15.0)+10.0); }
      float valueNoise(float2 p) {
        int2 cell=int2(floor(p)); float2 f=fract(p);
        float upper=mix(hashValue(cell.x,cell.y),
                        hashValue(cell.x+1,cell.y),fadeValue(f.x));
        float lower=mix(hashValue(cell.x,cell.y+1),
                        hashValue(cell.x+1,cell.y+1),fadeValue(f.x));
        return mix(upper,lower,fadeValue(f.y));
      }
      float signal(float2 q, float footprint) {
        float2 base=q*frequency;
        float sum=0.0,total=0.0,amplitude=1.0,scale=1.0;
        for (int i=0;i<8;i++) {
          if (float(i)>=octaves) break;
          float coverage=1.0-smoothstep(0.35,0.75,footprint*scale);
          sum+=valueNoise(base*scale)*amplitude*coverage;
          total+=amplitude; amplitude*=gain; scale*=2.0;
        }
        return clamp((total>0.0?sum/total:0.0)*contrast,-1.0,1.0);
      }
      half4 main(float2 p) {
        float2 q=float2(dot(map0,p)+map2.x,dot(map1,p)+map2.y);
        float footprint=max(length(map0),length(map1))*frequency;
        float2 field=float2(signal(q,footprint),
                            signal(q+domainOffset,footprint));
        float2 reach=spatialAmount>0.5 ?
          float2(amountX.eval(p).r,amountY.eval(p).r) : amount;
        return inputImage.eval(p+field*reach);
      }
    )";
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
    if (!compiled.effect)
      std::fprintf(stderr, "Smooth Noise Deform shader compilation failed: %s\n",
                   compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime) return {};
  const std::uint32_t octave_limit =
      quality == core::EvaluationQuality::interactive ? 3U :
      quality == core::EvaluationQuality::preview ? 6U : 8U;
  SkRuntimeEffectBuilder builder(runtime);
  builder.uniform("map0") = std::array<float, 2>{
      static_cast<float>(map.a), static_cast<float>(map.c)};
  builder.uniform("map1") = std::array<float, 2>{
      static_cast<float>(map.b), static_cast<float>(map.d)};
  builder.uniform("map2") = std::array<float, 2>{
      static_cast<float>(map.tx - effect.noise_deform_noise.offset_x / effect.noise_deform_noise.frequency),
      static_cast<float>(map.ty - effect.noise_deform_noise.offset_y / effect.noise_deform_noise.frequency)};
  builder.uniform("seed") = noise_seed_key(effect.noise_deform_noise.seed);
  builder.uniform("frequency") =
      static_cast<float>(effect.noise_deform_noise.frequency);
  builder.uniform("octaves") = static_cast<float>(
      std::min(effect.noise_deform_noise.octaves, octave_limit));
  builder.uniform("gain") =
      static_cast<float>(effect.noise_deform_noise.roughness);
  builder.uniform("contrast") =
      static_cast<float>(effect.noise_deform_noise.contrast);
  bind_amount(builder, effect, effect_bounds, raster_scale);
  builder.uniform("domainOffset") = std::array<float, 2>{0.371F, -0.619F};
  builder.child("inputImage") = input_image->makeShader(
      SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  return builder.makeShader();
}

}  // namespace

sk_sp<SkShader> noise_deform_shader(
    const core::EvaluatedEffect& effect, core::Rect effect_bounds,
    core::Rect source_bounds, double raster_scale,
    core::EvaluationQuality quality, const sk_sp<SkImage>& input_image, core::AffineTransform world) {
  if (!input_image || source_bounds.width <= 0.0 || source_bounds.height <= 0.0 ||
      raster_scale <= 0.0 ||
      (effect.noise_deform_amount.x == 0.0 &&
       effect.noise_deform_amount.y == 0.0 &&
       std::ranges::none_of(effect.parameter_maps, [](const auto& map) {
         return map.property != "opacity";
       }))) return {};

  const auto map=effect_noise_mapping(effect,effect.noise_deform_noise.mapping,
      effect_bounds,source_bounds,raster_scale,world);
  // A Seamless noise inside a Pattern repeats with the tile instead of following
  // Mapping; the fast smooth path below has no tiled variant.
  auto noise = seamless_effect_noise_shader(effect.noise_deform_noise, effect_bounds, raster_scale,
                                            world, effect.noise_object_mapping, quality);
  if (!noise && effect.noise_deform_noise.family == core::ScalarNoiseFamily::smooth_fbm &&
      effect.noise_deform_noise.remap.empty() && !effect.noise_deform_noise.use_w &&
      effect.noise_deform_noise.scale_x == 100.0 && effect.noise_deform_noise.scale_y == 100.0 &&
      effect.noise_deform_noise.rotation == 0.0)
    return smooth_noise_deform_shader(
        effect, map, effect_bounds, raster_scale, quality, input_image);

  if (!noise) noise = scalar_noise_shader(effect.noise_deform_noise, map, quality);
  if (!noise) return {};

  static const sk_sp<SkRuntimeEffect> runtime = [] {
    static constexpr char source[] = R"(
      uniform shader inputImage;
      uniform shader noise;
      uniform float2 amount;
      uniform shader amountX;
      uniform shader amountY;
      uniform float spatialAmount;
      uniform float2 decorrelationOffset;
      uniform float curlFlow;

      // The shared scalar noise shader returns the linear signal t = 0.5 + 0.5 * s.
      float signal(half4 sampled) {
        return float(sampled.r) * 2.0 - 1.0;
      }
      half4 main(float2 p) {
        float2 field;
        if (curlFlow > 0.5) {
          float dx = (signal(noise.eval(p + float2(1, 0))) -
                      signal(noise.eval(p - float2(1, 0)))) * 0.5;
          float dy = (signal(noise.eval(p + float2(0, 1))) -
                      signal(noise.eval(p - float2(0, 1)))) * 0.5;
          field = clamp(float2(dy, -dx) * 8.0, -1.0, 1.0);
        } else {
          field = float2(signal(noise.eval(p)),
                         signal(noise.eval(p + decorrelationOffset)));
        }
        float2 reach = spatialAmount > 0.5 ?
          float2(amountX.eval(p).r, amountY.eval(p).r) : amount;
        return inputImage.eval(p + field * reach);
      }
    )";
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
    if (!compiled.effect)
      std::fprintf(stderr, "Noise Deform shader compilation failed: %s\n",
                   compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime) return {};

  SkRuntimeEffectBuilder builder(runtime);
  bind_amount(builder, effect, effect_bounds, raster_scale);
  builder.uniform("decorrelationOffset") = std::array<float, 2>{
      static_cast<float>(source_bounds.width * raster_scale * 0.371),
      static_cast<float>(source_bounds.height * raster_scale * 0.619)};
  builder.uniform("curlFlow") =
      effect.noise_deform_noise.family == core::ScalarNoiseFamily::curl_flow
      ? 1.0F : 0.0F;
  builder.child("noise") = std::move(noise);
  builder.child("inputImage") = input_image->makeShader(
      SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions(SkFilterMode::kLinear));
  return builder.makeShader();
}

}  // namespace vecto::renderer::detail
