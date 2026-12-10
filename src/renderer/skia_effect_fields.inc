sk_sp<SkRuntimeEffect> effect_field_runtime(const char* source) {
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!compiled.effect) std::fprintf(stderr, "FX Field shader: %s\n", compiled.errorText.c_str());
  return std::move(compiled.effect);
}
double field_support(const core::EvaluatedEffect& effect, std::string_view property, double base) {
  for (const auto& map : effect.parameter_maps) if (map.property == property) return map.support;
  return base;
}
#include "skia_effect_blur_sampling.inc"
sk_sp<SkShader> spatial_effect_shader(SkSurface& surface, const core::EvaluatedEffect& effect, core::Rect bounds,
    core::Rect source_bounds, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input,
    SceneDrawMetrics& metrics, const sk_sp<SkShader>& backdrop = {}) {
  static const auto runtime = effect_field_runtime((std::string(kLightAlphaSksl) + kColorAdjustmentMath + kChromaticAberrationSkSL + field_blur_sampling_source() + R"(
    uniform shader first; uniform shader second; uniform shader third;
    uniform int mode; uniform int taps; uniform float2 origin;
    uniform float encoded; uniform float colorize; uniform float mixAmount;
    half4 main(float2 p) {
      float3 v=first.eval(p).rgb; float a=v.r, b=mode==6 ? v.g : second.eval(p).r, c=mode==6 ? v.b : third.eval(p).r;
      half4 original=image.eval(p);
      if(mode==0) return variable_gaussian(p,a,taps);
      if(mode==1) {
        if(a<.001) return original;
        float4 total=float4(0); float weight=0;
          float2 direction=float2(cos(b),sin(b));
          for(int i=-64;i<=64;++i) if(i>=-taps && i<=taps) {
            float t=float(i)/float(taps)*3; float w=exp(-.5*t*t);
            total+=image.eval(p+direction*t*a)*w; weight+=w;
          }
        return half4(total/max(weight,1e-6));
      }
      if(mode==2) { float size=max(a,1); return image.eval(origin+(floor((p-origin)/size)+.5)*size); }
      if(mode==3) {
        if(a<=0) return original;
        float2 offset=float2(cos(b),sin(b))*a;
        return composite_channels(p,image.eval(p+offset),original,image.eval(p-offset));
      }
      float w=lightWeight(float4(original)); if(w<=0) return original;
      float3 rgb=float3(original.rgb)/w;
      if(mode==4 || mode==6) rgb=clamp(rgb,0,1);
      if(encoded>.5) rgb=float3(encode(rgb.r),encode(rgb.g),encode(rgb.b));
      if(mode==4 || mode==6) rgb=adjust_hsl(rgb,float3(a,b,c),colorize);
      else rgb=adjust_bcg(rgb,float3(a,b>=0 ? 1/max(.001,1-b) : 1+b,1/max(.01,c)));
      if(encoded>.5) rgb=float3(decode(rgb.r),decode(rgb.g),decode(rgb.b));
      return mix(original,half4(half3(rgb*w),original.a),half(mixAmount));
    }
  )").c_str());
  if (!runtime || !input) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  bind_chromatic_aberration(builder, effect, backdrop);
  const auto parameter = [&](const char* name, double base, double multiplier = 1) {
    return effect_parameter(effect, name, base, bounds, scale, multiplier);
  };
  auto first = parameter("blur_radius", effect.blur_radius, scale);
  auto second = parameter("", 0); auto third = parameter("", 0); int mode = 0;
  using core::EffectType;
  switch (effect.type) {
    case EffectType::directional_blur:
      mode=1; first=parameter("directional_distance",effect.directional_distance,scale);
      second=parameter("directional_angle",effect.directional_angle,std::numbers::pi/180.); break;
    case EffectType::pixelate: mode=2; first=parameter("pixelate_size",effect.pixelate_size,scale); break;
    case EffectType::chromatic_aberration:
      mode=3; first=parameter("chromatic_aberration_distance",effect.chromatic_aberration_distance,scale);
      second=parameter("chromatic_aberration_angle",effect.chromatic_aberration_angle,std::numbers::pi/180.); break;
    case EffectType::hue_saturation_luminance:
      if(auto packed=hsl_color_range_parameters(effect,bounds,scale)) { first=packed; second=third=parameter("",0); mode=6; break; }
      mode=4; first=parameter(effect.colorize ? "colorize_hue" : "hue_shift", effect.colorize ? effect.colorize_hue : effect.hue_shift, 1./360); second=parameter(effect.colorize ? "colorize_saturation" : "saturation",effect.colorize ? effect.colorize_saturation : effect.saturation);
      third=parameter("luminance",effect.luminance); break;
    case EffectType::brightness_contrast_gamma:
      mode=5; first=parameter("brightness",effect.brightness); second=parameter("contrast",effect.contrast); third=parameter("gamma",effect.gamma); break;
    default: break;
  }
  if (!first || !second || !third) return nullptr;
  const int taps = mode==1 ? (quality==core::EvaluationQuality::interactive ? 16 : 64)
      : (quality==core::EvaluationQuality::interactive ? 8 : quality==core::EvaluationQuality::preview ? 12 : 16);
  const auto pyramid = field_blur_pyramid(surface,input,
      mode==0 ? field_support(effect,"blur_radius",effect.blur_radius)*scale : 0.,taps,metrics);
  if (!pyramid) return nullptr;
  pyramid->bind(builder);
  builder.child("first")=first; builder.child("second")=second; builder.child("third")=third;
  builder.uniform("mode")=mode;
  builder.uniform("taps")=taps;
  const float origin[]{float((source_bounds.x-bounds.x)*scale),float((source_bounds.y-bounds.y)*scale)};
  builder.uniform("origin").set(origin,2);
  builder.uniform("encoded")=effect.type==EffectType::brightness_contrast_gamma && effect.linear_light ? 0.f : 1.f;
  builder.uniform("colorize")=effect.colorize ? 1.f : 0.f;
  builder.uniform("mixAmount")=float(effect.adjustment_mix);
  return builder.makeShader();
}
