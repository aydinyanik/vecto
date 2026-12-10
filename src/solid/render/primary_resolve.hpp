#pragma once
#include "primary_contribution.hpp"
#include "primary_blend_device.hpp"
#include "vecto/color/rgb_space.hpp"
#if defined(__CUDACC__)
#define VECTO_RESOLVE_FN __device__ inline
#else
#define VECTO_RESOLVE_FN inline
#endif
namespace vecto::solid {
VECTO_RESOLVE_FN Pixel primary_convert(Pixel p, color::RgbMatrix m) {
  return {m.m[0]*p.r+m.m[1]*p.g+m.m[2]*p.b,
          m.m[3]*p.r+m.m[4]*p.g+m.m[5]*p.b,
          m.m[6]*p.r+m.m[7]*p.g+m.m[8]*p.b,p.a};
}
// Depth is measured along one camera sample. Insertion sorting a bounded span is
// deterministic on both backends; stable paint ties put later paint in front.
VECTO_RESOLVE_FN ResolvedPrimarySample resolve_primary_records(Pixel prefix,PrimaryContribution* records,
    unsigned count,const PrimaryReceiverContribution* receivers,unsigned receiver_count,core::BlendModeSpace space,
    color::RgbMatrix to_working = color::kIdentityRgbMatrix,
    color::RgbMatrix from_working = color::kIdentityRgbMatrix, Pixel receiver_backdrop = {}) {
  for (unsigned i=1;i<count;++i) {
    const auto value=records[i];unsigned at=i;
    while (at && (records[at-1].camera_depth<value.camera_depth ||
        (records[at-1].camera_depth==value.camera_depth && records[at-1].paint_tie>value.paint_tie))) {
      records[at]=records[at-1];--at;
    }
    records[at]=value;
  }
  ResolvedPrimarySample result;
  result.color=result.artwork=primary_convert(prefix,to_working);
  receiver_backdrop=primary_convert(receiver_backdrop,to_working);
  for (unsigned i=0;i<count;++i) {
    const auto& record=records[i];
    Pixel source=primary_convert(record.radiance,to_working);
    if (record.operation==PrimaryOperation::receiver && record.receiver_payload<receiver_count) {
      const auto& receiver=receivers[record.receiver_payload];
      const auto& lighting=receiver.lighting;
      const auto b=primary_convert({lighting.baseline.x,lighting.baseline.y,lighting.baseline.z,0},to_working);
      const auto l=primary_convert({lighting.with_objects.x,lighting.with_objects.y,lighting.with_objects.z,0},to_working);
      const glm::vec3 baseline(b.r,b.g,b.b), lit(l.r,l.g,l.b);
      glm::vec3 shadow(0);
      for (int c=0;c<3;++c) if (baseline[c]>1e-8f) shadow[c]=glm::clamp((baseline[c]-lit[c])/baseline[c],0.f,1.f);
      const auto added=glm::max(lit-baseline,glm::vec3(0));
      const float alpha=receiver.shadows_on_transparent ? glm::max(shadow.x,glm::max(shadow.y,shadow.z)) : 0;
      const float through=1-result.color.a;
      const Pixel target{result.color.r+receiver_backdrop.r*through,result.color.g+receiver_backdrop.g*through,
          result.color.b+receiver_backdrop.b*through,result.color.a+receiver_backdrop.a*through};
      const auto rgb=(alpha-shadow)*glm::vec3(target.r,target.g,target.b)+
          (receiver.shadows_on_transparent ? (alpha-shadow)*(1-target.a) : glm::vec3(0))+added;
      source={rgb.r,rgb.g,rgb.b,alpha};
    }
    source.r*=record.opacity;source.g*=record.opacity;source.b*=record.opacity;source.a*=record.opacity;
    result.color=blend_primary_pixel(source,result.color,record.blend,space);
    if (record.operation!=PrimaryOperation::artwork) result.guide=record.guide;
    if (record.operation==PrimaryOperation::artwork)
      result.artwork=blend_primary_pixel(source,result.artwork,record.blend,space);
    else if (record.operation==PrimaryOperation::surface) {
      // Preserve deterministic paint while keeping all stochastic RGB signed.
      const float transmission=1-source.a;
      result.artwork.r*=transmission;result.artwork.g*=transmission;result.artwork.b*=transmission;
      result.artwork.a*=transmission;
      result.guide=record.guide;
    }
  }
  result.color=primary_convert(result.color,from_working);
  result.artwork=primary_convert(result.artwork,from_working);
  result.residual={result.color.r-result.artwork.r,result.color.g-result.artwork.g,result.color.b-result.artwork.b,0};
  return result;
}
}
#undef VECTO_RESOLVE_FN
