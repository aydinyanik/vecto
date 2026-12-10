#pragma once
#include "vecto/core/parametric_3d.hpp"
#include <initializer_list>
#include <string_view>

namespace vecto::core {
[[nodiscard]] inline bool property_is_simulation_length(std::string_view property) noexcept {
  return property=="physics.force.core_radius" ||
      property=="physics.force.range";
}
// Unit semantics belong to typed property addresses, never to translated labels.
// Ratios, normalized coordinates, counts, times and angles stay dimensionless.
[[nodiscard]] inline bool property_is_length(std::string_view property) noexcept {
  if (property.starts_with(kParametric3DPrefix)) {
    for (const auto& spec : parametric_3d_numbers())
      if (spec.id == property) return spec.length;
    return false;
  }
  // Audio parameters (Stereo Width, probe arcs, Ceiling) are never document lengths.
  if(property.starts_with("audio_") || property.starts_with("artboard.audio.")) return false;
  // Capture-space radii stay in source pixels, independent of document units.
  if(property=="recording.jitter.radius") return false;
  // Barcode bar height counts modules; the module itself is the document length.
  if(property=="primitive.barcode.height") return false;
  if(property=="primitive.barcode.module_size") return true;
  if(property=="primitive.qr.size" || property=="solid.depth" || property=="solid.bevel_radius" ||
     property=="solid.inflate_amount" || property=="solid.material.subsurface_radius" ||
     property=="plane.material.subsurface_radius") return true;
  if(property_is_simulation_length(property)) return true;
  if (property.starts_with("layout.") || property.starts_with("layout_item.")) {
    const auto name = property.substr(property.rfind('.') + 1);
    return name == "width" || name == "height" || name == "size" || name.starts_with("padding_") ||
        name == "gap" || name == "line_gap" || name == "min_width" || name == "min_height" ||
        name == "max_width" || name == "max_height" || name.starts_with("frame_");
  }
  if(property.starts_with("effect.")) {
    auto field=property.substr(7);
    if(field.size()>36 && field[36]=='.') field.remove_prefix(37);
    for(auto length:{"mask.feather","blur_radius","spread_radius","shadow_x","shadow_y","directional_distance",
         "radial_blur_distance","radial_blur_center_x","radial_blur_center_y",
        "transform.position_x","transform.position_y","transform.pivot_x","transform.pivot_y",
        "path_blur_distance","path_blur_radius","film_grain_size",
        "noise_deform_amount_x","noise_deform_amount_y","echo_spacing","echo_max_distance",
        "projected_light_x","projected_light_y","projected_length","projected_separation","pixelate_size", "mosaic.size", "mosaic.offset_x", "mosaic.offset_y", "halftone.spacing",
         "chromatic_aberration_distance","morphology.distance","neighborhood.distance","dither.offset_x","dither.offset_y",
         "directional.distance","path_blur.distance","path_blur.radius","shadow.offset.x","shadow.offset.y",
          "bevel.width","bevel.depth","bevel.soften","bevel.outer_width","bevel.outer_depth","bevel.texture_scale","contour.thickness"})
      if(field==length) return true;
    return false;
  }
  for(auto suffix:{".position.x",".position.y",".origin.x",".origin.y",".size.x",".size.y",
      ".spacing.x",".spacing.y",".center.x",".center.y",".target.x",".target.y",
      ".width",".height",".radius",".radius_y",".inner_radius",".corner_radius",
      ".inner_corner_radius",".thickness",".head_length",".hole_radius",".top_width",
      ".distance",".maximum_distance",".length",".amplitude",".normal_offset",".normal_variation",
      ".stroke_width",".dash_offset",".mapping_transform.tx",".mapping_transform.ty",
      ".sdf_offset.x",".sdf_offset.y",".sdf_pivot_offset.x",".sdf_pivot_offset.y"})
    if(property.ends_with(suffix)) return true;
  for(auto length:{"primitive.size","text.size","text.tracking","outline.offset",
      "extrude.vanishing.x","extrude.vanishing.y","extrude.focal_length","cloner.path.step",
      "resampler.spacing","resampler.tolerance","cloner.linear.step.x","cloner.linear.step.y",
      "primitive.grid.random_offset.x","primitive.grid.random_offset.y",
      "primitive.material.displacement_scale",
      "cloner.grid.odd_row_x","cloner.grid.even_row_x","cloner.grid.odd_column_y","cloner.grid.even_column_y",
      "cloner.area.odd_row_offset","cloner.area.even_row_offset","cloner.area.phase.x","cloner.area.phase.y",
      "cloner.path.along_offset","cloner.path.offset_variation","effector.spline.along_offset",
      "effector.spline.offset_variation","physics.collision_tolerance",
      "growth.sample_spacing","growth.max_edge","growth.step_size","growth.attraction_radius",
      "growth.kill_radius","growth.particle_radius","growth.launch_margin","growth.split_length",
      "growth.repulsion_radius","growth.sensor_distance","growth.cell_size","growth.padding",
      "growth.fuse_distance","growth.simplify_error"})
    if(property==length) return true;
  return false;
}
} // namespace vecto::core
