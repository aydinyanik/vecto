#pragma once
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/noise_profile_animation.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <cmath>
#include <type_traits>

namespace vecto::core {
template<class Noise,class Visitor>
bool visit_noise_animation_field(Noise& noise,std::string_view field,Visitor&& visit,bool profiles=false) {
  if(profiles && field.starts_with("remap.")) return visit_noise_profile_field(noise,field,std::forward<Visitor>(visit));
#define NOISE_FIELD(MEMBER,LOW,HIGH) if(field==#MEMBER) return visit(noise.MEMBER,double(LOW),double(HIGH));
#include "noise_animation_fields.inc"
#undef NOISE_FIELD
  return false;
}
template<class T> std::string_view noise_animation_enum_name(T value) {
  if constexpr(std::is_same_v<T,ScalarNoiseFamily>) return scalar_noise_family_name(value);
  else if constexpr(std::is_same_v<T,ScalarNoiseMapping>) return scalar_noise_mapping_name(value);
  else if constexpr(std::is_same_v<T,ScalarNoiseCellularOutput>) return scalar_noise_cellular_output_name(value);
  else return scalar_noise_cellular_metric_name(value);
}
template<class T> std::optional<T> noise_animation_enum_value(std::string_view value) {
  if constexpr(std::is_same_v<T,ScalarNoiseFamily>) return parse_scalar_noise_family(value);
  else if constexpr(std::is_same_v<T,ScalarNoiseMapping>) return parse_scalar_noise_mapping(value);
  else if constexpr(std::is_same_v<T,ScalarNoiseCellularOutput>) return parse_scalar_noise_cellular_output(value);
  else return parse_scalar_noise_cellular_metric(value);
}
template<class T> AnimationValue noise_animation_value(T value) {
  if constexpr(std::is_enum_v<T>) return std::string(noise_animation_enum_name(value));
  else if constexpr(std::is_integral_v<T> && !std::is_same_v<T,bool>) return std::int64_t(value);
  else return value;
}
inline bool valid_noise_animation_value(const ScalarNoiseSettings& noise,std::string_view field,const AnimationValue& value,bool profiles=false) {
  return visit_noise_animation_field(noise,field,[&](const auto& member,double low,double high) {
    using Member=std::remove_cvref_t<decltype(member)>;
    if constexpr(std::is_enum_v<Member>) { const auto* v=std::get_if<std::string>(&value); return v && noise_animation_enum_value<Member>(*v).has_value(); }
    else if constexpr(std::is_same_v<Member,bool>) return std::holds_alternative<bool>(value);
    else if constexpr(std::is_integral_v<Member>) { const auto* v=std::get_if<std::int64_t>(&value); return v && *v>=low && *v<=high; }
    else { const auto* v=std::get_if<double>(&value); return v && std::isfinite(*v); }
  },profiles);
}
// Whether a noise signal of `s`'s family uses its member `name` ("octaves", "cellular_output"):
// rows of other families are not offered. Shared by the Noise node and Noise Field rows.
template <class Signal> [[nodiscard]] bool scalar_noise_signal_uses(const Signal& s, std::string_view name) {
  using F = ScalarNoiseFamily;
  const bool cellular = s.family == F::cellular;
  const bool gabor = s.family == F::gabor || s.family == F::phasor;
  const bool single = s.family == F::white || s.family == F::box || s.family == F::sparse || s.family == F::ripple;
  const bool metric = s.cellular_output != ScalarNoiseCellularOutput::distance_to_edge;
  if (name == "octaves" || name == "roughness") return !cellular && !single;
  if (name == "cellular_output") return cellular;
  if (name == "cellular_metric") return cellular && metric;
  if (name == "minkowski_exponent") return cellular && metric && s.cellular_metric == ScalarNoiseCellularMetric::minkowski;
  if (name == "cellular_smoothness") return cellular && s.cellular_output == ScalarNoiseCellularOutput::smooth_f1;
  if (name.starts_with("gabor_")) return gabor;
  if (name.starts_with("phasor_")) return s.family == F::phasor;
  if (name == "box_softness") return s.family == F::box;
  if (name.starts_with("ripple_")) return s.family == F::ripple;
  if (name.starts_with("spot_")) return s.family == F::sparse;
  if (name.starts_with("scratch_")) return s.family == F::scratches;
  if (name == "stone_distortion") return s.family == F::stone;
  if (name.starts_with("wave_")) return s.family == F::wave;
  if (name == "w" || name == "speed") return s.use_w;
  return true;
}
// The same for a member of the whole settings: rows of other families are not offered.
[[nodiscard]] inline bool scalar_noise_member_used(const ScalarNoiseSettings& noise, std::string_view member) {
  return scalar_noise_signal_uses(noise, member);
}
// Node property paths and component member names share one mapping.
inline std::string_view node_noise_animation_field(std::string_view property) {
  if(!property.starts_with("scalar_noise.")) return {};
  const auto field=property.substr(13);
  if(field=="cellular.output") return "cellular_output";
  if(field=="cellular.metric") return "cellular_metric";
  if(field=="cellular.minkowski") return "minkowski_exponent";
  if(field=="cellular.smoothness") return "cellular_smoothness";
  if(field=="gabor.bandwidth") return "gabor_bandwidth";
  if(field=="gabor.frequency") return "gabor_frequency";
  if(field=="gabor.anisotropy") return "gabor_anisotropy";
  if(field=="gabor.angle") return "gabor_angle";
  return field;
}
inline std::string node_noise_animation_property(std::string_view field) {
  if(field=="cellular_output") field="cellular.output";
  else if(field=="cellular_metric") field="cellular.metric";
  else if(field=="minkowski_exponent") field="cellular.minkowski";
  else if(field=="cellular_smoothness") field="cellular.smoothness";
  else if(field=="gabor_bandwidth") field="gabor.bandwidth";
  else if(field=="gabor_frequency") field="gabor.frequency";
  else if(field=="gabor_anisotropy") field="gabor.anisotropy";
  else if(field=="gabor_angle") field="gabor.angle";
  return "scalar_noise."+std::string(field);
}
template <class D> [[nodiscard]] match_const_t<D, ScalarNoiseSettings>* node_noise_animation_target_in(D& doc,const Uuid& owner) {
  if(auto* field=find_in<FieldIntent>(doc, owner)) return &field->noise;
  if(auto* effector=find_in<EffectorIntent>(doc, owner)) return &effector->shader_noise;
  if(auto* bend=find_in<BendIntent>(doc, owner); bend && bend->kind==DeformerKind::noise) return &bend->noise;
  if(auto* generator=find_in<GenerateModifierIntent>(doc, owner);
      generator && generator->kind==GenerateModifierKind::flow_trails) return &generator->trail_noise;
  return nullptr;
}
[[nodiscard]] inline const ScalarNoiseSettings* node_noise_animation_target(const Document& doc,const Uuid& owner) { return node_noise_animation_target_in(doc, owner); }
[[nodiscard]] inline ScalarNoiseSettings* mutable_node_noise_animation_target(Document& doc,const Uuid& owner) { return node_noise_animation_target_in(doc, owner); }
inline bool apply_noise_animation_value(ScalarNoiseSettings& noise,std::string_view field,const AnimationValue& value,bool profiles=false) {
  if(!valid_noise_animation_value(noise,field,value,profiles)) return false;
  return visit_noise_animation_field(noise,field,[&](auto& member,double low,double high) {
    using Member=std::remove_cvref_t<decltype(member)>;
    if constexpr(std::is_enum_v<Member>) member=*noise_animation_enum_value<Member>(std::get<std::string>(value));
    else if constexpr(std::is_same_v<Member,bool>) member=std::get<bool>(value);
    else if constexpr(std::is_integral_v<Member>) member=static_cast<Member>(std::get<std::int64_t>(value));
    else member=std::clamp(std::get<double>(value),low,high);
    return true;
  },profiles);
}
inline void normalize_sampled_noise(ScalarNoiseSettings& noise) {
  bound_sampled_profile(noise.remap,-1.0,1.0,false,std::nullopt,false);
  if(noise.cellular_output==ScalarNoiseCellularOutput::distance_to_edge)
    noise.cellular_metric=ScalarNoiseCellularMetric::euclidean;
}
inline std::string material_noise_animation_property(const Uuid& entry,std::string_view field) {
  return "appearance.entry."+entry.text()+".noise."+std::string(field);
}
template <class D> [[nodiscard]] match_const_t<D, ScalarNoiseSettings>* material_noise_animation_target_in(D& doc,const Uuid& owner,std::string_view& field) {
  if(!field.starts_with("appearance.entry.") || field.find(".noise.",17)==std::string_view::npos) return nullptr;
  const auto tail=field.substr(17);
  auto* entries=appearance_entries_in(doc, appearance_property_target(doc, owner, field));
  if(!entries) return nullptr;
  for (auto& entry:*entries) {
    if(!tail.starts_with(entry.id.text()) || !tail.substr(entry.id.text().size()).starts_with(".noise.")) continue;
    if(entry.kind==AppearanceEntryKind::stroke && entry.path_length_material &&
        entry.path_length_material->kind==PathLengthMaterialKind::path_length) {
      field=tail.substr(entry.id.text().size()+7); return &entry.path_length_material->noise;
    }
    if(entry.kind==AppearanceEntryKind::fill && entry.material.type!=FillMaterialType::unknown &&
        entry.material.type!=FillMaterialType::perlin_fbm && entry.material.type!=FillMaterialType::worley) {
      field=tail.substr(entry.id.text().size()+7); return &entry.material.noise;
    }
  }
  return nullptr;
}
[[nodiscard]] inline const ScalarNoiseSettings* material_noise_animation_target(const Document& doc,const Uuid& owner,std::string_view& field) { return material_noise_animation_target_in(doc, owner, field); }
// Legacy upgrades occur on ordinary material edits, not during evaluation.
inline ScalarNoiseSettings material_noise_settings(const FillMaterialIntent& material) {
  auto result=material.noise;
  if(material.type==FillMaterialType::perlin_fbm || material.type==FillMaterialType::worley) {
    result.family=material.type==FillMaterialType::perlin_fbm ? ScalarNoiseFamily::perlin : ScalarNoiseFamily::cellular;
    result.frequency=material.scale; result.seed=static_cast<std::int32_t>(material.seed);
    if(material.type==FillMaterialType::perlin_fbm) {result.octaves=material.octaves; result.roughness=material.gain;}
    else result.cellular_output=ScalarNoiseCellularOutput::f1;
  }
  return result;
}
} // namespace vecto::core
