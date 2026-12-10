#include "skia_lens_distortion.hpp"
#include "skia_lens_optics.hpp"
#include "skia_effect_parameter.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/lens_distortion_mapping.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>

namespace vecto::renderer::detail {
sk_sp<SkShader> lens_distortion_shader(const core::EvaluatedEffect& effect, core::Rect bounds,
    core::Rect source, double scale, core::EvaluationQuality quality, const sk_sp<SkShader>& input) {
  static const auto runtime = [] {
    // The lens equation itself is the shared GPU text (skia_lens_optics.cpp).
    const std::string program = std::string(R"(
      uniform shader image; uniform shader k1; uniform shader k2; uniform shader k3;
      uniform shader p1; uniform shader p2; uniform shader influence;
      uniform float2 center; uniform float unit; uniform float squeeze; uniform float2 rotation;
      uniform float outputScale; uniform float fovTan; uniform float fishNorm;
      uniform int model; uniform int projection; uniform int direction; uniform int edge; uniform int quality;
      uniform float4 source; uniform float4 domain; uniform float4 limit;
    )") + lens_optics_sksl() + R"(
      bool mapping(float2 target,LensOptics s,out float2 q,out float4 jac) {
        if (direction==1) {
          Optical v=lensOptical(target,s); q=v.q; jac=v.j; return lensRegular(v);
        }
        return lensSolve(target,s,q,jac);
      }
      float2 normalizeVector(float2 p) {
        return float2(rotation.x*p.x+rotation.y*p.y,-rotation.y*p.x+rotation.x*p.y)/float2(squeeze,1/squeeze);
      }
      float2 restoreVector(float2 p) {
        p*=float2(squeeze,1/squeeze);
        return float2(rotation.x*p.x-rotation.y*p.y,rotation.y*p.x+rotation.x*p.y);
      }
      half4 sampleImage(float2 p) {
        float2 q=p-source.xy, frame=source.zw;
        if (edge==0 && (q.x<0 || q.y<0 || q.x>=frame.x || q.y>=frame.y)) return half4(0);
        if (edge==2) q=mod(q,frame);
        if (edge==3) q=frame-abs(mod(q,2*frame)-frame);
        // Transparent uses decal filtering at the actual source boundary.
        if (edge!=0) q=clamp(q,float2(.5),max(float2(.5),frame-.5));
        return image.eval(source.xy+q);
      }
      half4 main(float2 p) {
        if (p.x<domain.x || p.y<domain.y || p.x>=domain.x+domain.z || p.y>=domain.y+domain.w) return half4(0);
        if (p.x<limit.x || p.y<limit.y || p.x>=limit.x+limit.z || p.y>=limit.y+limit.w) return half4(0);
        LensOptics s; s.k=float3(k1.eval(p).r,k2.eval(p).r,k3.eval(p).r);
        s.p=float2(p1.eval(p).r,p2.eval(p).r);s.influence=clamp(float(influence.eval(p).r),0.,1.);
        s.outputScale=outputScale; s.fovTan=fovTan; s.fishNorm=fishNorm; s.model=model; s.projection=projection;
        if (s.influence==0 || (model==0 && s.k==float3(0) && s.p==float2(0) && outputScale==1))
          return sampleImage(p);
        float2 q; float4 jac;
        if (!mapping(normalizeVector((p-center)/unit),s,q,jac)) return half4(0);
        q=center+unit*restoreVector(q);
        float2 dx=restoreVector(lensMul(jac,normalizeVector(float2(1,0))));
        float2 dy=restoreVector(lensMul(jac,normalizeVector(float2(0,1))));
        float footprint=max(length(dx),length(dy));
        if (quality==0 || footprint<=1.25) return sampleImage(q);
        // Bounded anisotropic pixel-footprint integration. No readback or color
        // unpremultiplication; extended-range RGB survives every tap.
        int count=int(clamp(ceil(footprint),2.,4.)); half4 sum=half4(0);
        for (int y=0;y<4;++y) for (int x=0;x<4;++x) {
          if (x>=count || y>=count) continue;
          float2 offset=(float2(x,y)+.5)/float(count)-.5;
          sum+=sampleImage(q+dx*offset.x+dy*offset.y);
        }
        return sum/half(count*count);
      }
    )";
    const auto result = SkRuntimeEffect::MakeForShader(SkString(program.c_str()));
    if (!result.effect) std::fprintf(stderr,"Lens Distortion shader: %s\n",result.errorText.c_str());
    return result.effect;
  }();
  if (!effect.lens_source_bounds.empty()) source=effect.lens_source_bounds;
  const auto reference=effect.lens_reference_bounds.empty()?source:effect.lens_reference_bounds;
  if (!runtime || !input || source.empty() || reference.empty()) return nullptr;
  const auto& s=effect.lens_distortion;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image")=input;
  for (const auto& property:core::lens_distortion_properties()) if (property.spatial) {
    const auto parameter=effect_parameter(effect,property.id,property.read(s),bounds,scale);
    if (!parameter) return nullptr;
    builder.child(std::string(property.id.substr(std::string_view("lens_distortion.").size())))=parameter;
  }
  builder.uniform("center")=SkV2{float((reference.x+reference.width/2+s.center_x-bounds.x)*scale),
      float((reference.y+reference.height/2+s.center_y-bounds.y)*scale)};
  builder.uniform("unit")=float(std::max(1.e-6,std::min(reference.width,reference.height)*.5*s.lens_scale)*scale);
  builder.uniform("squeeze")=float(std::sqrt(s.squeeze));
  const double angle=s.axis_angle*std::numbers::pi/180., fov=s.fov*std::numbers::pi/360.;
  builder.uniform("rotation")=SkV2{float(std::cos(angle)),float(std::sin(angle))};
  builder.uniform("outputScale")=float(s.output_scale);
  builder.uniform("fovTan")=float(std::tan(fov));
  builder.uniform("fishNorm")=float(s.projection==core::LensProjection::equisolid?2*std::sin(fov/2):fov);
  builder.uniform("model")=int(s.model);builder.uniform("projection")=int(s.projection);
  builder.uniform("direction")=int(s.direction);builder.uniform("edge")=int(s.edge);
  builder.uniform("quality")=quality==core::EvaluationQuality::interactive?0:1;
  const auto rect=[&](core::Rect r) {return SkV4{float((r.x-bounds.x)*scale),float((r.y-bounds.y)*scale),float(r.width*scale),float(r.height*scale)};};
  builder.uniform("source")=rect(source);
  builder.uniform("limit")=rect(core::lens_distortion_output_limit(s,source));
  builder.uniform("domain")=rect(s.bounds==core::LensBounds::crop?source:effect.lens_output_bounds.empty()?bounds:effect.lens_output_bounds);
  return builder.makeShader();
}
sk_sp<SkShader> lens_distortion_shader(const core::EvaluatedEffect& effect,core::Rect bounds,
    core::Rect source,double scale,core::EvaluationQuality quality,const sk_sp<SkImage>& input,double input_scale) {
  if(!input)return nullptr;
  const auto matrix=SkMatrix::Scale(float(1/input_scale),float(1/input_scale));
  const auto shader=input->makeShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear),input_scale==1?nullptr:&matrix);
  return lens_distortion_shader(effect,bounds,source,scale,quality,shader);
}
} // namespace vecto::renderer::detail
