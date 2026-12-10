#pragma once
#include "vecto/core/brush.hpp"
#include "vecto/core/profile_animation.hpp"
#include <algorithm>

namespace vecto::core {
template<class Behavior,class Visitor> void for_each_brush_mapping(Behavior& behavior,Visitor&& visitor) {
  for(std::size_t i=0;i<brush_channels.size();++i)
    visitor("brush.mapping."+std::string(brush_channels[i])+'.',behavior.mappings[i]);
  for(auto& layer:behavior.textures) {
    const auto prefix="brush.texture."+layer.id.text()+'.';
    visitor(prefix+"strength.",layer.strength.mapping);
    visitor(prefix+"scale.",layer.scale.mapping);
    visitor(prefix+"rotation.",layer.rotation.mapping);
  }
  visitor(std::string("brush.dual.texture.strength."),behavior.dual_texture.strength.mapping);
  visitor(std::string("brush.dual.texture.scale."),behavior.dual_texture.scale.mapping);
  visitor(std::string("brush.dual.texture.rotation."),behavior.dual_texture.rotation.mapping);
}
template<class Behavior> auto* brush_mapping(Behavior& behavior,std::string_view field) {
  using Mapping=std::conditional_t<std::is_const_v<Behavior>,const BrushMapping,BrushMapping>;
  Mapping* result{};
  for_each_brush_mapping(behavior,[&](const std::string& prefix,auto& mapping){if(field==prefix)result=&mapping;});
  return result;
}
inline bool apply_brush_structure(BrushBehavior& behavior, const BrushStructureEdit& edit) {
  if(edit.action==BrushStructureAction::curve) {
    auto* mapping=brush_mapping(behavior,edit.mapping); if(!mapping)return false;
    auto next=edit.points;
    for(auto& point:next) {
      const auto old=std::ranges::find(mapping->curve,point.id,&SplineProfilePoint::id);
      if(old!=mapping->curve.end())point=*old;
    }
    mapping->curve=std::move(next); return true;
  }
  auto& layers = behavior.textures;
  if (edit.action == BrushStructureAction::secondary) { behavior.secondary = edit.secondary; return true; }
  if (edit.action == BrushStructureAction::tip_image) { behavior.tip_image = edit.layer.image; return true; }
  if (edit.action == BrushStructureAction::dual_image) {
    behavior.dual_texture.image = edit.layer.image; behavior.dual_texture.name = edit.layer.name; return true;
  }
  if (edit.action == BrushStructureAction::add) {
    if (layers.size() >= 8) return false;
    layers.push_back(edit.layer); return true;
  }
  if (edit.index >= layers.size()) return false;
  if (edit.action == BrushStructureAction::duplicate) {
    if (layers.size() >= 8) return false;
    auto copy = layers[edit.index]; copy.id = edit.layer.id; copy.name += " copy";
    layers.insert(layers.begin() + static_cast<std::ptrdiff_t>(edit.index + 1), std::move(copy));
  } else if (edit.action == BrushStructureAction::remove) layers.erase(layers.begin() + static_cast<std::ptrdiff_t>(edit.index));
  else if (edit.action == BrushStructureAction::image) {
    layers[edit.index].image = edit.layer.image; layers[edit.index].name = edit.layer.name;
  } else if (edit.action == BrushStructureAction::move) {
    if (edit.destination >= layers.size()) return false;
    auto moved = std::move(layers[edit.index]);
    layers.erase(layers.begin() + static_cast<std::ptrdiff_t>(edit.index));
    layers.insert(layers.begin() + static_cast<std::ptrdiff_t>(edit.destination), std::move(moved));
  } else return false;
  return true;
}
template<class Mapping, class Visitor>
bool visit_brush_mapping(Mapping& mapping, std::string_view field, Visitor&& visitor) {
#define BRUSH_MAPPING_FIELD(ID, MEMBER, LOW, HIGH) if (field == ID) return visitor(mapping.MEMBER, LOW, HIGH);
#include "vecto/core/brush_mapping_fields.inc"
#undef BRUSH_MAPPING_FIELD
  if(field.starts_with("noise.") || field.starts_with("variation_noise.")) {
    const bool variation=field.starts_with("variation_noise.");
    auto& noise=variation ? mapping.variation_noise:mapping.noise;field.remove_prefix(variation ? 16:6);
#define NOISE_FIELD(MEMBER,LOW,HIGH) if(field==#MEMBER)return visitor(noise.MEMBER,double(LOW),double(HIGH));
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
  }
  if(field.starts_with("curve.point.")) for(auto& point:mapping.curve) {
    const auto prefix="curve.point."+point.id.text()+'.';
    if(field.starts_with(prefix))return visit_profile_animation_field(point,field.substr(prefix.size()),visitor);
  }
  return false;
}
// Wet media settings are raster tool data: saved with the preset, never animated.
// Pen input processing is capture-time tool data, likewise never animated.
inline bool brush_component_animatable(std::string_view field) noexcept {
  return !field.starts_with("brush.wet.") && !field.starts_with("brush.pen.");
}

// One texture layer's settings by field name (primary layers and the Dual Brush grain).
template<class Layer, class Visitor>
bool visit_brush_texture_layer(Layer& layer, std::string_view field, Visitor&& visitor) {
#define BRUSH_LAYER_FIELD(ID, MEMBER, LOW, HIGH) if (field == ID) return visitor(layer.MEMBER, LOW, HIGH);
#define BRUSH_LAYER_PARAMETER(ID, MEMBER, LOW, HIGH)
#include "vecto/core/brush_texture_layer_fields.inc"
#undef BRUSH_LAYER_PARAMETER
#undef BRUSH_LAYER_FIELD
  const auto parameter = [&](auto& value, std::string_view name, double low, double high) {
    if (!field.starts_with(name) || !field.substr(name.size()).starts_with('.')) return false;
    const auto tail = field.substr(name.size() + 1);
    return tail == "value" ? visitor(value.value, low, high) : visit_brush_mapping(value.mapping, tail, visitor);
  };
#define BRUSH_LAYER_FIELD(ID, MEMBER, LOW, HIGH)
#define BRUSH_LAYER_PARAMETER(ID, MEMBER, LOW, HIGH) parameter(layer.MEMBER, ID, LOW, HIGH) ||
  return
#include "vecto/core/brush_texture_layer_fields.inc"
      false;
#undef BRUSH_LAYER_PARAMETER
#undef BRUSH_LAYER_FIELD
}
template<class Behavior, class Visitor>
bool visit_brush_component(Behavior& behavior, std::string_view field, Visitor&& visitor) {
  if (field.starts_with("brush.wet.")) {
    field.remove_prefix(10);
    auto& wet = behavior.wet;
    if (field == "edges") return visitor(wet.edges, 0., 1.);
    if (field == "edge_width") return visitor(wet.edge_width, .01, 2.);
    if (field == "edge_darken") return visitor(wet.edge_darken, 0., 1.);
    if (field == "edge_amount") return visitor(wet.edge_amount, 0., 1.);
    if (field == "edge_variation") return visitor(wet.edge_variation, 0., 1.);
    if (field == "edge_grain") return visitor(wet.edge_grain, 0., 1.);
    if (field == "mixing") return visitor(wet.mixing, 0., 1.);
    if (field == "carry") return visitor(wet.carry, 0., 0.);
    if (field == "wet") return visitor(wet.wet, 0., 1.);
    if (field == "load") return visitor(wet.load, 0., 1.);
    if (field == "dry_out") return visitor(wet.dry_out, 0., 1.);
    if (field == "pressure_mix") return visitor(wet.pressure_mix, 0., 1.);
    if (field == "blur") return visitor(wet.blur, 0., 1.);
    if (field == "blur_jitter") return visitor(wet.blur_jitter, 0., 1.);
    if (field == "softening") return visitor(wet.softening, 0., 1.);
    if (field == "wetness_jitter") return visitor(wet.wetness_jitter, 0., 1.);
    return false;
  }
  if (field.starts_with("brush.pen.")) {
    field.remove_prefix(10);
    auto& pen = behavior.pen;
    if (field == "streamline") return visitor(pen.streamline, 0., 1.);
    if (field == "stabilization") return visitor(pen.stabilization, 0., 1.);
    if (field == "pressure_smoothing") return visitor(pen.pressure_smoothing, 0., 1.);
    if (field == "pressure_response") return visitor(pen.pressure_response, -1., 1.);
    if (field == "hover_fill") return visitor(pen.hover_fill, 0., 1.);
    if (field == "hover_pressure") return visitor(pen.hover_pressure, 0., 1.);
    return false;
  }
  if (field.starts_with("brush.mapping.")) {
    field.remove_prefix(14);
    for (std::size_t i = 0; i < brush_channels.size(); ++i) {
      const auto name = brush_channels[i];
      if (field.starts_with(name) && field.substr(name.size()).starts_with('.'))
        return visit_brush_mapping(behavior.mappings[i], field.substr(name.size() + 1), visitor);
    }
  } else if (field.starts_with("brush.texture.")) {
    field.remove_prefix(14);
    for (auto& layer : behavior.textures) {
      if (!field.starts_with(layer.id.text()) || !field.substr(layer.id.text().size()).starts_with('.')) continue;
      return visit_brush_texture_layer(layer, field.substr(layer.id.text().size() + 1), visitor);
    }
  } else if (field.starts_with("brush.dual.texture.")) {
    return visit_brush_texture_layer(behavior.dual_texture, field.substr(19), visitor);
  }
  return false;
}
template<class T> BrushComponentValue brush_component_value(const T& value) {
  if constexpr (std::is_enum_v<T>) {
    for (const auto& [mode, name] : brush_modes<T>()) if (mode == value) return std::string(name);
    return std::string{};
  } else if constexpr(std::is_same_v<T,bool>) return value;
  else return double(value);
}
template<class T> bool assign_brush_component(T& target, const BrushComponentValue& value,
    double low, double high, bool clamp = false) {
  if constexpr (std::is_enum_v<T>) {
    const auto* text = std::get_if<std::string>(&value);
    if (text) for (const auto& [mode, name] : brush_modes<T>()) if (*text == name) { target = mode; return true; }
  } else if constexpr (std::is_same_v<T, bool>) {
    if (const auto* flag = std::get_if<bool>(&value)) { target = *flag; return true; }
  } else if (const auto* number = std::get_if<double>(&value)) {
    if (std::isfinite(*number) && (clamp || (*number >= low && *number <= high))) {
      if constexpr(std::is_integral_v<T>) {
        if(!clamp && std::trunc(*number)!=*number)return false;
      }
      target = static_cast<T>(std::clamp(*number, low, high)); return true;
    }
  }
  return false;
}
inline bool apply_brush_edit(BrushBehavior& behavior, const BrushComponentEdit& edit) {
  return visit_brush_component(behavior, edit.field, [&](auto& value, double low, double high) {
    return assign_brush_component(value, edit.value, low, high);
  });
}
template<class Visitor> void for_each_brush_component(const BrushBehavior& behavior, Visitor&& visitor) {
  const auto mapping = [&](std::string prefix, const BrushMapping& value) {
    visitor(prefix + "control", brush_component_value(value.control));
    visitor(prefix + "variation_minus", BrushComponentValue{value.variation_minus});
    visitor(prefix + "variation_plus", BrushComponentValue{value.variation_plus});
    visitor(prefix + "minimum", BrushComponentValue{value.minimum});
    visitor(prefix + "maximum", BrushComponentValue{value.maximum});
    visitor(prefix+"input_range",BrushComponentValue{value.input_range});
    visitor(prefix+"cycles",BrushComponentValue{value.cycles});
    visitor(prefix+"phase",BrushComponentValue{value.phase});
    visitor(prefix+"variation_method",brush_component_value(value.variation_method));
#define NOISE_FIELD(MEMBER,LOW,HIGH) visitor(prefix+"noise."+#MEMBER,brush_component_value(value.noise.MEMBER));
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
#define NOISE_FIELD(MEMBER,LOW,HIGH) visitor(prefix+"variation_noise."+#MEMBER,brush_component_value(value.variation_noise.MEMBER));
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
    for(const auto& point:value.curve) {
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) visitor(prefix+"curve.point."+point.id.text()+'.'+ID,BrushComponentValue{point.MEMBER});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  };
  for (std::size_t i = 0; i < brush_channels.size(); ++i)
    mapping("brush.mapping." + std::string(brush_channels[i]) + '.', behavior.mappings[i]);
  const auto& wet = behavior.wet;
  visitor("brush.wet.edges", brush_component_value(wet.edges));
  visitor("brush.wet.edge_width", brush_component_value(wet.edge_width));
  visitor("brush.wet.edge_darken", brush_component_value(wet.edge_darken));
  visitor("brush.wet.edge_amount", brush_component_value(wet.edge_amount));
  visitor("brush.wet.edge_variation", brush_component_value(wet.edge_variation));
  visitor("brush.wet.edge_grain", brush_component_value(wet.edge_grain));
  visitor("brush.wet.mixing", brush_component_value(wet.mixing));
  visitor("brush.wet.carry", brush_component_value(wet.carry));
  visitor("brush.wet.wet", brush_component_value(wet.wet));
  visitor("brush.wet.load", brush_component_value(wet.load));
  visitor("brush.wet.dry_out", brush_component_value(wet.dry_out));
  visitor("brush.wet.pressure_mix", brush_component_value(wet.pressure_mix));
  visitor("brush.wet.blur", brush_component_value(wet.blur));
  visitor("brush.wet.blur_jitter", brush_component_value(wet.blur_jitter));
  visitor("brush.wet.softening", brush_component_value(wet.softening));
  visitor("brush.wet.wetness_jitter", brush_component_value(wet.wetness_jitter));
  const auto& pen = behavior.pen;
  visitor("brush.pen.streamline", brush_component_value(pen.streamline));
  visitor("brush.pen.stabilization", brush_component_value(pen.stabilization));
  visitor("brush.pen.pressure_smoothing", brush_component_value(pen.pressure_smoothing));
  visitor("brush.pen.pressure_response", brush_component_value(pen.pressure_response));
  visitor("brush.pen.hover_fill", brush_component_value(pen.hover_fill));
  visitor("brush.pen.hover_pressure", brush_component_value(pen.hover_pressure));
  const auto texture = [&](const std::string& prefix, const BrushTextureLayer& layer) {
#define TEXTURE_VALUE(MEMBER) visitor(prefix + #MEMBER, brush_component_value(layer.MEMBER));
    TEXTURE_VALUE(enabled) TEXTURE_VALUE(blend) TEXTURE_VALUE(opacity) TEXTURE_VALUE(procedural)
    TEXTURE_VALUE(space) TEXTURE_VALUE(invert) TEXTURE_VALUE(lock_aspect) TEXTURE_VALUE(deposition)
    TEXTURE_VALUE(offset_jitter) TEXTURE_VALUE(brightness) TEXTURE_VALUE(contrast) TEXTURE_VALUE(deposition_softness)
    TEXTURE_VALUE(height)
    TEXTURE_VALUE(movement) TEXTURE_VALUE(zoom)
#undef TEXTURE_VALUE
    const auto parameter = [&](std::string name, const BrushParameter& value) {
      visitor(prefix + name + ".value", BrushComponentValue{value.value});
      mapping(prefix + name + '.', value.mapping);
    };
    parameter("strength", layer.strength); parameter("scale", layer.scale); parameter("rotation", layer.rotation);
  };
  for (const auto& layer : behavior.textures) texture("brush.texture." + layer.id.text() + '.', layer);
  texture("brush.dual.texture.", behavior.dual_texture);
}
inline bool valid_brush_behavior(const BrushBehavior& behavior);
// An unset entry reads the default, which is valid; skip comparing it field by field.
inline bool valid_brush_behavior(const SharedBrushBehavior& behavior) {
  return behavior.unset() || valid_brush_behavior(behavior.get());
}
inline bool valid_brush_behavior(const BrushBehavior& behavior) {
  // The default is valid (its curve IDs are fixed); skip the replay below, which
  // dominates bulk creation such as SVG import where every stroke carries it.
  static const BrushBehavior defaults{};
  if (behavior == defaults) return true;
  if (behavior.textures.size() > 8 || behavior.secondary.name.size() > 256 ||
      !valid_brush_art(behavior.secondary.art) || !std::isfinite(behavior.secondary.angle) ||
      !std::isfinite(behavior.secondary.flattening) || behavior.secondary.flattening < 0 || behavior.secondary.flattening > .99 ||
      !std::isfinite(behavior.secondary.texture_amount) || behavior.secondary.texture_amount < 0 || behavior.secondary.texture_amount > 1)
    return false;
  const auto valid_mode = [](auto value) {
    for (const auto& [mode, name] : brush_modes<decltype(value)>()) if (mode == value) return true;
    return false;
  };
  if (!valid_mode(behavior.secondary.tip) || !valid_mode(behavior.secondary.texture)) return false;
  for (const auto& layer : behavior.textures) {
    if (layer.id.text().empty() || layer.name.size() > 256 || layer.image.name.size() > 256 ||
        std::ranges::count(behavior.textures, layer.id, &BrushTextureLayer::id) != 1 ||
        layer.image.width > kBrushTextureImageLimit || layer.image.height > kBrushTextureImageLimit ||
        layer.image.pixels.size() != std::size_t(layer.image.width) * layer.image.height ||
        ((layer.image.width == 0) != (layer.image.height == 0))) return false;
  }
  const auto& dual = behavior.dual_texture;
  const auto valid_image = [](const BrushTextureImage& image) {
    return image.name.size() <= 256 && image.width <= kBrushTextureImageLimit && image.height <= kBrushTextureImageLimit &&
        image.pixels.size() == std::size_t(image.width) * image.height && (image.width == 0) == (image.height == 0);
  };
  if (dual.name.size() > 256 || !valid_image(dual.image) || !valid_image(behavior.secondary.image)) return false;
  const auto& tip = behavior.tip_image;
  if (tip.name.size() > 256 || tip.width > kBrushTextureImageLimit || tip.height > kBrushTextureImageLimit ||
      tip.pixels.size() != std::size_t(tip.width) * tip.height || (tip.width == 0) != (tip.height == 0)) return false;
  bool valid = true;
  for_each_brush_mapping(behavior,[&](const auto&,const auto& mapping) {
    if(mapping.curve.size()<2 || mapping.curve.size()>64 || !mapping.noise.remap.empty() || !mapping.variation_noise.remap.empty()) {valid=false;return;}
    for(const auto& point:mapping.curve)
      if(point.id.text().empty() || std::ranges::count(mapping.curve,point.id,&SplineProfilePoint::id)!=1)valid=false;
    auto bounded=mapping.curve; bound_sampled_profile(bounded); valid &= bounded==mapping.curve;
  });
  auto copy = behavior;
  for_each_brush_component(behavior, [&](const std::string& field, const BrushComponentValue& value) {
    valid &= apply_brush_edit(copy, {field, value});
  });
  return valid;
}
inline double brush_random(std::uint64_t seed, std::size_t index, std::size_t lane) noexcept {
  auto x = seed + index * 0x9e3779b97f4a7c15ULL + lane * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return double((x ^ (x >> 31)) >> 11) / 9007199254740992.0;
}
struct BrushInput final {
  double pressure{1}, direction{}, position{}, distance{}, tilt{}, tilt_direction{}, velocity{}, curvature{};
  double roll{};  // barrel roll, [-1, 1] of a half turn; 0 without roll data
};
// Tilt magnitude (0 upright .. 1 flat) after the brush's cut-off: with a cut-off
// altitude (degrees above the canvas), tilt only counts once the pen leans
// below it, reaching 1 when flat. 0 keeps the full range (same as 90).
[[nodiscard]] inline double brush_tilt_signal(double tilt, double cutoff_degrees) noexcept {
  tilt = std::clamp(tilt, 0., 1.);
  if (!(cutoff_degrees > 0)) return tilt;
  const double altitude = 90 * (1 - tilt);
  return std::clamp((cutoff_degrees - altitude) / cutoff_degrees, 0., 1.);
}
// Roll is periodic in [-1, 1]: interpolate the short way round and wrap back.
[[nodiscard]] inline double brush_roll_lerp(double a, double b, double t) noexcept {
  const double wrap = [](double x) { return x - 2 * std::floor((x + 1) / 2); }(b - a);
  const double r = a + wrap * t;
  return r - 2 * std::floor((r + 1) / 2);
}
[[nodiscard]] double sample_brush_curve(const BrushMapping& mapping,double input) noexcept;
[[nodiscard]] double sample_brush_variation(const BrushMapping& mapping,double position,std::uint64_t seed,
    std::size_t lane,bool per_stroke=false) noexcept;
[[nodiscard]] double sample_brush_mapping(const BrushMapping& mapping,double base,const BrushInput& input,
    double random,bool relative=false) noexcept;
}  // namespace vecto::core
