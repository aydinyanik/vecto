#include "surface_material_properties.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/surface_material.hpp"
#include <array>
namespace vecto::core {
namespace {
// A Material tag's Mapping row (the tag's UV transform, shader-graph.md 4.2).
template<unsigned Field>
AuthoredProperty mapping_property(std::string_view id) {
  constexpr bool integer=Field==0 || Field==6 || Field==7;
  AuthoredProperty p{id,integer?AnimationValueType::integer:AnimationValueType::number,
    integer?-1.:-1000000.,integer?(Field==0?1.:2.):1000000.};
  p.step=integer;
  p.read=[](const PropertyBinding& binding,const Document& doc,const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* tag=doc.surface_materials.find_tag(binding.ids[0]);
    if(!tag || tag->owner!=owner)return {};
    const auto& mapping=tag->mapping;
    if constexpr(Field==0)return std::int64_t(mapping.uv);
    if constexpr(Field==1 || Field==2)return mapping.offset[Field-1];
    if constexpr(Field==3 || Field==4)return mapping.scale[Field-3];
    if constexpr(Field==5)return mapping.rotation;
    if constexpr(Field==6)return std::int64_t(mapping.wrap_u);
    if constexpr(Field==7)return std::int64_t(mapping.wrap_v);
  };
  p.write=[](const PropertyBinding& binding,Document& doc,const Uuid& owner,const AnimationValue& value) {
    const double number=[](const AnimationValue& v) {if constexpr(integer)return double(std::get<std::int64_t>(v));else return std::get<double>(v);}(value);
    const auto* tag=doc.surface_materials.find_tag(binding.ids[0]);
    return tag && tag->owner==owner && doc.surface_materials.set_mapping_field(tag->id,Field,number);
  };
  return p;
}
AuthoredProperty material_name() {
  AuthoredProperty property{"surface_material.name",AnimationValueType::text};
  property.read=[](const PropertyBinding&,const Document& doc,const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* item=doc.surface_materials.find(owner);
    return item?std::optional<AnimationValue>{item->name}:std::nullopt;
  };
  property.write=[](const PropertyBinding&,Document& doc,const Uuid& owner,const AnimationValue& value) {
    return doc.surface_materials.rename(owner,std::get<std::string>(value));
  };
  return property;
}
}

std::span<const AuthoredProperty> surface_material_properties() noexcept {
  static const std::array properties=[] {
    AuthoredProperty enabled{"surface_material_tag.*.enabled",AnimationValueType::boolean};
    enabled.step=true;
    enabled.read=[](const PropertyBinding& binding,const Document& doc,const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* tag=doc.surface_materials.find_tag(binding.ids[0]);
      if(!tag || tag->owner!=owner)return {};
      return tag->enabled;
    };
    enabled.write=[](const PropertyBinding& binding,Document& doc,const Uuid& owner,const AnimationValue& value) {
      const auto* tag=doc.surface_materials.find_tag(binding.ids[0]);
      return tag && tag->owner==owner && doc.surface_materials.set_enabled(tag->id,std::get<bool>(value));
    };
    return std::array{enabled, material_name(),
      mapping_property<0>("surface_material_tag.*.mapping.uv"),
      mapping_property<1>("surface_material_tag.*.mapping.offset_u"),
      mapping_property<2>("surface_material_tag.*.mapping.offset_v"),
      mapping_property<3>("surface_material_tag.*.mapping.scale_u"),
      mapping_property<4>("surface_material_tag.*.mapping.scale_v"),
      mapping_property<5>("surface_material_tag.*.mapping.rotation"),
      mapping_property<6>("surface_material_tag.*.mapping.wrap_u"),
      mapping_property<7>("surface_material_tag.*.mapping.wrap_v")};
  }();
  return properties;
}
}
