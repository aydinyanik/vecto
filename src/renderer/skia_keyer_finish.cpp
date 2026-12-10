#include "skia_keyer_finish.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkShader.h"
#include "include/effects/SkRuntimeEffect.h"

namespace vecto::renderer::detail {
sk_sp<SkShader> keyer_finish(const core::EvaluatedEffect& effect,core::Rect bounds,double scale,int channel,const KeyerImages& images) {
  static const auto runtime=keying_runtime(keying_color_sksl()+R"(
    uniform shader image; uniform shader plate; uniform shader raw; uniform shader pre; uniform shader matte;
    uniform shader band; uniform shader solid; uniform shader garbage;
    uniform shader spillStrength; uniform shader spillBalance; uniform shader spillLuma; uniform shader edgeMix;
    uniform float3 screenColor; uniform float3 reference; uniform float3 edgeColor; uniform float3 tuning;
    uniform float plateMix; uniform float fringeGamma; uniform float restoreFringe;
    uniform float low; uniform float high; uniform float softness;
    uniform int channel; uniform int view; uniform int spillMethod; uniform int sourceAlpha; uniform int replacement;
    uniform int solidPresent; uniform int garbagePresent; uniform int invertSolid; uniform int invertGarbage;
    uniform int solidLuminance; uniform int garbageLuminance;
    half4 main(float2 p) {
      float4 src=float4(image.eval(p));float3 c=keyerStraight(src);
      float a=clamp(float(matte.eval(p).a),0,1), original=clamp(float(raw.eval(p).a),0,1);
      float edge=pow(clamp(max(float(band.eval(p).a),4*a*(1-a)),0,1),1/fringeGamma);
      a=mix(a,original,restoreFringe*edge);
      float3 ranges=keyerRanges(keyerLuma(c),low,high,softness);
      if (view==1) return half4(a,a,a,1);
      if (view==2) {float v=float(pre.eval(p).a);return half4(v,v,v,1);}
      if (view==4) return half4(ranges,1);
      float4 sm=float4(solid.eval(p)), gm=float4(garbage.eval(p));
      float holdout=solidPresent!=0?clamp(solidLuminance!=0?dot(sm.rgb,float3(.2126,.7152,.0722)):sm.a,0,1):0;
      float reject=garbagePresent!=0?clamp(garbageLuminance!=0?dot(gm.rgb,float3(.2126,.7152,.0722)):gm.a,0,1):0;
      if (solidPresent!=0 && invertSolid!=0) holdout=1-holdout;
      if (garbagePresent!=0 && invertGarbage!=0) reject=1-reject;
      a=max(a,holdout);
      if (sourceAlpha==0) a*=src.a;
      else if (sourceAlpha==2) a=min(a+src.a,1);
      else if (sourceAlpha==3) a=max(a-src.a,0);
      a*=1-reject;
      if (src.a<=0) a=0;
      if (view==3) {
        float3 status=a<=.0001?float3(0):a>=.9999?float3(1):float3(.5);
        if (holdout>0) status=mix(status,float3(0,.6,1),holdout);
        if (reject>0) status=mix(status,float3(1,.15,0),reject);
        return half4(status,1);
      }
      if (view==5) return half4(c*a,a);
      float4 clean=float4(plate.eval(p));
      float3 bg=mix(screenColor,keyerStraight(clean),plateMix*clamp(clean.a,0,1));
      float3 recovered=c;
      if (original>.001 && original<.999) {
        float3 unmix=(c-(1-original)*bg)/original;
        recovered=mix(c,unmix,clamp(float(edgeMix.eval(p).r),0,1)*edge);
      }
      float3 neutral=max(reference,float3(.001)), balanced=recovered/neutral;
      float balance=clamp(float(spillBalance.eval(p).r),0,1);
      // Increasing suppression progressively favors the smaller alternate channel.
      float method=spillMethod==1?1:spillMethod==2?.66:spillMethod==3?.33:0;
      float excess=max(0,keyerDifference(balanced,channel,balance*method));
      float amount=spillMethod==0?0:clamp(float(spillStrength.eval(p).r)*dot(ranges,tuning),0,2);
      float removed=excess*amount;
      float3 correction=channel==0?float3(removed,0,0):channel==1?float3(0,removed,0):float3(0,0,removed);
      float3 result=(balanced-correction)*neutral;
      float lost=keyerLuma(correction*neutral);
      result+=neutral*(lost/max(keyerLuma(neutral),.001))*clamp(float(spillLuma.eval(p).r),0,1);
      if (replacement==1) result=mix(result,c,edge);
      else if (replacement==2) result=mix(result,edgeColor,edge);
      else if (replacement==3) result=mix(result,edgeColor*max(0,keyerLuma(result))/max(.001,keyerLuma(edgeColor)),edge);
      if (view==6) return half4(clamp(abs(c-result),float3(0),float3(1)),1);
      if (a<=0) return half4(0);
      return half4(clamp(result*a,float3(-65504),float3(65504)),a);
    }
  )");
  if (!runtime) return {};const auto& s=effect.delta_keyer;SkRuntimeEffectBuilder b(runtime);
  b.child("image")=keying_image(images.input);b.child("plate")=keying_image(images.plate);
  b.child("raw")=keying_image(images.raw);b.child("pre")=keying_image(images.pre);
  b.child("matte")=keying_image(images.matte);b.child("band")=keying_image(images.band);
  b.child("solid")=keying_image(images.solid);b.child("garbage")=keying_image(images.garbage);
  b.child("spillStrength")=effect_parameter(effect,"delta_keyer.spill_strength",s.spill_strength,bounds,scale);
  b.child("spillBalance")=effect_parameter(effect,"delta_keyer.spill_balance",s.spill_balance,bounds,scale);
  b.child("spillLuma")=effect_parameter(effect,"delta_keyer.spill_luma",s.spill_luma,bounds,scale);
  b.child("edgeMix")=effect_parameter(effect,"delta_keyer.edge_mix",s.edge_mix,bounds,scale);
  const auto color=[&](const char* name,core::Color value) {
    const auto c=working_color(value);b.uniform(name)=SkV3{c.fR,c.fG,c.fB};
  };
  color("screenColor",s.screen_color);color("reference",s.lock_balance?s.key_reference:s.spill_reference);color("edgeColor",s.edge_color);
  b.uniform("tuning")=s.lock_tuning?SkV3{float(s.key_shadows),float(s.key_midtones),float(s.key_highlights)}:
      SkV3{float(s.spill_shadows),float(s.spill_midtones),float(s.spill_highlights)};
  b.uniform("plateMix")=float(s.clean_plate_mix);b.uniform("fringeGamma")=float(s.fringe_gamma);
  b.uniform("restoreFringe")=float(s.restore_fringe);b.uniform("low")=float(s.range_low);
  b.uniform("high")=float(s.range_high);b.uniform("softness")=float(s.range_softness);
  b.uniform("channel")=channel;b.uniform("view")=int(s.view);b.uniform("spillMethod")=int(s.spill);
  b.uniform("sourceAlpha")=int(s.source_alpha);b.uniform("replacement")=int(s.replace);
  b.uniform("solidPresent")=int(bool(images.solid));b.uniform("garbagePresent")=int(bool(images.garbage));
  b.uniform("invertSolid")=int(s.invert_solid);b.uniform("invertGarbage")=int(s.invert_garbage);
  b.uniform("solidLuminance")=int(s.solid_luminance);b.uniform("garbageLuminance")=int(s.garbage_luminance);
  return b.makeShader();
}
} // namespace vecto::renderer::detail
