#pragma once
#include "vecto/core/evaluated_effect.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
[[nodiscard]] inline bool effect_reads_backdrop(const EvaluatedEffect& effect) noexcept {
  if (!effect.enabled || effect.opacity<=0) return false;
  if (effect.type==EffectType::surface_map)
    return effect.surface_map.source==SurfaceMapSource::artwork_behind;
  if (effect.type==EffectType::light_wrap)
    return effect.light_wrap.source==LightWrapSource::artwork_behind;
  if (effect.type==EffectType::seamless_blend) return true;
  return effect.type==EffectType::chromatic_aberration && effect.chromatic_aberration_background_aware &&
      (effect.chromatic_aberration_distance>0 || !effect.parameter_maps.empty());
}
template<class Styles> [[nodiscard]] bool reads_effect_backdrop(const Styles& styles) noexcept {
  for (const auto& style:styles) for (const auto& effect:style.effects)
    if (effect_reads_backdrop(effect)) return true;
  return false;
}
// Owner-local sampling support, distinct from output/coverage bounds. The
// renderer clips its GPU copy to the current compositing layer's device bounds.
[[nodiscard]] inline Rect surface_map_sampling_bounds(const EvaluatedEffect& effect,Rect bounds) {
  const auto range=[&](std::string_view property,double base) {
    for (const auto& map:effect.parameter_maps) if (map.property==property) return std::pair{map.support_minimum,map.support_maximum};
    return std::pair{base,base};
  };
  const auto& s=effect.surface_map;
  const auto thickness=range("surface_map.thickness",s.thickness).second;
  const auto roughness=range("surface_map.roughness",s.roughness).second;
  const auto scale=std::max(.01,range("surface_map.scale",s.scale).first);
  const auto x=range("surface_map.offset_x",s.offset_x),y=range("surface_map.offset_y",s.offset_y);
  // Snell displacement <= 4*thickness for the supported IOR/dispersion range.
  const auto radius=(std::hypot(bounds.width,bounds.height)*.5+4*thickness+roughness+
      std::hypot(std::max(std::abs(x.first),std::abs(x.second)),std::max(std::abs(y.first),std::abs(y.second))))/scale;
  return {bounds.x+bounds.width*.5-radius,bounds.y+bounds.height*.5-radius,2*radius,2*radius};
}
// Light Wrap gathers light just outside the edge: the largest softness kernel
// (3 sigma = 1.5 radius) plus one owner unit of edge placement.
[[nodiscard]] inline Rect light_wrap_sampling_bounds(const EvaluatedEffect& effect,Rect bounds) {
  double softness=effect.light_wrap.softness;
  for (const auto& map:effect.parameter_maps) if (map.property=="light_wrap.softness")
    softness=std::max({softness,map.support_maximum,map.maximum});
  const double pad=std::max(0.,softness)*1.5+1;
  return {bounds.x-pad,bounds.y-pad,bounds.width+2*pad,bounds.height+2*pad};
}
// Seamless Blend pins its solve to the backdrop one pixel outside the coverage;
// two owner units keep that ring inside the capture at ordinary zoom levels.
[[nodiscard]] inline Rect seamless_blend_sampling_bounds(Rect bounds) {
  constexpr double pad=2;
  return {bounds.x-pad,bounds.y-pad,bounds.width+2*pad,bounds.height+2*pad};
}
[[nodiscard]] inline Rect effect_backdrop_sampling_bounds(const EvaluatedEffect& effect,Rect bounds) {
  if (!effect_reads_backdrop(effect)) return bounds;
  if (effect.type==EffectType::surface_map) return surface_map_sampling_bounds(effect,bounds);
  if (effect.type==EffectType::light_wrap) return light_wrap_sampling_bounds(effect,bounds);
  if (effect.type==EffectType::seamless_blend) return seamless_blend_sampling_bounds(bounds);
  return bounds;
}
} // namespace vecto::core
