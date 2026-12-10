#include "automation_catalog.hpp"
#include "vecto/core/authored_property.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_types.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/property_definitions.hpp"
#include "../windows/effector_field_creation_catalog.hpp"
#include <QtCore/QJsonArray>
#include <array>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr std::array<const char*, 5> kMethods{"create", "generator_create", "field_create", "particle_create",
                                             "dimension_create"};
constexpr std::array<const char*, 6> kTypes{"number", "boolean", "color", "visibility", "string", "alignment"};

QJsonObject described(const PropertyDefinition& d) {
  QJsonArray choices;
  for (const auto& choice : d.options)
    choices.append(QJsonObject{{"index", static_cast<double>(choice.index)}, {"value", text(choice.value)},
                               {"label", text(choice.label)}});
  return {{"label", text(d.label)}, {"type", kTypes[static_cast<std::size_t>(d.type)]}, {"unit", text(d.unit)},
          {"minimum", d.minimum}, {"maximum", d.maximum}, {"step", d.step}, {"decimals", d.decimals},
          {"display_scale", d.display_scale}, {"choices", choices}};
}

QJsonObject build() {
  auto seeds = automation_type_seeds();
  // Fields and Effectors come from the desktop's Field/Effector menu catalog (API-010), never a second list.
  for (const auto& kind : field_catalog().value("kinds").toArray()) {
    const auto entry = kind.toObject();
    seeds.push_back({entry.value("id").toString().toStdString(), entry.value("label").toString().toStdString(),
                     TypeCreateMethod::field_create});
  }
  const auto catalog = automation_type_catalog(seeds);
  QJsonArray types, undescribed;
  QJsonObject properties;
  for (const auto& entry : catalog.types) {
    QJsonArray addresses;
    for (const auto* definition : entry.properties) {
      addresses.append(text(definition->id));
      if (!properties.contains(text(definition->id))) properties[text(definition->id)] = described(*definition);
    }
    types.append(QJsonObject{{"type", text(entry.type)}, {"family", text(entry.family)}, {"label", text(entry.label)},
        {"create", QJsonObject{{"method", kMethods[static_cast<std::size_t>(entry.create.method)]},
                               {"kind", text(entry.create.kind)}}},
        {"properties", addresses}});
  }
  for (const auto& [kind, code] : catalog.undescribed)
    undescribed.append(QJsonObject{{"kind", text(kind)}, {"code", text(code)}});
  QJsonArray material_properties, mapping_properties;
  for(const auto& definition:property_definitions())if(definition.id.starts_with("surface_material.")) {
    auto metadata=described(definition);
    metadata["keyable"]=definition.id!="surface_material.name";
    properties[text(definition.id)]=metadata;material_properties.append(text(definition.id));
  }
  for(const auto& definition:property_definitions())if(definition.id.starts_with("surface_material_tag.*.mapping.")) {
    auto metadata=described(definition);metadata["keyable"]=true;
    properties[text(definition.id)]=metadata;mapping_properties.append(text(definition.id));
  }
  QJsonArray resources{
      QJsonObject{{"kind", "material"}, {"label", "Material"}, {"describe", "material_describe"}, {"properties",material_properties}, {"rename","material_edit"}, {"edit","material_edit"}, {"commands",QJsonArray{"create","duplicate","rename","delete","delete_unused","reset_imported","select_users","restore_imported","texture","refresh_bounds","output_size","preview_size"}},
        {"texture_slots",QJsonArray{"base_color","metallic_roughness","normal","emissive","occlusion"}},
        {"texture_sources",QJsonArray{"none","imported","local","document","artboard","group"}},
        {"texture_storage",QJsonArray{"embedded","linked"}}},
      QJsonObject{{"kind", "material_tag"}, {"label", "Material Tag"}, {"describe", "material_describe"},
        {"mapping_properties",mapping_properties}, {"field_targets", QJsonArray{"surface_material_tag.*.mapping.offset_u","surface_material_tag.*.mapping.offset_v","surface_material_tag.*.mapping.position","surface_material_tag.*.mapping.rotation","surface_material_tag.*.mapping.scale_u","surface_material_tag.*.mapping.scale_v","surface_material_tag.*.mapping.scale"}}, {"field_owner", "tag"}, {"enabled_property", "surface_material_tag.*.enabled"}, {"value_type", "boolean"}, {"interpolation", "step"},
        {"remove", "material_edit"}, {"rename", "constraint_edit"}, {"edit","material_edit"}, {"commands",QJsonArray{"assign","remove_tags","relink","surface","make_unique"}}, {"surface_keyable",false}, {"material_keyable",false}}};
  return {{"resources", resources}, {"types", types}, {"properties", properties}, {"undescribed", undescribed},
          {"applicability", "default_created_instance"}};
}
}  // namespace

QJsonObject field_catalog() {
  QJsonArray kinds;
  for (const auto& entry : vecto::ui::windows::kFieldCreationCatalog) {
    auto category = QString::fromLatin1(entry.category);
    category.replace(QStringLiteral("&&"), QStringLiteral("&"));
    kinds.append(QJsonObject{{"id", text("field." + std::string(field_kind_name(entry.kind)))},
        {"label", QString::fromLatin1(entry.name) + QStringLiteral(" Field")}, {"role", "field"}, {"category", category}});
  }
  for (const auto& entry : vecto::ui::windows::kEffectorCreationCatalog)
    kinds.append(QJsonObject{{"id", text("effector." + std::string(effector_kind_name(entry.kind)))},
        {"label", QString::fromLatin1(entry.name) + QStringLiteral(" Effector")}, {"role", "effector"},
        {"category", "Effectors"}});
  return {{"kinds", kinds}, {"selection_aware", "normal"},
          {"modes", QJsonArray{"normal", "child", "parent", "sibling", "selection_aware"}},
          {"layer_kinds", QJsonArray{"source", "group", "remap", "rescale", "math", "clamp", "invert", "echo"}},
          {"profiles", QJsonArray{"remap", "along-remap", "noise-remap", "step-remap", "shader-remap", "sampler-remap"}}};
}

QJsonObject type_catalog() {
  // The catalogs are fixed for this build: describe once, on the first request.
  static const QJsonObject catalog = build();
  return catalog;
}
}  // namespace vecto_desktop::automation
