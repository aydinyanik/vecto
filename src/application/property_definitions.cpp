#include "vecto/core/property_definitions.hpp"
#include "vecto/core/image_source_target.hpp"
#include "property_presentation.hpp"
#include "gltf_property_definitions.hpp"
#include "splat_property_definitions.hpp"
#include "parametric_3d_property_definitions.hpp"
#include "layer_3d_property_definitions.hpp"
#include "particle_3d_property_definitions.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/text_effector.hpp"
#include "vecto/core/layout_channels.hpp"
#include "vecto/core/object_output.hpp"
#include "vecto/core/mobius_deformer.hpp"
#include "vecto/core/julia_deformer.hpp"
#include "vecto/core/grid_snap_deformer.hpp"
#include "vecto/core/inflate_deformer.hpp"
#include "vecto/core/angle_snap_deformer.hpp"
#include "vecto/core/spirograph_deformer.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/blend_alignment_animation.hpp"
#include "vecto/core/noise_animation.hpp"
#include "vecto/core/text_typography.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/custom_property.hpp"
#include "vecto/core/puzzle_properties.hpp"
#include <algorithm>
#include <limits>
#include <unordered_map>

namespace vecto::core {
void present_properties(std::vector<PropertyDefinition>& definitions) {
  append_gltf_property_definitions(definitions);
  append_splat_property_definitions(definitions);
  append_parametric_3d_property_definitions(definitions);
  for (auto& definition : definitions)
    if (definition.type == PropertyType::number)
      if (const auto binding = bind_authored_property(definition.id);
          binding && binding.property->type == AnimationValueType::integer)
        definition.decimals = 0;
  present_cloner_properties(definitions);
  present_generate_properties(definitions);
  present_effector_field_properties(definitions);
  present_panel_properties(definitions);
  // Concrete UUID addresses resolve to these types; per-owner validation and
  // clamping remain in the authored custom-property write path.
  definitions.push_back({"custom.number.*", "Custom number", PropertyType::number, {},
      -(std::numeric_limits<double>::max)(), (std::numeric_limits<double>::max)()});
  definitions.push_back({"custom.boolean.*", "Custom checkbox", PropertyType::boolean});
  definitions.push_back({"custom.choice.*", "Custom dropdown", PropertyType::string});
  definitions.push_back({"custom.color.*", "Custom color", PropertyType::color});
}

std::span<const PropertyDefinition> property_definitions() {
#include "common_property_definitions.inc"
  return definitions;
}

const PropertyDefinition* find_property_definition(std::string_view id) {
  static const auto index = [] {
    std::unordered_map<std::string_view, const PropertyDefinition*> result;
    for (const auto& definition : property_definitions()) result.emplace(definition.id, &definition);
    return result;
  }();
  std::string normalized;
  if (custom_property_id(id)) {
    normalized = std::string(id.substr(0, id.rfind('.') + 1)) + "*";
    id = normalized;
  }
  if(id.starts_with("surface_material_tag.")) {
    const auto mapping=id.find(".mapping.");
    if(mapping!=std::string_view::npos) {normalized="surface_material_tag.*"+std::string(id.substr(mapping));id=normalized;}
  }
  const auto found = index.find(id);
  return found == index.end() ? nullptr : found->second;
}
}
