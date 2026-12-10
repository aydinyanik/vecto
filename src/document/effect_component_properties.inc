// Included in effect_document.cpp's anonymous namespace. Prepare only: callers
// publish after every eligible target has passed validation.
bool prepare_effect_components(EffectEntry& value, const EffectProperties& edit,
                               const EffectEntry* curve_source) {
  if (edit.auto_gain || edit.auto_gain_remap) {
    if (value.type != EffectType::auto_gain) return false;
    if (edit.auto_gain) apply_auto_gain_patch(value.auto_gain, *edit.auto_gain);
    if (edit.auto_gain_remap) {
      const auto& curve = *edit.auto_gain_remap;
      if (curve.source_effect != value.id || !valid_curve(curve.points)) return false;
      value.auto_gain.remap = curve.points;
    }
  }
  if (edit.hsv || edit.hsv_curve) {
    if (value.type != EffectType::hsv_curves) return false;
    if (edit.hsv) apply_hsv_curves_patch(value.hsv, *edit.hsv);
    if (edit.hsv_curve) {
      const auto& curve = *edit.hsv_curve;
      if (curve.source_effect != value.id || curve.channel >= value.hsv.curves.size()) return false;
      value.hsv.curves[curve.channel] = curve.points;
    }
    if (!valid_hsv_curves(value.hsv)) return false;
  }
  if (edit.unmultiply_color) {
    if (value.type != EffectType::unmultiply) return false;
    value.unmultiply_color = *edit.unmultiply_color;
  }
  if (edit.overlay_color) {
    if (value.type != EffectType::color_overlay) return false;
    value.overlay_color = *edit.overlay_color;
  }
  if (edit.gradient_map) {
    if (value.type != EffectType::gradient_map) return false;
    apply_gradient_map_patch(value.gradient_map, *edit.gradient_map);
  }
#define LIGHT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH, APPLIES) \
  if (edit.MEMBER) { if (!light_property_supported(value.type,#MEMBER)) return false; value.MEMBER=*edit.MEMBER; }
#include "vecto/core/light_effect_fields.inc"
#undef LIGHT_FIELD
  if (edit.lens || edit.lens_source) {
    const bool aperture_only = value.type == EffectType::focus_blur && !edit.lens;
    if (value.type != EffectType::lens_blur && !aperture_only) return false;
    if (edit.lens) apply_lens_blur_patch(value.lens, *edit.lens);
    if (edit.lens_source) value.lens_source = *edit.lens_source;
  }
  if (edit.mask || edit.mask_source || edit.mask_target) {
    // A Mask input's settings (FX Graph nodes) use every Mask field but Source stage,
    // Target and Premultiplied content; Source and Target are the wire and the node.
    const bool mask_input = value.type != EffectType::mask && effect_has_mask_input(value) && edit.mask &&
        !edit.mask_source && !edit.mask_target && !edit.mask->stage && !edit.mask->target && !edit.mask->premultiplied;
    if (value.type != EffectType::mask && !mask_input) return false;
    if (edit.mask) apply_mask_patch(value.mask, *edit.mask);
    if (edit.mask_source) value.mask_source = *edit.mask_source;
    if (edit.mask_target) value.mask_target = *edit.mask_target;
  }
  if (edit.texture_noise || edit.texture_noise_settings || edit.texture_stops || edit.texture_stop || edit.texture_colorize) {
    if (!uses_effect_color_ramp(value.type) || (edit.texture_noise && edit.texture_noise_settings)) return false;
    if (value.type != EffectType::noise && (edit.texture_noise || edit.texture_noise_settings || edit.texture_colorize)) return false;
    if (edit.texture_noise) value.noise_texture.noise = *edit.texture_noise;
    if (edit.texture_noise_settings) edit.texture_noise_settings->apply(value.noise_texture.noise);
    if (edit.texture_stops) value.noise_texture.stops = *edit.texture_stops;
    if (edit.texture_stop) {
      if (edit.texture_stops || edit.texture_stop->empty()) return false;
      auto stop=std::ranges::find(value.noise_texture.stops,edit.texture_stop->stop,&GradientStop::id);
      if (stop==value.noise_texture.stops.end()) return false;
      edit.texture_stop->apply(*stop);
    }
    if (edit.texture_colorize) value.noise_texture.colorize = *edit.texture_colorize;
  }
  if (edit.ramp_arrangement || edit.ramp_sample_count) return false; // Resolve editor commands first.
  if (edit.ramp_interpolation) {
    if (!uses_effect_color_ramp(value.type) && value.type != EffectType::contour_lines) return false;
    value.ramp_interpolation = *edit.ramp_interpolation;
  }
  if (edit.ramp_longest_hue_route) {
    if (!uses_effect_color_ramp(value.type) && value.type != EffectType::contour_lines) return false;
    value.ramp_longest_hue_route = *edit.ramp_longest_hue_route;
  }
  if (edit.texture_stops || edit.texture_stop || edit.contour_stops || edit.contour_stop)
    value.ramp_sampling.reset();
  if (edit.ramp_sampling) {
    if ((!uses_effect_color_ramp(value.type) && value.type != EffectType::contour_lines) ||
        !valid_effect_ramp_sampling(*edit.ramp_sampling)) return false;
    value.ramp_sampling = edit.ramp_sampling;
  }
  if (edit.bevel) {
    if (value.type != EffectType::bevel_emboss) return false;
    apply_bevel_patch(value.bevel, *edit.bevel);
  }
  if(edit.contour || edit.contour_remap || edit.contour_stops || edit.contour_stop) {
    if(value.type!=EffectType::contour_lines) return false;
    if(edit.contour) apply_contour_patch(value.contour,*edit.contour);
    if(edit.contour_remap) {
      if(edit.contour_remap->source_effect!=value.id || !valid_curve(edit.contour_remap->points)) return false;
      value.contour.remap=edit.contour_remap->points;
    }
    if(edit.contour_stops) value.contour.stops=*edit.contour_stops;
    if(edit.contour_stop) {
      if(edit.contour_stops || edit.contour_stop->empty()) return false;
      auto stop=std::ranges::find(value.contour.stops,edit.contour_stop->stop,&GradientStop::id);
      if(stop==value.contour.stops.end()) return false;
      edit.contour_stop->apply(*stop);
    }
  }
  if (edit.bevel_profile) {
    const auto& p = *edit.bevel_profile;
    if (value.type != EffectType::bevel_emboss || p.channel >= 3 || !valid_curve(p.points)) return false;
    // The application maps corresponding owner-local identities before staging.
    if (p.source_effect != value.id) return false;
    value.bevel_profiles[p.channel] = p.points;
  }
  if (edit.kaleidoscope) {
    if (value.type != EffectType::kaleidoscope) return false;
    apply_kaleidoscope_patch(value.kaleidoscope, *edit.kaleidoscope);
  }
  if (edit.coordinate_space || edit.coordinate_space_source) {
    if (value.type != EffectType::coordinate_space) return false;
    if (edit.coordinate_space) apply_coordinate_space_patch(value.coordinate_space, *edit.coordinate_space);
    if (edit.coordinate_space_source) value.coordinate_space_source = *edit.coordinate_space_source;
  }
  if (edit.temporal_shift) {
    if (value.type != EffectType::temporal_shift) return false;
    apply_temporal_shift_patch(value.temporal_shift, *edit.temporal_shift);
  }
  if (edit.recursive_repeat) {
    if (value.type != EffectType::recursive_repeat) return false;
    apply_recursive_repeat_patch(value.recursive_repeat, *edit.recursive_repeat);
  }
  if (edit.datamosh) {
    if (value.type != EffectType::datamosh) return false;
    apply_datamosh_patch(value.datamosh, *edit.datamosh);
  }
  if (edit.rain_drops) {
    if (value.type != EffectType::rain_drops) return false;
    apply_rain_drops_patch(value.rain_drops, *edit.rain_drops);
  }
  if (edit.ink_bleed) {
    if (value.type != EffectType::ink_bleed) return false;
    apply_ink_bleed_patch(value.ink_bleed, *edit.ink_bleed);
  }
  if (edit.organic_flow || edit.organic_flow_noise || edit.organic_flow_noise_settings || edit.organic_source_remap) {
    if (value.type != EffectType::organic_flow || (edit.organic_flow_noise && edit.organic_flow_noise_settings)) return false;
    if (edit.organic_flow) apply_organic_flow_patch(value.organic_flow,*edit.organic_flow);
    if (edit.organic_flow_noise) value.organic_flow.noise=*edit.organic_flow_noise;
    if (edit.organic_flow_noise_settings) edit.organic_flow_noise_settings->apply(value.organic_flow.noise);
    if (edit.organic_source_remap) {
      if (edit.organic_source_remap->source_effect!=value.id || !valid_curve(edit.organic_source_remap->points)) return false;
      value.organic_flow.source_remap=edit.organic_source_remap->points;
    }
  }
  if (edit.merge) {
    if (value.type != EffectType::merge) return false;
    apply_merge_patch(value.merge, *edit.merge);
  }
  if (edit.transform) {
    // Merge's Front transform uses the Transform FX's settings.
    if (value.type != EffectType::transform && value.type != EffectType::merge) return false;
    apply_raster_transform_patch(value.transform, *edit.transform);
  }
  if (edit.corner_pin) {
    if (value.type != EffectType::corner_pin) return false;
    apply_corner_pin_patch(value.corner_pin, *edit.corner_pin);
  }
  if (edit.lens_distortion) {
    if (value.type != EffectType::lens_distortion) return false;
    apply_lens_distortion_patch(value.lens_distortion, *edit.lens_distortion);
  }
  if (edit.swirl || edit.swirl_remap) {
    if (value.type != EffectType::swirl) return false;
    if (edit.swirl) apply_swirl_patch(value.swirl, *edit.swirl);
    if (edit.swirl_remap) {
      const auto& curve = *edit.swirl_remap;
      if (curve.source_effect != value.id || !valid_curve(curve.points)) return false;
      value.swirl.remap = curve.points;
    }
  }
  if (edit.morphology || edit.morphology_profile) {
    if (value.type != EffectType::erode_dilate) return false;
    if (edit.morphology) apply_morphology_patch(value.morphology, *edit.morphology);
    if (edit.morphology_profile) {
      const auto& curve = *edit.morphology_profile;
      if (curve.source_effect != value.id || !valid_curve(curve.points)) return false;
      value.morphology.profile = curve.points;
    }
  }
  if (edit.channel_shuffle) {
    if (value.type != EffectType::channel_shuffle) return false;
    apply_channel_shuffle_patch(value.channel_shuffle, *edit.channel_shuffle);
  }
  if (edit.threshold) {
    if (value.type != EffectType::threshold) return false;
    apply_threshold_patch(value.threshold, *edit.threshold);
  }
  if (edit.posterize) {
    if (value.type != EffectType::posterize) return false;
    apply_posterize_patch(value.posterize, *edit.posterize);
  }
  if (edit.ocio) {
    if (!is_ocio_effect(value.type)) return false;
    apply_ocio_effect_patch(value.ocio, *edit.ocio);
  }
  if (edit.invert_colors) {
    if (value.type != EffectType::invert_colors) return false;
    apply_invert_colors_patch(value.invert_colors, *edit.invert_colors);
  }
  if (edit.kuwahara) {
    if (value.type != EffectType::kuwahara) return false;
    apply_kuwahara_patch(value.kuwahara, *edit.kuwahara);
  }
  if (edit.compression_cleanup) {
    if (value.type != EffectType::compression_cleanup) return false;
    apply_compression_cleanup_patch(value.compression_cleanup, *edit.compression_cleanup);
  }
  if (edit.ink_lines) {
    if (value.type != EffectType::ink_lines) return false;
    apply_ink_lines_patch(value.ink_lines, *edit.ink_lines);
  }
  if (edit.deflicker) {
    if (value.type != EffectType::deflicker) return false;
    apply_deflicker_patch(value.deflicker, *edit.deflicker);
  }
  if (edit.nan_cleanup) {
    if (value.type != EffectType::nan_cleanup) return false;
    apply_nan_cleanup_patch(value.nan_cleanup, *edit.nan_cleanup);
  }
  if (edit.reaction_diffusion) {
    if (value.type != EffectType::reaction_diffusion) return false;
    apply_reaction_diffusion_patch(value.reaction_diffusion, *edit.reaction_diffusion);
  }
  if (edit.lenia) {
    if (value.type != EffectType::lenia) return false;
    apply_lenia_patch(value.lenia, *edit.lenia);
  }
  if (edit.flow_blur) {
    if (value.type != EffectType::flow_blur) return false;
    apply_flow_blur_patch(value.flow_blur, *edit.flow_blur);
  }
  if (edit.crosshatch) {
    if (value.type != EffectType::crosshatch) return false;
    apply_crosshatch_patch(value.crosshatch, *edit.crosshatch);
  }
  if (edit.display) {
    if (value.type != EffectType::display) return false;
    apply_display_patch(value.display, *edit.display);
  }
  if (edit.video_denoise) {
    if (value.type != EffectType::video_denoise) return false;
    apply_video_denoise_patch(value.video_denoise, *edit.video_denoise);
  }
  if (edit.fx_baker) {
    if (value.type != EffectType::fx_baker) return false;
    apply_fx_baker_patch(value.fx_baker, *edit.fx_baker);
  }
  if (edit.round_corners) {
    if (value.type != EffectType::round_corners) return false;
    apply_round_corners_patch(value.round_corners, *edit.round_corners);
  }
  if (edit.stroke) {
    if (value.type != EffectType::stroke) return false;
    apply_stroke_fx_patch(value.stroke, *edit.stroke);
  }
  if (edit.distance || edit.distance_falloff) {
    if (value.type != EffectType::distance) return false;
    if (edit.distance) apply_distance_patch(value.distance, *edit.distance);
    if (edit.distance_falloff) {
      const auto& curve = *edit.distance_falloff;
      if (curve.source_effect != value.id || !valid_curve(curve.points)) return false;
      value.distance.falloff = curve.points;
    }
  }
  if (edit.curvature) {
    if (value.type != EffectType::curvature) return false;
    apply_curvature_fx_patch(value.curvature, *edit.curvature);
  }
  if (edit.ambient_occlusion) {
    if (value.type != EffectType::ambient_occlusion) return false;
    apply_ambient_occlusion_patch(value.ambient_occlusion, *edit.ambient_occlusion);
  }
  if (edit.flood_fill) {
    if (value.type != EffectType::flood_fill) return false;
    apply_flood_fill_patch(value.flood_fill, *edit.flood_fill);
  }
  if (edit.sharpen) {
    if (value.type != EffectType::sharpen) return false;
    apply_sharpen_patch(value.sharpen, *edit.sharpen);
  }
  if (edit.seamless_blend) {
    if (value.type != EffectType::seamless_blend) return false;
    apply_seamless_blend_patch(value.seamless_blend, *edit.seamless_blend);
  }
  if (edit.vignette || edit.vignette_source) {
    if (value.type != EffectType::vignette) return false;
    if (edit.vignette) apply_vignette_patch(value.vignette, *edit.vignette);
    if (edit.vignette_source) value.vignette_source = *edit.vignette_source;
  }
  if (edit.sdf_blend) {
    if (value.type != EffectType::sdf_blend) return false;
    apply_sdf_blend_patch(value.sdf_blend, *edit.sdf_blend);
  }
  if (edit.color_simplify) {
    if (value.type != EffectType::color_simplify) return false;
    apply_color_simplify_patch(value.color_simplify, *edit.color_simplify);
  }
  if (edit.remove_small_details) {
    if (value.type != EffectType::remove_small_details) return false;
    apply_remove_small_details_patch(value.remove_small_details, *edit.remove_small_details);
  }
  if (edit.mosaic) {
    if (value.type != EffectType::mosaic) return false;
    apply_mosaic_patch(value.mosaic, *edit.mosaic);
  }
  if (edit.halftone || edit.halftone_shapes) {
    if (value.type != EffectType::halftone) return false;
    if (edit.halftone) apply_halftone_fx_patch(value.halftone, *edit.halftone);
    if (edit.halftone_shapes) value.halftone_shapes = *edit.halftone_shapes;
  }
  if (edit.edge_smoothing) {
    if (value.type != EffectType::edge_smoothing) return false;
    apply_edge_smoothing_patch(value.edge_smoothing, *edit.edge_smoothing);
  }
  if (edit.color_replace) {
    if (value.type != EffectType::color_replace) return false;
    apply_color_replace_patch(value.color_replace, *edit.color_replace);
  }
  if (edit.delta_keyer || edit.keyer_clean_plate || edit.keyer_solid_source || edit.keyer_garbage_source) {
    if (value.type != EffectType::delta_keyer) return false;
    if (edit.delta_keyer) apply_delta_keyer_patch(value.delta_keyer,*edit.delta_keyer);
    if (edit.keyer_clean_plate) value.keyer_clean_plate=*edit.keyer_clean_plate;
    if (edit.keyer_solid_source) value.keyer_solid_source=*edit.keyer_solid_source;
    if (edit.keyer_garbage_source) value.keyer_garbage_source=*edit.keyer_garbage_source;
  }
  if (edit.shadows_highlights) {
    if (value.type != EffectType::shadows_highlights) return false;
    apply_shadows_highlights_patch(value.shadows_highlights, *edit.shadows_highlights);
  }
  if (edit.temperature_tint) {
    if (value.type != EffectType::temperature_tint) return false;
    apply_temperature_tint_patch(value.temperature_tint, *edit.temperature_tint);
  }
  if (edit.normal_map) {
    if (value.type != EffectType::normal_map) return false;
    apply_normal_map_patch(value.normal_map, *edit.normal_map);
  }
  if (edit.fx_reference_source) {
    if (value.type != EffectType::fx_reference) return false;
    value.fx_reference_source = *edit.fx_reference_source;
  }
  if (edit.object_image || edit.object_image_source) {
    if (value.type != EffectType::object_image) return false;
    if (edit.object_image) apply_object_image_patch(value.object_image, *edit.object_image);
    if (edit.object_image_source) value.object_image_source = *edit.object_image_source;
  }
  if (edit.combine_channels) {
    if (value.type != EffectType::combine_channels) return false;
    apply_combine_channels_patch(value.combine_channels, *edit.combine_channels);
  }
  if (edit.focus_blur || edit.focus_blur_source) {
    if (value.type != EffectType::focus_blur) return false;
    if (edit.focus_blur) apply_focus_blur_patch(value.focus_blur, *edit.focus_blur);
    if (edit.focus_blur_source) value.focus_blur_source = *edit.focus_blur_source;
  }
  if (edit.slope_blur) {
    if (value.type != EffectType::slope_blur) return false;
    apply_slope_blur_patch(value.slope_blur, *edit.slope_blur);
  }
  if (edit.texture_blend) {
    if (value.type != EffectType::texture_blend) return false;
    apply_texture_blend_patch(value.texture_blend, *edit.texture_blend);
  }
  if (edit.texture_source) {
    if (!uses_texture_source(value.type)) return false;
    value.texture_source = *edit.texture_source;
  }
  if (edit.st_map || edit.st_map_source) {
    if (value.type != EffectType::st_map) return false;
    if (edit.st_map) apply_st_map_patch(value.st_map, *edit.st_map);
    if (edit.st_map_source) value.st_map_source = *edit.st_map_source;
  }
  if (edit.surface_map || edit.surface_source || edit.surface_reflection_source || edit.surface_response) {
    if (value.type != EffectType::surface_map) return false;
    if (edit.surface_map) apply_surface_map_patch(value.surface_map,*edit.surface_map);
    if (edit.surface_source) value.surface_source=*edit.surface_source;
    if (edit.surface_reflection_source) value.surface_reflection_source=*edit.surface_reflection_source;
    if (edit.surface_response) {
      if (edit.surface_response->source_effect!=value.id || !valid_curve(edit.surface_response->points)) return false;
      value.surface_map.response=edit.surface_response->points;
    }
  }
  if (edit.light_wrap || edit.light_wrap_source || edit.light_wrap_point || edit.light_wrap_falloff) {
    if (value.type != EffectType::light_wrap) return false;
    if (edit.light_wrap) apply_light_wrap_patch(value.light_wrap, *edit.light_wrap);
    if (edit.light_wrap_source) value.light_wrap_source = *edit.light_wrap_source;
    if (edit.light_wrap_point) value.light_wrap_point = *edit.light_wrap_point;
    if (edit.light_wrap_falloff) {
      const auto& curve = *edit.light_wrap_falloff;
      if (curve.source_effect != value.id || !valid_curve(curve.points)) return false;
      value.light_wrap.falloff = curve.points;
    }
  }
  if (edit.tone || edit.tone_matte_source || edit.tone_light_point) {
    if (value.type != EffectType::tone) return false;
    if (edit.tone) apply_tone_patch(value.tone, *edit.tone);
    if (edit.tone_matte_source) value.tone_matte_source = *edit.tone_matte_source;
    if (edit.tone_light_point) value.tone_light_point = *edit.tone_light_point;
  }
  if (edit.refine_matte || edit.refine_matte_keep || edit.refine_matte_remove) {
    if (value.type != EffectType::refine_matte) return false;
    if (edit.refine_matte) apply_refine_matte_patch(value.refine_matte, *edit.refine_matte);
    if (edit.refine_matte_keep) value.refine_matte_keep = *edit.refine_matte_keep;
    if (edit.refine_matte_remove) value.refine_matte_remove = *edit.refine_matte_remove;
  }
  if (edit.speed_lines || edit.speed_lines_center || edit.speed_lines_path) {
    if (value.type != EffectType::speed_lines) return false;
    if (edit.speed_lines) apply_speed_lines_patch(value.speed_lines, *edit.speed_lines);
    if (edit.speed_lines_center) value.speed_lines_center = *edit.speed_lines_center;
    if (edit.speed_lines_path) value.speed_lines_path = *edit.speed_lines_path;
  }
  if (edit.lens_flare || edit.lens_flare_light || edit.lens_flare_dirt_image || edit.lens_flare_element ||
      edit.lens_flare_elements || edit.lens_flare_group || edit.lens_flare_occluders || edit.lens_flare_occluder) {
    if (value.type != EffectType::lens_flare) return false;
    if (edit.lens_flare) apply_lens_flare_patch(value.lens_flare, *edit.lens_flare);
    if (edit.lens_flare_light) value.lens_flare_light = *edit.lens_flare_light;
    if (edit.lens_flare_dirt_image) value.lens_flare_dirt_image = *edit.lens_flare_dirt_image;
    if (edit.lens_flare_occluders &&
        !apply_lens_flare_occluders_edit(value.lens_flare_occluders, *edit.lens_flare_occluders)) return false;
    if (edit.lens_flare_occluder) {
      // Slot IDs never migrate: only the FX owning the slot changes.
      auto& slots = value.lens_flare_occluders;
      const auto slot = std::ranges::find(slots, edit.lens_flare_occluder->slot, &LensFlareOccluder::id);
      if (slot != slots.end()) slot->object = edit.lens_flare_occluder->object;
      if (!valid_lens_flare_occluders(slots)) return false;
    }
  }
  if (edit.databend) {
    if (value.type != EffectType::databend) return false;
    apply_databend_patch(value.databend, *edit.databend);
  }
  if (edit.fragment_shift) {
    if (value.type != EffectType::fragment_shift) return false;
    apply_fragment_shift_patch(value.fragment_shift, *edit.fragment_shift);
  }
  if (edit.pixel_sort) {
    if (value.type != EffectType::pixel_sort) return false;
    apply_pixel_sort_patch(value.pixel_sort, *edit.pixel_sort);
  }
  if (edit.slice || edit.slice_source) {
    if (value.type != EffectType::slice) return false;
    if (edit.slice) apply_slice_patch(value.slice, *edit.slice);
    if (edit.slice_source) value.slice_source = *edit.slice_source;
  }
  if (edit.transition || edit.transition_noise || edit.transition_noise_settings ||
      edit.transition_shape_source || edit.transition_luma_source) {
    if (value.type != EffectType::transition || (edit.transition_noise && edit.transition_noise_settings)) return false;
    if (edit.transition) apply_transition_patch(value.transition, *edit.transition);
    if (edit.transition_noise) value.transition_noise = *edit.transition_noise;
    if (edit.transition_noise_settings) edit.transition_noise_settings->apply(value.transition_noise);
    if (edit.transition_shape_source) value.transition_shape_source = *edit.transition_shape_source;
    if (edit.transition_luma_source) value.transition_luma_source = *edit.transition_luma_source;
  }
  if ((edit.noise_deform_amount && (edit.noise_deform_amount_x || edit.noise_deform_amount_y)) ||
      (edit.noise_deform_noise && edit.noise_deform_settings) ||
      (edit.levels && edit.levels_channel) || (edit.curves && edit.curve_channel) ||
      (edit.reset_all_curves && (edit.curves || edit.curve_channel))) return false;
  if (edit.shadow_offset_x || edit.shadow_offset_y) {
    if (edit.shadow_offset || !supports_shadow_offset(value.type)) return false;
    if (edit.shadow_offset_x) value.shadow_offset.x=*edit.shadow_offset_x;
    if (edit.shadow_offset_y) value.shadow_offset.y=*edit.shadow_offset_y;
  }
  if (edit.noise_deform_amount_x || edit.noise_deform_amount_y || edit.noise_deform_settings) {
    if (value.type != EffectType::noise_deform) return false;
    if (edit.noise_deform_amount_x) value.noise_deform_amount.x = *edit.noise_deform_amount_x;
    if (edit.noise_deform_amount_y) value.noise_deform_amount.y = *edit.noise_deform_amount_y;
    if (edit.noise_deform_settings) edit.noise_deform_settings->apply(value.noise_deform_noise);
  }
  if (edit.levels_channel) {
    const auto& patch = *edit.levels_channel;
    const auto channel = static_cast<std::size_t>(patch.channel);
    if (value.type != EffectType::levels || channel >= value.levels.channels.size()) return false;
    auto& destination = value.levels.channels[channel];
    if (patch.input_black) destination.input_black = *patch.input_black;
    if (patch.input_white) destination.input_white = *patch.input_white;
    if (patch.gamma) destination.gamma = *patch.gamma;
    if (patch.output_black) destination.output_black = *patch.output_black;
    if (patch.output_white) destination.output_white = *patch.output_white;
  }
  if (edit.reset_all_curves) {
    if (value.type != EffectType::curves) return false;
    for (auto& channel : value.curves.channels) {
      if (channel.size() < 2) return false;
      channel = identity_curve(channel.front().id, channel.back().id);
    }
  }
  if (edit.curve_channel) {
    const auto& patch = *edit.curve_channel;
    const auto channel = static_cast<std::size_t>(patch.channel);
    if (value.type != EffectType::curves || channel >= value.curves.channels.size()) return false;
    auto& destination = value.curves.channels[channel];
    if (patch.reset_to_identity) {
      if (!patch.points.empty() || patch.coordinate || destination.size() < 2) return false;
      // Creation-equivalent tangent geometry, with owner-local endpoint IDs.
      destination = identity_curve(destination.front().id, destination.back().id);
    } else {
      if (!curve_source || curve_source->type != EffectType::curves ||
          !valid_curve(patch.points)) return false;
      const auto& source = curve_source->curves.channels[channel];
      if (patch.coordinate) {
        // Numeric coordinates cannot introduce topology or ambiguous ordinal
        // correspondence, even when called without the production UI.
        if (source.size() != destination.size() || patch.points.size() != source.size()) return false;
        for (std::size_t i = 0; i < source.size(); ++i)
          if (patch.points[i].id != source[i].id) return false;
        const auto point = std::ranges::find(source, patch.coordinate->point, &SplineProfilePoint::id);
        if (point == source.end() || (patch.coordinate->input &&
            (point == source.begin() || point + 1 == source.end()))) return false;
      }
      auto next = patch.points;
      if (value.id != curve_source->id) {
        for (auto& point : next) {
          const auto found = std::ranges::find(source, point.id, &SplineProfilePoint::id);
          const auto ordinal = static_cast<std::size_t>(found - source.begin());
          if (found == source.begin() && !destination.empty()) point.id = destination.front().id;
          else if (found != source.end() && ordinal + 1 == source.size() && destination.size() > 1)
            point.id = destination.back().id;
          else if (found != source.end() && ordinal + 1 < destination.size()) point.id = destination[ordinal].id;
          else point.id = make_uuid_v7();
        }
      }
      destination = std::move(next);
    }
  }
  if (edit.echo_profile && !prepare_echo_profile(value, *edit.echo_profile, curve_source)) return false;
  return valid_effect_entry(value);
}
