#include "skia_color_range_shader.hpp"
#include "skia_image_draw.hpp"
#include "skia_render_caches.hpp"
#include "vecto/core/evaluated_color_range.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/image_intent.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <array>
#include <cstdio>
#include <string>

namespace vecto::renderer::detail {
namespace {
// The shader topology depends only on the bounded layer count. Range, strength,
// transforms and blend edits update uniforms, never shader source or image data.
sk_sp<SkRuntimeEffect> runtime(std::size_t count) {
  struct Cache { std::array<sk_sp<SkRuntimeEffect>, core::kColorRangeGpuLayers + 1> programs; };
  auto& cached = render_caches().get<Cache>().programs[count];
  if (cached) return cached;
  std::string source = R"(
    uniform float3 base; uniform float3 neutral; uniform float3 low; uniform float3 high;
    uniform float3 multiplier; uniform float3 owner;
    float finiteHalf(float x) { return abs(x)<=65504 ? x : 0; }
    float4 clean(float4 c) { return float4(finiteHalf(c.r),finiteHalf(c.g),finiteHalf(c.b),finiteHalf(c.a)); }
    float encode(float x) {
      float m=abs(x); return sign(x)*(m<=.0031308 ? 12.92*m : 1.055*pow(m,1./2.4)-.055);
    }
    float band(float x,float3 b) {
      if(b.x>b.y) return 0;
      float d=max(b.x-x,x-b.y);
      if(d<=0) return 1;
      if(b.z<=0) return 0;
      float t=clamp(d/b.z,0,1); return 1-t*t*(3-2*t);
    }
    float qualify(float4 rgba,float3 hue,float3 saturation,float3 brightness,float3 flags) {
      float alpha=clamp(rgba.a,0,1);
      if(alpha<=1e-8) return 0;
      float3 rgb=rgba.rgb/alpha;
      float3 encoded=float3(encode(rgb.r),encode(rgb.g),encode(rgb.b));
      float hi=max(max(encoded.r,encoded.g),encoded.b), lo=min(min(encoded.r,encoded.g),encoded.b);
      float chroma=hi-lo, h=0;
      if(chroma>1e-12) {
        if(hi==encoded.r) h=(encoded.g-encoded.b)/chroma;
        else if(hi==encoded.g) h=(encoded.b-encoded.r)/chroma+2;
        else h=(encoded.r-encoded.g)/chroma+4;
        h=h/6-floor(h/6);
      }
      float delta=h*360-hue.x; delta=abs(delta-floor((delta+180)/360)*360);
      float v=flags.x>.5 ? dot(rgb,float3(.2126,.7152,.0722)) : hi;
      float result=(hue.y>=360 ? 1 : band(delta,float3(0,hue.y*.5,hue.z))) *
          band(hi>1e-12 ? chroma/hi : 0,saturation)*band(v,brightness)*(flags.y>.5 ? alpha : 1);
      return clamp(flags.z>.5 ? 1-result : result,0,1);
    }
    float operation(float a,float b,int mode) {
      if(mode==0) return a+b;
      if(mode==1) return a-b;
      if(mode==2) return a*b;
      if(mode==3) return abs(b)>1e-12 ? a/b : a;
      if(mode==4) return min(a,b);
      if(mode==5) return max(a,b);
      if(mode==6) return abs(a-b);
      if(mode==7) return a+b-2*a*b;
      if(mode==9) return .5*(a+b);
      return b;
    }
  )";
  for (std::size_t i = 0; i < count; ++i) {
    const auto n = std::to_string(i);
    source += "uniform shader image"+n+"; uniform float3 rowX"+n+",rowY"+n+"; uniform float2 size"+n+";\n";
    source += "uniform float3 hue"+n+",sat"+n+",bright"+n+",flags"+n+"; uniform float strength"+n+"; uniform int blend"+n+";\n";
    source += "float sample"+n+"(float2 p) { float3 q=float3(p,1); float2 uv=float2(dot(rowX"+n+",q),dot(rowY"+n+",q));\n";
    source += "if(!all(greaterThanEqual(uv,float2(0))) || !all(lessThanEqual(uv,float2(1)))) return 0;\n";
    source += "float2 xy=clamp(uv*size"+n+"-.5,float2(0),size"+n+"-1); float2 a=floor(xy), b=min(a+1,size"+n+"-1), t=xy-a;\n";
    source += "float4 top=mix(clean(image"+n+".eval(a+.5)),clean(image"+n+".eval(float2(b.x,a.y)+.5)),t.x);\n";
    source += "float4 bottom=mix(clean(image"+n+".eval(float2(a.x,b.y)+.5)),clean(image"+n+".eval(b+.5)),t.x);\n";
    source += "return qualify(mix(top,bottom,t.y),hue"+n+",sat"+n+",bright"+n+",flags"+n+"); }\n";
  }
  source += "float4 main(float2 p) { float2 q=owner.xy+p*owner.z; float mask=1;\n";
  for (std::size_t i = 0; i < count; ++i) {
    const auto n = std::to_string(i);
    source += "{ float next=operation(mask,sample"+n+"(q),blend"+n+"); float mixed=mask+strength"+n+"*(next-mask);\n";
    source += "if(abs(mixed)<=3.402823466e38) mask=mixed; }\n";
  }
  source += "return float4(clamp(neutral+(base-neutral)*clamp(mask,0,1),low,high)*multiplier,1); }";
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
  if (!compiled.effect) std::fprintf(stderr, "Color Range Field shader: %s\n", compiled.errorText.c_str());
  cached = std::move(compiled.effect);
  return cached;
}

sk_sp<SkShader> parameters(const std::array<const core::EvaluatedColorRangeParameter*, 3>& values,
    core::Rect bounds, double scale, const std::array<float, 3>& multipliers) {
  const auto& layers = values.front()->layers;
  if (layers.size() > core::kColorRangeGpuLayers || scale <= 0) return {};
  auto effect = runtime(layers.size());
  if (!effect) return {};
  SkRuntimeEffectBuilder builder(effect);
  std::array<float, 3> base, neutral, low, high;
  for (std::size_t i = 0; i < values.size(); ++i) {
    base[i]=float(values[i]->base); neutral[i]=float(values[i]->neutral);
    low[i]=float(values[i]->minimum); high[i]=float(values[i]->maximum);
  }
  builder.uniform("base").set(base.data(), 3); builder.uniform("neutral").set(neutral.data(), 3);
  builder.uniform("low").set(low.data(), 3); builder.uniform("high").set(high.data(), 3);
  builder.uniform("multiplier").set(multipliers.data(), 3);
  const float owner[]{float(bounds.x), float(bounds.y), float(1/scale)};
  builder.uniform("owner").set(owner, 3);
  for (std::size_t i = 0; i < layers.size(); ++i) {
    const auto& layer = layers[i]; const auto& settings = layer.settings;
    auto image = field_source_image(layer.pixels);
    if (!image || layer.bounds.empty()) return {};
    const auto n = std::to_string(i);
    builder.child(("image"+n).c_str()) = image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
        SkSamplingOptions(SkFilterMode::kNearest));
    const auto uniform = [&](const char* name, std::array<float, 3> v) { builder.uniform((name+n).c_str()).set(v.data(), 3); };
    const auto& m = layer.owner_to_image; const auto& b = layer.bounds;
    uniform("rowX", {float(m.a/b.width),float(m.c/b.width),float((m.tx-b.x)/b.width)});
    uniform("rowY", {float(m.b/b.height),float(m.d/b.height),float((m.ty-b.y)/b.height)});
    const float size[]{float(layer.pixels->width),float(layer.pixels->height)};
    builder.uniform(("size"+n).c_str()).set(size, 2);
    uniform("hue", {float(settings.hue_center),float(settings.hue_width),float(settings.hue_softness)});
    uniform("sat", {float(settings.saturation_min),float(settings.saturation_max),float(settings.saturation_softness)});
    uniform("bright", {float(settings.brightness_min),float(settings.brightness_max),float(settings.brightness_softness)});
    uniform("flags", {float(settings.use_luminance),float(settings.coverage_weighted),float(layer.invert)});
    builder.uniform(("strength"+n).c_str()) = float(layer.strength);
    builder.uniform(("blend"+n).c_str()) = int(layer.blend);
  }
  return builder.makeShader();
}
} // namespace

sk_sp<SkShader> color_range_parameter_shader(const core::EvaluatedColorRangeParameter& value,
    core::Rect bounds, double scale, double multiplier) {
  return parameters({&value,&value,&value}, bounds, scale, {float(multiplier),float(multiplier),float(multiplier)});
}

sk_sp<SkShader> color_range_hsl_shader(const core::EvaluatedEffect& effect, core::Rect bounds, double scale) {
  const std::array<std::string_view,3> names{effect.colorize ? "colorize_hue" : "hue_shift",
      effect.colorize ? "colorize_saturation" : "saturation", "luminance"};
  std::array<const core::EvaluatedColorRangeParameter*,3> values{};
  for (std::size_t i = 0; i < names.size(); ++i) {
    for (const auto& map : effect.parameter_maps) if (map.property == names[i]) values[i] = map.color_range.get();
    if (!values[i] || values[i]->layers != values[0]->layers) return {};
  }
  return parameters(values, bounds, scale, {1.f/360,1,1});
}
} // namespace vecto::renderer::detail
