// Guide edits use the existing FX candidate/transaction. Resolve shared Style
// ownership once; key the requested identity and restore only its authored base.
bool prepare_effect_reference_edit(Document& candidate, const Document& original,
    const EffectSelection& target, EffectProperties& properties, bool auto_key,
    std::int32_t frame) {
  auto owner = target.definition;
  if (const auto* tag = candidate.appearance.find_style_tag(owner)) owner = tag->definition;
  const auto source_edit = [&](std::string_view field, std::optional<std::optional<Uuid>>& edit) {
    if (!edit) return true;
    const AnimationPropertyAddress address{owner, effect_animation_property(target.effect, field)};
    const auto* base = effect_source_reference_target(original, owner, address.property);
    const auto value = optional_reference_value(*edit);
    if (!base || !valid_effect_source_reference(candidate, field, value) ||
        !animation_component_editable(candidate, address)) return false;
    const auto* track = candidate.find_container_animation_track(owner, address.property);
    if ((track && track->enabled) || (!track && auto_key)) {
      if (!candidate.upsert_animation_key(owner, address.property, frame, value, AnimationInterpolation::step)) return false;
      edit = *base;
    }
    return true;
  };
  if (properties.texture_source) {
    const auto targets = [&](std::string_view property) {
      return effect_source_reference_target(original, owner, effect_animation_property(target.effect, property)) != nullptr;
    };
    const auto* property = targets("slope_blur.source") ? "slope_blur.source"
        : targets(kStrokeFxPatternProperty) ? "stroke.pattern" : "texture_blend.source";
    if (!source_edit(property, properties.texture_source)) return false;
  }
  // Lens Blur and Depth of Field keep their aperture in one member, each under its own address.
  const bool focus_blur_aperture = effect_source_reference_target(original, owner,
      effect_animation_property(target.effect, "focus_blur.aperture_source")) != nullptr;
  if (!source_edit(focus_blur_aperture ? "focus_blur.aperture_source" : "lens.source", properties.lens_source) ||
      !source_edit("delta_keyer.clean_plate",properties.keyer_clean_plate) ||
      !source_edit("delta_keyer.solid_source",properties.keyer_solid_source) ||
      !source_edit("delta_keyer.garbage_source",properties.keyer_garbage_source) ||
      !source_edit("fx_reference.source", properties.fx_reference_source) ||
      !source_edit("object_image.source", properties.object_image_source) ||
      !source_edit("st_map.source_object", properties.st_map_source) ||
      !source_edit("focus_blur.depth_source", properties.focus_blur_source) ||
      !source_edit("surface_map.source_object", properties.surface_source) ||
      !source_edit("surface_map.reflection_object", properties.surface_reflection_source) ||
      !source_edit("light_wrap.source_object", properties.light_wrap_source) ||
      !source_edit("light_wrap.point_object", properties.light_wrap_point) ||
      !source_edit("tone.matte_source", properties.tone_matte_source) ||
      !source_edit("tone.light_point", properties.tone_light_point) ||
      !source_edit(kRefineMatteKeepSource, properties.refine_matte_keep) ||
      !source_edit(kRefineMatteRemoveSource, properties.refine_matte_remove) ||
      !source_edit("speed_lines.center_object", properties.speed_lines_center) ||
      !source_edit("speed_lines.path_object", properties.speed_lines_path) ||
      !source_edit("lens_flare.light_object", properties.lens_flare_light) ||
      !source_edit("lens_flare.dirt_image", properties.lens_flare_dirt_image) ||
      !source_edit("vignette.source_object", properties.vignette_source) ||
      !source_edit("mask.source", properties.mask_source) ||
      !source_edit("transition.shape_source", properties.transition_shape_source) ||
      !source_edit("transition.luma_source", properties.transition_luma_source) ||
      !source_edit("slice.source", properties.slice_source) ||
      !source_edit("coordinate_space.source", properties.coordinate_space_source)) return false;
  if (auto& occluder = properties.lens_flare_occluder) {
    // A Lens Flare occluder slot keys like any reference; another FX's slot is not this target's.
    const AnimationPropertyAddress address{owner,
        effect_animation_property(target.effect, lens_flare_occluder_field(occluder->slot))};
    if (const auto* base = effect_source_reference_target(original, owner, address.property)) {
      const auto value = optional_reference_value(occluder->object);
      if (!valid_effect_source_reference(candidate, EffectSourceRule::mask, value) ||
          !animation_component_editable(candidate, address)) return false;
      const auto* track = candidate.find_container_animation_track(owner, address.property);
      if ((track && track->enabled) || (!track && auto_key)) {
        if (!candidate.upsert_animation_key(owner, address.property, frame, value, AnimationInterpolation::step))
          return false;
        occluder->object = *base;
      }
    }
  }
  if (!properties.path_blur_source) return true;
  const AnimationPropertyAddress address{owner, effect_animation_property(target.effect, kPathBlurGuideField)};
  const auto* source = path_blur_reference_target(original, owner, address.property);
  const AnimationValue value = optional_reference_value(*properties.path_blur_source);
  if (!source || !valid_path_blur_reference(candidate, value) ||
      !animation_component_editable(candidate, address)) return false;
  const auto* track = candidate.find_container_animation_track(owner, address.property);
  if ((track && track->enabled) || (!track && auto_key)) {
    if (!candidate.upsert_animation_key(owner, address.property, frame, value,
                                        AnimationInterpolation::step)) return false;
    properties.path_blur_source = source->path_blur_source;
  }
  return true;
}
