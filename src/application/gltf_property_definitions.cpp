#include "gltf_property_definitions.hpp"
#include "vecto/core/gltf_intent.hpp"
#include <algorithm>
namespace vecto::core {
namespace {
std::string_view section(std::string_view id) {
  if(id.starts_with("gltf.light.0."))return "Key Light";
  if(id.starts_with("gltf.light.1."))return "Fill Light";
  if(id.starts_with("gltf.light.2."))return "Third Light";
  if(id.starts_with("gltf.ground"))return "Ground";
  if(id=="gltf.scene" || id=="gltf.clip" || id=="gltf.imported_camera" || id=="gltf.native_camera")return "Reference Source";
  if(id.starts_with(kGltfVisibilityPrefix))return "Visibility";
  if(id=="gltf.display" || id=="gltf.maps" || id=="gltf.receive_shadows" || id=="gltf.shadows" || id=="gltf.shadow_softness")return "Display";
  return "Timing";
}
}
void append_gltf_property_definitions(std::vector<PropertyDefinition>& out) {
  out.push_back({.id="surface_material.name",.label="Name",.type=PropertyType::string,.section="Basic"});
  out.push_back({.id="surface_material_tag.*.mapping.uv",.label="UV Set",.type=PropertyType::string,.choices="Inherit|UV0|UV1",.options={{-1,"inherit","Inherit"},{0,"uv0","UV0"},{1,"uv1","UV1"}},.section="Mapping"});
  out.push_back({.id="surface_material_tag.*.mapping.offset_u",.label="Offset U",.type=PropertyType::number,.minimum=-1000000,.maximum=1000000,.step=.01,.decimals=3,.unit="",.section="Mapping"});
  out.push_back({.id="surface_material_tag.*.mapping.offset_v",.label="Offset V",.type=PropertyType::number,.minimum=-1000000,.maximum=1000000,.step=.01,.decimals=3,.unit="",.section="Mapping"});
  out.push_back({.id="surface_material_tag.*.mapping.scale_u",.label="Scale U",.type=PropertyType::number,.minimum=-1000000,.maximum=1000000,.step=.01,.decimals=3,.unit="",.section="Mapping"});
  out.push_back({.id="surface_material_tag.*.mapping.scale_v",.label="Scale V",.type=PropertyType::number,.minimum=-1000000,.maximum=1000000,.step=.01,.decimals=3,.unit="",.section="Mapping"});
  out.push_back({.id="surface_material_tag.*.mapping.rotation",.label="Rotation",.type=PropertyType::number,.minimum=-1000000,.maximum=1000000,.step=1,.decimals=3,.unit="°",.section="Mapping"});
  out.push_back({.id="surface_material_tag.*.mapping.wrap_u",.label="Wrap U",.type=PropertyType::string,.choices="Inherit|Repeat|Clamp|Mirror",.options={{-1,"inherit","Inherit"},{0,"repeat","Repeat"},{1,"clamp","Clamp"},{2,"mirror","Mirror"}},.section="Mapping"});
  out.push_back({.id="surface_material_tag.*.mapping.wrap_v",.label="Wrap V",.type=PropertyType::string,.choices="Inherit|Repeat|Clamp|Mirror",.options={{-1,"inherit","Inherit"},{0,"repeat","Repeat"},{1,"clamp","Clamp"},{2,"mirror","Mirror"}},.section="Mapping"});
  const auto start=out.size();
  for(const auto& spec:gltf_number_specs())
    out.push_back({.id=spec.id,.label=spec.label,.type=PropertyType::number,.minimum=spec.minimum,.maximum=spec.maximum,.step=spec.step,.decimals=3,.section=section(spec.id)});
  for(const auto& spec:gltf_bool_specs())
    out.push_back({.id=spec.id,.label=spec.label,.type=PropertyType::boolean,.section=section(spec.id)});
  for(const auto& spec:gltf_color_specs())
    out.push_back({.id=spec.id,.label=spec.label,.type=PropertyType::color,.section=section(spec.id)});
  for(const auto& spec:gltf_integer_specs()) {
    PropertyDefinition property{.id=spec.id,.label=spec.label,.type=PropertyType::string,.minimum=double(spec.minimum),.maximum=double(spec.maximum),.decimals=0,.section=section(spec.id)};
    if(!spec.choices[0].empty()) {
      property.type=PropertyType::string;
      for(std::size_t index=0;index<spec.choices.size();++index) {
        if(index)property.choices+='|';
        property.choices+=spec.choices[index];
        property.options.push_back({std::int64_t(index),std::string(spec.choices[index]),std::string(spec.choices[index])});
      }
    }
    out.push_back(std::move(property));
  }
  out.push_back({.id="gltf.native_camera",.label="Native Camera",.type=PropertyType::string,.section="Reference Source"});
  std::stable_sort(out.begin()+std::ptrdiff_t(start),out.end(),[](const auto& a,const auto& b) {
    const auto rank=[](std::string_view name) {
      constexpr std::array names{"Reference Source","Timing","Display","Visibility","Ground","Key Light","Fill Light","Third Light"};
      return std::ranges::find(names,name)-names.begin();
    };
    return rank(a.section)<rank(b.section);
  });
}
}
