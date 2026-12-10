// The authored settings an evaluated FX copies from its entry (resolve_style_effects), shared
// with the per-pass views of FX Graph Repeat zones (fx_pass_view.hpp).

#include "vecto/core/fx_pass_view.hpp"

namespace vecto::core {

void copy_effect_settings(EvaluatedEffect& evaluated, const EffectEntry& effect) {
  evaluated.mask = effect.mask;
  evaluated.mask_source = effect.mask_source; evaluated.mask_target = effect.mask_target;
#define MOTION_BLUR_FIELD(M) evaluated.M = effect.M;
#include "vecto/core/motion_blur_fields.inc"
#undef MOTION_BLUR_FIELD
#define ECHO_FIELD(M) evaluated.M = effect.M;
#include "vecto/core/echo_fields.inc"
#undef ECHO_FIELD
  evaluated.echo_profiles = effect.echo_profiles;
  evaluated.effect = effect.id;
  evaluated.group = effect.group;
  evaluated.group_input = effect.group_input;
  evaluated.group_composition = effect.group_composition;
  evaluated.group_opacity = effect.group_opacity;
  evaluated.repeat = effect.repeat;
  evaluated.effect_only = effect.effect_only;
  evaluated.type = effect.type;
  evaluated.enabled = effect.enabled;
  evaluated.opacity = effect.opacity;
#include "blur_effect_evaluation.inc"
#include "texture_effect_evaluation.inc"
  evaluated.pixelate_size = effect.pixelate_size;
  evaluated.switch_index = effect.switch_index;
  evaluated.morphology = effect.morphology;
  evaluated.neighborhood = effect.neighborhood;
  evaluated.transition = effect.transition;
  evaluated.slice = effect.slice;
  evaluated.kaleidoscope = effect.kaleidoscope;
  evaluated.recursive_repeat = effect.recursive_repeat;
  evaluated.coordinate_space = effect.coordinate_space;
  evaluated.coordinate_space_source = effect.coordinate_space_source;
  evaluated.temporal_shift = effect.temporal_shift;
  evaluated.datamosh = effect.datamosh;
  evaluated.organic_flow = effect.organic_flow;
  evaluated.ink_bleed = effect.ink_bleed;
  evaluated.transform = effect.transform;
  evaluated.merge = effect.merge;
  evaluated.object_image = effect.object_image;
  evaluated.object_image_source = effect.object_image_source;
  evaluated.combine_channels = effect.combine_channels;
  evaluated.lens_distortion = effect.lens_distortion;
  evaluated.swirl = effect.swirl;
  evaluated.corner_pin = effect.corner_pin;
  evaluated.channel_shuffle = effect.channel_shuffle; evaluated.posterize = effect.posterize; evaluated.threshold = effect.threshold;
  evaluated.invert_colors = effect.invert_colors;
  evaluated.ocio = effect.ocio;
  evaluated.reaction_diffusion = effect.reaction_diffusion;
  evaluated.lenia = effect.lenia;
  evaluated.flow_blur = effect.flow_blur; evaluated.compression_cleanup = effect.compression_cleanup; evaluated.ink_lines = effect.ink_lines; evaluated.deflicker = effect.deflicker; evaluated.nan_cleanup = effect.nan_cleanup; evaluated.fx_baker = effect.fx_baker;
  evaluated.crosshatch = effect.crosshatch;
  evaluated.display = effect.display;
  evaluated.kuwahara = effect.kuwahara; evaluated.sharpen = effect.sharpen; evaluated.round_corners = effect.round_corners; evaluated.stroke = effect.stroke; evaluated.distance = effect.distance; evaluated.curvature = effect.curvature; evaluated.ambient_occlusion = effect.ambient_occlusion; evaluated.video_denoise = effect.video_denoise; evaluated.sdf_blend = effect.sdf_blend;
  evaluated.vignette = effect.vignette; evaluated.vignette_source = effect.vignette_source;
  evaluated.color_simplify = effect.color_simplify; evaluated.seamless_blend = effect.seamless_blend;
  evaluated.edge_smoothing = effect.edge_smoothing;
  evaluated.mosaic = effect.mosaic;
  evaluated.halftone = effect.halftone;
  evaluated.halftone_shapes = effect.halftone_shapes;
  evaluated.remove_small_details = effect.remove_small_details;
  evaluated.flood_fill = effect.flood_fill;
  evaluated.color_replace = effect.color_replace; evaluated.temperature_tint = effect.temperature_tint;
  evaluated.shadows_highlights=effect.shadows_highlights;
  evaluated.delta_keyer=effect.delta_keyer;
  evaluated.keyer_clean_plate=effect.keyer_clean_plate;evaluated.keyer_solid_source=effect.keyer_solid_source;
  evaluated.keyer_garbage_source=effect.keyer_garbage_source;
  evaluated.auto_gain = effect.auto_gain;
  evaluated.unmultiply_color = effect.unmultiply_color;
  evaluated.overlay_color = effect.overlay_color;
  evaluated.normal_map = effect.normal_map;
  evaluated.st_map = effect.st_map;
  evaluated.slope_blur = effect.slope_blur;
  evaluated.texture_blend = effect.texture_blend;
  evaluated.texture_source = effect.texture_source;
  evaluated.fx_reference_source = effect.fx_reference_source;
  evaluated.st_map_source = effect.st_map_source;
  evaluated.focus_blur = effect.focus_blur;
  evaluated.focus_blur_source = effect.focus_blur_source;
  evaluated.lens_source = effect.lens_source;
  evaluated.surface_map = effect.surface_map;
  evaluated.spectral_refraction = effect.spectral_refraction;
  evaluated.surface_source = effect.surface_source;
  evaluated.surface_reflection_source = effect.surface_reflection_source;
  evaluated.light_wrap = effect.light_wrap; evaluated.light_wrap_source = effect.light_wrap_source; evaluated.light_wrap_point = effect.light_wrap_point;
  evaluated.tone = effect.tone; evaluated.tone_matte_source = effect.tone_matte_source; evaluated.tone_light_point = effect.tone_light_point;
  evaluated.refine_matte = effect.refine_matte; evaluated.refine_matte_keep = effect.refine_matte_keep; evaluated.refine_matte_remove = effect.refine_matte_remove;
  evaluated.speed_lines = effect.speed_lines; evaluated.speed_lines_center = effect.speed_lines_center;
  evaluated.speed_lines_path = effect.speed_lines_path;
  evaluated.rain_drops = effect.rain_drops;
  evaluated.lens_flare = effect.lens_flare;
  evaluated.lens_flare_light = effect.lens_flare_light;
  evaluated.lens_flare_dirt_image = effect.lens_flare_dirt_image;
  evaluated.lens_flare_occluders = effect.lens_flare_occluders;
  evaluated.fragment_shift = effect.fragment_shift;
  evaluated.databend = effect.databend;
  evaluated.pixel_sort = effect.pixel_sort;
  evaluated.bevel = effect.bevel;
  evaluated.contour = effect.contour;
  evaluated.bevel_profiles = effect.bevel_profiles;
  evaluated.slice_source = effect.slice_source;
  evaluated.transition_noise = effect.transition_noise;
  evaluated.transition_shape_source = effect.transition_shape_source;
  evaluated.transition_luma_source = effect.transition_luma_source;
  evaluated.dither = effect.dither;
  evaluated.palette = effect.palette;
  evaluated.chromatic_aberration_distance =
      effect.chromatic_aberration_distance;
  evaluated.chromatic_aberration_angle = effect.chromatic_aberration_angle;
  evaluated.chromatic_aberration_channels = effect.chromatic_aberration_channels;
  evaluated.chromatic_aberration_first_blend = effect.chromatic_aberration_first_blend;
  evaluated.chromatic_aberration_second_blend = effect.chromatic_aberration_second_blend;
  evaluated.chromatic_aberration_background_aware = effect.chromatic_aberration_background_aware;
  evaluated.spread_radius = effect.spread_radius;
#define PROJECTED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) evaluated.MEMBER = effect.MEMBER;
#include "vecto/core/projected_shadow_fields.inc"
#undef PROJECTED_FIELD
#define LIGHT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH, APPLIES) evaluated.MEMBER = effect.MEMBER;
#include "vecto/core/light_effect_fields.inc"
#undef LIGHT_FIELD
  evaluated.shadow_offset = effect.shadow_offset;
  evaluated.shadow_color = effect.shadow_color;
  evaluated.shadow_opacity = effect.shadow_opacity;
  evaluated.blend_mode = effect.blend_mode;
  evaluated.wrap_edges = effect.wrap_edges;
  evaluated.adjustment_mix = effect.adjustment_mix;
  evaluated.hue_shift = effect.hue_shift;
  evaluated.saturation = effect.saturation;
  evaluated.luminance = effect.luminance;
  evaluated.colorize = effect.colorize;
  evaluated.colorize_hue = effect.colorize_hue;
  evaluated.colorize_saturation = effect.colorize_saturation;
  evaluated.brightness = effect.brightness;
  evaluated.contrast = effect.contrast;
  evaluated.gamma = effect.gamma;
  evaluated.linear_light = effect.linear_light;
  evaluated.levels = effect.levels;
  evaluated.curves = effect.curves;
  evaluated.hsv = effect.hsv;
}

}  // namespace vecto::core
