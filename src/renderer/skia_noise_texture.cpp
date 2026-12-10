#include "skia_scene_draw_internal.hpp"
#include "skia_blend_mode.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_noise_mapping.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_working_color.hpp"
#include "../evaluation/scalar_noise_evaluator.hpp"
#include "include/core/SkBlender.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
constexpr int lookup_size = 1024;
sk_sp<SkImage> texture_lookup(const core::NoiseTextureSettings& settings, core::BlendColorSpace space, bool longest_hue_route) {
  // One bounded, disposable lookup per rendering thread. Noise itself stays on
  // the GPU; only the small authored remap/ramp is sampled on the CPU.
  struct Cache {
    bool colorize{};
    std::vector<core::GradientStop> stops;
    std::vector<core::SplineProfilePoint> remap;
    sk_sp<SkImage> image;
    std::uint64_t cmyk_identity{};
    core::BlendColorSpace space{core::BlendColorSpace::oklch};
    bool longest_hue_route{};
  };
  // A small ring (like ParameterTextureCache) so several Noise effects do not thrash.
  struct Ring { std::array<Cache,8> caches; std::size_t next{}; };
  auto& [caches, next] = render_caches().get<Ring>();
  std::uint64_t cmyk_identity=0;  // CMYK converter and named-ink alternates.
  if(settings.colorize) for(const auto& stop:settings.stops) cmyk_identity=cmyk_identity*31+core::color_context_identity(stop.color);
  for (const auto& cache : caches)
    if (cache.image && cache.space==space && cache.longest_hue_route==longest_hue_route && cache.cmyk_identity==cmyk_identity && cache.colorize==settings.colorize && cache.remap==settings.noise.remap &&
        (!settings.colorize || cache.stops==settings.stops)) return cache.image;
  std::array<std::array<float,4>,lookup_size> pixels{};
  for (int i=0;i<lookup_size;++i) {
    double t=double(i)/(lookup_size-1);
    if (!settings.noise.remap.empty())
      t=std::clamp((core::evaluate_spline_profile(settings.noise.remap,t).value_or(t*2-1)+1)*.5,0.,1.);
    const auto color=settings.colorize ? core::sample_gradient_ramp(settings.stops,t,space,longest_hue_route)
        : core::LinearRgba{t,t,t,1};
    pixels[std::size_t(i)]={float(color.red),float(color.green),float(color.blue),float(color.alpha)};
  }
  const auto info=SkImageInfo::Make(lookup_size,1,kRGBA_F32_SkColorType,kPremul_SkAlphaType,
                                  SkColorSpace::MakeSRGBLinear());
  auto image=working_raster_image(SkPixmap(info,pixels.data(),info.minRowBytes()));
  caches[next]={settings.colorize,settings.stops,settings.noise.remap,image,cmyk_identity,space,longest_hue_route};
  next=(next+1)%caches.size();
  return image;
}
} // namespace

sk_sp<SkShader> light_ramp_shader(const std::vector<core::GradientStop>& stops, core::BlendColorSpace space, bool longest_hue_route) {
  core::NoiseTextureSettings settings;settings.colorize=true;settings.stops=stops;settings.noise.remap.clear();
  const auto lookup=texture_lookup(settings,space,longest_hue_route);
  return lookup?lookup->makeShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kLinear)):nullptr;
}

sk_sp<SkShader> noise_texture_shader(const core::EvaluatedEffect& effect,
    core::Rect bounds,core::Rect source,double scale,core::EvaluationQuality quality,
    const sk_sp<SkImage>& input, core::AffineTransform world) {
  if (!input || source.width<=0 || source.height<=0 || scale<=0) return {};
  const auto map=effect_noise_mapping(effect,effect.noise_texture.noise.mapping,bounds,source,scale,world);
  auto settings=effect.noise_texture.noise;
  settings.remap.clear(); // The signed canonical remap is applied by the lookup.
  // A Seamless noise inside a Pattern repeats with the tile instead of following Mapping.
  auto noise=seamless_effect_noise_shader(settings,bounds,scale,world,effect.noise_object_mapping,quality);
  if (!noise) {
    // Field-driven Offset, Scale X/Y and Rotation, read per pixel of this raster.
    const auto control=[&](std::string_view property,double base)->sk_sp<SkShader> {
      const bool mapped=std::ranges::any_of(effect.parameter_maps,
          [&](const auto& parameter){return parameter.property==property;});
      return mapped?effect_parameter(effect,property,base,bounds,scale):nullptr;
    };
    NoiseShaderControls controls;
    controls.offset_x=control("noise.offset_x",settings.offset_x);
    controls.offset_y=control("noise.offset_y",settings.offset_y);
    controls.scale_x=control("noise.scale_x",settings.scale_x);
    controls.scale_y=control("noise.scale_y",settings.scale_y);
    controls.rotation=control("noise.rotation",settings.rotation);
    noise=scalar_noise_shader(settings,map,quality,{1,0},{0,1},nullptr,controls.any()?&controls:nullptr);
  }
  auto lookup=texture_lookup(effect.noise_texture,effect.ramp_interpolation,effect.ramp_longest_hue_route);
  if (!noise || !lookup) return {};
  static const sk_sp<SkRuntimeEffect> runtime=[] {
    auto compiled=SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl)+R"(
      uniform shader inputImage;
      uniform shader noise;
      uniform shader ramp;
      uniform blender textureBlend;
      uniform float lookupSize;
      half4 main(float2 p) {
        // Full precision: an edge pixel's coverage can lie below the smallest normal
        // 16-bit float, where the GPU divides half values as 0/0. That NaN then spreads
        // through every later blur of the layer.
        float4 original=float4(inputImage.eval(p));
        float w=lightWeight(original);
        if (w<=0) return half4(original);
        float t=float(noise.eval(p).r);
        half4 layer=ramp.eval(float2(clamp(t,0.0,1.0)*(lookupSize-1.0)+0.5,0.5));
        float4 result=float4(textureBlend.eval(layer,half4(half3(original.rgb/w),1)));
        // The input's coverage, including translucent edges, is authoritative.
        return half4(half3(result.a>0 ? result.rgb/result.a*w : float3(0)),half(original.a));
      }
    )").c_str()));
    if (!compiled.effect) std::fprintf(stderr,"Noise texture shader compilation failed: %s\n",compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime) return {};
  SkRuntimeShaderBuilder builder(runtime);
  builder.uniform("lookupSize")=float(lookup_size);
  builder.child("inputImage")=input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions{});
  builder.child("noise")=std::move(noise);
  builder.child("ramp")=lookup->makeShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("textureBlend")=blend_mode_blender(effect.blend_mode);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
