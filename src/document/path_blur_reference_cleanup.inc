// Keyed live references were guarded before mutation. Unkeyed base guides use
// the existing None fallback when their source geometry is explicitly deleted.
// Style FX and the FX nodes of object graphs hold the same references.
const auto clear_effect_references = [&](EffectEntry& effect) {
  for (auto* source:{&effect.keyer_clean_plate,&effect.keyer_solid_source,&effect.keyer_garbage_source})
    if (*source && contains_id(erased,**source)) source->reset();
  if (effect.lens_source && contains_id(erased, *effect.lens_source)) effect.lens_source.reset();
  if (effect.fx_reference_source && contains_id(erased, *effect.fx_reference_source)) effect.fx_reference_source.reset();
  if (effect.texture_source && contains_id(erased, *effect.texture_source)) effect.texture_source.reset();
  if (effect.st_map_source && contains_id(erased, *effect.st_map_source)) effect.st_map_source.reset();
  if (effect.focus_blur_source && contains_id(erased, *effect.focus_blur_source)) effect.focus_blur_source.reset();
  if (effect.surface_source && contains_id(erased, *effect.surface_source)) effect.surface_source.reset();
  if (effect.surface_reflection_source && contains_id(erased, *effect.surface_reflection_source)) effect.surface_reflection_source.reset();
  if (effect.light_wrap_source && contains_id(erased, *effect.light_wrap_source)) effect.light_wrap_source.reset();
  if (effect.light_wrap_point && contains_id(erased, *effect.light_wrap_point)) effect.light_wrap_point.reset();
  if (effect.tone_matte_source && contains_id(erased, *effect.tone_matte_source)) effect.tone_matte_source.reset();
  if (effect.tone_light_point && contains_id(erased, *effect.tone_light_point)) effect.tone_light_point.reset();
  if (effect.refine_matte_keep && contains_id(erased, *effect.refine_matte_keep)) effect.refine_matte_keep.reset();
  if (effect.refine_matte_remove && contains_id(erased, *effect.refine_matte_remove)) effect.refine_matte_remove.reset();
  if (effect.speed_lines_center && contains_id(erased, *effect.speed_lines_center)) effect.speed_lines_center.reset();
  if (effect.lens_flare_light && contains_id(erased, *effect.lens_flare_light)) effect.lens_flare_light.reset();
  if (effect.lens_flare_dirt_image && contains_id(erased, *effect.lens_flare_dirt_image))
    effect.lens_flare_dirt_image.reset();
  for (auto& occluder : effect.lens_flare_occluders)
    if (occluder.object && contains_id(erased, *occluder.object)) occluder.object.reset();
  if (effect.vignette_source && contains_id(erased, *effect.vignette_source)) effect.vignette_source.reset();
  if (effect.speed_lines_path && contains_id(erased, *effect.speed_lines_path)) effect.speed_lines_path.reset();
  std::erase_if(effect.halftone_shapes, [&](const Uuid& shape) { return contains_id(erased, shape); });
  if (effect.mask_source && contains_id(erased, *effect.mask_source)) effect.mask_source.reset();
  if (effect.path_blur_source && contains_id(erased, *effect.path_blur_source))
    effect.path_blur_source.reset();
  if (effect.transition_shape_source && contains_id(erased, *effect.transition_shape_source)) effect.transition_shape_source.reset();
  if (effect.slice_source && contains_id(erased, *effect.slice_source)) effect.slice_source.reset();
  if (effect.coordinate_space_source && contains_id(erased, *effect.coordinate_space_source)) effect.coordinate_space_source.reset();
  if (effect.transition_luma_source && contains_id(erased, *effect.transition_luma_source)) effect.transition_luma_source.reset();
};
for (auto& definition : style_definitions_)
  for (auto& effect : definition.effects) clear_effect_references(effect);
for (const auto& owner : graph_objects(*this)) {
  if (contains_id(erased, owner)) continue;
  auto* object = mutable_object_of(owner);
  if (!object) continue;
  for (auto& graph : object->node_graphs)
    if (!graph_effects(graph).empty())
      for (auto& effect : graph.effects.write()) clear_effect_references(effect);
}
