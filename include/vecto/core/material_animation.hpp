#pragma once
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/appearance.hpp"
#include <algorithm>
#include <cmath>
#include <type_traits>

namespace vecto::core {
template<class Material,class Visitor>
bool visit_material_animation_field(Material& m,std::string_view field,Visitor&& visit) {
  if constexpr(std::is_same_v<std::remove_cvref_t<Material>,PathLengthMaterialIntent>) {
    // Keep latent coefficients addressable: a mode track can activate them in
    // the same frame regardless of track order. Along Curve ignores the matrix.
    if(m.kind==PathLengthMaterialKind::unknown && field!="enabled") return false;
#define FIELD(ID,MEMBER,PRESENT,VALUE,LOW,HIGH,SDF) if(field==ID) return visit(m.MEMBER,double(LOW),double(HIGH));
#include "path_material_animation_fields.inc"
#undef FIELD
  } else {
  // Coordinate mapping and SDF parameters retain their addresses while dormant:
  // a sampled type can activate either without replacing authored companions.
#define FIELD(ID,MEMBER,PRESENT,VALUE,LOW,HIGH,SDF) \
  if(field==ID && m.type!=FillMaterialType::unknown) \
    return visit(m.MEMBER,double(LOW),double(HIGH));
#include "material_animation_fields.inc"
#undef FIELD
  }
  return false;
}
template<class T> std::string_view material_animation_enum_name(T value) {
  if constexpr(std::is_same_v<T,PathGradientMode>) return path_gradient_mode_name(value);
  else if constexpr(std::is_same_v<T,FillMaterialType>) return fill_material_type_name(value);
  else if constexpr(std::is_same_v<T,MappingSpace>) return mapping_space_name(value);
  else if constexpr(std::is_same_v<T,GradientExtendMode>) return gradient_extend_mode_name(value);
  else if constexpr(std::is_same_v<T,SdfPivotMode>) return sdf_pivot_mode_name(value);
  else if constexpr(std::is_same_v<T,BlendColorSpace>) return blend_color_space_name(value);
  else if constexpr(std::is_same_v<T,PatternPaintMapping>) return pattern_paint_mapping_name(value);
  else if constexpr(std::is_same_v<T,DataGradientChannel>) return data_gradient_channel_name(value);
  else if constexpr(std::is_same_v<T,IndexGradientSpacing>) return index_gradient_spacing_name(value);
  else if constexpr(std::is_same_v<T,GradientStopInterpolation>) return gradient_stop_interpolation_name(value);
  else if constexpr(std::is_same_v<T,CurvatureMode> || std::is_same_v<T,CurvatureSide> ||
                    std::is_same_v<T,CurvatureOcclusionSources> || std::is_same_v<T,CurvatureRampMapping>)
    return curvature_name(value);
  else return sdf_scale_mode_name(value);
}
template<class T> std::optional<T> material_animation_enum_value(std::string_view value) {
  if constexpr(std::is_same_v<T,PathGradientMode>) return parse_path_gradient_mode(value);
  else if constexpr(std::is_same_v<T,FillMaterialType>) {
    const auto type=parse_fill_material_type(value);
    return type==FillMaterialType::unknown ? std::nullopt : std::optional<T>{type};
  } else if constexpr(std::is_same_v<T,MappingSpace>) return parse_mapping_space(value);
  else if constexpr(std::is_same_v<T,GradientExtendMode>) return parse_gradient_extend_mode(value);
  else if constexpr(std::is_same_v<T,SdfPivotMode>) return parse_sdf_pivot_mode(value);
  else if constexpr(std::is_same_v<T,BlendColorSpace>) return parse_blend_color_space(value);
  else if constexpr(std::is_same_v<T,PatternPaintMapping>) return parse_pattern_paint_mapping(value);
  else if constexpr(std::is_same_v<T,DataGradientChannel>) return parse_data_gradient_channel(value);
  else if constexpr(std::is_same_v<T,IndexGradientSpacing>) return parse_index_gradient_spacing(value);
  else if constexpr(std::is_same_v<T,GradientStopInterpolation>) return parse_gradient_stop_interpolation(value);
  else if constexpr(std::is_same_v<T,CurvatureMode> || std::is_same_v<T,CurvatureSide> ||
                    std::is_same_v<T,CurvatureOcclusionSources> || std::is_same_v<T,CurvatureRampMapping>)
    return parse_curvature<T>(value);
  else return parse_sdf_scale_mode(value);
}
template<class T> AnimationValue material_animation_value(T value) {
  if constexpr(std::is_enum_v<T>) return std::string(material_animation_enum_name(value));
  else return value;
}
inline std::string material_animation_property(const Uuid& entry,std::string_view field) {
  return "appearance.entry."+entry.text()+".material."+std::string(field);
}
template <class D> [[nodiscard]] match_const_t<D, FillMaterialIntent>* material_animation_target_in(D& doc,const Uuid& owner,std::string_view& field) {
  if(!field.starts_with("appearance.entry.") || field.find(".material.",17)==std::string_view::npos) return nullptr;
  const auto tail=field.substr(17);
  auto* entries=appearance_entries_in(doc, appearance_property_target(doc, owner, field));
  if(entries) for (auto& entry:*entries)
    if(entry.kind==AppearanceEntryKind::fill && tail.starts_with(entry.id.text()) && tail.substr(entry.id.text().size()).starts_with(".material.")) {
      field=tail.substr(entry.id.text().size()+10); return &entry.material;
    }
  return nullptr;
}
[[nodiscard]] inline const FillMaterialIntent* material_animation_target(const Document& doc,const Uuid& owner,std::string_view& field) { return material_animation_target_in(doc, owner, field); }
[[nodiscard]] inline FillMaterialIntent* mutable_material_animation_target(Document& doc,const Uuid& owner,std::string_view& field) { return material_animation_target_in(doc, owner, field); }
inline std::string path_material_animation_property(const Uuid& entry,std::string_view field) {
  return "appearance.entry."+entry.text()+".path_material."+std::string(field);
}
template <class D> [[nodiscard]] match_const_t<D, PathLengthMaterialIntent>* path_material_animation_target_in(D& doc,const Uuid& owner,std::string_view& field) {
  if(!field.starts_with("appearance.entry.") || field.find(".path_material.",17)==std::string_view::npos) return nullptr;
  const auto tail=field.substr(17);
  auto* entries=appearance_entries_in(doc, appearance_property_target(doc, owner, field));
  if(entries) for (auto& entry:*entries)
    if(entry.kind==AppearanceEntryKind::stroke && entry.path_length_material && tail.starts_with(entry.id.text()) &&
        tail.substr(entry.id.text().size()).starts_with(".path_material.")) {
      field=tail.substr(entry.id.text().size()+15); return &*entry.path_length_material;
    }
  return nullptr;
}
[[nodiscard]] inline const PathLengthMaterialIntent* path_material_animation_target(const Document& doc,const Uuid& owner,std::string_view& field) { return path_material_animation_target_in(doc, owner, field); }
[[nodiscard]] inline PathLengthMaterialIntent* mutable_path_material_animation_target(Document& doc,const Uuid& owner,std::string_view& field) { return path_material_animation_target_in(doc, owner, field); }
template<class Material>
bool valid_material_animation_value(const Material& material,std::string_view field,const AnimationValue& value) {
  return visit_material_animation_field(material,field,[&](const auto& member,double low,double high) {
    using T=std::remove_cvref_t<decltype(member)>;
    if constexpr(std::is_enum_v<T>) {
      const auto* text=std::get_if<std::string>(&value); return text && material_animation_enum_value<T>(*text).has_value();
    } else if constexpr(std::is_same_v<T,bool>) return std::holds_alternative<bool>(value);
    else {const auto* number=std::get_if<double>(&value); return number && std::isfinite(*number) &&
        (!field.starts_with("index_") || (*number>=low && *number<=high));}
  });
}
inline bool material_animation_patch_present(const MaterialProperties& p) {
#define FIELD(ID,MEMBER,PRESENT,VALUE,LOW,HIGH,SDF) if(PRESENT) return true;
#include "material_animation_fields.inc"
#undef FIELD
  return false;
}
inline bool material_animation_patch_supported(const FillMaterialIntent& m,const MaterialProperties& p) {
#define FIELD(ID,MEMBER,PRESENT,VALUE,LOW,HIGH,SDF) \
  if(PRESENT) if(!visit_material_animation_field(m,ID,[](const auto&,double,double){return true;})) return false;
#include "material_animation_fields.inc"
#undef FIELD
  return true;
}
inline bool apply_material_animation_patch(FillMaterialIntent& m,const MaterialProperties& p) {
  if(!material_animation_patch_supported(m,p)) return false;
#define FIELD(ID,MEMBER,PRESENT,VALUE,LOW,HIGH,SDF) \
  if(PRESENT) m.MEMBER=VALUE;
#include "material_animation_fields.inc"
#undef FIELD
  if(p.type) m.type_discriminator=std::string(fill_material_type_name(m.type));
  return valid_fill_material(m);
}
} // namespace vecto::core
