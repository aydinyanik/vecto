#include "vecto/core/appearance_entry_evaluation.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/document_materials.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/geometry/path_gradient.hpp"

namespace vecto::core {
EvaluatedAppearanceEntry evaluate_appearance_entry(const AppearanceEntry& entry,
    std::optional<Uuid> tag, const Uuid& definition) {
  EvaluatedAppearanceEntry result;
  result.entry = entry.id;
  result.tag = std::move(tag);
  result.definition = definition;
  result.kind = entry.kind;
  result.color = entry.color;
  result.stroke_width = entry.stroke_width;
  result.stroke_width_profile = entry.stroke_width_profile;
  result.stroke_pressure_influence = entry.stroke_pressure_influence;
  if (entry.brush_enabled && entry.brush_family != BrushFamily::none) {
#define BRUSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) result.MEMBER = entry.MEMBER;
#include "vecto/core/brush_fields.inc"
#undef BRUSH_FIELD
    result.brush_secondary_color = entry.brush_secondary_color;
    result.brush_art = entry.brush_art;
    result.brush_behavior = entry.brush_behavior;
  }
  result.stroke_alignment = entry.stroke_alignment;
  result.stroke_cap = entry.stroke_cap;
  result.stroke_fit_endpoints = entry.stroke_fit_endpoints;
  result.stroke_join = entry.stroke_join;
  result.miter_limit = entry.miter_limit;
  result.dash_pattern = stroke_dash_values(entry.dash_pattern);
  result.dash_offset = entry.dash_offset;
  result.opacity = entry.opacity;
  result.blend_mode = entry.blend_mode;
  result.overprint = entry.overprint;
  result.material = entry.material;
  result.path_length_material = entry.path_length_material;
  if (result.path_length_material && !result.path_length_material->enabled) {
    result.path_length_material.reset(); // discard only evaluated state
    result.material = {}; // disabled gradient renders the entry's solid Stroke color
  }
  if (result.path_length_material &&
      result.path_length_material->kind == PathLengthMaterialKind::path_length &&
      result.path_length_material->mode != PathGradientMode::along_curve)
    result.material = path_gradient_paint(*result.path_length_material);
  return result;
}
bool appearance_entry_paint_sampled(const EvaluatedAppearanceEntry& entry) noexcept {
  return !entry.blend_paint && !entry.material_mesh && entry.sdf_sources.empty() &&
      entry.material.type != FillMaterialType::sdf_gradient && entry.material.type != FillMaterialType::curvature &&
      entry.material.type != FillMaterialType::thickness && entry.material.type != FillMaterialType::unknown;
}
LinearRgba sample_appearance_entry_color(const EvaluatedAppearanceEntry& entry, const DrawItem& item, Point world, double along) {
  if (entry.path_length_material && entry.path_length_material->mode == PathGradientMode::along_curve)
    return geometry::sample_path_gradient(*entry.path_length_material, along);
  if (entry.path_length_material && entry.path_length_material->mode == PathGradientMode::index) {
    const auto& ramp = *entry.path_length_material;
    return sample_index_gradient(ramp.stops, item.member_index, item.member_count,
        gradient_ramp_window(ramp), ramp.index_spacing, ramp.reverse, ramp.extend, ramp.interpolation, ramp.longest_hue_route);
  }
  const auto mapping = inverse(entry.mapping_world);
  const MaterialSampleContext context{mapping ? transform_point(*mapping, world) : Point{}, world, entry.mapping_bounds,
      item.member_index, item.member_count};
  return sample_fill_material(entry.material, context, entry.color);
}
} // namespace vecto::core
