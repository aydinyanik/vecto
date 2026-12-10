#pragma once
#include "scene.hpp"
#include "vecto/core/blend_mode.hpp"
#include <cmath>
#include <glm/glm.hpp>
#if defined(__CUDACC__)
#define VECTO_PRIMARY_FN __device__ inline
#else
#define VECTO_PRIMARY_FN inline
#endif

namespace vecto::solid {
namespace primary_detail {
VECTO_PRIMARY_FN float lum(glm::vec3 c) { return glm::dot(c,glm::vec3(.30f,.59f,.11f)); }
VECTO_PRIMARY_FN float sat(glm::vec3 c) { return glm::max(c.r,glm::max(c.g,c.b))-glm::min(c.r,glm::min(c.g,c.b)); }
VECTO_PRIMARY_FN glm::vec3 set_lum(glm::vec3 c,float target) {
  c+=target-lum(c);
  const float l=lum(c),n=glm::min(c.r,glm::min(c.g,c.b)),x=glm::max(c.r,glm::max(c.g,c.b));
  if (n<0 && glm::abs(l-n)>1e-6f) c=l+(c-l)*l/(l-n);
  if (x>1 && glm::abs(x-l)>1e-6f) c=l+(c-l)*(1-l)/(x-l);
  return c;
}
VECTO_PRIMARY_FN glm::vec3 set_sat(glm::vec3 c,float target) {
  const float lo=glm::min(c.r,glm::min(c.g,c.b)),hi=glm::max(c.r,glm::max(c.g,c.b));
  return hi>lo ? (c-lo)*target/(hi-lo) : glm::vec3(0);
}
VECTO_PRIMARY_FN float burn(float d,float s) {
  return glm::abs(d-1)<=.00001f ? 1 : glm::abs(s)<=.00001f ? 0 : 1-glm::min(1.f,(1-d)/s);
}
VECTO_PRIMARY_FN float dodge(float d,float s) {
  return glm::abs(d)<=.00001f ? 0 : glm::abs(s-1)<=.00001f ? 1 : glm::min(1.f,d/(1-s));
}
VECTO_PRIMARY_FN float hard(float s,float d) { return s<.5f ? 2*s*d : 1-2*(1-s)*(1-d); }
VECTO_PRIMARY_FN float channel(float s,float d,core::BlendMode mode) {
  switch (mode) {
    case core::BlendMode::normal: case core::BlendMode::pass_through: return s;
    default: break;
  }
  // Ordinals are the same contract as skia_blend_mode.cpp's managed shader.
  switch (static_cast<unsigned>(mode)) {
    case 1: return glm::sqrt(glm::max(0.f,s*d));
    case 2: return glm::min(s,d);
    case 3: return s*d;
    case 4: return burn(d,s);
    case 5: return glm::max(0.f,s+d-1);
    case 7: return glm::max(s,d);
    case 8: return s+d-s*d;
    case 9: return dodge(d,s);
    case 12: return hard(d,s);
    case 13: {
      const float lifted=d<=.25f ? ((16*d-12)*d+4)*d : glm::sqrt(glm::max(d,0.f));
      return s<.5f ? d-(1-2*s)*d*(1-d) : d+(2*s-1)*(lifted-d);
    }
    case 14: return hard(s,d);
    case 15: return s<.5f ? burn(d,2*s) : dodge(d,2*(s-.5f));
    case 16: return glm::clamp(d+2*s-1,0.f,1.f);
    case 17: return s<.5f ? glm::min(d,2*s) : glm::max(d,2*s-1);
    case 18: return s+d>=.99999f ? 1.f : 0.f;
    case 19: return glm::abs(d-s);
    case 20: return d+s-2*d*s;
    case 21: return glm::max(0.f,d-s);
    case 22: return s<=.00001f ? 1.f : glm::min(1.f,d/s);
    case 27: return .5f*(s+d);
    case 28: return 1-glm::abs(1-s-d);
    case 29: return s>=.99999f ? 1.f : glm::min(1.f,d*d/(1-s));
    case 30: return d>=.99999f ? 1.f : glm::min(1.f,s*s/(1-d));
    case 31: return glm::clamp(.5f-2*(s-.5f)*(d-.5f),0.f,1.f);
    default: return s;
  }
}
VECTO_PRIMARY_FN float encode(float x) { return x<.0031308f ? x*12.92f : 1.055f*powf(x,1.f/2.4f)-.055f; }
VECTO_PRIMARY_FN float decode(float x) { return x<.04045f ? x/12.92f : powf((x+.055f)/1.055f,2.4f); }
}
// Shared host/device numerical implementation. No Skia objects or color clamping
// enter signed Normal replacement. Non-Normal modes match the managed blender.
VECTO_PRIMARY_FN Pixel blend_primary_pixel(Pixel source,Pixel destination,
    core::BlendMode mode,core::BlendModeSpace space) {
  const float sa=source.a,da=destination.a;
  if (mode==core::BlendMode::normal || mode==core::BlendMode::pass_through)
    return {source.r+(1-sa)*destination.r,source.g+(1-sa)*destination.g,
        source.b+(1-sa)*destination.b,sa+(1-sa)*da};
  if (mode==core::BlendMode::erase)
    return {(1-sa)*destination.r,(1-sa)*destination.g,(1-sa)*destination.b,(1-sa)*da};
  if (mode==core::BlendMode::add)
    return {glm::min(1.f,source.r+destination.r),glm::min(1.f,source.g+destination.g),
        glm::min(1.f,source.b+destination.b),glm::min(1.f,sa+da)};
  glm::vec3 s=sa>0 ? glm::vec3(source.r,source.g,source.b)/sa : glm::vec3(0);
  glm::vec3 d=da>0 ? glm::vec3(destination.r,destination.g,destination.b)/da : glm::vec3(0);
  if (space==core::BlendModeSpace::perceptual)
    for (int c=0;c<3;++c) { s[c]=primary_detail::encode(s[c]); d[c]=primary_detail::encode(d[c]); }
  glm::vec3 b;
  for (int c=0;c<3;++c) b[c]=primary_detail::channel(s[c],d[c],mode);
  using namespace primary_detail;
  const auto number=static_cast<unsigned>(mode);
  if (number==6 || number==11) {
    const bool less=glm::dot(s,glm::vec3(.2126f,.7152f,.0722f))<glm::dot(d,glm::vec3(.2126f,.7152f,.0722f));
    b=(number==6 ? less : !less) ? s : d;
  } else if (number==23) b=set_lum(set_sat(s,sat(d)),lum(d));
  else if (number==24) b=set_lum(set_sat(d,sat(s)),lum(d));
  else if (number==25) b=set_lum(s,lum(d));
  else if (number==26) b=set_lum(d,lum(s));
  if (space==core::BlendModeSpace::perceptual) for (int c=0;c<3;++c) b[c]=decode(b[c]);
  const auto color=glm::vec3(source.r,source.g,source.b)*(1-da)+
      glm::vec3(destination.r,destination.g,destination.b)*(1-sa)+b*sa*da;
  return {color.r,color.g,color.b,sa+da-sa*da};
}
}
#undef VECTO_PRIMARY_FN
