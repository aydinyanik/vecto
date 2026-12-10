#include "vecto/core/evaluated_input.hpp"
#include "vecto/core/evaluator.hpp"
#include "paint_layer_item.hpp"
#include "layer_3d_capture.hpp"
#include <algorithm>
namespace vecto::core {
namespace {
bool same_scene(const EvaluatedScene&, const EvaluatedScene&, unsigned, bool);
bool same_item(const DrawItem& left, const DrawItem& right, unsigned depth, bool compare_nested) {
  if (depth > 32) return false;
  const auto path_equal = [](const auto& a, const auto& b) {
    return a == b || (a && b && *a == *b);
  };
    return left.owner == right.owner && left.source == right.source && left.loom_strand == right.loom_strand &&
        left.artboard_owner == right.artboard_owner && left.artboard_transform == right.artboard_transform &&
        left.world_matrix == right.world_matrix && left.transform == right.transform &&
        left.local_bounds == right.local_bounds && left.transformed_bounds == right.transformed_bounds &&
        left.visual_bounds == right.visual_bounds && left.local_clip == right.local_clip &&
        path_equal(left.path, right.path) && path_equal(left.local_clip_path, right.local_clip_path) &&
        left.image_key == right.image_key &&
        left.image_pixels == right.image_pixels &&
        left.image_pending == right.image_pending && left.scan_cleanup == right.scan_cleanup &&
        left.image_plate == right.image_plate && left.composition_input == right.composition_input &&
        left.spatial_card == right.spatial_card && left.particle_pose == right.particle_pose &&
        left.particle_instance == right.particle_instance && left.particle_paint == right.particle_paint &&
        left.particle_batch == right.particle_batch && left.canonical_filled_region == right.canonical_filled_region &&
        left.ignore_parent_clip == right.ignore_parent_clip && left.ignore_ancestor_clips == right.ignore_ancestor_clips &&
        left.perspective_source_item == right.perspective_source_item &&
        left.perspective_source_to_world == right.perspective_source_to_world &&
        same_video_retime(left.video_retime, right.video_retime) && same_video_provenance(left.video_provenance, right.video_provenance) &&
        same_paint_raster(left.paint_raster, right.paint_raster) &&
        same_raster_warp(left.raster_warp, right.raster_warp) && same_data_gradient_field(left.data_field, right.data_field) &&
        (left.filter_input == right.filter_input || (compare_nested && left.filter_input && right.filter_input && same_scene(*left.filter_input, *right.filter_input, depth + 1, true))) && left.text_layout == right.text_layout &&
        left.text_paint_plan == right.text_paint_plan && left.text_path_scale == right.text_path_scale &&
        left.color == right.color && left.appearance_layers == right.appearance_layers &&
        left.appearance_program == right.appearance_program && left.style_program == right.style_program &&
        left.composite_scopes == right.composite_scopes && left.appearance_resolved == right.appearance_resolved &&
        left.independent_stroke_contours == right.independent_stroke_contours &&
        left.paint_visible == right.paint_visible && left.stale == right.stale &&
        left.modifiers == right.modifiers && left.modifier_mappings == right.modifier_mappings &&
        left.generated_instance == right.generated_instance && left.halftone_mark == right.halftone_mark && left.instance_index == right.instance_index &&
        left.instance_source_index == right.instance_source_index && left.instance_source_root == right.instance_source_root &&
        left.member_index == right.member_index && left.member_count == right.member_count &&
        left.member_draw_order == right.member_draw_order &&
        left.clone_occurrences == right.clone_occurrences && left.expansion_path == right.expansion_path &&
        left.instance_selections == right.instance_selections &&
        left.instance_viewport_display == right.instance_viewport_display && left.instance_show_index == right.instance_show_index &&
        left.continuous_blend_owner == right.continuous_blend_owner &&
        left.continuous_blend_parameter == right.continuous_blend_parameter &&
        left.blend_color_space == right.blend_color_space &&
        left.blend_longest_hue_route == right.blend_longest_hue_route &&
        left.continuous_blend_path == right.continuous_blend_path &&
        left.continuous_blend_fill_progress == right.continuous_blend_fill_progress &&
        (left.continuous_blend_color_spline == right.continuous_blend_color_spline ||
         (left.continuous_blend_color_spline && right.continuous_blend_color_spline &&
          *left.continuous_blend_color_spline == *right.continuous_blend_color_spline)) &&
        left.role == right.role && left.stroke == right.stroke;
}
bool same_scene(const EvaluatedScene& a, const EvaluatedScene& b, unsigned depth, bool compare_nested) {
  return depth <= 32 && a.quality == b.quality && a.artboard_bounds == b.artboard_bounds &&
      same_layer_3d_capture(a, b) && a.artboard_transform == b.artboard_transform &&
      a.artboards == b.artboards && a.paint_scopes == b.paint_scopes &&
      std::ranges::equal(a.items, b.items, [&](const auto& x, const auto& y) { return same_item(x,y,depth,compare_nested); });
}
}
bool same_evaluated_input(const DrawItem& a, const DrawItem& b) { return same_item(a,b,0,true); }
// Preserve reference sampling's existing nested-input pointer invalidation.
bool same_reference_scene(const EvaluatedScene& a, const EvaluatedScene& b) { return same_scene(a,b,0,false); }
}
