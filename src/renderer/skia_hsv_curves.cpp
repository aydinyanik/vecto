#include "skia_hsv_curves.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_render_caches.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <stdexcept>
#include <string>

namespace vecto::renderer::detail {
namespace {
sk_sp<SkShader> curve_table(const core::HsvCurvesSettings& settings) {
  struct Entry { decltype(settings.curves) curves; bool full{}; sk_sp<SkShader> shader; };
  struct Cache { std::array<Entry, 16> entries; std::size_t next{}; };
  auto& cache = render_caches().get<Cache>(); // 16 × 32 KiB at most; bounded per renderer
  const bool full = full_precision_active();
  for (const auto& entry : cache.entries)
    if (entry.shader && entry.full == full && entry.curves == settings.curves) return entry.shader;
  std::array<SkColor4f, 2048> pixels{};
  for (std::size_t i = 0; i < 1024; ++i) {
    std::array<float, 6> values{};
    for (std::size_t channel = 0; channel < values.size(); ++channel)
      values[channel] = float(core::sample_hsv_curve(settings.curves[channel], double(i) / 1023, channel < 3));
    pixels[i] = {values[0], values[1], values[2], values[3]};
    pixels[i + 1024] = {values[4], values[5], 0, 1};
  }
  const auto info = SkImageInfo::Make(1024, 2, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  auto table = precise_raster_image(SkPixmap(info, pixels.data(), 1024 * sizeof(SkColor4f)));
  if (!table) return {};
  auto shader = table->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions(SkFilterMode::kLinear));
  cache.entries[cache.next] = {settings.curves, full, shader};
  cache.next = (cache.next + 1) % cache.entries.size();
  return shader;
}
sk_sp<SkRuntimeEffect> program() {
  static const auto result = [] {
    auto compiled = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + R"(
      uniform shader inputImage; uniform shader curves;
      uniform shader hh; uniform shader hs; uniform shader hb;
      uniform shader ls; uniform shader ss; uniform shader sb; uniform shader rangeShift;
      uniform float4 enabledFirst; uniform float2 enabledLast;
      uniform float neutralProtection; uniform float shadowProtection;
       uniform float preserveLuminance; uniform float exposure; uniform float preview; uniform float opacity;
      float encode(float v) { float a=abs(v); return sign(v)*(a<=.0031308?12.92*a:1.055*pow(a,1.0/2.4)-.055); }
      float decode(float v) { float a=abs(v); return sign(v)*(a<=.04045?a/12.92:pow((a+.055)/1.055,2.4)); }
      float3 hsv(float3 c) {
        float high=max(c.r,max(c.g,c.b)), low=min(c.r,min(c.g,c.b)), chroma=high-low, h=0;
        if(chroma>1e-12) {
          h=high==c.r?(c.g-c.b)/chroma:high==c.g?(c.b-c.r)/chroma+2:(c.r-c.g)/chroma+4;
          h=fract(h/6);
        }
        return float3(h,high>1e-12?chroma/high:0,high);
      }
      float3 rgb(float3 c) {
        float3 p=abs(fract(c.xxx+float3(0,2.0/3,1.0/3))*6-3);
        return c.z*mix(float3(1),clamp(p-1,0,1),c.y);
      }
      half4 main(float2 p) {
        half4 original=inputImage.eval(p);
        float w=lightWeight(float4(original));
        if(w<=0) return original;
        float3 linear=float3(original.rgb)/w;
        float luma=dot(linear,float3(.2126,.7152,.0722));
        float3 encoded=float3(encode(linear.r),encode(linear.g),encode(linear.b));
        float3 components=hsv(encoded);
        float hue=fract(components.x-rangeShift.eval(p).r/360);
        float4 hueCurves=float4(curves.eval(float2(hue*1023+.5,.5)));
        float lumaCurve=curves.eval(float2(clamp(luma,0,1)*1023+.5,.5)).a;
        float2 satCurves=float2(curves.eval(float2(clamp(components.y,0,1)*1023+.5,1.5)).rg);
        float chromaGate=neutralProtection>0?smoothstep(0,neutralProtection,max(components.y,0)):1;
        float shadowGate=shadowProtection>0?smoothstep(0,shadowProtection,max(luma,0)):1;
        float dh=hueCurves.r*hh.eval(p).r*enabledFirst.r*chromaGate*shadowGate;
        float ds=(hueCurves.g*hs.eval(p).r*enabledFirst.g*chromaGate+
          lumaCurve*ls.eval(p).r*enabledFirst.a+satCurves.r*ss.eval(p).r*enabledLast.r)*shadowGate;
        float db=(hueCurves.b*hb.eval(p).r*enabledFirst.b*chromaGate+
          satCurves.g*sb.eval(p).r*enabledLast.g)*shadowGate;
        if(preview>.5) {
          float mask=clamp(max(abs(dh),max(abs(ds),abs(db)))*opacity,0,1);
          return half4(half3(mask*w),original.a);
        }
        if(dh==0 && ds==0 && db==0) return original;
        if(dh==0 && ds==0 && exposure>.5) return half4(half3(linear*exp2(4*db)*w),original.a);
        components.x=fract(components.x+dh*.5);
        components.y=max(0,components.y*max(0,1+ds));
        float3 changed=rgb(components);
        float3 corrected=float3(decode(changed.r),decode(changed.g),decode(changed.b));
        float correctedLuma=dot(corrected,float3(.2126,.7152,.0722));
        if(preserveLuminance>.5 && luma>0 && correctedLuma>1e-12) corrected*=luma/correctedLuma;
        if(exposure>.5) corrected*=exp2(4*db);
        else if(db!=0) {
          float3 valueColor=hsv(float3(encode(corrected.r),encode(corrected.g),encode(corrected.b)));
          valueColor.z+=db; changed=rgb(valueColor);
          corrected=float3(decode(changed.r),decode(changed.g),decode(changed.b));
        }
        return half4(half3(corrected*w),original.a);
      }
    )").c_str()));
    if (!compiled.effect) throw std::runtime_error(std::string("HSV Curves shader: ") + compiled.errorText.c_str());
    return compiled.effect;
  }();
  return result;
}
}
sk_sp<SkShader> hsv_curves_shader(const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input, const std::array<sk_sp<SkShader>, 7>& parameters) {
  if (!input || std::ranges::any_of(parameters, [](const auto& shader) { return !shader; })) return {};
  auto table = curve_table(effect.hsv); if (!table) return {};
  SkRuntimeShaderBuilder builder(program());
  builder.child("inputImage") = input->makeRawShader(SkSamplingOptions(SkFilterMode::kNearest));
  builder.child("curves") = table;
  constexpr std::array names{"hh", "hs", "hb", "ls", "ss", "sb", "rangeShift"};
  for (std::size_t i = 0; i < names.size(); ++i) builder.child(names[i]) = parameters[i];
  const auto enabled = core::hsv_curve_enabled(effect.hsv);
  const float first[]{float(enabled[0]), float(enabled[1]), float(enabled[2]), float(enabled[3])};
  const float last[]{float(enabled[4]), float(enabled[5])};
  builder.uniform("enabledFirst").set(first, 4); builder.uniform("enabledLast").set(last, 2);
  builder.uniform("neutralProtection") = float(effect.hsv.protect_neutrals);
  builder.uniform("shadowProtection") = float(effect.hsv.protect_shadows);
  builder.uniform("preserveLuminance") = float(effect.hsv.preserve_luminance);
  builder.uniform("exposure") = float(effect.hsv.exposure);
  builder.uniform("preview") = float(effect.hsv_preview);
  builder.uniform("opacity") = float(effect.opacity);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
