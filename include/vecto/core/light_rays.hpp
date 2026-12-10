#pragma once
#include "vecto/core/projected_shadow.hpp"

namespace vecto::core {
// Light Rays shares Projected Shadow's owner-local direction and penumbra model.
// Its origin remains fixed while Direction turns the cone or parallel beam plane.
template<class Effect>
[[nodiscard]] ProjectedShadowLayout light_ray_projection(const Effect& effect,Rect source) noexcept {
  auto layout=projected_shadow_layout(effect,source);
  layout.origin=layout.light={source.x+source.width*.5+effect.projected_light_x,
                              source.y+source.height*.5+effect.projected_light_y};
  layout.width=source.width;layout.fan=1;layout.skew=0;layout.separation=0;
  return layout;
}
template<class Effect>
[[nodiscard]] Rect light_ray_bounds(const Effect& effect,Rect source,double reach,double softness) noexcept {
  auto layout=light_ray_projection(effect,source);layout.length=reach;layout.base_sigma=softness;
  // Reach begins at each emitter, including sources far from an off-canvas light.
  const double pad=3*layout.sigma(reach);
  if(effect.projected_perspective)
    return {source.x-reach-pad,source.y-reach-pad,source.width+2*(reach+pad),source.height+2*(reach+pad)};
  const double dx=layout.direction.x*reach,dy=layout.direction.y*reach;
  return {source.x+std::min(0.,dx)-pad,source.y+std::min(0.,dy)-pad,
      source.width+std::abs(dx)+2*pad,source.height+std::abs(dy)+2*pad};
}
} // namespace vecto::core
