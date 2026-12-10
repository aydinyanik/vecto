#include "effect_property_match.hpp"
#include "vecto/core/effect_animation.hpp"
namespace vecto::core {
bool effect_properties_match(const EffectEntry& effect,
                       const EffectProperties& value) {
  if (value.spectral_refraction) return false;
  if (value.auto_gain_remap) return false;
  if (value.swirl_remap || value.light_wrap_falloff || value.morphology_profile || value.distance_falloff) return false;
  if (value.light_wrap) {
    auto next = effect.light_wrap; apply_light_wrap_patch(next, *value.light_wrap);
    if (effect.type != EffectType::light_wrap || !valid_light_wrap(next) || next != effect.light_wrap) return false;
  }
  if (value.tone) {
    auto next = effect.tone; apply_tone_patch(next, *value.tone);
    if (effect.type != EffectType::tone || !valid_tone(next) || next != effect.tone) return false;
  }
  if (value.speed_lines) {
    auto next = effect.speed_lines; apply_speed_lines_patch(next, *value.speed_lines);
    if (effect.type != EffectType::speed_lines || !valid_speed_lines(next) || next != effect.speed_lines) return false;
  }
  if (value.lens_flare_element || value.lens_flare_elements || value.lens_flare_group || value.lens_flare_occluders ||
      value.lens_flare_occluder)
    return false;
  if (value.lens_flare) {
    auto next = effect.lens_flare; apply_lens_flare_patch(next, *value.lens_flare);
    if (effect.type != EffectType::lens_flare || !valid_lens_flare(next) || next != effect.lens_flare) return false;
  }
  if (value.lens_flare_light && *value.lens_flare_light != effect.lens_flare_light) return false;
  if (value.lens_flare_dirt_image && *value.lens_flare_dirt_image != effect.lens_flare_dirt_image) return false;
  if ((value.speed_lines_center && *value.speed_lines_center != effect.speed_lines_center) ||
      (value.speed_lines_path && *value.speed_lines_path != effect.speed_lines_path)) return false;
  if (value.halftone) {
    auto next = effect.halftone; apply_halftone_fx_patch(next, *value.halftone);
    if (effect.type != EffectType::halftone || !valid_halftone_fx(next) || next != effect.halftone) return false;
  }
  if (value.halftone_shapes && (effect.type != EffectType::halftone || *value.halftone_shapes != effect.halftone_shapes))
    return false;
  if ((value.tone_matte_source && *value.tone_matte_source != effect.tone_matte_source) ||
      (value.tone_light_point && *value.tone_light_point != effect.tone_light_point)) return false;
  if ((value.refine_matte_keep && *value.refine_matte_keep != effect.refine_matte_keep) ||
      (value.refine_matte_remove && *value.refine_matte_remove != effect.refine_matte_remove)) return false;
  if ((value.light_wrap_source && *value.light_wrap_source != effect.light_wrap_source) ||
      (value.light_wrap_point && *value.light_wrap_point != effect.light_wrap_point)) return false;
  if (value.auto_gain) {
    auto next = effect.auto_gain; apply_auto_gain_patch(next, *value.auto_gain);
    if (effect.type != EffectType::auto_gain || next != effect.auto_gain) return false;
  }
  if (value.hsv_curve) return false;
  if (value.hsv) {
    auto next = effect.hsv; apply_hsv_curves_patch(next, *value.hsv);
    if (effect.type != EffectType::hsv_curves || next != effect.hsv) return false;
  }
  if (value.ramp_interpolation && ((!uses_effect_color_ramp(effect.type) &&
      effect.type != EffectType::contour_lines) || effect.ramp_interpolation != *value.ramp_interpolation)) return false;
  if (value.ramp_longest_hue_route && ((!uses_effect_color_ramp(effect.type) &&
      effect.type != EffectType::contour_lines) || effect.ramp_longest_hue_route != *value.ramp_longest_hue_route)) return false;
  if (value.ramp_arrangement || value.ramp_sample_count ||
      (value.ramp_sampling && effect.ramp_sampling != value.ramp_sampling)) return false;
  if (value.unmultiply_color && (effect.type != EffectType::unmultiply ||
      effect.unmultiply_color != *value.unmultiply_color)) return false;
  if (value.overlay_color && (effect.type != EffectType::color_overlay ||
      effect.overlay_color != *value.overlay_color)) return false;
  if (value.lens) {
    auto next = effect.lens; apply_lens_blur_patch(next, *value.lens);
    if (effect.type != EffectType::lens_blur || !valid_lens_blur(next) || next != effect.lens) return false;
  }
  if (value.lens_source && *value.lens_source != effect.lens_source) return false;
  if (value.mask_source || value.mask_target) return false;
  if (value.mask) {
    auto next = effect.mask; apply_mask_patch(next, *value.mask);
    if (!effect_has_mask_input(effect) || !valid_mask(next) || next != effect.mask) return false;
  }
  if (value.merge) {
    auto next = effect.merge; apply_merge_patch(next, *value.merge);
    if (effect.type != EffectType::merge || !valid_merge(next) || next != effect.merge) return false;
  }
  if(value.contour_remap || value.contour_stop || (value.contour_stops && *value.contour_stops!=effect.contour.stops)) return false;
  if(value.contour) {
    auto next=effect.contour;apply_contour_patch(next,*value.contour);
    if(effect.type!=EffectType::contour_lines || !valid_contour(next) || next!=effect.contour) return false;
  }
  if (value.texture_noise_settings || value.texture_stop ||
      (value.texture_noise && *value.texture_noise != effect.noise_texture.noise) ||
      (value.texture_stops && *value.texture_stops != effect.noise_texture.stops) ||
      (value.texture_colorize && *value.texture_colorize != effect.noise_texture.colorize)) return false;
  if (value.echo_profile || value.bevel_profile || value.reset_all_curves) return false;
  if (value.bevel) {
    auto next = effect.bevel; apply_bevel_patch(next, *value.bevel);
    if (effect.type != EffectType::bevel_emboss || !valid_bevel(next) || next != effect.bevel) return false;
  }
  if (value.kaleidoscope) {
    auto next = effect.kaleidoscope; apply_kaleidoscope_patch(next, *value.kaleidoscope);
    if (effect.type != EffectType::kaleidoscope || !valid_kaleidoscope(next) || next != effect.kaleidoscope) return false;
  }
  if (value.coordinate_space) {
    auto next = effect.coordinate_space; apply_coordinate_space_patch(next, *value.coordinate_space);
    if (effect.type != EffectType::coordinate_space || !valid_coordinate_space(next) || next != effect.coordinate_space) return false;
  }
  if (value.recursive_repeat) {
    auto next = effect.recursive_repeat; apply_recursive_repeat_patch(next, *value.recursive_repeat);
    if (effect.type != EffectType::recursive_repeat || !valid_recursive_repeat(next) || next != effect.recursive_repeat) return false;
  }
  if (value.coordinate_space_source && (effect.type != EffectType::coordinate_space ||
      *value.coordinate_space_source != effect.coordinate_space_source)) return false;
  if (value.temporal_shift) {
    auto next = effect.temporal_shift; apply_temporal_shift_patch(next, *value.temporal_shift);
    if (effect.type != EffectType::temporal_shift || !valid_temporal_shift(next) || next != effect.temporal_shift) return false;
  }
  if (value.datamosh) {
    auto next = effect.datamosh; apply_datamosh_patch(next, *value.datamosh);
    if (effect.type != EffectType::datamosh || !valid_datamosh(next) || next != effect.datamosh) return false;
  }
  if (value.rain_drops) {
    auto next = effect.rain_drops;
    apply_rain_drops_patch(next, *value.rain_drops);
    if (effect.type != EffectType::rain_drops || !valid_rain_drops(next) || next != effect.rain_drops) return false;
  }
  if (value.ink_bleed) {
    auto next = effect.ink_bleed; apply_ink_bleed_patch(next, *value.ink_bleed);
    if (effect.type != EffectType::ink_bleed || !valid_ink_bleed(next) || next != effect.ink_bleed) return false;
  }
  if (value.transform) {
    auto next = effect.transform; apply_raster_transform_patch(next, *value.transform);
    if ((effect.type != EffectType::transform && effect.type != EffectType::merge) || !valid_raster_transform(next) ||
        next != effect.transform) return false;
  }
  if (value.corner_pin) {
    auto next = effect.corner_pin; apply_corner_pin_patch(next, *value.corner_pin);
    if (effect.type != EffectType::corner_pin || !valid_corner_pin(next) || next != effect.corner_pin) return false;
  }
  if (value.lens_distortion) {
    auto next = effect.lens_distortion; apply_lens_distortion_patch(next, *value.lens_distortion);
    if (effect.type != EffectType::lens_distortion || !valid_lens_distortion(next) || next != effect.lens_distortion) return false;
  }
  if (value.swirl) {
    auto next = effect.swirl; apply_swirl_patch(next, *value.swirl);
    if (effect.type != EffectType::swirl || !valid_swirl(next) || next != effect.swirl) return false;
  }
  if (value.morphology) {
    auto next = effect.morphology; apply_morphology_patch(next, *value.morphology);
    if (effect.type != EffectType::erode_dilate || !valid_morphology(next) || next != effect.morphology) return false;
  }
  if (value.channel_shuffle) {
    auto next = effect.channel_shuffle; apply_channel_shuffle_patch(next, *value.channel_shuffle);
    if (effect.type != EffectType::channel_shuffle || !valid_channel_shuffle(next) || next != effect.channel_shuffle) return false;
  }
  if (value.threshold) {
    auto next = effect.threshold; apply_threshold_patch(next, *value.threshold);
    if (effect.type != EffectType::threshold || !valid_threshold(next) || next != effect.threshold) return false;
  }
  if (value.posterize) {
    auto next = effect.posterize; apply_posterize_patch(next, *value.posterize);
    if (effect.type != EffectType::posterize || !valid_posterize(next) || next != effect.posterize) return false;
  }
  if (value.ocio) {
    auto next = effect.ocio; apply_ocio_effect_patch(next, *value.ocio);
    if (!is_ocio_effect(effect.type) || !valid_ocio_effect(next) || next != effect.ocio) return false;
  }
  if (value.invert_colors) {
    auto next = effect.invert_colors; apply_invert_colors_patch(next, *value.invert_colors);
    if (effect.type != EffectType::invert_colors || !valid_invert_colors(next) || next != effect.invert_colors) return false;
  }
  if (value.kuwahara) {
    auto next = effect.kuwahara; apply_kuwahara_patch(next, *value.kuwahara);
    if (effect.type != EffectType::kuwahara || !valid_kuwahara(next) || next != effect.kuwahara) return false;
  }
  if (value.refine_matte) {
    auto next = effect.refine_matte; apply_refine_matte_patch(next, *value.refine_matte);
    if (effect.type != EffectType::refine_matte || !valid_refine_matte(next) || next != effect.refine_matte) return false;
  }
  if (value.compression_cleanup) {
    auto next = effect.compression_cleanup; apply_compression_cleanup_patch(next, *value.compression_cleanup);
    if (effect.type != EffectType::compression_cleanup || !valid_compression_cleanup(next) || next != effect.compression_cleanup) return false;
  }
  if (value.ink_lines) {
    auto next = effect.ink_lines; apply_ink_lines_patch(next, *value.ink_lines);
    if (effect.type != EffectType::ink_lines || !valid_ink_lines(next) || next != effect.ink_lines) return false;
  }
  if (value.deflicker) {
    auto next = effect.deflicker; apply_deflicker_patch(next, *value.deflicker);
    if (effect.type != EffectType::deflicker || !valid_deflicker(next) || next != effect.deflicker) return false;
  }
  if (value.nan_cleanup) {
    auto next = effect.nan_cleanup;
    apply_nan_cleanup_patch(next, *value.nan_cleanup);
    if (effect.type != EffectType::nan_cleanup || !valid_nan_cleanup(next) || next != effect.nan_cleanup) return false;
  }
  if (value.reaction_diffusion) {
    auto next = effect.reaction_diffusion;
    apply_reaction_diffusion_patch(next, *value.reaction_diffusion);
    if (effect.type != EffectType::reaction_diffusion || !valid_reaction_diffusion(next) ||
        next != effect.reaction_diffusion) return false;
  }
  if (value.lenia) {
    auto next = effect.lenia;
    apply_lenia_patch(next, *value.lenia);
    if (effect.type != EffectType::lenia || !valid_lenia(next) || next != effect.lenia) return false;
  }
  if (value.flow_blur) {
    auto next = effect.flow_blur; apply_flow_blur_patch(next, *value.flow_blur);
    if (effect.type != EffectType::flow_blur || !valid_flow_blur(next) || next != effect.flow_blur) return false;
  }
  if (value.crosshatch) {
    auto next = effect.crosshatch; apply_crosshatch_patch(next, *value.crosshatch);
    if (effect.type != EffectType::crosshatch || !valid_crosshatch(next) || next != effect.crosshatch) return false;
  }
  if (value.display) {
    auto next = effect.display; apply_display_patch(next, *value.display);
    if (effect.type != EffectType::display || !valid_display(next) || next != effect.display) return false;
  }
  if (value.video_denoise) {
    auto next = effect.video_denoise; apply_video_denoise_patch(next, *value.video_denoise);
    if (effect.type != EffectType::video_denoise || !valid_video_denoise(next) || next != effect.video_denoise) return false;
  }
  if (value.fx_baker) {
    auto next = effect.fx_baker; apply_fx_baker_patch(next, *value.fx_baker);
    if (effect.type != EffectType::fx_baker || !valid_fx_baker(next) || next != effect.fx_baker) return false;
  }
  if (value.distance) {
    auto next = effect.distance; apply_distance_patch(next, *value.distance);
    if (effect.type != EffectType::distance || !valid_distance(next) || next != effect.distance) return false;
  }
  if (value.curvature) {
    auto next = effect.curvature; apply_curvature_fx_patch(next, *value.curvature);
    if (effect.type != EffectType::curvature || !valid_curvature_fx(next) || next != effect.curvature) return false;
  }
  if (value.ambient_occlusion) {
    auto next = effect.ambient_occlusion; apply_ambient_occlusion_patch(next, *value.ambient_occlusion);
    if (effect.type != EffectType::ambient_occlusion || !valid_ambient_occlusion_fx(next) || next != effect.ambient_occlusion)
      return false;
  }
  if (value.flood_fill) {
    auto next = effect.flood_fill; apply_flood_fill_patch(next, *value.flood_fill);
    if (effect.type != EffectType::flood_fill || !valid_flood_fill(next) || next != effect.flood_fill) return false;
  }
  if (value.round_corners) {
    auto next = effect.round_corners; apply_round_corners_patch(next, *value.round_corners);
    if (effect.type != EffectType::round_corners || !valid_round_corners(next) || next != effect.round_corners)
      return false;
  }
  if (value.stroke) {
    auto next = effect.stroke; apply_stroke_fx_patch(next, *value.stroke);
    if (effect.type != EffectType::stroke || !valid_stroke_fx(next) || next != effect.stroke) return false;
  }
  if (value.sharpen) {
    auto next = effect.sharpen; apply_sharpen_patch(next, *value.sharpen);
    if (effect.type != EffectType::sharpen || !valid_sharpen(next) || next != effect.sharpen) return false;
  }
  if (value.seamless_blend) {
    auto next = effect.seamless_blend; apply_seamless_blend_patch(next, *value.seamless_blend);
    if (effect.type != EffectType::seamless_blend || !valid_seamless_blend(next) || next != effect.seamless_blend) return false;
  }
  if (value.vignette_source && *value.vignette_source != effect.vignette_source) return false;
  if (value.vignette) {
    auto next = effect.vignette; apply_vignette_patch(next, *value.vignette);
    if (effect.type != EffectType::vignette || !valid_vignette(next) || next != effect.vignette) return false;
  }
  if (value.sdf_blend) {
    auto next = effect.sdf_blend; apply_sdf_blend_patch(next, *value.sdf_blend);
    if (effect.type != EffectType::sdf_blend || !valid_sdf_blend(next) || next != effect.sdf_blend) return false;
  }
  if (value.color_simplify) {
    auto next = effect.color_simplify; apply_color_simplify_patch(next, *value.color_simplify);
    if (effect.type != EffectType::color_simplify || !valid_color_simplify(next) || next != effect.color_simplify) return false;
  }
  if (value.remove_small_details) {
    auto next = effect.remove_small_details; apply_remove_small_details_patch(next, *value.remove_small_details);
    if (effect.type != EffectType::remove_small_details || !valid_remove_small_details(next) || next != effect.remove_small_details) return false;
  }
  if (value.mosaic) {
    auto next = effect.mosaic; apply_mosaic_patch(next, *value.mosaic);
    if (effect.type != EffectType::mosaic || !valid_mosaic(next) || next != effect.mosaic) return false;
  }
  if (value.edge_smoothing) {
    auto next = effect.edge_smoothing; apply_edge_smoothing_patch(next, *value.edge_smoothing);
    if (effect.type != EffectType::edge_smoothing || !valid_edge_smoothing(next) || next != effect.edge_smoothing) return false;
  }
  if (value.color_replace) {
    auto next = effect.color_replace; apply_color_replace_patch(next, *value.color_replace);
    if (effect.type != EffectType::color_replace || !valid_color_replace(next) || next != effect.color_replace) return false;
  }
  if (value.delta_keyer) {
    auto next=effect.delta_keyer;apply_delta_keyer_patch(next,*value.delta_keyer);
    if (effect.type!=EffectType::delta_keyer || !valid_delta_keyer(next) || next!=effect.delta_keyer) return false;
  }
  if (value.keyer_clean_plate || value.keyer_solid_source || value.keyer_garbage_source) return false;
  if (value.shadows_highlights && (effect.type!=EffectType::shadows_highlights || !unchanged_shadows_highlights(effect.shadows_highlights,*value.shadows_highlights))) return false;
  if (value.temperature_tint) {
    auto next = effect.temperature_tint; apply_temperature_tint_patch(next, *value.temperature_tint);
    if (effect.type != EffectType::temperature_tint || !valid_temperature_tint(next) || next != effect.temperature_tint) return false;
  }
  if (value.gradient_map) {
    auto next = effect.gradient_map; apply_gradient_map_patch(next, *value.gradient_map);
    if (effect.type != EffectType::gradient_map || !valid_gradient_map(next) || next != effect.gradient_map) return false;
  }
  if (value.normal_map) {
    auto next = effect.normal_map; apply_normal_map_patch(next, *value.normal_map);
    if (effect.type != EffectType::normal_map || !valid_normal_map(next) || next != effect.normal_map) return false;
  }
  if (value.organic_flow_noise || value.organic_flow_noise_settings || value.organic_source_remap) return false;
  if (value.organic_flow) {
    auto next=effect.organic_flow; apply_organic_flow_patch(next,*value.organic_flow);
    if (effect.type!=EffectType::organic_flow || !valid_organic_flow(next) || next!=effect.organic_flow) return false;
  }
  if (value.surface_response || value.surface_source || value.surface_reflection_source) return false;
  if (value.fx_reference_source) return false;
  if (value.object_image_source) return false;
  if (value.object_image) {
    auto next = effect.object_image;
    apply_object_image_patch(next, *value.object_image);
    if (effect.type != EffectType::object_image || !valid_object_image(next) || next != effect.object_image) return false;
  }
  if (value.combine_channels) {
    auto next = effect.combine_channels;
    apply_combine_channels_patch(next, *value.combine_channels);
    if (effect.type != EffectType::combine_channels || !valid_combine_channels(next) || next != effect.combine_channels)
      return false;
  }
  if (value.focus_blur_source) return false;
  if (value.focus_blur) {
    auto next = effect.focus_blur;
    apply_focus_blur_patch(next, *value.focus_blur);
    if (effect.type != EffectType::focus_blur || !valid_focus_blur(next) || next != effect.focus_blur) return false;
  }
  if (value.texture_source) return false;
  if (value.slope_blur) {
    auto next = effect.slope_blur;
    apply_slope_blur_patch(next, *value.slope_blur);
    if (effect.type != EffectType::slope_blur || !valid_slope_blur(next) || next != effect.slope_blur) return false;
  }
  if (value.texture_blend) {
    auto next = effect.texture_blend;
    apply_texture_blend_patch(next, *value.texture_blend);
    if (effect.type != EffectType::texture_blend || !valid_texture_blend(next) || next != effect.texture_blend) return false;
  }
  if (value.st_map_source) return false;
  if (value.st_map) {
    auto next = effect.st_map; apply_st_map_patch(next, *value.st_map);
    if (effect.type != EffectType::st_map || !valid_st_map(next) || next != effect.st_map) return false;
  }
  if (value.surface_map) {
    auto next=effect.surface_map;apply_surface_map_patch(next,*value.surface_map);
    if (effect.type!=EffectType::surface_map || !valid_surface_map(next) || next!=effect.surface_map) return false;
  }
  if (value.databend) {
    auto next = effect.databend; apply_databend_patch(next, *value.databend);
    if (effect.type != EffectType::databend || !valid_databend(next) || next != effect.databend) return false;
  }
  if (value.fragment_shift) {
    auto next = effect.fragment_shift; apply_fragment_shift_patch(next, *value.fragment_shift);
    if (effect.type != EffectType::fragment_shift || !valid_fragment_shift(next) || next != effect.fragment_shift) return false;
  }
  if (value.pixel_sort) {
    auto next = effect.pixel_sort; apply_pixel_sort_patch(next, *value.pixel_sort);
    if (effect.type != EffectType::pixel_sort || !valid_pixel_sort(next) || next != effect.pixel_sort) return false;
  }
  if (value.slice) {
    auto next = effect.slice; apply_slice_patch(next, *value.slice);
    if (effect.type != EffectType::slice || !valid_slice(next) || next != effect.slice) return false;
  }
  if (value.slice_source && (effect.type != EffectType::slice || *value.slice_source != effect.slice_source)) return false;
  if (value.transition) {
    auto next = effect.transition; apply_transition_patch(next, *value.transition);
    if (effect.type != EffectType::transition || !valid_transition(next) || next != effect.transition) return false;
  }
  if (value.transition_noise_settings ||
      (value.transition_noise && (effect.type != EffectType::transition || *value.transition_noise != effect.transition_noise)) ||
      (value.transition_shape_source && (effect.type != EffectType::transition || *value.transition_shape_source != effect.transition_shape_source)) ||
      (value.transition_luma_source && (effect.type != EffectType::transition || *value.transition_luma_source != effect.transition_luma_source))) return false;
  if (value.dither) {
    auto next = effect.dither;
    apply_dither_patch(next, *value.dither);
    if (effect.type != EffectType::dither || !valid_dither(next) || next != effect.dither) return false;
  }
  if (value.palette) {
    auto next = effect.palette;
    apply_palette_patch(next, *value.palette);
    if (effect.type != EffectType::color_palette || !valid_palette(next) || next != effect.palette) return false;
  }
  if (value.neighborhood) {
    auto next = effect.neighborhood;
    apply_neighborhood_patch(next, *value.neighborhood);
    if (effect.type != EffectType::neighborhood_filter || !valid_neighborhood(next) || next != effect.neighborhood) return false;
  }
#define PROJECTED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (value.MEMBER && (!projected_property_supported(effect.type,#MEMBER) || effect.MEMBER != *value.MEMBER)) return false;
#include "vecto/core/projected_shadow_fields.inc"
#undef PROJECTED_FIELD
#define LIGHT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH, APPLIES) \
  if (value.MEMBER && (!light_property_supported(effect.type,#MEMBER) || effect.MEMBER != *value.MEMBER)) return false;
#include "vecto/core/light_effect_fields.inc"
#undef LIGHT_FIELD
  if ((value.group && effect.group != *value.group) ||
      (value.group_name && effect.group_name != *value.group_name) ||
      (value.group_input && ((effect.type != EffectType::group && effect.type != EffectType::fx_graph) ||
                             effect.group_input != *value.group_input)) ||
      (value.group_composition && ((effect.type != EffectType::group && effect.type != EffectType::fx_graph) ||
                                   effect.group_composition != *value.group_composition)) ||
      (value.group_opacity && effect.group_opacity != *value.group_opacity) ||
      (value.repeat && ((effect.type != EffectType::group && effect.type != EffectType::fx_repeat) || [&] {
        auto next = effect.repeat; apply_repeat_patch(next, *value.repeat); return next != effect.repeat; }())) ||
      (value.effect_only && effect.effect_only != *value.effect_only)) return false;
#define MOTION_BLUR_FIELD(M) if (value.M && (effect.type != EffectType::motion_blur || effect.M != *value.M)) return false;
#include "vecto/core/motion_blur_fields.inc"
#undef MOTION_BLUR_FIELD
#define ECHO_FIELD(M) if (value.M && (effect.type != EffectType::echo || effect.M != *value.M)) return false;
#include "vecto/core/echo_fields.inc"
#undef ECHO_FIELD
  // Document validates component patches against every target and accepts
  // their no-ops explicitly. Never disguise a rejected partial patch as a match.
  if (value.noise_deform_amount_x || value.noise_deform_amount_y || value.noise_deform_settings || value.levels_channel || value.curve_channel) return false;
  if ((value.shadow_offset_x || value.shadow_offset_y) && (value.shadow_offset || !supports_shadow_offset(effect.type))) return false;
  if ((value.shadow_offset_x && effect.shadow_offset.x!=*value.shadow_offset_x) ||
      (value.shadow_offset_y && effect.shadow_offset.y!=*value.shadow_offset_y)) return false;
  return (!value.opacity || effect.opacity == *value.opacity) &&
      (!value.fields || effect.fields == *value.fields) &&
      (!value.enabled || effect.enabled == *value.enabled) &&
      (!value.blur_radius || effect.blur_radius == *value.blur_radius) &&
      (!value.directional_distance ||
       effect.directional_distance == *value.directional_distance) &&
      (!value.directional_angle || effect.directional_angle == *value.directional_angle) &&
      (!value.radial_blur_mode || effect.radial_blur_mode == *value.radial_blur_mode) &&
      (!value.blur_color_space || effect.blur_color_space == *value.blur_color_space) &&
      (!value.blur_protect_alpha || effect.blur_protect_alpha == *value.blur_protect_alpha) &&
      (!value.radial_blur_distance ||
       effect.radial_blur_distance == *value.radial_blur_distance) &&
      (!value.radial_blur_center_x || effect.radial_blur_center_x == *value.radial_blur_center_x) &&
      (!value.radial_blur_sharp || effect.radial_blur_sharp == *value.radial_blur_sharp) &&
      (!value.radial_blur_center_y || effect.radial_blur_center_y == *value.radial_blur_center_y) &&
      (!value.path_blur_source || effect.path_blur_source == *value.path_blur_source) &&
      (!value.path_blur_distance ||
       effect.path_blur_distance == *value.path_blur_distance) &&
      (!value.path_blur_radius || effect.path_blur_radius == *value.path_blur_radius) &&
      (!value.path_blur_strength ||
       effect.path_blur_strength == *value.path_blur_strength) &&
      (!value.film_grain_amount ||
       effect.film_grain_amount == *value.film_grain_amount) &&
      (!value.film_grain_size || effect.film_grain_size == *value.film_grain_size) &&
      (!value.film_grain_roughness ||
       effect.film_grain_roughness == *value.film_grain_roughness) &&
      (!value.film_grain_softness ||
       effect.film_grain_softness == *value.film_grain_softness) &&
      (!value.film_grain_monochromatic ||
       effect.film_grain_monochromatic == *value.film_grain_monochromatic) &&
      (!value.film_grain_color_amount ||
       effect.film_grain_color_amount == *value.film_grain_color_amount) &&
      (!value.film_grain_shadows ||
       effect.film_grain_shadows == *value.film_grain_shadows) &&
      (!value.film_grain_midtones ||
       effect.film_grain_midtones == *value.film_grain_midtones) &&
      (!value.film_grain_highlights ||
       effect.film_grain_highlights == *value.film_grain_highlights) &&
      (!value.film_grain_seed || effect.film_grain_seed == *value.film_grain_seed) &&
      (!value.film_grain_evolution ||
       effect.film_grain_evolution == *value.film_grain_evolution) &&
      (!value.film_grain_mapping ||
       effect.film_grain_mapping == *value.film_grain_mapping) &&
      (!value.film_grain_seamless ||
       effect.film_grain_seamless == *value.film_grain_seamless) &&
      (!value.noise_deform_amount ||
       effect.noise_deform_amount == *value.noise_deform_amount) &&
      (!value.noise_deform_noise ||
       effect.noise_deform_noise == *value.noise_deform_noise) &&
      (!value.pixelate_size || effect.pixelate_size == *value.pixelate_size) &&
      (!value.switch_index || effect.switch_index == *value.switch_index) &&
      (!value.chromatic_aberration_distance ||
       effect.chromatic_aberration_distance ==
           *value.chromatic_aberration_distance) &&
      (!value.chromatic_aberration_angle ||
       effect.chromatic_aberration_angle == *value.chromatic_aberration_angle) &&
      (!value.chromatic_aberration_channels || (effect.type == EffectType::chromatic_aberration &&
       effect.chromatic_aberration_channels == *value.chromatic_aberration_channels)) &&
      (!value.chromatic_aberration_first_blend || (effect.type == EffectType::chromatic_aberration &&
       effect.chromatic_aberration_first_blend == *value.chromatic_aberration_first_blend)) &&
      (!value.chromatic_aberration_second_blend || (effect.type == EffectType::chromatic_aberration &&
       effect.chromatic_aberration_second_blend == *value.chromatic_aberration_second_blend)) &&
      (!value.chromatic_aberration_background_aware || (effect.type == EffectType::chromatic_aberration &&
       effect.chromatic_aberration_background_aware == *value.chromatic_aberration_background_aware)) &&
      (!value.spread_radius || effect.spread_radius == *value.spread_radius) &&
      (!value.shadow_offset || effect.shadow_offset == *value.shadow_offset) &&
      (!value.shadow_color || effect.shadow_color == *value.shadow_color) &&
      (!value.shadow_opacity || effect.shadow_opacity == *value.shadow_opacity) &&
      (!value.blend_mode || effect.blend_mode == *value.blend_mode) &&
      (!value.wrap_edges || effect.wrap_edges == *value.wrap_edges) &&
      (!value.adjustment_mix || effect.adjustment_mix == *value.adjustment_mix) &&
      (!value.hue_shift || effect.hue_shift == *value.hue_shift) &&
      (!value.saturation || effect.saturation == *value.saturation) &&
      (!value.luminance || effect.luminance == *value.luminance) &&
      (!value.colorize || effect.colorize == *value.colorize) &&
      (!value.colorize_hue || effect.colorize_hue == *value.colorize_hue) &&
      (!value.colorize_saturation ||
       effect.colorize_saturation == *value.colorize_saturation) &&
      (!value.brightness || effect.brightness == *value.brightness) &&
      (!value.contrast || effect.contrast == *value.contrast) &&
      (!value.gamma || effect.gamma == *value.gamma) &&
      (!value.linear_light || effect.linear_light == *value.linear_light) &&
      (!value.levels || effect.levels == *value.levels) &&
      (!value.curves || effect.curves == *value.curves);
}

}
