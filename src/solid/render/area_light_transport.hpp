#pragma once
#include "scene.hpp"
#include "openpbr_bridge.hpp"
#include "ray_camera.hpp"

namespace vecto::solid {
// The panel's visible/reflected appearance is a local emission profile, not a
// view-dependent section through its illumination cone.
SOLID_DEVICE inline AreaLight area_light_appearance(AreaLight light) {
  light.spread_sine=1;light.spread_cosine=0;return light;
}
// Inverse parallelogram coordinates retain the authored profile under scale/shear.
SOLID_DEVICE inline glm::vec2 area_light_uv(const AreaLight& light,glm::vec3 point) {
  const auto u=v(light.half_u),w=v(light.half_v),n=glm::cross(u,w),offset=point-v(light.center);
  return {glm::dot(glm::cross(offset,w),n)/glm::dot(n,n),
          glm::dot(glm::cross(u,offset),n)/glm::dot(n,n)};
}
SOLID_DEVICE inline float area_light_profile(const AreaLight& light,glm::vec2 uv) {
  if (glm::abs(uv.x)>1 || glm::abs(uv.y)>1) return 0;
  if (!light.scrim) return 1;
  const auto edge=light.feather>0 ? glm::smoothstep(glm::vec2(0),glm::vec2(light.feather),
      glm::vec2(1)-glm::abs(uv)) : glm::vec2(1);
  // Each smoothstep edge has mean 1-feather/2. Odd tilt terms integrate to zero
  // against the even edge profile, so total radiant power stays unchanged.
  const auto mean=1-light.feather*.5f;
  return edge.x*edge.y*(1+light.tilt_u*uv.x)*(1+light.tilt_v*uv.y)/(mean*mean);
}
SOLID_DEVICE inline float area_light_disk_radius(const AreaLight& light,float height) {
  return light.spread_cosine>0 ? height*light.spread_sine/light.spread_cosine : -1.f;
}
SOLID_DEVICE inline bool area_light_use_disk(const AreaLight& light,float radius) {
  return radius>=0 && radius<glm::sqrt(light.area/3.14159265358979323846f);
}
struct AreaLightSample {
  glm::vec3 position{},direction{};
  float weight{},inverse_pdf{};
};
SOLID_DEVICE inline AreaLightSample sample_area_light(const AreaLight& light,glm::vec3 point,
    unsigned count,const SobolSampleGroup& samples) {
  constexpr float pi=3.14159265358979323846f;
  AreaLightSample sample;
  const auto normal=v(light.normal);
  const auto height=glm::dot(point-v(light.center),normal);
  if (!(height>0)) return sample;
  const auto projection=point-height*normal;
  if (light.spread_sine==0) {
    sample.position=projection; sample.direction=-normal;
    sample.weight=pi*float(count)*area_light_profile(light,area_light_uv(light,projection));
    return sample; // Delta direction: finite panel footprint, no continuous BSDF MIS.
  }
  const auto radius=area_light_disk_radius(light,height);
  const bool disk=area_light_use_disk(light,radius);
  const auto a=samples.value(0),b=samples.value(1);
  if (disk) {
    const auto x=glm::normalize(v(light.half_u)),y=glm::cross(normal,x);
    const auto r=radius*glm::sqrt(a),angle=2*pi*b;
    sample.position=projection+r*(glm::cos(angle)*x+glm::sin(angle)*y);
  } else sample.position=v(light.center)+(2*a-1)*v(light.half_u)+(2*b-1)*v(light.half_v);
  const auto offset=sample.position-point;
  const auto distance=glm::length(offset),cosine=height/distance;
  if (!disk && cosine<light.spread_cosine) return sample;
  sample.direction=offset/distance;
  const auto profile=area_light_profile(light,area_light_uv(light,sample.position));
  // Sample the smaller of the cone's footprint and the panel. Reject samples
  // outside their intersection. This remains efficient as spread approaches zero.
  if (disk) {
    const auto relative_radius=radius/distance;
    sample.inverse_pdf=pi*relative_radius*relative_radius*cosine*float(count);
    sample.weight=pi*cosine*cosine*cosine*float(count)*profile/
        (light.spread_cosine*light.spread_cosine);
  } else {
    sample.inverse_pdf=(light.area/distance)/distance*cosine*float(count);
    sample.weight=sample.inverse_pdf*profile/(light.spread_sine*light.spread_sine);
  }
  return sample;
}
SOLID_DEVICE inline float area_light_hit_weight(const AreaLight& light,glm::vec3 point,
    glm::vec3 outgoing,float distance,unsigned count,bool nee,float bsdf_pdf) {
  const auto cosine=glm::dot(v(light.normal),outgoing);
  // A delta emitter has no finite radiance along a continuously sampled ray.
  if (light.spread_sine==0 || cosine<=0 || cosine<light.spread_cosine) return 0;
  const auto profile=area_light_profile(light,area_light_uv(light,point));
  if (!nee) return profile/(light.spread_sine*light.spread_sine);
  const auto radius=area_light_disk_radius(light,distance*cosine);
  const auto inverse_pdf_over_sine=area_light_use_disk(light,radius) ?
      3.14159265358979323846f*cosine*cosine*cosine*float(count)*light.spread_sine/
          (light.spread_cosine*light.spread_cosine) :
      (light.area/distance)/distance*cosine*float(count)/light.spread_sine;
  const auto ratio_over_sine=bsdf_pdf*inverse_pdf_over_sine;
  const auto ratio=ratio_over_sine*light.spread_sine;
  if (ratio>1) {
    const auto inverse=1/ratio;
    return profile/((1+inverse*inverse)*light.spread_sine*light.spread_sine);
  }
  return profile*ratio_over_sine*ratio_over_sine/(1+ratio*ratio);
}
}
