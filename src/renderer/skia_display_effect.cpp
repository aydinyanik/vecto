#include "skia_display_effect.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
namespace vecto::renderer::detail {
namespace {
constexpr auto source=R"(
uniform shader image;
uniform float4 basis; uniform float2 translation;
uniform float4 inverseBasis; uniform float2 inverseTranslation;
uniform float2 origin; uniform float pixelScale; uniform float footprint;
uniform float seconds; uniform float seed; uniform float rowAnchor;
uniform int maskLayout; uniform int sampling;
uniform float spacing;
uniform shader thicknessMap;
uniform shader scan_strengthMap;
uniform shader softnessMap;
uniform shader phaseMap;
uniform float cell_size;
uniform float aspect;
uniform shader gapMap;
uniform shader roundingMap;
uniform shader cell_strengthMap;
uniform float pitch;
uniform shader separationMap;
uniform shader subpixel_strengthMap;
uniform shader brightnessMap;
uniform shader contrastMap;
uniform shader tint_amountMap;
uniform shader tint_hueMap;
uniform shader tint_saturationMap;
uniform shader emissionMap;
uniform shader phosphorMap;
uniform shader band_positionMap;
uniform shader band_widthMap;
uniform shader band_strengthMap;
uniform float band_speed;
uniform shader flickerMap;
uniform float signal_rate;
uniform shader row_offsetMap;
uniform shader row_dropoutMap;
uniform shader cell_dropoutMap;

float2 pattern(float2 p) {
  float2 q=p/pixelScale+origin;
  return float2(dot(basis.xy,q),dot(basis.zw,q))+translation;
}
float2 raster(float2 q) {
  return (float2(dot(inverseBasis.xy,q),dot(inverseBasis.zw,q))+inverseTranslation-origin)*pixelScale;
}
float randomValue(float2 v) {
  float3 p=fract(float3(v.x,v.y,v.x)*.1031+seed*.0137);
  p+=dot(p,p.yzx+33.33);
  return fract((p.x+p.y)*p.z);
}
// Integral of a centered unit-period rectangular pulse. Convolution with the
// pixel footprint preserves average energy rather than aliasing narrow stripes.
float integral(float x,float width) {
  float v=x+.5*width;
  return floor(v)*width+min(fract(v),width);
}
float pulse(float x,float width,float filterWidth) {
  float w=clamp(width,0,1), f=max(filterWidth,.0001);
  if(f>=1) return w; // Below one pixel per period, retain only the mean coverage.
  return clamp((integral(x+.5*f,w)-integral(x-.5*f,w))/f,0,1);
}
float3 hueColor(float hue,float saturation) {
  float3 rgb=clamp(abs(fract(hue/360+float3(0,2./3,1./3))*6-3)-1,0,1);
  return mix(float3(1),rgb,saturation);
}
float4 main(float2 p) {
  float4 original=image.eval(p);
  float w=lightWeight(original);
  if(w<=0) return original;
  float2 q=pattern(p);
  float row=floor(q.y/spacing);
  float2 rp=raster(float2(rowAnchor,(row+.5)*spacing));
  float tick=floor(seconds*signal_rate);
  float shift=(randomValue(float2(row,tick))- .5)*2*row_offsetMap.eval(rp).r;
  float2 cellSize=float2(cell_size,cell_size*aspect);
  float2 cell=floor(q/cellSize);
  float2 cp=raster((cell+.5)*cellSize);
  float2 sampleQ=sampling==1 ? (cell+.5)*cellSize : q;
  sampleQ.x+=shift;
  float2 at=raster(sampleQ);
  float radius=phosphorMap.eval(p).r;
  float4 source=image.eval(at)*.4;
  source+=image.eval(raster(sampleQ+float2(radius,0)))*.15;
  source+=image.eval(raster(sampleQ-float2(radius,0)))*.15;
  source+=image.eval(raster(sampleQ+float2(0,radius)))*.15;
  source+=image.eval(raster(sampleQ-float2(0,radius)))*.15;
  float3 rgb=lightStraight(source,.00001);
  rgb=max((rgb-.18)*contrastMap.eval(p).r+.18,0);
  float luminance=dot(rgb,float3(.2126,.7152,.0722));
  rgb=mix(rgb,luminance*hueColor(tint_hueMap.eval(p).r,tint_saturationMap.eval(p).r),tint_amountMap.eval(p).r);
  float line=pulse(q.y/spacing+phaseMap.eval(p).r,thicknessMap.eval(p).r,
      footprint/spacing+softnessMap.eval(p).r);
  float modulation=1-scan_strengthMap.eval(p).r*line;
  float gap=gapMap.eval(p).r;
  float2 halfSize=.5*cellSize*(1-gap);
  float radiusCell=min(halfSize.x,halfSize.y)*roundingMap.eval(p).r;
  float2 distanceCell=abs(q-(cell+.5)*cellSize)-halfSize+radiusCell;
  float distance=length(max(distanceCell,0))+min(max(distanceCell.x,distanceCell.y),0)-radiusCell;
  float coverage=1-smoothstep(-.5*footprint,.5*footprint,distance);
  float average=max(0,((1-gap)*(1-gap)-(.85840735*radiusCell*radiusCell)/(cellSize.x*cellSize.y)));
  coverage=mix(coverage,average,smoothstep(.5,1.5,footprint/min(cellSize.x,cellSize.y)));
  if(gap>=1) coverage=0;
  modulation*=mix(1,coverage,cell_strengthMap.eval(p).r);
  float separation=separationMap.eval(p).r;
  float stripeWidth=(1-separation)/3;
  float3 mask;
  if(maskLayout<2) {
    mask=float3(pulse(q.x/pitch-1./6,stripeWidth,footprint/pitch),
                pulse(q.x/pitch-.5,stripeWidth,footprint/pitch),
                pulse(q.x/pitch-5./6,stripeWidth,footprint/pitch));
    if(maskLayout==1) mask=mask.bgr;
  } else {
    float rowPitch=pitch*(maskLayout==2 ? .33333333 : .66666667);
    float maskRow=floor(q.y/rowPitch);
    float x=q.x/pitch+mod(maskRow,2)*.5;
    float y=fract(q.y/rowPitch)-.5;
    float3 dx=abs(fract(float3(x)-float3(1./6,.5,5./6)+.5)-.5)*3;
    if(maskLayout==2) {
      float3 dist=sqrt(dx*dx+float3(y*y));
      mask=1-smoothstep(float3(.5*(1-separation)-footprint/pitch),
          float3(.5*(1-separation)+footprint/pitch),dist);
      mask=mix(mask,float3(.26179939*(1-separation)*(1-separation)),smoothstep(.25,.8,footprint/pitch));
    } else {
      mask=float3(pulse(x-1./6,stripeWidth,footprint/pitch),
                  pulse(x-.5,stripeWidth,footprint/pitch),
                  pulse(x-5./6,stripeWidth,footprint/pitch));
      mask*=pulse(y,1-separation,footprint/rowPitch);
    }
  }
  if(separation>=1) mask=float3(0);
  rgb*=mix(float3(1),mask,subpixel_strengthMap.eval(p).r);
  float bandDelta=(q.y-band_positionMap.eval(p).r-seconds*band_speed)/max(band_widthMap.eval(p).r*.5,.0001);
  float band=1-smoothstep(0,1,abs(bandDelta));
  float flicker=1-flickerMap.eval(p).r*randomValue(float2(tick,17));
  float damagedRow=step(row_dropoutMap.eval(rp).r,randomValue(float2(row,tick+31)));
  float deadCell=step(cell_dropoutMap.eval(cp).r,randomValue(cell+float2(79,113)));
  modulation*=damagedRow*deadCell*flicker;
  rgb*=modulation*brightnessMap.eval(p).r*(1+band*band_strengthMap.eval(p).r)*(1+emissionMap.eval(p).r);
  return float4(rgb*w,original.a);
}
)";
}
sk_sp<SkShader> display_shader(const core::EvaluatedEffect& effect, core::Rect bounds, double scale,
    const sk_sp<SkImage>& input) {
  if(!input || scale<=0) return nullptr;
  static const auto runtime=[] {
    auto result=SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl)+source).c_str()));
    if(!result.effect) std::fprintf(stderr,"Display: %s\n",result.errorText.c_str());
    return result.effect;
  }();
  if(!runtime) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image")=input->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear));
  const auto& settings=effect.display;
  for(const auto& field : core::kDisplayParameters) {
    const auto name=std::string(field.property.substr(8));
    if(field.spatial) {
      auto parameter=effect_parameter(effect,field.property,settings.*field.member,bounds,scale);
      if(!parameter) return nullptr;
      builder.child((name+"Map").c_str())=std::move(parameter);
    } else if(name!="angle") builder.uniform(name.c_str())=float(settings.*field.member);
  }
  const auto world=settings.space==core::DisplaySpace::world ? effect.display_to_world : core::AffineTransform{};
  const double angle=settings.angle*3.14159265358979323846/180;
  const double c=std::cos(angle), s=std::sin(angle);
  const core::AffineTransform transform{c*world.a+s*world.b,-s*world.a+c*world.b,
      c*world.c+s*world.d,-s*world.c+c*world.d,c*world.tx+s*world.ty,-s*world.tx+c*world.ty};
  const auto inverse=core::inverse(transform);
  if(!inverse) return nullptr;
  const std::array<float,4> basis{float(transform.a),float(transform.c),float(transform.b),float(transform.d)};
  const std::array<float,4> inverseBasis{float(inverse->a),float(inverse->c),float(inverse->b),float(inverse->d)};
  const std::array<float,2> translation{float(transform.tx),float(transform.ty)}, inverseTranslation{float(inverse->tx),float(inverse->ty)};
  const std::array<float,2> origin{float(bounds.x),float(bounds.y)};
  builder.uniform("basis").set(basis.data(),4); builder.uniform("translation").set(translation.data(),2);
  builder.uniform("inverseBasis").set(inverseBasis.data(),4); builder.uniform("inverseTranslation").set(inverseTranslation.data(),2);
  builder.uniform("origin").set(origin.data(),2); builder.uniform("pixelScale")=float(scale);
  builder.uniform("footprint")=float(std::max(std::hypot(transform.a,transform.b),std::hypot(transform.c,transform.d))/scale);
  builder.uniform("rowAnchor")=float(transform.a*(bounds.x+bounds.width*.5)+transform.c*(bounds.y+bounds.height*.5)+transform.tx);
  builder.uniform("seconds")=float(effect.display_seconds); builder.uniform("seed")=float(settings.seed);
  builder.uniform("maskLayout")=int(settings.layout); builder.uniform("sampling")=int(settings.sampling);
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
