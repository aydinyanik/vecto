#pragma once
#include "vecto/core/appearance.hpp"
#include "vecto/core/stroke_animation.hpp"

namespace vecto::core {
inline void activate_brush(AppearanceEntry& entry) {
  entry.brush_enabled = entry.brush_family != BrushFamily::none;
  const auto pressure = [](const BrushMapping& mapping) {
    return mapping.control == BrushControl::pressure;
  };
  const auto& behavior = entry.brush_behavior.get();
  const bool uses_pressure = entry.brush_taper_pressure > 0 || std::ranges::any_of(behavior.mappings, pressure) ||
      std::ranges::any_of(behavior.textures, [&](const auto& layer) {
        return layer.enabled && (pressure(layer.strength.mapping) ||
            pressure(layer.scale.mapping) || pressure(layer.rotation.mapping));
      }) ||
      (entry.brush_dual_enabled && behavior.dual_texture.enabled &&
       (pressure(behavior.dual_texture.strength.mapping) ||
        pressure(behavior.dual_texture.scale.mapping) ||
        pressure(behavior.dual_texture.rotation.mapping)));
  entry.stroke_pressure_influence = entry.brush_enabled && uses_pressure ? 1.0 : 0.0;
}
template<class T> bool valid_brush_value(T value, double low, double high) {
  if constexpr (std::is_enum_v<T>) return !stroke_animation_mode_name(value).empty();
  else if constexpr (std::is_same_v<T, bool>) return true;
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_brush(const AppearanceEntry& entry) {
#define BRUSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (!valid_brush_value(entry.MEMBER, LOW, HIGH)) return false;
#include "brush_fields.inc"
#undef BRUSH_FIELD
  return valid_color(entry.brush_secondary_color) && valid_brush_art(entry.brush_art) &&
      valid_brush_behavior(entry.brush_behavior);
}
inline bool valid_brush_patch(const AppearanceProperties& patch) {
#define BRUSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (patch.MEMBER && !valid_brush_value(*patch.MEMBER, LOW, HIGH)) return false;
#include "brush_fields.inc"
#undef BRUSH_FIELD
  return (!patch.brush_secondary_color || valid_color(*patch.brush_secondary_color)) &&
      (!patch.brush_art || valid_brush_art(*patch.brush_art)) &&
      (!patch.brush_behavior || valid_brush_behavior(*patch.brush_behavior));
}
inline AppearanceProperties brush_properties(const AppearanceEntry& entry) {
  AppearanceProperties patch;
  patch.enabled = true;
  patch.stroke_width = entry.stroke_width;
  patch.stroke_pressure_influence = entry.stroke_pressure_influence;
  patch.opacity = entry.opacity;
  patch.color = entry.color;
#define BRUSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) patch.MEMBER = entry.MEMBER;
#include "brush_fields.inc"
#undef BRUSH_FIELD
  patch.brush_secondary_color = entry.brush_secondary_color;
  patch.brush_art = entry.brush_art;
  patch.brush_behavior = entry.brush_behavior.get();
  return patch;
}
// Sampling copies values/assets, not source animation tracks. Reuse the target's
// matching layer/point identities so its active tracks receive ordinary edits.
inline AppearanceProperties sampled_brush_properties(const AppearanceEntry& source,
                                                     const AppearanceEntry& target) {
  auto patch=brush_properties(source);
  auto& behavior=*patch.brush_behavior;
  for(std::size_t i=0;i<behavior.textures.size();++i)
    behavior.textures[i].id=i<target.brush_behavior.get().textures.size() ? target.brush_behavior.get().textures[i].id:make_uuid_v7();
  for_each_brush_mapping(behavior,[&](const auto& prefix,auto& mapping) {
    // Match the evaluator's bounded, sampled curve before storing its snapshot.
    bound_sampled_profile(mapping.curve);
    if(const auto* original=brush_mapping(target.brush_behavior.get(),prefix)) {
      for(std::size_t i=0;i<mapping.curve.size();++i) {
        if(i==0)mapping.curve[i].id=original->curve.front().id;
        else if(i+1==mapping.curve.size())mapping.curve[i].id=original->curve.back().id;
        else mapping.curve[i].id=i+1<original->curve.size() ? original->curve[i].id:make_uuid_v7();
      }
    }
  });
  return patch;
}
}  // namespace vecto::core
