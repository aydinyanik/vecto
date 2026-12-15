#pragma once

#include "vecto/core/document_properties.hpp"
#include "vecto/core/effector_field_intent.hpp"

#include <string_view>

namespace vecto::core {

// Whether a Field of `kind` uses the Field setting `property` (field.*, scalar_noise.* or
// effector.sound.*). Shared by the inspector's targets and the Field node's card, so both show
// the settings of the Field's own type only. Settings of other types stay addressable while
// Field Type is keyed; this decides only what is offered.
[[nodiscard]] inline bool field_property_eligible(FieldKind kind, std::string_view property) {
  if (sound_field_property(property)) return kind == FieldKind::sound;
  if (property.starts_with("scalar_noise.")) return kind == FieldKind::noise;
  if (property.starts_with("field.time.")) return kind == FieldKind::time;
  if (property.starts_with("field.point.")) return kind == FieldKind::point;
  if (property.starts_with("field.particle.")) return kind == FieldKind::particle_property;
  if (property.starts_with("field.color_range.")) return kind == FieldKind::color_range;
  if (property.starts_with("field.optical_flow.")) return kind == FieldKind::optical_flow;
  if (property == kFieldDepthAiModel) return kind == FieldKind::depth_ai;
  if (property.starts_with("field.automata.")) return kind == FieldKind::automata_data;
  if (property.starts_with("field.data_source.")) return kind == FieldKind::data_source;
  if (property.starts_with("field.path_data.")) return kind == FieldKind::path;
  if (property.starts_with("field.object.") || property.starts_with(kFieldObjectsPrefix)) {
    return kind == FieldKind::object;
  }
  if (property.starts_with("field.growth.") || property.starts_with(kFieldGrowthSourcesPrefix) ||
      property.starts_with(kFieldGrowthSeedsPrefix) || property.starts_with(kFieldGrowthBridgesPrefix)) {
    return kind == FieldKind::growth;
  }
  if (property.starts_with("field.curvature.") || property.starts_with(kFieldCurvatureSourcesPrefix) ||
      property.starts_with(kFieldCurvatureOccludersPrefix)) {
    return kind == FieldKind::curvature;
  }
  if (property == kFieldKind || property == kFieldInvert) return true;
  if (property == kFieldIndexSingleFull || property == kFieldIndexModulo || property == kFieldIndexPopulation) {
    return kind == FieldKind::index;
  }
  if (property == kFieldDepth) {
    return kind == FieldKind::ellipse || kind == FieldKind::rectangle || kind == FieldKind::noise;
  }
  if (property == kFieldSizeX || property == kFieldSizeY) {
    return kind == FieldKind::linear || kind == FieldKind::radial || kind == FieldKind::ellipse ||
        kind == FieldKind::rectangle || kind == FieldKind::noise;
  }
  if (property == kFieldImageReference) {
    return kind == FieldKind::image || kind == FieldKind::color_range || kind == FieldKind::growth ||
        kind == FieldKind::optical_flow || kind == FieldKind::depth_ai;
  }
  if (property.starts_with("field.image.")) return kind == FieldKind::image;
  if (property.starts_with("field.path.")) return kind == FieldKind::path;
  if (property == kFieldPaintBlur) return kind == FieldKind::paint;
  return property == kFieldRandomSeed && kind == FieldKind::random;
}

}  // namespace vecto::core
