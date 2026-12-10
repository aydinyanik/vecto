if ((!mask_processing_effect(effect.type) && effect_inside_mask(definition.effects, effect.group)) || !valid_effect_entry(effect) ||
    (effect.mask_source && !valid_effect_source_reference(*this, EffectSourceRule::mask, optional_reference_value(effect.mask_source))) ||
    (effect.keyer_clean_plate && !valid_effect_source_reference(*this,EffectSourceRule::object,optional_reference_value(effect.keyer_clean_plate))) ||
    (effect.keyer_solid_source && !valid_effect_source_reference(*this,EffectSourceRule::object,optional_reference_value(effect.keyer_solid_source))) ||
    (effect.keyer_garbage_source && !valid_effect_source_reference(*this,EffectSourceRule::object,optional_reference_value(effect.keyer_garbage_source))) ||
    (effect.lens_source && !valid_effect_source_reference(*this, "lens.source", optional_reference_value(effect.lens_source))) ||
    (effect.fx_reference_source && !valid_effect_source_reference(*this, "fx_reference.source", optional_reference_value(effect.fx_reference_source))) ||
    (effect.texture_source && !valid_effect_source_reference(*this, effect.type == EffectType::stroke ? EffectSourceRule::pattern
        : EffectSourceRule::object, optional_reference_value(effect.texture_source))) ||
    (effect.st_map_source && !valid_effect_source_reference(*this, "st_map.source_object", optional_reference_value(effect.st_map_source))) ||
    (effect.focus_blur_source && !valid_effect_source_reference(*this, "focus_blur.depth_source", optional_reference_value(effect.focus_blur_source))) ||
    (effect.surface_source && !valid_effect_source_reference(*this, "surface_map.source_object", optional_reference_value(effect.surface_source))) ||
    (effect.surface_reflection_source && !valid_effect_source_reference(*this, "surface_map.reflection_object", optional_reference_value(effect.surface_reflection_source))) ||
    (effect.light_wrap_source && !valid_effect_source_reference(*this, "light_wrap.source_object", optional_reference_value(effect.light_wrap_source))) ||
    (effect.light_wrap_point && !valid_effect_source_reference(*this, "light_wrap.point_object", optional_reference_value(effect.light_wrap_point))) ||
    (effect.tone_matte_source && !valid_effect_source_reference(*this, "tone.matte_source", optional_reference_value(effect.tone_matte_source))) ||
    (effect.tone_light_point && !valid_effect_source_reference(*this, "tone.light_point", optional_reference_value(effect.tone_light_point))) ||
    (effect.refine_matte_keep && !valid_effect_source_reference(*this, kRefineMatteKeepSource, optional_reference_value(effect.refine_matte_keep))) ||
    (effect.refine_matte_remove && !valid_effect_source_reference(*this, kRefineMatteRemoveSource, optional_reference_value(effect.refine_matte_remove))) ||
    (effect.speed_lines_center && !valid_effect_source_reference(*this, "speed_lines.center_object", optional_reference_value(effect.speed_lines_center))) ||
    (effect.lens_flare_light && !valid_effect_source_reference(*this, "lens_flare.light_object", optional_reference_value(effect.lens_flare_light))) ||
    (effect.lens_flare_dirt_image &&
     !valid_effect_source_reference(*this, "lens_flare.dirt_image", optional_reference_value(effect.lens_flare_dirt_image))) ||
    std::ranges::any_of(effect.lens_flare_occluders, [&](const LensFlareOccluder& occluder) {
      return occluder.object && !valid_lens_flare_occluder_object(*this, *occluder.object);
    }) ||
    (effect.vignette_source && !is_curve_reference_source(*this,*effect.vignette_source)) ||
    (effect.speed_lines_path && !is_curve_reference_source(*this,*effect.speed_lines_path)) ||
    std::ranges::any_of(effect.halftone_shapes, [&](const Uuid& shape) { return !is_curve_reference_source(*this, shape); }) ||
    (effect.slice_source && !is_curve_reference_source(*this,*effect.slice_source)) ||
    (effect.coordinate_space_source && !is_curve_reference_source(*this,*effect.coordinate_space_source)) ||
    (effect.transition_shape_source && !is_curve_reference_source(*this,*effect.transition_shape_source)) ||
    (effect.transition_luma_source && !valid_effect_source_reference(*this, EffectSourceRule::image, optional_reference_value(effect.transition_luma_source))) ||
    (effect.path_blur_source && !is_curve_reference_source(*this,*effect.path_blur_source)) ||
    !identities.insert(effect.id).second) return false;
